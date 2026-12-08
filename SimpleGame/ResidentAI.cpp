#include "stdafx.h"
#include "ResidentAI.h"
#include "Civic.h"
#include "Level.h"
#include "Overworld.h"
#include "StoryArc.h"
#include "TransitLayout.h"
#include "Profiler.h"
#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <utility>

namespace tutorial
{
namespace
{
Vector2 Offset(Vector2 p, Vector2 d, float amount)
{
    return {p.x + d.x * amount, p.y + d.y * amount};
}
unsigned int Random(Resident &resident)
{
    auto &state = resident.randomState;
    state ^= state << 13;
    state ^= state >> 17;
    state ^= state << 5;
    return state;
}
bool Clear(const GameState &world, Vector2 p)
{
    if (p.x < kWorldMinX || p.x > kWorldMaxX || p.y < kWorldMinY || p.y > kWorldMaxY ||
        CityLayout::IsQuestSpace(p, .4f) || Overworld::Scenery().IsBlocked(p, .3f) ||
        TransitLayout::IsBlocked(p, .3f))
    {
        return false;
    }
    for (const auto &b : world.buildings)
    {
        if (p.x > b.x - .3f && p.x < b.x + b.width + .3f && p.y > b.y - .3f && p.y < b.y + b.depth + .3f)
        {
            return false;
        }
    }
    return true;
}
bool WalkSegment(const GameState &world, Vector2 from, Vector2 to, bool checkEndpoints, bool crossing = false)
{
    const int steps = (std::max)(1, int(std::ceil(Game::Distance(from, to) / .25f)));
    const int first = checkEndpoints ? 0 : 1;
    const int last = from.x == to.x && from.y == to.y ? 0 : checkEndpoints ? steps : steps - 1;
    for (int i = first; i <= last; ++i)
    {
        Vector2 p = {from.x + (to.x - from.x) * i / steps, from.y + (to.y - from.y) * i / steps};
        if (!Clear(world, p) || (!crossing && RoadNetwork::Get().Contains(p, .32f)))
        {
            return false;
        }
    }
    return true;
}
bool Suitable(ResidentProfession profession, models::SceneryType type)
{
    using P = ResidentProfession;
    using S = models::SceneryType;
    switch (profession)
    {
    case P::Courier:
        return type == S::CargoContainer || type == S::TransitShelter;
    case P::Worker:
        return type == S::LandingPad || type == S::CargoContainer;
    case P::Engineer:
        return type == S::Transformer || type == S::HVAC;
    case P::Technician:
        return type == S::CommRelay || type == S::ChargePost;
    case P::Student:
        return type == S::TransitShelter || type == S::Bench;
    case P::Merchant:
        return type == S::TransitShelter || type == S::CargoContainer;
    case P::Observer:
        return type == S::SurveyTripod || type == S::CommRelay;
    case P::Explorer:
        return type == S::Wayfinding || type == S::LandingPad;
    default:
        return type == S::Bench || type == S::Planter;
    }
}
} // namespace

CityResidents &CityResidents::Get()
{
    static CityResidents residents;
    return residents;
}
size_t CityResidents::NavigationNodeCount() const
{
    return nodes.size();
}
std::uint64_t CityResidents::NavigationFingerprint() const
{
    std::uint64_t hash = 1469598103934665603ull;
    auto mix = [&hash](std::uint64_t value) { hash = (hash ^ value) * 1099511628211ull; };
    for (const auto &node : nodes)
    {
        mix(std::hash<float>{}(node.position.x));
        mix(std::hash<float>{}(node.position.y));
        mix(node.city);
        mix(node.component);
        mix(node.sidewalk);
        mix(node.links.size());
        for (const auto &link : node.links)
        {
            mix(link.to);
            mix(link.crossing);
        }
    }
    return hash;
}
bool CityResidents::CanWalkSegment(const GameState &world, Vector2 from, Vector2 to)
{
    if (story::StoryArc::Get().LegacyHaloPointInLossZone(from, .5f) ||
        story::StoryArc::Get().LegacyHaloPointInLossZone(to, .5f))
    {
        return false;
    }
    return WalkSegment(world, from, to, true);
}
void CityResidents::Build(const GameState &world)
{
    profiling::Scope timer(profiling::Timer::NpcNavigation);
    nodes.clear();
    nodeCells.clear();
    auto addNode = [&](Node node) {
        nodeCells[{int(std::floor(node.position.x / 4)), int(std::floor(node.position.y / 4))}].push_back(
            int(nodes.size()));
        nodes.push_back(std::move(node));
    };
    const auto &net = RoadNetwork::Get();
    constexpr int width = 87, height = 79;
    for (int city = 0; city < Overworld::kCityCount; ++city)
    {
        auto center = Overworld::Cities()[city].center;
        std::vector<int> grid(width * height, -1);
        for (int y = 0; y < height; ++y)
        {
            for (int x = 0; x < width; ++x)
            {
                Vector2 p = {center.x + x - 43, center.y + y - 39};
                if (CanWalkSegment(world, p, p))
                {
                    grid[y * width + x] = int(nodes.size());
                    addNode({p, city, -1, {}});
                    nodes.back().sidewalk = net.Contains(p, 1.5f) || CityPlan::IsWalkway(p);
                }
            }
        }
        for (int y = 0; y < height; ++y)
        {
            for (int x = 0; x < width; ++x)
            {
                int a = grid[y * width + x];
                if (a < 0)
                {
                    continue;
                }
                for (Vector2 delta : {Vector2{1, 0}, {0, 1}, {1, 1}, {-1, 1}})
                {
                    int nx = x + int(delta.x), ny = y + int(delta.y);
                    if (nx < 0 || nx >= width || ny >= height)
                    {
                        continue;
                    }
                    int b = grid[ny * width + nx];
                    // Both endpoints were validated while filling the grid; preserve every interior sample.
                    if (b >= 0 && WalkSegment(world, nodes[a].position, nodes[b].position, false))
                    {
                        nodes[a].links.push_back({b, -1});
                        nodes[b].links.push_back({a, -1});
                    }
                }
            }
        }
        // Crossing endpoints and the holograms use exactly the same arm geometry.
        for (size_t j = 0; j < net.junctions.size(); ++j)
        {
            const auto &junction = net.junctions[j];
            if (!net.IsSignalized(int(j)) || Game::Distance(center, junction.position) > 48)
            {
                continue;
            }
            for (int arm : junction.outgoing)
            {
                const auto &lane = net.lanes[arm];
                if (lane.slot != 0)
                {
                    continue;
                }
                Vector2 normal = {-lane.direction.y, lane.direction.x};
                auto across = Offset(junction.position, lane.direction, junction.radius + 1.f);
                float half = net.roads[lane.road].lanes * RoadNetwork::kLaneWidth * .5f + .95f;
                for (int direction = 0; direction < 2; ++direction)
                {
                    // Opposing pedestrians use separated tracks, avoiding a head-on crossing deadlock.
                    const float side = direction ? -1.f : 1.f;
                    auto track = Offset(across, lane.direction, side * .27f);
                    Vector2 ends[] = {Offset(track, normal, half * side),
                                      Offset(track, normal, -half * side)};
                    int anchors[] = {Nearest(world, ends[0], city, 2.5f),
                                     Nearest(world, ends[1], city, 2.5f)};
                    if (anchors[0] < 0 || anchors[1] < 0)
                    {
                        continue;
                    }
                    bool clear = true;
                    const int steps = int(std::ceil(half * 8));
                    for (int sample = 0; sample <= steps; ++sample)
                    {
                        clear &= Clear(world, Offset(ends[0], normal, -half * side * 2 * sample / steps));
                    }
                    if (!clear)
                    {
                        continue;
                    }
                    const int a = int(nodes.size()), b = a + 1;
                    addNode({ends[0], city, -1, {{anchors[0], -1}, {b, int(j)}}, true});
                    addNode({ends[1], city, -1, {{anchors[1], -1}}, true});
                    nodes[anchors[0]].links.push_back({a, -1});
                    nodes[anchors[1]].links.push_back({b, -1});
                }
            }
        }
    }
    int component = 0;
    for (size_t start = 0; start < nodes.size(); ++start)
    {
        if (nodes[start].component >= 0)
        {
            continue;
        }
        std::vector<int> open = {int(start)};
        nodes[start].component = component;
        for (size_t next = 0; next < open.size(); ++next)
        {
            for (const auto &link : nodes[open[next]].links)
            {
                if (nodes[link.to].component < 0)
                {
                    nodes[link.to].component = component;
                    open.push_back(link.to);
                }
            }
        }
        ++component;
    }
    workplaces.assign(Overworld::kCityCount * 10, {});
    for (int city = 0; city < Overworld::kCityCount; ++city)
    {
        const auto center = Overworld::Cities()[city].center;
        for (const auto &prop : Overworld::Scenery().Props())
        {
            if (Game::Distance(center, prop.position) > 48)
            {
                continue;
            }
            for (int profession = 0; profession < 10; ++profession)
            {
                if (!Suitable(static_cast<ResidentProfession>(profession), prop.type))
                {
                    continue;
                }
                for (float x : {prop.minimum.x - .8f, prop.maximum.x + .8f})
                {
                    int target = Nearest(world, {x, prop.position.y}, city, 3);
                    if (target >= 0)
                    {
                        workplaces[city * 10 + profession].push_back(target);
                    }
                }
            }
        }
    }
}
int CityResidents::Nearest(const GameState &world, Vector2 position, int city, float limit) const
{
    int nearest = -1;
    const int minX = int(std::floor((position.x - limit) / 4)),
              maxX = int(std::floor((position.x + limit) / 4));
    const int minY = int(std::floor((position.y - limit) / 4)),
              maxY = int(std::floor((position.y + limit) / 4));
    for (int x = minX; x <= maxX; ++x)
    {
        for (int y = minY; y <= maxY; ++y)
        {
            const auto cell = nodeCells.find({x, y});
            if (cell == nodeCells.end())
            {
                continue;
            }
            for (int i : cell->second)
            {
                if (nodes[i].city != city)
                {
                    continue;
                }
                float distance = Game::Distance(position, nodes[i].position);
                // Preserve the original lowest-node-index choice for equal-distance anchors.
                if ((distance < limit || (nearest >= 0 && distance == limit && i < nearest)) &&
                    CanWalkSegment(world, position, nodes[i].position))
                {
                    nearest = i;
                    limit = distance;
                }
            }
        }
    }
    return nearest;
}
void CityResidents::RefreshSidewalks()
{
    for (auto &node : nodes)
    {
        node.sidewalk = node.baseSidewalk;
    }
}
void CityResidents::Reset(GameState &world)
{
    decisionCursor = 0;
    // Reuse the fixed city's graph across resets unless physical obstacle bounds change.
    size_t signature = 0x63816bu;
    auto mix = [&signature](float value) {
        signature ^= std::hash<float>{}(value) + size_t(0x9e3779b9u) + (signature << 6) + (signature >> 2);
    };
    for (const auto &b : world.buildings)
    {
        mix(b.x);
        mix(b.y);
        mix(b.width);
        mix(b.depth);
    }
    for (const auto &prop : Overworld::Scenery().Props())
    {
        mix(prop.minimum.x);
        mix(prop.minimum.y);
        mix(prop.maximum.x);
        mix(prop.maximum.y);
        mix(prop.solid ? 1.f : 0.f);
        mix(float(prop.type));
    }
    if (nodes.empty() || signature != layoutSignature)
    {
        Build(world);
        for (auto &node : nodes)
        {
            node.baseSidewalk = node.sidewalk;
        }
        layoutSignature = signature;
    }
    RefreshSidewalks();
    for (size_t i = 0; i < world.residents.size(); ++i)
    {
        auto &resident = world.residents[i];
        resident.home = resident.destination = resident.position;
        resident.route.clear();
        resident.routeCursor = 0;
        resident.crossingJunction = -1;
        resident.routineStep = 0;
        resident.randomState = 0x639b27u + unsigned(i) * 7919;
        resident.speed = .5f + (Random(resident) % 26) * .01f;
        if (resident.profession == ResidentProfession::Guard)
        {
            resident.speed += .15f;
        }
        if (resident.profession == ResidentProfession::Courier)
        {
            resident.speed += .3f;
        }
        resident.waitSeconds = float(i % 19) * .13f;
        resident.activity = ResidentActivity::Resting;
        resident.conversationSeconds = resident.blockedSeconds = 0;
        resident.destinationIsWork = false;
        resident.facing.walking = false;
        resident.threat = {};
        resident.decision = ai::Decision::Routine;
        resident.perceptionCooldown = float(i % 7) * ai::PerceptionSettings::kScanPhaseSeconds;
    }
}
bool CityResidents::FindRoute(int from, int to, Resident &resident)
{
    profiling::Scope timer(profiling::Timer::NpcNavigation);
    profiling::Count(profiling::Counter::NpcPathRequests);
    searchNodes.resize(nodes.size());
    if (++searchGeneration == 0)
    {
        std::fill(searchNodes.begin(), searchNodes.end(), SearchNode{});
        searchGeneration = 1;
    }
    auto visit = [&](int index) -> SearchNode & {
        auto &node = searchNodes[index];
        if (node.generation != searchGeneration)
        {
            node = {(std::numeric_limits<float>::max)(), -1, -1, searchGeneration};
        }
        return node;
    };
    using Candidate = std::pair<float, int>;
    searchOpen.clear();
    auto push = [&](Candidate candidate) {
        searchOpen.push_back(candidate);
        std::push_heap(searchOpen.begin(), searchOpen.end(), std::greater<Candidate>{});
    };
    visit(from).cost = 0;
    push({Game::Distance(nodes[from].position, nodes[to].position), from});
    while (!searchOpen.empty())
    {
        std::pop_heap(searchOpen.begin(), searchOpen.end(), std::greater<Candidate>{});
        auto [priority, current] = searchOpen.back();
        searchOpen.pop_back();
        if (priority >
            visit(current).cost + Game::Distance(nodes[current].position, nodes[to].position) + .001f)
        {
            continue;
        }
        profiling::Count(profiling::Counter::NpcPathVisitedCells);
        if (current == to)
        {
            break;
        }
        for (const auto &link : nodes[current].links)
        {
            const float cost = visit(current).cost +
                               Game::Distance(nodes[current].position, nodes[link.to].position) *
                                   (nodes[link.to].sidewalk ? 1.f : 1.35f) +
                               (link.crossing >= 0 ? 3.f : 0.f);
            auto &next = visit(link.to);
            if (cost < next.cost)
            {
                next.cost = cost;
                next.previous = current;
                next.crossing = link.crossing;
                push({cost + Game::Distance(nodes[link.to].position, nodes[to].position), link.to});
            }
        }
    }
    if (visit(to).previous < 0)
    {
        return false;
    }
    resident.route.clear();
    for (int step = to; step != from; step = searchNodes[step].previous)
    {
        resident.route.push_back({nodes[step].position, searchNodes[step].crossing});
    }
    resident.route.push_back({nodes[from].position, -1});
    std::reverse(resident.route.begin(), resident.route.end());
    resident.routeCursor = 0;
    resident.destination = nodes[to].position;
    resident.crossingJunction = -1;
    ++resident.routineStep;
    return true;
}
bool CityResidents::Plan(GameState &world, Resident &resident)
{
    profiling::Count(profiling::Counter::NpcDecisions);
    int from = Nearest(world, resident.position, resident.cityIndex, 3);
    if (from < 0)
    {
        return false;
    }
    resident.destinationIsWork = false;
    int to = -1;
    const bool duty = resident.profession != ResidentProfession::Guard && resident.routineStep % 3 != 2;
    if (duty)
    {
        std::vector<int> sites;
        for (int target : workplaces[resident.cityIndex * 10 + int(resident.profession)])
        {
            if (nodes[target].component == nodes[from].component &&
                Game::Distance(resident.position, nodes[target].position) > 4)
            {
                sites.push_back(target);
            }
        }
        if (!sites.empty())
        {
            to = sites[Random(resident) % sites.size()];
            resident.destinationIsWork = true;
        }
    }
    else if (resident.profession != ResidentProfession::Guard)
    {
        to = Nearest(world, resident.home, resident.cityIndex, 4);
    }
    if (to < 0 || nodes[to].component != nodes[from].component ||
        Game::Distance(nodes[from].position, nodes[to].position) < 4)
    {
        // A bounded reachable fallback, not a teleport or an unwalkable random world coordinate.
        resident.destinationIsWork = false;
        std::vector<int> candidates;
        for (size_t i = 0; i < nodes.size(); ++i)
        {
            if (nodes[i].city == resident.cityIndex && nodes[i].sidewalk &&
                nodes[i].component == nodes[from].component &&
                Game::Distance(nodes[i].position, resident.position) > 7)
            {
                candidates.push_back(int(i));
            }
        }
        if (candidates.empty())
        {
            return false;
        }
        to = candidates[Random(resident) % candidates.size()];
    }
    return FindRoute(from, to, resident);
}
void CityResidents::UpdateThreat(GameState &world, Resident &resident, size_t index, float dt)
{
    const bool remembered = resident.threat.Known();
    resident.threat.Advance(dt);
    if (remembered && !resident.threat.Known())
    {
        profiling::Count(profiling::Counter::NpcMemoriesExpired);
    }
    resident.perceptionCooldown -= dt;
    if (resident.perceptionCooldown <= 0)
    {
        profiling::Scope timer(profiling::Timer::NpcPerception);
        resident.perceptionCooldown = ai::PerceptionSettings::kScanSeconds +
                                      float(index % 4) * ai::PerceptionSettings::kScanSpreadSeconds;
        const float reputation = CivicJustice::State().infamy;
        const bool watcher = resident.profession == ResidentProfession::Guard ||
                             resident.profession == ResidentProfession::Observer;
        const ai::Vision vision{3 + reputation * .05f, watcher ? 1.4f : 1.1f, 1.2f, .8f};
        const bool exterior = !world.IsInsideAny() && !Game::Get().IsSurfaceMine() &&
                              !world.aircraft.mounted;
        const float height = world.isBikeMounted ? world.bikeElevation : 0;
        profiling::Count(profiling::Counter::NpcPerceptionQueries);
        const bool sees =
            exterior && reputation >= 25 &&
            ai::Perception::InSight({resident.position.x, resident.position.y, 0}, resident.facing.yaw,
                                    {world.playerPosition.x, world.playerPosition.y, height}, vision) &&
            CivicJustice::ClearLine(resident.position, world.playerPosition);
        resident.threat.Observe(sees, watcher ? ai::PerceptionSettings::kWatcherMemorySeconds
                                              : ai::PerceptionSettings::kCivilianMemorySeconds);
        if (sees)
        {
            resident.lastThreat = world.playerPosition;
            profiling::Count(profiling::Counter::NpcVisualDetections);
        }
    }
    const bool watcher = resident.profession == ResidentProfession::Guard ||
                         resident.profession == ResidentProfession::Observer;
    resident.decision =
        ai::Perception::Decide(watcher ? ai::Role::Watcher : ai::Role::Civilian, resident.threat,
                               Game::Distance(resident.position, resident.lastThreat));
    resident.fearSeconds = (std::max)(resident.fearSeconds, resident.threat.Remaining());
}
void CityResidents::Update(GameState &world, float dt, int activeCity, int *decisionBudget)
{
    profiling::Scope timer(profiling::Timer::NpcUpdate);
    dt = Game::Clamp(dt, 0, .05f);
    if (dt <= 0 || world.isPaused)
    {
        return;
    }
    // Bound replanning bursts when a city loads; every resident still advances movement each frame.
    int localBudget = 2;
    int &budget = decisionBudget ? *decisionBudget : localBudget;
    for (size_t step = 0; step < world.residents.size(); ++step)
    {
        size_t index = (decisionCursor + step) % world.residents.size();
        auto &resident = world.residents[index];
        if (activeCity >= 0 && resident.cityIndex != activeCity)
        {
            continue;
        }
        resident.facing.walking = false;
        if (index == Overworld::kKainResidentSlot && game::GameLevels::Chapter().GetState().kainJoined)
        {
            resident.activity = ResidentActivity::Resting;
            resident.crossingJunction = -1;
            resident.route.clear();
            resident.routeCursor = 0;
            continue;
        }
        if (resident.health <= 0)
        {
            resident.threat.Forget();
            resident.decision = ai::Decision::Routine;
            resident.activity = ResidentActivity::Dead;
            resident.crossingJunction = -1;
            resident.route.clear();
            resident.routeCursor = 0;
            continue;
        }
        if (resident.impact.seconds > 0)
        {
            resident.activity = ResidentActivity::Injured;
            resident.blockedSeconds = 0;
            continue;
        }
        resident.fearSeconds = (std::max)(0.f, resident.fearSeconds - dt);
        UpdateThreat(world, resident, index, dt);
        if (resident.threat.Known() && resident.crossingJunction < 0 &&
            resident.decision == ai::Decision::Observe)
        {
            resident.facing.yaw = std::atan2(resident.lastThreat.y - resident.position.y,
                                             resident.lastThreat.x - resident.position.x);
            resident.activity = ResidentActivity::Patrolling;
            resident.conversationSeconds = resident.blockedSeconds = 0;
            continue;
        }
        if (resident.threat.Known() && resident.crossingJunction < 0 &&
            resident.decision == ai::Decision::Withdraw)
        {
            auto before = resident.position;
            float angle = std::atan2(before.y - resident.lastThreat.y, before.x - resident.lastThreat.x);
            for (float turn : {0.f, .6f, -.6f, 1.2f, -1.2f})
            {
                Vector2 next = {before.x + std::cos(angle + turn) * 2.2f * dt,
                                before.y + std::sin(angle + turn) * 2.2f * dt};
                if (CanWalkSegment(world, before, next))
                {
                    resident.position = BodyCollision::MoveResident(index, before, next);
                    break;
                }
            }
            resident.activity = ResidentActivity::Fleeing;
            resident.conversationSeconds = 0;
            resident.route.clear();
            resident.routeCursor = 0;
            resident.facing.Update(before, resident.position, dt);
            continue;
        }
        const auto before = resident.position;
        if (resident.conversationSeconds > 0 && resident.activity != ResidentActivity::Crossing)
        {
            const std::string myScene = "resident/" + std::to_string(index);
            const bool activeChat = world.dialogue.active && !world.dialogue.blocking &&
                                    world.dialogue.sceneId == myScene;
            const float distToPlayer = Game::Distance(resident.position, world.playerPosition);
            if (activeChat && distToPlayer > 5.5f)
            {
                world.dialogue.active = false;
                resident.conversationSeconds = 0.f;
            }
            else
            {
                if (activeChat)
                {
                    resident.conversationSeconds = (std::max)(resident.conversationSeconds, 1.5f);
                }
                else
                {
                    resident.conversationSeconds = (std::max)(0.f, resident.conversationSeconds - dt);
                }
                const float dx = world.playerPosition.x - resident.position.x;
                const float dy = world.playerPosition.y - resident.position.y;
                if (dx * dx + dy * dy > 1.e-4f)
                {
                    const float targetYaw = std::atan2(dy, dx);
                    float diff = targetYaw - resident.facing.yaw;
                    while (diff > kPi)
                    {
                        diff -= 2.f * kPi;
                    }
                    while (diff < -kPi)
                    {
                        diff += 2.f * kPi;
                    }
                    resident.facing.yaw += std::clamp(diff, -8.5f * dt, 8.5f * dt);
                }
                resident.activity = ResidentActivity::Talking;
                resident.facing.walking = false;
                resident.blockedSeconds = 0;
                continue;
            }
        }
        resident.waitSeconds = (std::max)(0.f, resident.waitSeconds - dt);
        resident.peerCooldown = (std::max)(0.f, resident.peerCooldown - dt);
        if (resident.peerChatSeconds > 0.f && resident.crossingJunction < 0)
        {
            const bool validPartner =
                resident.peerPartner >= 0 && size_t(resident.peerPartner) < world.residents.size() &&
                world.residents[size_t(resident.peerPartner)].health > 0 &&
                world.residents[size_t(resident.peerPartner)].fearSeconds <= 0.f &&
                Game::Distance(resident.position, world.residents[size_t(resident.peerPartner)].position) < 3.2f;
            if (!validPartner)
            {
                resident.peerChatSeconds = 0.f;
                resident.peerPartner = -1;
            }
            else
            {
                resident.peerChatSeconds = (std::max)(0.f, resident.peerChatSeconds - dt);
                const auto &other = world.residents[size_t(resident.peerPartner)];
                const float dx = other.position.x - resident.position.x;
                const float dy = other.position.y - resident.position.y;
                if (dx * dx + dy * dy > 1.e-4f)
                {
                    float diff = std::atan2(dy, dx) - resident.facing.yaw;
                    while (diff > kPi) diff -= 2.f * kPi;
                    while (diff < -kPi) diff += 2.f * kPi;
                    resident.facing.yaw += std::clamp(diff, -8.f * dt, 8.f * dt);
                }
                resident.activity = ResidentActivity::Talking;
                resident.facing.walking = false;
                resident.blockedSeconds = 0.f;
                if (resident.peerChatSeconds <= 0.f)
                {
                    resident.peerPartner = -1;
                    resident.ambientLine.clear();
                }
                continue;
            }
        }
        else if (resident.crossingJunction < 0 && resident.peerCooldown <= 0.f && resident.waitSeconds <= 0.f &&
                 resident.activity == ResidentActivity::Walking)
        {
            for (size_t otherIdx = index + 1; otherIdx < world.residents.size(); ++otherIdx)
            {
                auto &other = world.residents[otherIdx];
                if (other.cityIndex != resident.cityIndex || other.health <= 0 || other.fearSeconds > 0.f ||
                    other.crossingJunction >= 0 || other.peerChatSeconds > 0.f || other.peerCooldown > 0.f ||
                    other.conversationSeconds > 0.f)
                {
                    continue;
                }
                const float d = Game::Distance(resident.position, other.position);
                if (d >= .85f && d <= 1.75f && (Random(resident) % 100u) < 18u)
                {
                    const float dur = 4.2f + float(Random(resident) % 4u);
                    resident.peerPartner = int(otherIdx);
                    other.peerPartner = int(index);
                    resident.peerChatSeconds = other.peerChatSeconds = dur;
                    resident.peerCooldown = other.peerCooldown = dur + 18.f;
                    static constexpr const char *kCityChats[][2] = {
                        {"오늘 광장 쪽이 꽤 활기차네.", "그러게, 상점도 벌써 문 열었더라."},
                        {"퇴근길에 정비소 잠깐 들러야 해.", "부품 재고는 넉넉하다던데 다행이네."},
                        {"외곽 중계환 보수 끝났대?", "응, 이제 다른 도시 오가기 편해졌어."},
                        {"잠깐 숨 좀 돌리고 갈까?", "좋아, 여기서 몇 분만 얘기하자."}};
                    const size_t pick = (index + otherIdx) % std::size(kCityChats);
                    resident.ambientLine = kCityChats[pick][0];
                    other.ambientLine = kCityChats[pick][1];
                    break;
                }
            }
        }
        if (resident.activity == ResidentActivity::Talking)
        {
            resident.activity = ResidentActivity::Resting;
        }
        if (resident.routeCursor >= resident.route.size())
        {
            if (resident.waitSeconds > 0 || budget <= 0)
            {
                continue;
            }
            --budget;
            if (!Plan(world, resident))
            {
                resident.activity = ResidentActivity::NoRoute;
                resident.waitSeconds = 4;
            }
            continue;
        }
        auto waypoint = resident.route[resident.routeCursor];
        if (waypoint.crossing >= 0 && resident.crossingJunction < 0)
        {
            const float travel = Game::Distance(resident.position, waypoint.position) / resident.speed;
            if (!Overworld::Traffic().CanStartCrossing(
                    waypoint.crossing, travel,
                    Overworld::Traffic().CrossingRoad(waypoint.crossing, resident.position)))
            {
                resident.activity = ResidentActivity::WaitingSignal;
                resident.blockedSeconds = 0;
                continue;
            }
            resident.crossingJunction = waypoint.crossing;
        }
        resident.activity = resident.crossingJunction >= 0                     ? ResidentActivity::Crossing
                            : resident.profession == ResidentProfession::Guard ? ResidentActivity::Patrolling
                                                                               : ResidentActivity::Walking;
        const float distance = Game::Distance(before, waypoint.position);
        const float amount = (std::min)(distance, resident.speed * dt);
        Vector2 next = distance > .0001f
                           ? Vector2{before.x + (waypoint.position.x - before.x) * amount / distance,
                                     before.y + (waypoint.position.y - before.y) * amount / distance}
                           : waypoint.position;
        // Graph edges (including the initial connector) were validated against immutable obstacles.
        // Don't rescan every building/prop/road for every moving resident every frame.
        auto crowded = [&](Vector2 candidate) {
            if (!world.Mounted() && Game::Distance(candidate, world.playerPosition) < .65f &&
                Game::Distance(candidate, world.playerPosition) <
                    Game::Distance(before, world.playerPosition))
            {
                return true;
            }
            for (size_t other = 0; other < world.residents.size(); ++other)
            {
                const auto &person = world.residents[other];
                if ((world.surfaceExploration && person.cityIndex != resident.cityIndex) ||
                    person.health <= 0 || other == index ||
                    (other == Overworld::kKainResidentSlot &&
                     game::GameLevels::Chapter().GetState().kainJoined))
                {
                    continue;
                }
                if (Game::Distance(candidate, person.position) < .38f &&
                    Game::Distance(candidate, person.position) < Game::Distance(before, person.position))
                {
                    return true;
                }
            }
            return false;
        };
        if (resident.crossingJunction < 0 && waypoint.crossing < 0 && crowded(waypoint.position) &&
            resident.routeCursor + 1 < resident.route.size() &&
            resident.route[resident.routeCursor + 1].crossing < 0 &&
            CanWalkSegment(world, before, resident.route[resident.routeCursor + 1].position))
        {
            ++resident.routeCursor;
            resident.blockedSeconds = 0;
            continue;
        }
        const bool sharedGoal = resident.crossingJunction < 0 &&
                                resident.routeCursor + 1 == resident.route.size() && distance <= .65f &&
                                crowded(waypoint.position) &&
                                CanWalkSegment(world, before, waypoint.position);
        bool blocked = crowded(next);
        bool sidestepping = false;
        auto clearStep = [&](Vector2 candidate) {
            if (resident.crossingJunction < 0)
            {
                return CanWalkSegment(world, before, candidate);
            }
            const auto entry =
                resident.routeCursor > 0 ? resident.route[resident.routeCursor - 1].position : before;
            const Vector2 axis{waypoint.position.x - entry.x, waypoint.position.y - entry.y};
            const float length = std::hypot(axis.x, axis.y);
            if (length < .001f ||
                std::abs((candidate.x - entry.x) * axis.y - (candidate.y - entry.y) * axis.x) / length > .5f)
            {
                return false;
            }
            return WalkSegment(world, before, candidate, true, true);
        };
        if (!blocked && resident.blockedSeconds >= .35f)
        {
            blocked = !clearStep(waypoint.position);
        }
        if (blocked && resident.blockedSeconds >= .35f && amount > .001f)
        {
            // Opposing pedestrians step to their own right. Crossing actors stay within
            // their reserved crosswalk; other detours stay off roads.
            const float angle = std::atan2(waypoint.position.y - before.y, waypoint.position.x - before.x);
            for (float turn : {-.9f, -kPi * .5f})
            {
                const Vector2 detour{before.x + std::cos(angle + turn) * amount,
                                     before.y + std::sin(angle + turn) * amount};
                if (!crowded(detour) && clearStep(detour))
                {
                    next = detour;
                    blocked = false;
                    sidestepping = true;
                    break;
                }
            }
        }
        if (!blocked)
        {
            resident.position = BodyCollision::MoveResident(index, before, next);
            blocked = amount > .001f && Game::Distance(before, resident.position) < amount * .2f;
        }
        resident.facing.Update(before, resident.position, dt);
        if (blocked && !sharedGoal)
        {
            resident.blockedSeconds += dt;
            if (resident.crossingJunction < 0)
            {
                resident.activity = ResidentActivity::Yielding;
                if (resident.blockedSeconds > 2)
                {
                    resident.route.clear();
                    resident.routeCursor = 0;
                    resident.waitSeconds = .4f + (Random(resident) % 10) * .1f;
                    resident.blockedSeconds = 0;
                }
            }
            continue;
        }
        resident.blockedSeconds = sidestepping ? .35f : 0;
        if (sidestepping && resident.crossingJunction < 0)
        {
            resident.activity = ResidentActivity::Yielding;
        }
        if (Game::Distance(resident.position, waypoint.position) <= (sharedGoal ? .65f : .08f))
        {
            resident.crossingJunction = -1;
            resident.activity = resident.profession == ResidentProfession::Guard
                                    ? ResidentActivity::Patrolling
                                    : ResidentActivity::Walking;
            ++resident.routeCursor;
            if (resident.routeCursor == resident.route.size())
            {
                bool resting = !resident.destinationIsWork || resident.routineStep % 3 == 0 ||
                               resident.profession == ResidentProfession::Citizen ||
                               resident.profession == ResidentProfession::Student;
                resident.activity = resting ? ResidentActivity::Resting : ResidentActivity::Working;
                resident.waitSeconds = resident.profession == ResidentProfession::Guard ? 1.5f
                                       : resident.profession == ResidentProfession::Courier
                                           ? 2.5f
                                           : 5.f + Random(resident) % 8;
            }
        }
    }
    if (!world.residents.empty())
    {
        decisionCursor = (decisionCursor + 1) % world.residents.size();
    }
}
const char *CityResidents::ProfessionName(ResidentProfession profession)
{
    constexpr const char *names[] = {"배송 기사", "교대 근무자", "정비공", "경비원",    "학생",
                                     "상인",      "주민",        "관측원", "통신 기사", "탐사원"};
    return names[size_t(profession)];
}
const char *CityResidents::ActivityName(ResidentActivity activity)
{
    constexpr const char *names[] = {"resting",  "walking", "patrolling", "waiting_signal",
                                     "crossing", "working", "talking",    "yielding",
                                     "no_route", "fleeing", "injured",    "dead"};
    return names[size_t(activity)];
}
const char *CityResidents::ActivityLabel(const Resident &resident)
{
    if (resident.threat.Known() && resident.decision == ai::Decision::Observe &&
        resident.crossingJunction < 0 && resident.activity == ResidentActivity::Patrolling)
    {
        return "위험 관찰 / 거리 유지";
    }
    if (resident.activity == ResidentActivity::Working)
    {
        switch (resident.profession)
        {
        case ResidentProfession::Engineer:
            return "전력·공조 설비 점검";
        case ResidentProfession::Technician:
            return "통신·충전 설비 점검";
        case ResidentProfession::Courier:
            return "물류 전달 확인";
        case ResidentProfession::Worker:
            return "교대 작업장 확인";
        case ResidentProfession::Merchant:
            return "물류·거래 장소 확인";
        case ResidentProfession::Observer:
            return "관측 장치 기록";
        case ResidentProfession::Explorer:
            return "탐사·출발 준비";
        default:
            return "직업 활동";
        }
    }
    constexpr const char *labels[] = {"휴식",
                                      "보행로 이동",
                                      "구역 순찰",
                                      "횡단 신호 대기",
                                      "횡단보도 이동",
                                      "직업 활동",
                                      "플레이어와 대화",
                                      "보행자 양보",
                                      "경로 재탐색 대기",
                                      "기억한 위험 지점 회피",
                                      "피격 / 회복",
                                      "사망"};
    return labels[size_t(resident.activity)];
}
} // namespace tutorial
