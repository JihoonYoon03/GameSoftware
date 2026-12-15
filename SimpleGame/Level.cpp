#include "stdafx.h"
#include "Level.h"
#include "PlayerCombat.h"
#include "Story.h"
#include "StoryArc.h"
#include "Overworld.h"
#include "Civic.h"
#include "FieldMinigame.h"
#include "Hud.h"
#include "Profiler.h"
#include "ResourceAssets.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <queue>
#include <random>
#include <utility>

namespace game
{

namespace
{
template <class Walkable> bool BodyHitsTile(tutorial::Vector2 p, Walkable walkable)
{
    constexpr float radius = .16f;
    for (int y = int(std::floor(p.y - radius)); y <= int(std::floor(p.y + radius)); ++y)
    {
        for (int x = int(std::floor(p.x - radius)); x <= int(std::floor(p.x + radius)); ++x)
        {
            if (!walkable(x, y))
            {
                float dx = p.x - tutorial::Game::Clamp(p.x, float(x), float(x + 1));
                float dy = p.y - tutorial::Game::Clamp(p.y, float(y), float(y + 1));
                if (dx * dx + dy * dy < radius * radius)
                {
                    return true;
                }
            }
        }
    }
    return false;
}
} // namespace

// ============================================================================
// MineQuest
// ============================================================================
MineQuestStage MineQuest::GetStage() const
{
    return stage;
}
bool MineQuest::Advance(MineQuestStage expected)
{
    if (stage != expected || stage == MineQuestStage::Complete ||
        (expected == MineQuestStage::TravelToMine && !riaJoined))
    {
        return false;
    }
    stage = static_cast<MineQuestStage>(static_cast<int>(stage) + 1);
    return true;
}
bool MineQuest::BeginJourney()
{
    if (stage < MineQuestStage::TravelToMine)
    {
        return false;
    }
    riaJoined = true;
    return true;
}
bool MineQuest::IsRiaJoined() const
{
    return riaJoined;
}
bool MineQuest::IsPowerBypassed() const
{
    return stage >= MineQuestStage::InvestigateSignal;
}
bool MineQuest::AreCoordinatesFound() const
{
    return stage >= MineQuestStage::ReturnToHalo;
}
std::optional<tutorial::Vector2> MineQuest::InvestigationTarget() const
{
    switch (stage)
    {
    case MineQuestStage::BypassPower: return kPowerBypass;
    case MineQuestStage::InvestigateSignal: return kRuinSignal;
    case MineQuestStage::InvestigateGlyph: return kObserverGlyph;
    case MineQuestStage::CollectCoordinates: return kCoordinateTerminal;
    default: return std::nullopt;
    }
}

const char *MineQuest::GetObjective() const
{
    switch (stage)
    {
    case MineQuestStage::ShowRecord:
        return "헤일로 광장의 리아에게 신호 기록 보여 주기 [E]";
    case MineQuestStage::CheckCityRelay:
        return "리아와 함께 신호 발신 경로 추적 [E]";
    case MineQuestStage::TravelToMine:
        return "광산 입구에서 도보로 진입 [E]";
    case MineQuestStage::BypassPower:
        return "주 갱도 끝의 비상 배전반에서 전력 우회 [E]";
    case MineQuestStage::InvestigateSignal:
        return "격벽 너머 지하 유적의 구조 신호 조사 [E]";
    case MineQuestStage::InvestigateGlyph:
        return "구조 신호 옆 벽면의 문양 조사 [E]";
    case MineQuestStage::CollectCoordinates:
        return "유적 안쪽 단말에서 중계 좌표 확보 [E]";
    case MineQuestStage::ReturnToHalo:
        return "광산을 나와 헤일로의 리아에게 좌표 보고 [E]";
    case MineQuestStage::Complete:
        return "광산 조사 완료 / 리아와 대화해 1장 개척지 조사 시작";
    }
    return "광산 조사";
}
const char *MineQuest::GetRiaDialogue() const
{
    switch (stage)
    {
    case MineQuestStage::ShowRecord:
        return "리아 / 전망대에서 받아 온 기록부터 들려 줘. 어디를 거쳐 들어온 건지 뜯어봐야지.";
    case MineQuestStage::CheckCityRelay:
        return "리아 / 목소리만 들어선 장비 오류인지 진짜인지 몰라. 단말에 걸어서 경로를 추적해 보자.";
    case MineQuestStage::TravelToMine:
        return "리아 / 잡음 밑에 낡은 광산 통신선 주소가 겹쳐 있어. 바이크 타고 가자—입구에선 내려서 들어가야 해.";
    case MineQuestStage::BypassPower:
        return "리아 / 격벽이 전기가 끊겨서 꼼짝도 안 해. 주 갱도 끝 배전반에서 비상 전력부터 우회하자.";
    case MineQuestStage::InvestigateSignal:
        return "리아 / 좋다, 격벽 열렸어! 비상등 켜진 쪽으로 따라가서 구조 신호 발신지부터 보자.";
    case MineQuestStage::InvestigateGlyph:
        return "리아 / 잠깐… 신호 나오는 돌벽에 사람 형상이 새겨져 있어. 가까이 와서 봐 줄래?";
    case MineQuestStage::CollectCoordinates:
        return "리아 / 문양은 사진으로 남겨 뒀어. 안쪽 단말에 신호가 스쳐 간 좌표가 아직 남아 있을 거야.";
    case MineQuestStage::ReturnToHalo:
        return "리아 / 좌표는 챙겼어. 입구로 빠져나가서 헤일로로 돌아가자.";
    case MineQuestStage::Complete:
        return "리아 / 광산 보고는 끝났어. 이제 1장 외곽 개척지 현장을 돌아볼 차례야.";
    }
    return "리아 / 손에 쥔 기록부터 다시 펼쳐 보자.";
}
namespace
{
constexpr int kDirections[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
constexpr float kPi = tutorial::kPi;
} // namespace

// ============================================================================
// MineMap
// ============================================================================
MineMap::MineMap(MineLevel &owner) : level(owner), state(owner.GetState())
{
}
void MineMap::Carve(int x, int y)
{
    if (x > 0 && y > 0 && x < kMapSize - 1 && y < kMapSize - 1)
    {
        state.tiles[y * kMapSize + x] = Tile::Floor;
    }
}

void MineMap::Room(int left, int top, int right, int bottom)
{
    for (int y = top; y <= bottom; ++y)
    {
        for (int x = left; x <= right; ++x)
        {
            Carve(x, y);
        }
    }
}

std::vector<int> MineMap::Distances(tutorial::Vector2 destination, bool ignoreGate)
{
    std::vector<int> distances(kMapSize * kMapSize, -1);
    int x = int(std::floor(destination.x)), y = int(std::floor(destination.y));
    if (!IsWalkable(x, y))
    {
        return distances;
    }
    std::queue<int> frontier;
    frontier.push(y * kMapSize + x);
    distances[y * kMapSize + x] = 0;
    while (!frontier.empty())
    {
        int cell = frontier.front();
        frontier.pop();
        for (const auto &direction : kDirections)
        {
            int nx = cell % kMapSize + direction[0], ny = cell / kMapSize + direction[1];
            if (nx < 0 || nx >= kMapSize || ny < 0 || ny >= kMapSize)
            {
                continue;
            }
            int next = ny * kMapSize + nx;
            bool walkable = ignoreGate ? state.tiles[next] != Tile::Wall : IsWalkable(nx, ny);
            if (walkable && distances[next] < 0)
            {
                distances[next] = distances[cell] + 1;
                frontier.push(next);
            }
        }
    }
    return distances;
}

bool MineMap::IsGateCell(int x, int y)
{
    return x == kMineGateX && y >= kMineGateY - 3 && y <= kMineGateY + 3;
}

bool MineMap::IsWalkable(int x, int y)
{
    return x >= 0 && y >= 0 && x < kMapSize && y < kMapSize && state.tiles.size() == kMapSize * kMapSize &&
           state.tiles[y * kMapSize + x] != Tile::Wall && (!IsGateCell(x, y) || level.PowerAvailable());
}

bool MineMap::IsBlocked(tutorial::Vector2 position)
{
    profiling::Count(profiling::Counter::CollisionQueries);
    return BodyHitsTile(position, [this](int x, int y) { return IsWalkable(x, y); });
}

bool MineMap::HasLineOfSight(tutorial::Vector2 from, tutorial::Vector2 to)
{
    profiling::Count(profiling::Counter::LineOfSightQueries);
    int steps = (std::max)(1, int(tutorial::Game::Distance(from, to) / .12f));
    for (int i = 0; i <= steps; ++i)
    {
        float t = float(i) / steps;
        if (!IsWalkable(int(std::floor(from.x + (to.x - from.x) * t)),
                        int(std::floor(from.y + (to.y - from.y) * t))))
        {
            return false;
        }
    }
    return true;
}

bool MineMap::IsExplored(tutorial::Vector2 p) const
{
    int x = int(std::floor(p.x)), y = int(std::floor(p.y));
    return x >= 0 && y >= 0 && x < kMapSize && y < kMapSize && state.explored.size() == kMapSize * kMapSize &&
           state.explored[y * kMapSize + x] != 0;
}
void MineMap::Reveal(tutorial::Vector2 position)
{
    if (state.explored.size() != kMapSize * kMapSize)
    {
        state.explored.assign(kMapSize * kMapSize, 0);
    }
    constexpr float radius = 4;
    for (int y = (std::max)(0, int(position.y - radius));
         y <= (std::min)(kMapSize - 1, int(position.y + radius)); ++y)
    {
        for (int x = (std::max)(0, int(position.x - radius));
             x <= (std::min)(kMapSize - 1, int(position.x + radius)); ++x)
        {
            tutorial::Vector2 center = {x + .5f, y + .5f};
            if (tutorial::Game::Distance(position, center) > radius)
            {
                continue;
            }
            // The final wall cell may be remembered, but nothing behind that wall is disclosed.
            float distance = tutorial::Game::Distance(position, center);
            float fraction = distance > .7f ? (distance - .7f) / distance : 0;
            tutorial::Vector2 near = {position.x + (center.x - position.x) * fraction,
                                      position.y + (center.y - position.y) * fraction};
            if (HasLineOfSight(position, near))
            {
                state.explored[y * kMapSize + x] = 1;
            }
        }
    }
}
std::vector<tutorial::Vector2> MineMap::FindRoute(tutorial::Vector2 from, tutorial::Vector2 to)
{
    profiling::Scope timer(profiling::Timer::NpcNavigation);
    profiling::Count(profiling::Counter::NpcPathRequests);
    auto distances = Distances(to);
    std::vector<tutorial::Vector2> route;
    int x = int(std::floor(from.x)), y = int(std::floor(from.y));
    if (!IsWalkable(x, y) || distances[y * kMapSize + x] < 0)
    {
        return route;
    }
    // First reach the current cell center; turns then remain clear of wall corners.
    route.push_back({x + .5f, y + .5f});
    while (distances[y * kMapSize + x] > 0)
    {
        int current = distances[y * kMapSize + x];
        for (const auto &direction : kDirections)
        {
            int nx = x + direction[0], ny = y + direction[1];
            if (IsWalkable(nx, ny) && distances[ny * kMapSize + nx] == current - 1)
            {
                x = nx;
                y = ny;
                route.push_back({x + .5f, y + .5f});
                profiling::Count(profiling::Counter::NpcPathVisitedCells);
                break;
            }
        }
    }
    return route;
}

void MineMap::UpdateNavigation()
{
    auto &world = tutorial::Game::Get().GetState();
    profiling::Scope timer(profiling::Timer::Navigation);
    state.navigationDistances = Distances(world.playerPosition);
}

void MineMap::Generate(std::uint32_t seed)
{
    profiling::Scope timer(profiling::Timer::MapGeneration);
    state.mapRevision = ++level.generationRevision;
    state.seed = seed;
    state.bossAwakened = state.bossDefeated = false;
    state.tiles.assign(kMapSize * kMapSize, Tile::Wall);
    std::mt19937 random(seed);
    auto integer = [&random](int low, int high) {
        return std::uniform_int_distribution<int>(low, high)(random);
    };
    auto chamber = [this](int x, int y, int rx, int ry) {
        for (int dy = -ry; dy <= ry; ++dy)
        {
            for (int dx = -rx; dx <= rx; ++dx)
            {
                if (float(dx * dx) / (rx * rx) + float(dy * dy) / (ry * ry) <= 1.15f)
                {
                    Carve(x + dx, y + dy);
                }
            }
        }
    };
    auto passage = [&chamber, &integer](tutorial::Vector2 from, tutorial::Vector2 to) {
        // A drifting midpoint breaks up straight grid corridors; circular brushes widen turns.
        tutorial::Vector2 middle = {(from.x + to.x) * .5f + integer(-5, 5),
                                    (from.y + to.y) * .5f + integer(-5, 5)};
        for (auto segment : {std::make_pair(from, middle), std::make_pair(middle, to)})
        {
            int steps =
                (std::max)(1, int(std::ceil(tutorial::Game::Distance(segment.first, segment.second) * 2)));
            int radius = integer(3, 4);
            for (int step = 0; step <= steps; ++step)
            {
                float t = float(step) / steps;
                chamber(int(segment.first.x + (segment.second.x - segment.first.x) * t),
                        int(segment.first.y + (segment.second.y - segment.first.y) * t), radius, radius);
            }
        }
    };
    // Each half has its own connected, loop-rich graph. The quest bulkhead is the only crossing.
    std::vector<tutorial::Vector2> nodes;
    for (int side = 0; side < 2; ++side)
    {
        for (int row = 0; row < 6; ++row)
        {
            for (int column = 0; column < 3; ++column)
            {
                tutorial::Vector2 p = {float(side * 64 + 12 + column * 18 + integer(-3, 3)),
                                       float(12 + row * 20 + integer(-4, 4))};
                nodes.push_back(p);
                chamber(int(p.x), int(p.y), integer(5, 9), integer(5, 9));
                if (column > 0)
                {
                    passage(nodes.back(), nodes[nodes.size() - 2]);
                }
                if (row > 0)
                {
                    passage(nodes.back(), nodes[nodes.size() - 4]);
                }
            }
        }
    }
    auto attach = [&nodes, &chamber, &passage](tutorial::Vector2 p) {
        const tutorial::Vector2 *nearest = nullptr;
        float distance = 1.e9f;
        for (const auto &node : nodes)
        {
            if ((node.x < kMineGateX) != (p.x < kMineGateX))
            {
                continue;
            }
            float candidate = tutorial::Game::Distance(p, node);
            if (candidate < distance)
            {
                distance = candidate;
                nearest = &node;
            }
        }
        chamber(int(p.x), int(p.y), 5, 5);
        if (nearest)
        {
            passage(p, *nearest);
        }
    };
    for (auto p : {state.entry,
                   kPowerBypass,
                   kRuinSignal,
                   kObserverGlyph,
                   kCoordinateTerminal,
                   tutorial::Vector2{35.5f, 41.5f},
                   {23.5f, 87.5f},
                   {89.5f, 31.5f},
                   {107.5f, 73.5f},
                   {54.5f, kMineGateY + .5f},
                   {74.5f, kMineGateY + .5f}})
    {
        attach(p);
    }
    Room(54, kMineGateY - 3, 74, kMineGateY + 3);
    Room(93, 82, 117, 111); // Final ruin chamber provides room for readable boss patterns.
    for (int y = 1; y < kMapSize - 1; ++y)
    {
        if (!IsGateCell(kMineGateX, y))
        {
            state.tiles[y * kMapSize + kMineGateX] = Tile::Wall;
        }
    }
    auto connected = Distances(state.entry, true);
    state.reachableCells.clear();
    for (int cell = 0; cell < kMapSize * kMapSize; ++cell)
    {
        if (connected[cell] < 0)
        {
            state.tiles[cell] = Tile::Wall;
        }
        else
        {
            state.reachableCells.push_back(cell);
        }
    }
    state.lights = {{state.entry, 4.8f},
                    {{35.5f, 41.5f}, 3.2f},
                    {{23.5f, 87.5f}, 3.2f},
                    {kPowerBypass, 3.5f},
                    {{kMineGateX + .5f, kMineGateY + .5f}, 4.f, true},
                    {{89.5f, 31.5f}, 3.2f},
                    {{107.5f, 73.5f}, 3.2f},
                    {kRuinSignal, 3.8f},
                    {kCoordinateTerminal, 3.f}};
    state.rescueGroups = {
        {{35.5f, 41.5f}, false}, {{23.5f, 87.5f}, true}, {{89.5f, 31.5f}, false}, {{107.5f, 73.5f}, true}};
    state.survivors.clear();
    state.rescuedPeople = 0;
    state.returnedPeople = 0;
    state.scannerCooldown = 0;
    state.scannerSeconds = 0;
    state.scannerOrigin = state.entry;
    state.scannerRadius = 0;
    std::uint64_t id = 1;
    for (size_t i = 0; i < state.rescueGroups.size(); ++i)
    {
        auto center = state.rescueGroups[i].position;
        for (int member = 0; member < 3; ++member)
        {
            state.survivors.push_back({id++, i, {center.x + (member - 1) * .6f, center.y + .5f}});
            state.survivors.back().gender = (member + i) % 2 ? models::Gender::Female : models::Gender::Male;
            state.survivors.back().hair =
                models::HairStyle((member + i * 3) % size_t(models::HairStyle::Count));
        }
    }
    std::shuffle(state.reachableCells.begin(), state.reachableCells.end(), random);
    state.enemies.clear();
    int elitesAssigned = 0;
    for (int cell : state.reachableCells)
    {
        tutorial::Vector2 position = {cell % kMapSize + .5f, cell / kMapSize + .5f};
        if (tutorial::Game::Distance(position, state.entry) < kEnemySpawnRadius ||
            tutorial::Game::Distance(position, kPowerBypass) < 2 ||
            IsGateCell(cell % kMapSize, cell / kMapSize))
        {
            continue;
        }
        Enemy spawned{position};
        const size_t idx = state.enemies.size();
        spawned.sector = position.x < float(kMineGateX) ? 1 : (position.x < 96.f ? 2 : 3);
        const bool deepEnough = (elitesAssigned == 0 && spawned.sector == 1 && position.y > 52.f) ||
                                (elitesAssigned == 1 && spawned.sector == 2) ||
                                (elitesAssigned == 2 && spawned.sector == 3);
        if (elitesAssigned < 3 && idx >= 18 && deepEnough)
        {
            spawned.kind = MineEnemyKind::RuinElite;
            spawned.maxHealth = kRuinEliteHealth;
            spawned.health = kRuinEliteHealth;
            ++elitesAssigned;
        }
        else if (idx % 5 == 2)
        {
            spawned.kind = MineEnemyKind::Spitter;
            spawned.maxHealth = 43;
            spawned.health = 43;
        }
        else if (idx % 7 == 4)
        {
            spawned.kind = MineEnemyKind::ArmoredBrute;
            spawned.maxHealth = 98;
            spawned.health = 98;
        }
        else
        {
            spawned.kind = MineEnemyKind::Crawler;
            spawned.maxHealth = kEnemyMaxHealth;
            spawned.health = kEnemyMaxHealth;
        }
        state.enemies.push_back(spawned);
        if (state.enemies.size() == kEnemyPopulation)
        {
            break;
        }
    }
    // Deterministically place 20 harvestable resource nodes (10 IronVein, 4 PrismCrystal, 6 SupplyCrate).
    state.resourceNodes.clear();
    state.resourcePings.clear();
    state.huntStreak = 0;
    state.huntStreakTimer = 0.f;
    state.elitesDefeated = 0;
    state.veinsHarvested = 0;
    int ironCount = 0, crystalCount = 0, crateCount = 0;
    for (int cell : state.reachableCells)
    {
        if (state.resourceNodes.size() >= 20)
        {
            break;
        }
        tutorial::Vector2 position = {cell % kMapSize + .5f, cell / kMapSize + .5f};
        if (tutorial::Game::Distance(position, state.entry) < 7.f ||
            tutorial::Game::Distance(position, kPowerBypass) < 2.5f ||
            tutorial::Game::Distance(position, kRuinSignal) < 2.5f ||
            tutorial::Game::Distance(position, kObserverGlyph) < 2.5f ||
            tutorial::Game::Distance(position, kCoordinateTerminal) < 2.5f ||
            IsGateCell(cell % kMapSize, cell / kMapSize))
        {
            continue;
        }
        bool tooClose = false;
        for (const auto &node : state.resourceNodes)
        {
            if (tutorial::Game::Distance(position, node.position) < 9.f)
            {
                tooClose = true;
                break;
            }
        }
        if (tooClose)
        {
            continue;
        }
        MineNodeKind kind = MineNodeKind::IronVein;
        int yield = 2;
        if (position.x > float(kMineGateX) + 4.f && crystalCount < 4)
        {
            kind = MineNodeKind::PrismCrystal;
            yield = 4;
            ++crystalCount;
        }
        else if (crateCount < 6 && (state.resourceNodes.size() % 3 == 1))
        {
            kind = MineNodeKind::SupplyCrate;
            yield = 2;
            ++crateCount;
        }
        else if (ironCount < 10)
        {
            kind = MineNodeKind::IronVein;
            yield = 3;
            ++ironCount;
        }
        else if (crateCount < 6)
        {
            kind = MineNodeKind::SupplyCrate;
            yield = 2;
            ++crateCount;
        }
        else
        {
            continue;
        }
        state.resourceNodes.push_back(
            {position, kind, false, yield, unsigned(cell) ^ (seed * 2654435761u)});
    }
    state.drops.clear();
    state.bullets.clear();
    state.tracers.clear();
    state.scannerContacts.clear();
    state.riaPosition = {state.entry.x + 1, state.entry.y + 1};
    state.riaFacing = {};
    state.riaCombat = {};
    state.riaRoute.clear();
    state.riaRouteIndex = 0;
    state.navigationDistances = Distances(state.entry);
    state.generated = true;
    state.explored.assign(kMapSize * kMapSize, 0);
    state.meleeSeconds = 0;
    Reveal(state.entry);
}

// ============================================================================
// MineCombat
// ============================================================================
MineCombat::MineCombat(MineLevel &owner) : level(owner), state(owner.GetState())
{
}
void MineCombat::MoveEnemy(Enemy &enemy, float deltaSeconds, tutorial::Vector2 target, bool playerTarget)
{
    int x = int(std::floor(enemy.position.x)), y = int(std::floor(enemy.position.y));
    if (!level.Map().IsWalkable(x, y) || state.navigationDistances.empty())
    {
        return;
    }
    int best = state.navigationDistances[y * kMapSize + x];
    if ((playerTarget && (best < 0 || best > 19)) ||
        tutorial::Game::Distance(target, state.entry) < kSafeAreaRadius)
    {
        return;
    }
    auto previous = enemy.position;
    if (playerTarget && !level.Map().HasLineOfSight(enemy.position, target))
    {
        target = {x + .5f, y + .5f};
        constexpr int directions[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
        for (const auto &direction : directions)
        {
            int nx = x + direction[0], ny = y + direction[1];
            if (level.Map().IsWalkable(nx, ny))
            {
                int distance = state.navigationDistances[ny * kMapSize + nx];
                if (distance >= 0 && distance < best)
                {
                    best = distance;
                    const tutorial::Vector2 center{nx + .5f, ny + .5f};
                    // Reach this cell's center before taking a turn across a blocked corner.
                    target = level.Map().HasLineOfSight(enemy.position, center)
                                 ? center
                                 : tutorial::Vector2{x + .5f, y + .5f};
                }
            }
        }
    }
    float distance = tutorial::Game::Distance(enemy.position, target);
    if (distance < .6f && level.Map().HasLineOfSight(enemy.position, enemy.target))
    {
        return;
    }
    float step = (std::min)(distance, 1.35f * deltaSeconds);
    if (distance < .0001f)
    {
        return;
    }
    const float angle = std::atan2(target.y - previous.y, target.x - previous.x);
    for (float turn : {0.f, .6f, -.6f, 1.2f, -1.2f})
    {
        const tutorial::Vector2 next{previous.x + std::cos(angle + turn) * step,
                                     previous.y + std::sin(angle + turn) * step};
        if (tutorial::Game::Distance(next, state.entry) < kSafeAreaRadius || level.Map().IsBlocked(next) ||
            !level.Map().HasLineOfSight(previous, next))
        {
            continue;
        }
        const bool crowded = std::any_of(state.enemies.begin(), state.enemies.end(), [&](const Enemy &other) {
            return &other != &enemy && other.health > 0 &&
                   tutorial::Game::Distance(next, other.position) < .42f &&
                   tutorial::Game::Distance(next, other.position) <
                       tutorial::Game::Distance(previous, other.position);
        });
        if (!crowded)
        {
            enemy.position = next;
            break;
        }
    }
    enemy.facing.Update(previous, enemy.position, deltaSeconds);
}

void MineCombat::AdvanceBullet(Bullet &bullet, float movement)
{
    // Swept substeps prevent tunnelling through walls or enemies on slow frames.
    int steps = (std::max)(1, int(std::ceil(movement / .08f)));
    float step = movement / steps;
    for (int i = 0; i < steps && bullet.remaining > 0; ++i)
    {
        tutorial::Vector2 next = {bullet.position.x + bullet.direction.x * step,
                                  bullet.position.y + bullet.direction.y * step};
        if (!level.Map().IsWalkable(int(std::floor(next.x)), int(std::floor(next.y))))
        {
            bullet.remaining = 0;
            break;
        }
        bullet.position = next;
        bullet.remaining = (std::max)(0.f, bullet.remaining - step);
        if (bullet.enemyOwned)
        {
            auto &world = tutorial::Game::Get().GetState();
            if (state.player.health > 0 && tutorial::Game::Distance(next, world.playerPosition) < .42f)
            {
                if (state.invulnerability <= 0 && !world.playerMotion.mobility.Invulnerable())
                {
                    state.player.health -= (std::max)(1, bullet.damage - state.player.defense);
                    world.InterruptDodge();
                    world.AddCameraImpulse({bullet.direction.x * .08f, bullet.direction.y * .08f},
                                           tutorial::Game::Clamp(.22f + float(bullet.damage) * .012f, .26f, .62f));
                    state.invulnerability = .40f;
                    if (state.player.health <= 0)
                    {
                        tutorial::CivicJustice::State().playerImpact.StartRagdoll(
                            {bullet.direction.x * 2.4f, bullet.direction.y * 2.4f}, world.facingYaw);
                        tutorial::HospitalRecovery::Begin();
                    }
                }
                bullet.remaining = 0;
                break;
            }
            continue;
        }
        for (size_t j = 0; j < state.enemies.size(); ++j)
        {
            if (state.enemies[j].health > 0 &&
                tutorial::Game::Distance(next, state.enemies[j].position) <
                    (state.enemies[j].kind == MineEnemyKind::RuinBoss ? .8f : state.enemies[j].kind == MineEnemyKind::RuinElite ? .55f : .4f))
            {
                DamageEnemy(j, bullet.damage, bullet.playerOwned);
                bullet.remaining = 0;
                break;
            }
        }
    }
}
void MineCombat::UpdateBullets(float deltaSeconds)
{
    for (auto &bullet : state.bullets)
    {
        auto start = bullet.position;
        AdvanceBullet(bullet, (std::min)(bullet.remaining, bullet.speed * deltaSeconds));
        state.tracers.push_back({start, bullet.position, bullet.guardianVolley && bullet.remaining <= 0 ? .18f : .12f,
                                 !bullet.playerOwned, 0.f, bullet.guardianVolley, bullet.remaining <= 0});
    }
    auto &bullets = state.bullets;
    bullets.erase(std::remove_if(bullets.begin(), bullets.end(),
                                 [](const Bullet &bullet) { return bullet.remaining <= 0; }),
                  bullets.end());
    if (state.tracers.size() > 256)
    {
        state.tracers.erase(state.tracers.begin(), state.tracers.end() - 256);
    }
}

void MineCombat::Attack()
{
    auto &g = tutorial::Game::Get();
    auto &world = g.GetState();
    if (!state.loadout.IsFirearmEquipped())
    {
        Melee();
        return;
    }
    if (!combat::PlayerCombat::Allow(combat::CombatAction::Fire, combat::CombatArea::Mine))
    {
        return;
    }
    combat::Shot shot;
    const float aimAngle = GameLevels::FireAngle();
    if (!g.ActiveFirearm().TryFire(aimAngle, shot))
    {
        return;
    }
    const auto recoilDir = MineLevel::GetAimDirection(shot.angle);
    world.AddCameraImpulse({-recoilDir.x * .038f, -recoilDir.y * .038f}, .12f);
    const bool focused = world.playerMotion.mobility.ConsumeFocus();
    if (focused)
    {
        shot.angle = aimAngle + (shot.angle - aimAngle) * .45f;
    }
    // A shot is a position-bearing sound event, not permission to track its shooter through walls.
    for (auto &enemy : state.enemies)
    {
        if (enemy.health > 0 && !enemy.threat.Visible() &&
            tutorial::Game::Distance(enemy.position, world.playerPosition) <
                ai::PerceptionSettings::kSoundRange)
        {
            enemy.target = world.playerPosition;
            enemy.threat.Remember(ai::Stimulus::Sound, ai::PerceptionSettings::kCombatMemorySeconds);
            enemy.teamwork = {ai::TeamTask::Investigate, 0, 0};
            enemy.searchRoute.clear();
            enemy.searchWaypoint = 0;
            profiling::Count(profiling::Counter::NpcStimuliReceived);
        }
    }
    auto aim = level.GetAimDirection(aimAngle);
    world.playerAnimation.Fire();
    auto pose = g.PlayerPose(1);
    auto muzzle = models::ModelRig::Muzzle(pose);
    float muzzleDistance =
        std::sqrt(muzzle.x * muzzle.x + muzzle.y * muzzle.y) * models::WorldScale::characterScale;
    const int finalDamage = int((shot.damage + (state.player.level - 1) * 4) * (focused ? 1.3f : 1.f));
    Bullet bullet = {world.playerPosition, aim, shot.speed, shot.range, finalDamage};
    // A gun pressed against a wall cannot spawn a projectile on its far side.
    AdvanceBullet(bullet, muzzleDistance);
    if (bullet.remaining > 0)
    {
        bullet.direction = level.GetAimDirection(shot.angle);
        state.bullets.push_back(bullet);
    }
    state.muzzleFlash = .055f;
}

void MineCombat::Melee()
{
    auto &world = tutorial::Game::Get().GetState();
    if (state.meleeSeconds > 0 || !combat::PlayerCombat::Allow(combat::CombatAction::Melee, combat::CombatArea::Mine))
    {
        return;
    }
    state.meleeSeconds = .65f;
    const bool focused = world.playerMotion.mobility.ConsumeFocus();
    auto aim = level.GetAimDirection(GameLevels::FireAngle());
    size_t closest = state.enemies.size();
    float best = .95f;
    for (size_t i = 0; i < state.enemies.size(); ++i)
    {
        const auto &enemy = state.enemies[i];
        float dx = enemy.position.x - world.playerPosition.x, dy = enemy.position.y - world.playerPosition.y;
        float distance = std::hypot(dx, dy);
        if (enemy.health > 0 && distance < best &&
            (distance < .35f || dx * aim.x + dy * aim.y > distance * .5f) &&
            level.Map().HasLineOfSight(world.playerPosition, enemy.position))
        {
            best = distance;
            closest = i;
        }
    }
    if (closest < state.enemies.size())
    {
        DamageEnemy(closest, int((9 + (std::min)(10, (state.player.level - 1) / 2)) * (focused ? 1.3f : 1.f)));
    }
}

void MineCombat::Reload()
{
    const auto context = combat::PlayerCombat::Current();
    auto &weapon = tutorial::Game::Get().ActiveFirearm();
    if (combat::PlayerCombat::Allow(combat::CombatAction::Reload, context.area) && weapon.Reload())
    {
        tutorial::Game::Get().ShowNotice(std::string(weapon.GetName()) +
                                         " / 재장전 중. 예비 탄창은 제한 없이 보급됩니다.");
    }
}

bool MineCombat::DamageEnemy(size_t index, int damage, bool playerCredit)
{
    if (index >= state.enemies.size() || damage <= 0 || state.enemies[index].health <= 0)
    {
        return false;
    }
    auto &enemy = state.enemies[index];
    if (enemy.kind == MineEnemyKind::RuinBoss && enemy.phase == MineAttackPhase::Absorb)
    {
        enemy.absorbedEnergy = (std::min)(100000, enemy.absorbedEnergy + damage);
        if (!enemy.enraged && enemy.absorbedEnergy >= kRuinBossHealth / 6)
        {
            enemy.enraged = true;
            enemy.enragedAt = tutorial::Game::Get().GetState().animationTimeSeconds;
            tutorial::Game::Get().ShowNotice("수호자 광폭화 / 흡수 에너지 임계치 도달! 공격 템포가 빨라집니다. 흡수 중에는 사격을 멈추세요.");
        }
        return false;
    }
    enemy.health = (std::max)(0, enemy.health - damage);
    if (playerCredit && enemy.health > 0)
    {
        enemy.target = tutorial::Game::Get().GetState().playerPosition;
        enemy.threat.Remember(ai::Stimulus::Report, ai::PerceptionSettings::kCombatMemorySeconds);
        enemy.teamwork = {ai::TeamTask::Investigate, 0, 0};
        enemy.searchRoute.clear();
        enemy.searchWaypoint = 0;
        profiling::Count(profiling::Counter::NpcStimuliReceived);
    }
    if (enemy.health > 0)
    {
        return false;
    }
    enemy.threat.Forget();
    enemy.decision = ai::Decision::Routine;
    enemy.teamwork = {};
    enemy.searchRoute.clear();
    enemy.searchWaypoint = 0;
    ++state.totalEnemyDeaths;
    enemy.respawnSeconds = 15;
    enemy.defeatedAt = tutorial::Game::Get().GetState().animationTimeSeconds;
    if (enemy.kind == MineEnemyKind::RuinBoss)
    {
        state.bossDefeated = true;
        const bool ria = tutorial::Game::Get().HasCompanion(tutorial::CompanionId::Ria, tutorial::CompanionPlace::Mine) && state.riaCombat.health > 0;
        tutorial::Dialogue::Say("MQ00/mine/guardian_defeated", ria
            ? "리아 / 멈췄어… 구조 신호는 아직 남아 있어. 저건 발신자가 아니라, 여기로 접근하는 걸 막던 개체 같아. 단말 좌표부터 챙겨서 나가자."
            : "현장 기록 / 수호 개체가 활동을 멈췄다. 구조 신호는 여전히 남아 있다. 단말의 중계 좌표를 확보하면 신호가 거쳐 간 경로를 추적할 수 있다.");
    }
    if (!playerCredit)
    {
        profiling::Count(profiling::Counter::NpcEnemyKills);
        return true; // NPC defence does not grant unattended player rewards.
    }
    ++state.kills;
    ++state.huntStreak;
    state.huntStreakTimer = 12.f;
    const float streakMult = 1.f + 0.15f * float((std::min)(6, (std::max)(0, state.huntStreak - 1)));
    // A seeded 30% roll replaces guaranteed drops (at least 70% fewer ordinary pickups).
    unsigned loot = state.seed ^ (state.totalEnemyDeaths * 0x9e3779b9u);
    loot ^= loot >> 16; loot *= 0x7feb352du; loot ^= loot >> 15;
    if (loot % 100u < 30u)
    {
        state.drops.push_back({enemy.position, (loot / 100u) % 2u ? ItemKind::RecoveryKit : ItemKind::Salvage,
                               state.nextDropActorId++});
    }
    int bonusCredits = 4;
    int bonusExp = 0;
    if (enemy.kind == MineEnemyKind::RuinElite)
    {
        ++state.elitesDefeated;
        bonusCredits = 45;
        bonusExp = 45;

        tutorial::Game::Get().ShowNotice(
            "정예 개체 처치 / 유적 수호체 격파! (현상금 +" +
            std::to_string(int(std::round(float(bonusCredits) * streakMult))) + " Cr)");
    }
    else if (enemy.kind == MineEnemyKind::ArmoredBrute)
    {
        bonusCredits = 18;
        bonusExp = 12;

    }
    else if (enemy.kind == MineEnemyKind::Spitter)
    {
        bonusCredits = 10;
        bonusExp = 6;
    }
    if (enemy.kind == MineEnemyKind::RuinBoss)
    {
        bonusCredits = 180;
        bonusExp = 180;
    }
    const int earnedCredits = int(std::round(float(bonusCredits) * streakMult));
    state.player.credits = (std::min)(PlayerStats::kMaximumCredits, state.player.credits + earnedCredits);
    if (state.drops.size() > 128)
    {
        state.drops.erase(state.drops.begin(), state.drops.end() - 128);
    }
    level.AddExperience(int(std::round(float(kExperiencePerKill + bonusExp) * streakMult)));
    return true;
}

void MineCombat::Update(float deltaSeconds)
{
    auto &world = tutorial::Game::Get().GetState();
    state.pistol.Update(deltaSeconds);
    state.carbine.Update(deltaSeconds);
    state.meleeSeconds = (std::max)(0.f, state.meleeSeconds - deltaSeconds);
    float angle = level.GetAimAngle();
    float aimX = std::cos(angle), aimY = std::sin(angle);
    world.facingDirection = std::fabs(aimX) > std::fabs(aimY) ? (aimX < 0 ? 1 : 2) : (aimY < 0 ? 3 : 0);
    state.invulnerability = (std::max)(0.f, state.invulnerability - deltaSeconds);
    state.muzzleFlash = (std::max)(0.f, state.muzzleFlash - deltaSeconds);
    for (auto &tracer : state.tracers)
    {
        tracer.remaining -= deltaSeconds;
    }
    auto &tracers = state.tracers;
    tracers.erase(std::remove_if(tracers.begin(), tracers.end(),
                                 [](const Tracer &tracer) { return tracer.remaining <= 0; }),
                  tracers.end());
    if (world.mouseFiring)
    {
        Attack();
    }
    UpdateBullets(deltaSeconds);
}

void MineCombat::UpdateNpcs(float deltaSeconds)
{
    profiling::Scope cooperationTimer(profiling::Timer::NpcCooperation);
    std::vector<unsigned> claims(state.enemies.size());
    std::vector<bool> protectedTargets(state.enemies.size());
    for (size_t i = 0; i < state.enemies.size(); ++i)
    {
        const auto &enemy = state.enemies[i];
        protectedTargets[i] =
            enemy.health > 0 &&
            std::any_of(state.survivors.begin(), state.survivors.end(), [&](const RescueNpc &person) {
                return (person.combat.health <= 0 || !state.rescueGroups[person.group].combatants) &&
                       tutorial::Game::Distance(enemy.position, person.position) <
                           ai::CooperationSettings::kProtectedRange;
            });
    }
    auto defend = [&](tutorial::Vector2 &position, tutorial::MovementFacing &facing, NpcCombatState &combat,
                      bool armed, bool evacuating, tutorial::Vector2 anchor) {
        combat.pistol.Update(deltaSeconds);
        combat.cooldown = (std::max)(0.f, combat.cooldown - deltaSeconds);
        combat.hitGrace = (std::max)(0.f, combat.hitGrace - deltaSeconds);
        combat.muzzleFlash = (std::max)(0.f, combat.muzzleFlash - deltaSeconds);
        combat.engaged = combat.evading = false;
        combat.teamwork = {};
        const bool remembered = combat.threat.Known();
        combat.threat.Advance(deltaSeconds);
        if (remembered && !combat.threat.Known())
        {
            profiling::Count(profiling::Counter::NpcMemoriesExpired);
        }
        combat.threat.Observe(false, ai::PerceptionSettings::kCombatMemorySeconds);
        if (combat.health <= 0)
        {
            combat.threat.Forget();
            facing.walking = false;
            combat.downedSeconds -= deltaSeconds;
            if (combat.downedSeconds <= 0)
            {
                combat.health = 50;
                combat.hitGrace = 3;
            }
            return;
        }
        if (ai::Support::Busy(combat.support))
        {
            return;
        }
        profiling::Count(profiling::Counter::NpcDecisions);
        size_t target = state.enemies.size();
        float nearest = armed ? 7.f : 3.f;
        float bestScore = (std::numeric_limits<float>::max)();
        for (size_t i = 0; i < state.enemies.size(); ++i)
        {
            const auto &enemy = state.enemies[i];
            float distance = tutorial::Game::Distance(position, enemy.position);
            const float score = ai::Cooperation::TargetScore(distance, claims[i], protectedTargets[i]);
            if (enemy.health > 0 && !(enemy.kind == MineEnemyKind::RuinBoss && enemy.phase == MineAttackPhase::Absorb) &&
                distance < (armed ? 7.f : 3.f) && score < bestScore &&
                level.Map().HasLineOfSight(position, enemy.position))
            {
                nearest = distance;
                bestScore = score;
                target = i;
            }
        }
        if (target == state.enemies.size())
        {
            if (combat.threat.Known())
            {
                combat.aimYaw =
                    std::atan2(combat.lastThreat.y - position.y, combat.lastThreat.x - position.x);
                facing.yaw = combat.aimYaw;
            }
            return;
        }
        auto threat = state.enemies[target].position;
        combat.threat.Observe(true, ai::PerceptionSettings::kCombatMemorySeconds);
        combat.lastThreat = {threat.x, threat.y, 0};
        profiling::Count(profiling::Counter::NpcVisualDetections);
        ++claims[target];
        combat.teamwork = {ai::TeamTask::Defend, target + 1, 0};
        if (protectedTargets[target])
        {
            combat.teamwork.task = ai::TeamTask::Protect;
        }
        profiling::Count(profiling::Counter::NpcTeamAssignments);
        combat.aimYaw = std::atan2(threat.y - position.y, threat.x - position.x);
        combat.engaged = true;
        if (armed)
        {
            if (FriendlyFireBlocked(position, threat, combat))
            {
                combat.teamwork.task = ai::TeamTask::HoldFire;
                profiling::Count(profiling::Counter::NpcFriendlyFireHolds);
                return;
            }
            if (combat.pistol.GetRounds() == 0)
            {
                combat.pistol.Reload();
            }
            if (combat.cooldown > 0 || state.bullets.size() >= 128)
            {
                return;
            }
            const float isoScale = tutorial::WorldCamera::IsoYScale() / 36.f;
            float aim = std::atan2((threat.x - position.x + threat.y - position.y) * isoScale,
                                   threat.x - position.x - threat.y + position.y);
            combat::Shot shot;
            if (!combat.pistol.TryFire(aim, shot))
            {
                return;
            }
            Bullet bullet = {position, level.GetAimDirection(shot.angle), shot.speed, 7.5f, 10, false};
            auto muzzle = models::ModelRig::Muzzle(models::ModelRig::Pose(0, false, true, 1));
            AdvanceBullet(bullet, std::sqrt(muzzle.x * muzzle.x + muzzle.y * muzzle.y) *
                                      models::WorldScale::characterScale);
            profiling::Count(profiling::Counter::NpcShots);
            if (bullet.remaining > 0)
            {
                state.bullets.push_back(bullet);
            }
            combat.cooldown = .55f;
            combat.muzzleFlash = .055f;
        }
        else
        {
            if (nearest < 1.15f && combat.cooldown <= 0)
            {
                DamageEnemy(target, 8, false);
                combat.cooldown = 1.1f;
            }
            // Miners back away within their distress-signal area; evacuees keep following the exit route.
            if (!evacuating && nearest > .01f)
            {
                auto previous = position;
                float step = 1.8f * deltaSeconds;
                tutorial::Vector2 next = {position.x + (position.x - threat.x) / nearest * step,
                                          position.y + (position.y - threat.y) / nearest * step};
                if (!level.Map().IsBlocked(next) && tutorial::Game::Distance(next, anchor) < 3)
                {
                    position = next;
                }
                facing.Update(previous, position, deltaSeconds);
                combat.evading = facing.walking;
            }
        }
    };
    if (tutorial::Game::Get().HasCompanion(tutorial::CompanionId::Ria, tutorial::CompanionPlace::Mine))
    {
        defend(state.riaPosition, state.riaFacing, state.riaCombat, true, false, state.riaPosition);
    }
    if (tutorial::Game::Get().HasCompanion(tutorial::CompanionId::Kain, tutorial::CompanionPlace::Mine))
    {
        defend(state.kain.position, state.kain.facing, state.kain.combat, true, false, state.kain.position);
    }
    for (auto &npc : state.survivors)
    {
        const auto &group = state.rescueGroups[npc.group];
        defend(npc.position, npc.facing, npc.combat, group.combatants, npc.evacuating, group.position);
    }
}

// ============================================================================
// MineCombat — telegraphed elite / ancient guardian patterns
// ============================================================================
void MineCombat::PatternDamage(tutorial::Vector2 from, tutorial::Vector2 to, float radius,
                               int damage, const Enemy *safe)
{
    auto inside = [&](tutorial::Vector2 p) {
        const float dx = to.x - from.x, dy = to.y - from.y;
        const float len2 = dx * dx + dy * dy;
        const float t = len2 > .0001f ? std::clamp(((p.x-from.x)*dx+(p.y-from.y)*dy)/len2, 0.f, 1.f) : 0.f;
        const tutorial::Vector2 nearest{from.x+dx*t, from.y+dy*t};
        if (tutorial::Game::Distance(p, nearest) > radius || !level.Map().HasLineOfSight(nearest, p)) return false;
        if (safe)
            for (auto zone : safe->safeZones)
                if (tutorial::Game::Distance(p, zone) < 1.25f) return false;
        return true;
    };
    auto &game = tutorial::Game::Get();
    auto &w = game.GetState();
    if (state.player.health > 0 && state.invulnerability <= 0 &&
        !w.playerMotion.mobility.Invulnerable() && inside(w.playerPosition))
    {
        state.player.health = (std::max)(0, state.player.health - (std::max)(1, damage-state.player.defense));
        state.invulnerability = .55f;
        w.InterruptDodge();
        if (state.player.health == 0) tutorial::HospitalRecovery::Begin();
    }
    auto hurtNpc = [&](tutorial::Vector2 p, NpcCombatState &npc) {
        if (npc.health > 0 && npc.hitGrace <= 0 && inside(p))
        {
            npc.health = (std::max)(0, npc.health-damage);
            npc.hitGrace = .55f;
            if (!npc.health) { npc.downedSeconds = 12; npc.engaged = false; }
        }
    };
    if (game.HasCompanion(tutorial::CompanionId::Ria, tutorial::CompanionPlace::Mine)) hurtNpc(state.riaPosition, state.riaCombat);
    if (game.HasCompanion(tutorial::CompanionId::Kain, tutorial::CompanionPlace::Mine)) hurtNpc(state.kain.position, state.kain.combat);
    for (auto &npc : state.survivors) hurtNpc(npc.position, npc.combat);
}

bool MineCombat::UpdatePattern(Enemy &enemy, float dt)
{
    const bool boss = enemy.kind == MineEnemyKind::RuinBoss;
    if (!boss && enemy.kind != MineEnemyKind::RuinElite) return false;
    const auto player = tutorial::Game::Get().GetState().playerPosition;
    const float distance = tutorial::Game::Distance(enemy.position, player);
    const float tempo = enemy.enraged ? 1.4f : 1.f;
    auto charge = [&]() {
        enemy.phase = MineAttackPhase::ChargeWindup;
        enemy.patternSeconds = 1.f; // Every charge has a full one-second, non-tracking floor warning.
        enemy.patternOrigin = enemy.position;
        const float angle = std::atan2(player.y-enemy.position.y, player.x-enemy.position.x);
        enemy.facing.yaw = angle;
        const float length = std::clamp(distance+1.5f, 3.f, 10.f);
        enemy.patternTarget = enemy.position;
        for (float d = .12f; d <= length; d += .12f)
        {
            tutorial::Vector2 test{enemy.position.x+std::cos(angle)*d, enemy.position.y+std::sin(angle)*d};
            if (level.Map().IsBlocked(test) || level.Map().IsBlocked({test.x+.4f, test.y}) ||
                level.Map().IsBlocked({test.x-.4f, test.y}) || level.Map().IsBlocked({test.x, test.y+.4f}) ||
                level.Map().IsBlocked({test.x, test.y-.4f})) break;
            enemy.patternTarget = test;
        }
    };
    if (enemy.phase == MineAttackPhase::Idle)
    {
        enemy.patternCooldown = (std::max)(0.f, enemy.patternCooldown-dt);
        if (distance > (boss ? 22.f : 9.f) || !level.Map().HasLineOfSight(enemy.position, player)) return boss;
        if (enemy.patternCooldown > 0) return boss;
        int pattern = 0;
        if (boss)
        {
            // Saved as one plus the last choice (zero means no previous attack).
            static thread_local std::mt19937 random(std::random_device{}());
            const int previous = enemy.patternCycle - 1;
            pattern = std::uniform_int_distribution<int>(0, previous >= 0 && previous < 4 ? 2 : 3)(random);
            if (previous >= 0 && previous < 4 && pattern >= previous) ++pattern;
            enemy.patternCycle = pattern + 1;
        }
        if (pattern == 0)
        {
            enemy.comboRemaining = boss ? 3 : 1;
            charge();
        }
        else if (pattern == 1)
        {
            enemy.phase = MineAttackPhase::EnergyWindup;
            enemy.patternSeconds = 2.f;
            for (size_t z = 0; z < enemy.safeZones.size(); ++z)
            {
                const float angle = enemy.facing.yaw + float(z) * tutorial::kPi * 2.f / 3.f;
                auto candidate = tutorial::Vector2{enemy.position.x+std::cos(angle)*4.2f, enemy.position.y+std::sin(angle)*4.2f};
                bool found = false;
                for (float radius : {4.2f, 3.0f, 1.8f})
                {
                    for (int a = 0; a < 16 && !found; ++a)
                    {
                        const float yaw = angle + float(a) * tutorial::kPi / 8.f;
                        candidate = {enemy.position.x+std::cos(yaw)*radius, enemy.position.y+std::sin(yaw)*radius};
                        if (!level.Map().IsBlocked(candidate) && !level.Map().IsBlocked({candidate.x+1.3f,candidate.y}) &&
                            !level.Map().IsBlocked({candidate.x-1.3f,candidate.y}) && !level.Map().IsBlocked({candidate.x,candidate.y+1.3f}) &&
                            !level.Map().IsBlocked({candidate.x,candidate.y-1.3f}) && level.Map().HasLineOfSight(enemy.position, candidate)) found = true;
                    }
                    if (found) break;
                }
                enemy.safeZones[z] = found ? candidate : player; // A cramped old save still gets a reachable refuge.
            }
            tutorial::Game::Get().ShowNotice("에너지 발산 전조 / 바닥의 푸른 원 안으로 대피하세요!");
        }
        else if (pattern == 2)
        {
            enemy.phase = MineAttackPhase::Volley;
            enemy.patternSeconds = 2.8f / tempo;
            enemy.fireCooldown = .4f / tempo;
            tutorial::Game::Get().ShowNotice("추적 연사 / 멈추지 말고 옆으로 계속 이동하세요!");
        }
        else
        {
            enemy.phase = MineAttackPhase::Absorb;
            enemy.patternSeconds = 4.f;
            enemy.absorbedEnergy = 0;
            tutorial::Game::Get().ShowNotice("피해 흡수 / 4초 동안 피해를 에너지로 전환합니다. 지금은 사격을 멈추세요!");
        }
        return true;
    }
    enemy.facing.walking = false;
    enemy.patternSeconds -= dt;
    if (enemy.phase == MineAttackPhase::ChargeWindup && enemy.patternSeconds <= 0)
    {
        enemy.phase = MineAttackPhase::Charge;
        enemy.patternSeconds = tutorial::Game::Distance(enemy.position, enemy.patternTarget) / (20.f * tempo) + .03f;
    }
    else if (enemy.phase == MineAttackPhase::Charge)
    {
        const auto from = enemy.position;
        const float left = tutorial::Game::Distance(from, enemy.patternTarget);
        const float travel = (std::min)(left, dt * 20.f * tempo);
        if (left > .001f)
        {
            const tutorial::Vector2 dir{(enemy.patternTarget.x-from.x)/left, (enemy.patternTarget.y-from.y)/left};
            for (float d = 0; d < travel; d += .1f)
            {
                const float step = (std::min)(travel, d+.1f);
                const tutorial::Vector2 next{from.x+dir.x*step, from.y+dir.y*step};
                if (level.Map().IsBlocked(next)) break;
                enemy.position = next;
            }
        }
        enemy.facing.walking = true;
        PatternDamage(from, enemy.position, boss ? .95f : .7f, boss ? 132 : 72);
        if (enemy.patternSeconds <= 0 || tutorial::Game::Distance(enemy.position, enemy.patternTarget) < .12f)
        {
            if (--enemy.comboRemaining > 0) charge();
            else { enemy.phase = MineAttackPhase::Recovery; enemy.patternSeconds = .9f / tempo; }
        }
    }
    else if (enemy.phase == MineAttackPhase::EnergyWindup && enemy.patternSeconds <= 0)
    {
        PatternDamage(enemy.position, enemy.position, 8.f, 156, &enemy);
        enemy.phase = MineAttackPhase::EnergyBurst;
        enemy.patternSeconds = .35f;
    }
    else if (enemy.phase == MineAttackPhase::Volley)
    {
        enemy.fireCooldown -= dt;
        if (enemy.fireCooldown <= 0 && state.bullets.size() < 128)
        {
            const float angle = std::atan2(player.y-enemy.position.y, player.x-enemy.position.x);
            enemy.facing.yaw = angle;
            state.bullets.push_back({enemy.position, {std::cos(angle), std::sin(angle)}, 10.f, 22.f, 8,
                                     false, false, 0.f, true, true});
            enemy.firedAt = tutorial::Game::Get().GetState().animationTimeSeconds;
            enemy.fireCooldown += .15f / tempo;
        }
        if (enemy.patternSeconds <= 0) { enemy.phase = MineAttackPhase::Recovery; enemy.patternSeconds = 1.f / tempo; }
    }
    else if (enemy.patternSeconds <= 0 &&
             (enemy.phase == MineAttackPhase::EnergyBurst || enemy.phase == MineAttackPhase::Absorb))
    {
        enemy.phase = MineAttackPhase::Recovery;
        enemy.patternSeconds = 1.f / tempo;
    }
    else if (enemy.phase == MineAttackPhase::Recovery && enemy.patternSeconds <= 0)
    {
        enemy.phase = MineAttackPhase::Idle;
        enemy.patternCooldown = (boss ? .8f : 4.f) / tempo;
    }
    return enemy.phase != MineAttackPhase::Idle || boss;
}

void MineCombat::UpdateEnemies(float deltaSeconds)
{
    auto &world = tutorial::Game::Get().GetState();
    int searchBudget = ai::PerceptionSettings::kEnemySearchBudget;
    state.navigationCooldown -= deltaSeconds;
    if (state.navigationCooldown <= 0)
    {
        level.Map().UpdateNavigation();
        state.navigationCooldown = .3f;
    }
    for (auto &enemy : state.enemies)
    {
        const bool remembered = enemy.threat.Known();
        enemy.threat.Advance(deltaSeconds);
        if (!enemy.threat.Known())
        {
            enemy.teamwork = {};
        }
        enemy.searchCooldown = (std::max)(0.f, enemy.searchCooldown - deltaSeconds);
        if (remembered && !enemy.threat.Known())
        {
            profiling::Count(profiling::Counter::NpcMemoriesExpired);
        }
        if (enemy.health <= 0)
        {
            enemy.threat.Forget();
            enemy.decision = ai::Decision::Routine;
            enemy.searchRoute.clear();
            enemy.searchWaypoint = 0;
            if (enemy.kind == MineEnemyKind::RuinBoss) continue;
            enemy.respawnSeconds -= deltaSeconds;
            if (enemy.respawnSeconds > 0)
            {
                continue;
            }
            for (size_t i = 0; i < state.reachableCells.size(); ++i)
            {
                int cell =
                    state.reachableCells[(i + state.totalEnemyDeaths * 17u) % state.reachableCells.size()];
                tutorial::Vector2 position = {cell % kMapSize + .5f, cell / kMapSize + .5f};
                if (!level.Map().IsWalkable(cell % kMapSize, cell / kMapSize) ||
                    tutorial::Game::Distance(position, world.playerPosition) < 10 ||
                    tutorial::Game::Distance(position, state.entry) < kEnemySpawnRadius ||
                    level.Lighting().At(position) > .2f)
                {
                    continue;
                }
                bool occupied =
                    std::any_of(state.enemies.begin(), state.enemies.end(), [&](const Enemy &other) {
                        return other.health > 0 && tutorial::Game::Distance(other.position, position) < 1;
                    });
                occupied =
                    occupied ||
                    (tutorial::Game::Get().HasCompanion(tutorial::CompanionId::Ria,
                                                        tutorial::CompanionPlace::Mine) &&
                     tutorial::Game::Distance(position, state.riaPosition) < 4) ||
                    (tutorial::Game::Get().HasCompanion(tutorial::CompanionId::Kain,
                                                        tutorial::CompanionPlace::Mine) &&
                     tutorial::Game::Distance(position, state.kain.position) < 4) ||
                    std::any_of(state.survivors.begin(), state.survivors.end(), [&](const RescueNpc &npc) {
                        return tutorial::Game::Distance(position, npc.position) < 4;
                    });
                if (!occupied)
                {
                    enemy.position = position;
                    enemy.health = enemy.maxHealth > 0 ? enemy.maxHealth : kEnemyMaxHealth;
                    enemy.attackCooldown = 1;
                    enemy.fireCooldown = 1.4f;
                    break;
                }
            }
            continue;
        }
        const auto previous = enemy.phase;
        const bool patternControlsMovement = UpdatePattern(enemy, deltaSeconds);
        if (enemy.phase != previous)
        {
            enemy.previousVisualPhase = previous;
            enemy.previousPhaseAge = enemy.phaseAge;
            enemy.phaseAge = 0;
        }
        else
            enemy.phaseAge += deltaSeconds;
        if (patternControlsMovement) continue;
        enemy.attackCooldown -= deltaSeconds;
        enemy.fireCooldown = (std::max)(0.f, enemy.fireCooldown - deltaSeconds);
        // Only visible combatants can replace a remembered target position.
        auto sees = [&](tutorial::Vector2 p) {
            profiling::Scope timer(profiling::Timer::NpcPerception);
            profiling::Count(profiling::Counter::NpcPerceptionQueries);
            return ai::Perception::InSight({enemy.position.x, enemy.position.y, 0}, enemy.facing.yaw,
                                           {p.x, p.y, 0},
                                           {ai::PerceptionSettings::kEnemySightRange, tutorial::kPi * .75f,
                                            ai::PerceptionSettings::kEnemyNearRange, 0}) &&
                   level.Map().HasLineOfSight(enemy.position, p);
        };
        tutorial::Vector2 target = world.playerPosition;
        NpcCombatState *victim = nullptr;
        int x = int(std::floor(enemy.position.x)), y = int(std::floor(enemy.position.y));
        int navigation =
            x >= 0 && y >= 0 && x < kMapSize && y < kMapSize && !state.navigationDistances.empty()
                ? state.navigationDistances[y * kMapSize + x]
                : -1;
        bool playerTarget = tutorial::Game::Distance(target, state.entry) >= kSafeAreaRadius &&
                            navigation >= 0 && navigation <= 19 && state.player.health > 0 && sees(target);
        float nearest = playerTarget ? tutorial::Game::Distance(enemy.position, target) : 1000.f;
        auto consider = [&](tutorial::Vector2 position, NpcCombatState &combat) {
            float distance = tutorial::Game::Distance(enemy.position, position);
            if (combat.health > 0 && distance < 10 && distance < nearest &&
                tutorial::Game::Distance(position, state.entry) >= kSafeAreaRadius && sees(position))
            {
                nearest = distance;
                target = position;
                victim = &combat;
                playerTarget = false;
            }
        };
        if (tutorial::Game::Get().HasCompanion(tutorial::CompanionId::Ria, tutorial::CompanionPlace::Mine))
        {
            consider(state.riaPosition, state.riaCombat);
        }
        if (tutorial::Game::Get().HasCompanion(tutorial::CompanionId::Kain, tutorial::CompanionPlace::Mine))
        {
            consider(state.kain.position, state.kain.combat);
        }
        for (auto &npc : state.survivors)
        {
            consider(npc.position, npc.combat);
        }
        enemy.facing.walking = false;
        const bool visibleTarget = playerTarget || victim;
        enemy.threat.Observe(visibleTarget, ai::PerceptionSettings::kCombatMemorySeconds);
        if (visibleTarget)
        {
            enemy.teamwork = {ai::TeamTask::Defend, 0, 0};
            enemy.target = target;
            enemy.searchRoute.clear();
            enemy.searchWaypoint = 0;
            profiling::Count(profiling::Counter::NpcVisualDetections);
        }
        enemy.decision = ai::Perception::Decide(ai::Role::Predator, enemy.threat, nearest);
        if (!enemy.threat.Known())
        {
            enemy.searchRoute.clear();
            enemy.searchWaypoint = 0;
            continue;
        }
        if (!visibleTarget)
        {
            target = enemy.target;
            if (tutorial::Game::Distance(enemy.position, target) < .6f)
            {
                enemy.facing.yaw += deltaSeconds * .8f;
                continue;
            }
            if (!level.Map().HasLineOfSight(enemy.position, target))
            {
                if (enemy.searchCooldown <= 0 && searchBudget > 0)
                {
                    --searchBudget;
                    enemy.searchRoute = level.Map().FindRoute(enemy.position, target);
                    enemy.searchWaypoint = 0;
                    enemy.searchCooldown = ai::PerceptionSettings::kSearchRetrySeconds;
                    profiling::Count(profiling::Counter::NpcMemoryPathRequests);
                }
                if (enemy.searchWaypoint >= enemy.searchRoute.size())
                {
                    continue;
                }
                target = enemy.searchRoute[enemy.searchWaypoint];
            }
        }
        MoveEnemy(enemy, deltaSeconds, target, playerTarget);
        if (!visibleTarget)
        {
            if (enemy.searchWaypoint < enemy.searchRoute.size() &&
                tutorial::Game::Distance(enemy.position, enemy.searchRoute[enemy.searchWaypoint]) < .15f)
            {
                ++enemy.searchWaypoint;
            }
            continue; // Reaching a remembered position never deals damage to a hidden combatant.
        }
        if (enemy.kind == MineEnemyKind::Spitter && playerTarget && enemy.fireCooldown <= 0.f &&
            state.bullets.size() < 128)
        {
            const float dist = tutorial::Game::Distance(enemy.position, target);
            if (dist > 1.8f && dist < 7.5f && level.Map().HasLineOfSight(enemy.position, target))
            {
                const tutorial::Vector2 dir{(target.x - enemy.position.x) / dist,
                                            (target.y - enemy.position.y) / dist};
                enemy.facing.yaw = std::atan2(dir.y, dir.x);
                Bullet bolt{enemy.position, dir, 7.2f, 8.2f, 10, false, false, 0.f, true};
                state.bullets.push_back(bolt);
                enemy.fireCooldown = 2.1f;
            }
        }
        if (enemy.attackCooldown > 0 || tutorial::Game::Distance(enemy.position, target) >= .8f ||
            !level.Map().HasLineOfSight(enemy.position, target))
        {
            continue;
        }
        enemy.facing.yaw = std::atan2(target.y - enemy.position.y, target.x - enemy.position.x);
        const int meleeDamage = enemy.kind == MineEnemyKind::RuinElite      ? 22
                                : enemy.kind == MineEnemyKind::ArmoredBrute ? 18
                                                                            : 12;
        if (victim)
        {
            if (victim->hitGrace > 0)
            {
                continue;
            }
            victim->health = (std::max)(0, victim->health - meleeDamage);
            victim->hitGrace = .45f;
            if (!victim->health)
            {
                victim->downedSeconds = 12;
                victim->engaged = false;
            }
            enemy.attackCooldown = 1;
        }
        else if (state.invulnerability <= 0 &&
                 !tutorial::Game::Get().GetState().playerMotion.mobility.Invulnerable())
        {
            state.player.health -= (std::max)(1, meleeDamage - state.player.defense);
            auto &ws = tutorial::Game::Get().GetState();
            ws.InterruptDodge();
            ws.AddCameraImpulse({0.f, .09f},
                                enemy.kind == MineEnemyKind::RuinBoss ? .68f : .44f);
            enemy.attackCooldown = 1;
            state.invulnerability = .45f;
            if (state.player.health <= 0)
            {
                tutorial::CivicJustice::State().playerImpact.StartRagdoll(
                    {ws.playerPosition.x - enemy.position.x, ws.playerPosition.y - enemy.position.y}, ws.facingYaw);
                tutorial::HospitalRecovery::Begin();
                break;
            }
        }
    }
    ShareThreats();
}

// ============================================================================
// MineRescue
// ============================================================================
MineRescue::MineRescue(MineLevel &owner) : level(owner), state(owner.GetState())
{
}
float MineRescue::WalkRoute(tutorial::Vector2 &position, const std::vector<tutorial::Vector2> &route,
                            size_t &index, float amount, tutorial::MovementFacing &facing, float dt)
{
    const auto previous = position;
    float travelled = 0;
    facing.walking = false;
    auto crowded = [&](tutorial::Vector2 next) {
        auto blocks = [&](const tutorial::Vector2 &other, int health) {
            return &other != &position && health > 0 && tutorial::Game::Distance(next, other) < .38f &&
                   tutorial::Game::Distance(next, other) <= tutorial::Game::Distance(position, other);
        };
        const auto &g = tutorial::Game::Get();
        if ((g.HasCompanion(tutorial::CompanionId::Ria, tutorial::CompanionPlace::Mine) &&
             blocks(state.riaPosition, state.riaCombat.health)) ||
            (g.HasCompanion(tutorial::CompanionId::Kain, tutorial::CompanionPlace::Mine) &&
             blocks(state.kain.position, state.kain.combat.health)))
        {
            return true;
        }
        return std::any_of(state.survivors.begin(), state.survivors.end(),
                           [&](const RescueNpc &npc) { return blocks(npc.position, npc.combat.health); });
    };
    while (index < route.size() && amount > 0)
    {
        auto target = route[index];
        float distance = tutorial::Game::Distance(position, target);
        if (distance < .025f)
        {
            ++index;
            continue;
        }
        if (crowded(target) && index + 1 < route.size() &&
            level.Map().HasLineOfSight(position, route[index + 1]))
        {
            ++index; // A temporary occupant cannot pin every follower to the same intermediate cell.
            continue;
        }
        float step = (std::min)(amount, distance);
        tutorial::Vector2 next = {position.x + (target.x - position.x) / distance * step,
                                  position.y + (target.y - position.y) / distance * step};
        if (level.Map().IsBlocked(next) || !level.Map().HasLineOfSight(position, next))
        {
            break;
        }
        if (crowded(next))
        {
            const float angle = std::atan2(target.y - position.y, target.x - position.x);
            bool clear = false;
            for (float turn : {-tutorial::kPi * .5f, tutorial::kPi * .5f})
            {
                const tutorial::Vector2 side{position.x + std::cos(angle + turn) * step,
                                             position.y + std::sin(angle + turn) * step};
                if (!crowded(side) && !level.Map().IsBlocked(side) &&
                    level.Map().HasLineOfSight(position, side))
                {
                    next = side;
                    clear = true;
                    break;
                }
            }
            if (!clear)
            {
                break;
            }
        }
        position = next;
        travelled += step;
        amount -= step;
        if (tutorial::Game::Distance(position, target) < .025f)
        {
            ++index;
        }
    }
    facing.Update(previous, position, dt);
    return travelled;
}

void MineRescue::Update(float deltaSeconds)
{
    auto &world = tutorial::Game::Get().GetState();
    int routeBudget = 3;
    state.riaMovement = 0;
    const auto supported = UpdateSupport(deltaSeconds);
    UpdateScanner(deltaSeconds);
    state.scannerCooldown = (std::max)(0.f, state.scannerCooldown - deltaSeconds);
    profiling::Scope timer(profiling::Timer::NpcUpdate);
    if (!supported[0])
    {
        state.riaNavigationCooldown -= deltaSeconds;
        state.riaMovement = 0;
        const float riaDistance = tutorial::Game::Distance(state.riaPosition, world.playerPosition);
        const bool riaSeesPlayer = level.Map().HasLineOfSight(state.riaPosition, world.playerPosition);
        const bool riaFollowing = state.riaFacing.Follow(riaDistance, 2, riaSeesPlayer);
        if (!riaFollowing)
        {
            state.riaRoute.clear();
            state.riaRouteIndex = 0;
        }
        if (tutorial::Game::Get().HasCompanion(tutorial::CompanionId::Ria, tutorial::CompanionPlace::Mine) &&
            state.riaNavigationCooldown <= 0 && routeBudget > 0)
        {
            state.riaNavigationCooldown = .65f;
            if (riaFollowing && state.riaCombat.health > 0 &&
                (state.riaRouteIndex >= state.riaRoute.size() ||
                 tutorial::Game::Distance(state.riaRoute.back(), world.playerPosition) > 1.5f))
            {
                --routeBudget;
                state.riaRoute = level.Map().FindRoute(state.riaPosition, world.playerPosition);
                state.riaRouteIndex = 0;
            }
            else if (!riaFollowing)
            {
                state.riaRoute.clear();
                state.riaRouteIndex = 0;
            }
        }
        if (tutorial::Game::Get().HasCompanion(tutorial::CompanionId::Ria, tutorial::CompanionPlace::Mine) &&
            state.riaCombat.health > 0)
        {
            const float requested = !riaFollowing ? 0
                                    : riaSeesPlayer
                                        ? (std::min)(4.8f * deltaSeconds, (std::max)(0.f, riaDistance - 2))
                                        : 4.8f * deltaSeconds;
            state.riaMovement = WalkRoute(state.riaPosition, state.riaRoute, state.riaRouteIndex, requested,
                                          state.riaFacing, deltaSeconds);
            if (requested > .001f && state.riaMovement < requested * .2f)
            {
                state.riaRoute.clear();
                state.riaRouteIndex = 0;
            }
        }
        else
        {
            state.riaFacing.walking = false;
        }
    }
    if (!supported[1] &&
        tutorial::Game::Get().HasCompanion(tutorial::CompanionId::Kain, tutorial::CompanionPlace::Mine))
    {
        auto &npc = state.kain;
        const float distance = tutorial::Game::Distance(npc.position, world.playerPosition);
        const bool seesPlayer = level.Map().HasLineOfSight(npc.position, world.playerPosition);
        const bool following = npc.facing.Follow(distance, 2.8f, seesPlayer);
        if (!following)
        {
            npc.route.clear();
            npc.routeIndex = 0;
        }
        npc.navigationCooldown -= deltaSeconds;
        if (npc.navigationCooldown <= 0 && npc.combat.health > 0 && routeBudget > 0)
        {
            npc.navigationCooldown = .7f;
            if (following && (npc.routeIndex >= npc.route.size() ||
                              tutorial::Game::Distance(npc.route.back(), world.playerPosition) > 1.5f))
            {
                --routeBudget;
                npc.route = level.Map().FindRoute(npc.position, world.playerPosition);
                npc.routeIndex = 0;
            }
        }
        if (npc.combat.health > 0)
        {
            const float requested = !following ? 0
                                    : seesPlayer
                                        ? (std::min)(4.6f * deltaSeconds, (std::max)(0.f, distance - 2.8f))
                                        : 4.6f * deltaSeconds;
            const float actual =
                WalkRoute(npc.position, npc.route, npc.routeIndex, requested, npc.facing, deltaSeconds);
            if (requested > .001f && actual < requested * .2f)
            {
                npc.route.clear();
                npc.routeIndex = 0;
            }
        }
        else
        {
            npc.facing.walking = false;
        }
    }
    for (auto &npc : state.survivors)
    {
        if (npc.combat.health <= 0)
        {
            npc.facing.walking = false;
            continue;
        }
        if (!npc.evacuating)
        {
            if (!npc.combat.evading)
            {
                npc.facing.walking = false;
            }
            continue;
        }
        npc.navigationRetrySeconds = (std::max)(0.f, npc.navigationRetrySeconds - deltaSeconds);
        const bool atExit = tutorial::Game::Distance(npc.position, state.entry) <= .65f &&
                            level.Map().HasLineOfSight(npc.position, state.entry);
        const float walked = WalkRoute(npc.position, npc.route, npc.routeIndex,
                                       atExit ? 0 : 2.1f * deltaSeconds, npc.facing, deltaSeconds);
        npc.walkedDistance += walked;
        if (walked < 2.1f * deltaSeconds * .2f && tutorial::Game::Distance(npc.position, state.entry) > 1 &&
            npc.navigationRetrySeconds <= 0 && routeBudget > 0)
        {
            --routeBudget;
            npc.route = level.Map().FindRoute(npc.position, state.entry);
            npc.routeIndex = 0;
            npc.navigationRetrySeconds = 1;
        }
        auto screen = level.Project(npc.position, 25);
        bool outside = screen.x < -240 || screen.x > tutorial::WorldCamera::LogicalWidth() + 240 || screen.y < -200 ||
                       screen.y > tutorial::kCanvasHeight + 200;
        npc.outsideSeconds = outside && npc.walkedDistance > 4 ? npc.outsideSeconds + deltaSeconds : 0;
    }
    auto &people = state.survivors;
    people.erase(std::remove_if(people.begin(), people.end(),
                                [this](const RescueNpc &npc) {
                                    if (npc.evacuating && npc.outsideSeconds > 1.2f)
                                    {
                                        ++state.returnedPeople;
                                        return true;
                                    }
                                    return false;
                                }),
                 people.end());
}

void MineRescue::UpdateScanner(float deltaSeconds)
{
    for (auto &contact : state.scannerContacts)
    {
        contact.secondsRemaining -= deltaSeconds;
    }
    auto &contacts = state.scannerContacts;
    contacts.erase(std::remove_if(contacts.begin(), contacts.end(),
                                  [&](const ScannerContact &contact) {
                                      return contact.secondsRemaining <= 0 ||
                                             contact.group >= state.rescueGroups.size() ||
                                             state.rescueGroups[contact.group].rescued;
                                  }),
                   contacts.end());
    for (auto &ping : state.resourcePings)
    {
        ping.secondsRemaining -= deltaSeconds;
    }
    state.resourcePings.erase(std::remove_if(state.resourcePings.begin(), state.resourcePings.end(),
                                             [](const MineResourcePing &ping) {
                                                 return ping.secondsRemaining <= 0.f;
                                             }),
                              state.resourcePings.end());
    if (state.scannerSeconds <= 0)
    {
        return;
    }
    const float elapsed = kScannerDuration - state.scannerSeconds;
    const float frameEnd = elapsed + deltaSeconds;
    state.scannerSeconds = (std::max)(0.f, state.scannerSeconds - deltaSeconds);
    state.scannerRadius = (std::min)(kScannerRange, frameEnd * kScannerSpeed);
    for (size_t groupIndex = 0; groupIndex < state.rescueGroups.size(); ++groupIndex)
    {
        const auto &group = state.rescueGroups[groupIndex];
        const float distance = tutorial::Game::Distance(state.scannerOrigin, group.position);
        if (group.rescued || distance > state.scannerRadius || distance > kScannerRange ||
            std::any_of(contacts.begin(), contacts.end(),
                        [=](const ScannerContact &contact) { return contact.group == groupIndex; }))
        {
            continue;
        }
        // Discovery and contact lifetime use the wave's actual arrival time, including long frames.
        const float lifetime = kScannerContactSeconds - (frameEnd - distance / kScannerSpeed);
        if (lifetime <= 0)
        {
            continue;
        }
        float dx = (group.position.x - state.scannerOrigin.x) - (group.position.y - state.scannerOrigin.y);
        float dy =
            ((group.position.x - state.scannerOrigin.x) + (group.position.y - state.scannerOrigin.y)) * .5f;
        float angle = std::round(std::atan2(dy, dx) / (kPi / 8)) * (kPi / 8);
        float approximateDistance = (std::min)(kScannerRange, std::floor(distance / 6) * 6 + 3);
        tutorial::Vector2 bearing = {std::cos(angle) + 2 * std::sin(angle),
                                     2 * std::sin(angle) - std::cos(angle)};
        float magnitude = std::hypot(bearing.x, bearing.y);
        float estimate = distance < .1f ? 0 : approximateDistance / magnitude;
        tutorial::Vector2 marker = {state.scannerOrigin.x + bearing.x * estimate,
                                    state.scannerOrigin.y + bearing.y * estimate};
        contacts.push_back({angle, approximateDistance, groupIndex, marker, lifetime});
    }
    // Reveal harvestable ore veins, supply crates, and deep sector elites onto a separate ping list.
    for (const auto &node : state.resourceNodes)
    {
        if (node.harvested)
        {
            continue;
        }
        const float dist = tutorial::Game::Distance(state.scannerOrigin, node.position);
        if (dist > state.scannerRadius || dist > kScannerRange)
        {
            continue;
        }
        const bool exists = std::any_of(state.resourcePings.begin(), state.resourcePings.end(),
                                        [&](const MineResourcePing &p) {
                                            return !p.isElite &&
                                                   tutorial::Game::Distance(p.position, node.position) < 0.25f;
                                        });
        if (!exists)
        {
            state.resourcePings.push_back({node.position, node.kind, false, 9.5f});
        }
    }
    for (const auto &enemy : state.enemies)
    {
        if (enemy.health <= 0 || enemy.kind != MineEnemyKind::RuinElite)
        {
            continue;
        }
        const float dist = tutorial::Game::Distance(state.scannerOrigin, enemy.position);
        if (dist > state.scannerRadius || dist > kScannerRange)
        {
            continue;
        }
        const bool exists = std::any_of(state.resourcePings.begin(), state.resourcePings.end(),
                                        [&](const MineResourcePing &p) {
                                            return p.isElite &&
                                                   tutorial::Game::Distance(p.position, enemy.position) < 1.2f;
                                        });
        if (!exists)
        {
            state.resourcePings.push_back({enemy.position, MineNodeKind::PrismCrystal, true, 9.5f});
        }
    }
}

void MineRescue::Scan()
{
    if (state.scannerCooldown > 0)
    {
        return;
    }
    state.scannerOrigin = tutorial::Game::Get().GetState().playerPosition;
    state.scannerSeconds = kScannerDuration;
    state.scannerRadius = 0;
    state.scannerCooldown = 6;
    state.scannerContacts.clear();
    UpdateScanner(0); // A transmitter at the scan origin is reached immediately.
    const auto &quest = state.quest;
    const auto stage = quest.GetStage();
    std::string anomalyHint;
    if (const auto point = quest.InvestigationTarget())
    {
        const auto target = *point;
        const char *label = stage == MineQuestStage::BypassPower         ? "비상 배전반"
                            : stage == MineQuestStage::InvestigateSignal ? "지하 구조 신호"
                            : stage == MineQuestStage::InvestigateGlyph  ? "관측자 문양"
                                                                         : "중계 좌표 단말";
        const float dx = target.x - state.scannerOrigin.x;
        const float dy = target.y - state.scannerOrigin.y;
        const int meters = int(std::lround(std::hypot(dx, dy) * 2.f));
        const char *dir = std::fabs(dx) > std::fabs(dy) ? (dx > 0 ? "동쪽" : "서쪽") : (dy > 0 ? "남쪽" : "북쪽");
        anomalyHint = std::string(" / 반향 감지: ") + label + " (" + dir + " 약 " + std::to_string(meters) + "m)";
    }
    tutorial::Game::Get().ShowNotice(
        "스캐너 / 펄스가 구조 신호에 도달하면 방향을 표시합니다." + anomalyHint);
}

bool MineRescue::TryInteract()
{
    auto aid = [&](tutorial::Vector2 position, NpcCombatState &combat) {
        if (combat.health > 0 || !level.IsNear(position))
        {
            return false;
        }
        combat.health = 50;
        combat.downedSeconds = 0;
        combat.hitGrace = 3;
        tutorial::Game::Get().ShowNotice("응급 처치 / 다시 움직일 수 있습니다.");
        return true;
    };
    if (tutorial::Game::Get().HasCompanion(tutorial::CompanionId::Ria, tutorial::CompanionPlace::Mine) &&
        aid(state.riaPosition, state.riaCombat))
    {
        return true;
    }
    if (tutorial::Game::Get().HasCompanion(tutorial::CompanionId::Kain, tutorial::CompanionPlace::Mine) &&
        aid(state.kain.position, state.kain.combat))
    {
        return true;
    }
    for (auto &npc : state.survivors)
    {
        if (npc.evacuating && aid(npc.position, npc.combat))
        {
            return true;
        }
    }
    for (auto &group : state.rescueGroups)
    {
        size_t index = size_t(&group - state.rescueGroups.data());
        bool nearMember =
            std::any_of(state.survivors.begin(), state.survivors.end(), [this, index](const RescueNpc &npc) {
                return npc.group == index && level.IsNear(npc.position);
            });
        if (!group.rescued && (level.IsNear(group.position) || nearMember))
        {
            group.rescued = true;
            for (auto &npc : state.survivors)
            {
                if (npc.group == index)
                {
                    if (npc.combat.health <= 0)
                    {
                        npc.combat.health = 50;
                        npc.combat.downedSeconds = 0;
                        npc.combat.hitGrace = 3;
                    }
                    npc.route = level.Map().FindRoute(npc.position, state.entry);
                    npc.routeIndex = 0;
                    npc.evacuating = true;
                    ++state.rescuedPeople;
                }
            }
            // Salvage from each rescued crew is shared exactly once, even on a return trip.
            auto &player = state.player;
            std::string aidMessage;
            if (!group.combatants && player.recoveryKits < 999)
            {
                ++player.recoveryKits;
                aidMessage = "광부 / 구급함 하나 두고 갈게요. 회복 키트 +1";
            }
            else
            {
                const int reward = (std::min)(60, PlayerStats::kMaximumCredits - player.credits);
                player.credits += reward;
                aidMessage = "구조대 / 갱도를 따라 입구로 철수합니다. 구조 수당 +" + std::to_string(reward) + " Cr";
            }
            tutorial::Game::Get().ShowNotice(aidMessage + " · 구조 " + std::to_string(state.rescuedPeople) + "/12");
            return true;
        }
    }
    return false;
}

// ============================================================================
// MineLighting
// ============================================================================
MineLighting::MineLighting(MineLevel &owner) : level(owner), state(owner.GetState())
{
}
float MineLighting::FlashlightAngle() const
{
    // Project the actor's forward axis into the same isometric space as the light cone.
    float yaw = tutorial::Game::Get().GetState().facingYaw;
    float x = std::cos(yaw), y = std::sin(yaw);
    return std::atan2((x + y) * .5f, x - y);
}
bool MineLighting::LightPath(tutorial::Vector2 from, tutorial::Vector2 to)
{
    float distance = tutorial::Game::Distance(from, to);
    int steps = (std::max)(1, int(std::ceil(distance / .22f)));
    // Allow the final rock face to receive light, but never illuminate through it.
    for (int i = 0; i < steps; ++i)
    {
        float t = float(i) / steps;
        if (!level.Map().IsWalkable(int(std::floor(from.x + (to.x - from.x) * t)),
                                    int(std::floor(from.y + (to.y - from.y) * t))))
        {
            return false;
        }
    }
    return true;
}

float MineLighting::RadialLight(tutorial::Vector2 from, tutorial::Vector2 to, float radius)
{
    float distance = tutorial::Game::Distance(from, to);
    if (distance >= radius || !LightPath(from, to))
    {
        return 0;
    }
    return (std::min)(1.f, (1 - distance / radius) * 1.8f);
}

float MineLighting::At(tutorial::Vector2 position)
{
    auto &world = tutorial::Game::Get().GetState();
    auto player = world.playerPosition;
    float light = RadialLight(player, position, 2.8f) * .8f;
    if (state.scannerSeconds > 0 && !level.Map().IsBlocked(position))
    {
        const float band =
            std::fabs(tutorial::Game::Distance(state.scannerOrigin, position) - state.scannerRadius) /
            (std::max)(.05f, state.scannerRadius * .024f);
        const float opacity = (std::min)(1.f, state.scannerSeconds / .3f);
        light = (std::max)(light, (std::max)(0.f, 1 - band) * opacity);
    }
    float distance = tutorial::Game::Distance(player, position);
    if (distance < 12)
    {
        float sx = (position.x - player.x) - (position.y - player.y);
        float sy = ((position.x - player.x) + (position.y - player.y)) * .5f;
        float length = std::sqrt(sx * sx + sy * sy);
        float angle = FlashlightAngle();
        float alignment = length > .001f ? (sx * std::cos(angle) + sy * std::sin(angle)) / length : 1;
        float cone = tutorial::Game::Clamp((alignment - .86f) / .1f, 0, 1);
        if (cone > 0 && LightPath(player, position))
        {
            light = (std::max)(light, cone * (std::min)(1.f, (1 - distance / 12) * 1.65f));
        }
    }
    for (const auto &enemy : state.enemies)
    {
        if (enemy.health > 0 && enemy.phase != MineAttackPhase::Idle && enemy.phase != MineAttackPhase::Recovery)
            light = (std::max)(light, RadialLight(enemy.position, position, 12.f) * .7f);
    }
    for (const auto &lamp : state.lights)
    {
        if (!lamp.needsPower || level.PowerAvailable())
        {
            light = (std::max)(light, RadialLight(lamp.position, position, lamp.radius));
        }
    }
    for (const auto &tracer : state.tracers)
    {
        float dx = tracer.end.x - tracer.start.x, dy = tracer.end.y - tracer.start.y;
        float squaredLength = dx * dx + dy * dy;
        float t = squaredLength > .0001f ? tutorial::Game::Clamp(((position.x - tracer.start.x) * dx +
                                                                  (position.y - tracer.start.y) * dy) /
                                                                     squaredLength,
                                                                 0, 1)
                                         : 0;
        tutorial::Vector2 closest = {tracer.start.x + dx * t, tracer.start.y + dy * t};
        light = (std::max)(light, RadialLight(closest, position, 1.3f) * tracer.remaining / .12f);
    }
    if (state.muzzleFlash > 0)
    {
        light = (std::max)(light, RadialLight(player, position, 3.5f));
    }
    if (tutorial::Game::Get().HasCompanion(tutorial::CompanionId::Kain, tutorial::CompanionPlace::Mine) &&
        state.kain.combat.muzzleFlash > 0)
    {
        light = (std::max)(light, RadialLight(state.kain.position, position, 3));
    }
    if (tutorial::Game::Get().HasCompanion(tutorial::CompanionId::Ria, tutorial::CompanionPlace::Mine) &&
        state.riaCombat.muzzleFlash > 0)
    {
        light = (std::max)(light, RadialLight(state.riaPosition, position, 3));
    }
    for (const auto &npc : state.survivors)
    {
        if (npc.combat.muzzleFlash > 0)
        {
            light = (std::max)(light, RadialLight(npc.position, position, 3));
        }
    }
    return tutorial::Game::Clamp(light, 0, 1);
}

// ============================================================================
// MineLevel
// ============================================================================
tutorial::Vector2 MineLevel::Project(tutorial::Vector2 p, float height)
{
    auto &world = tutorial::Game::Get().GetState();
    const auto camera = world.cameraPosition;
    return tutorial::WorldCamera::ToViewport(
        {tutorial::WorldCamera::LogicalWidth() * .5f + (p.x - p.y - camera.x + camera.y) * 36,
         tutorial::kCanvasHeight * .57f +
             (p.x + p.y - camera.x - camera.y) * tutorial::WorldCamera::IsoYScale() - height});
}

void MineLevel::ClearInput()
{
    auto &world = tutorial::Game::Get().GetState();
    tutorial::WeaponWheel::Close();
    world.mapVisible = false;
    std::fill(world.pressedKeys, world.pressedKeys + 256, false);
    world.mouseFiring = world.mouseAiming = false;
    world.StopMotion();
}

bool MineLevel::IsNear(tutorial::Vector2 position)
{
    auto &world = tutorial::Game::Get().GetState();
    return tutorial::Game::Distance(world.playerPosition, position) < 1.8f &&
           Map().HasLineOfSight(world.playerPosition, position);
}

bool MineLevel::IsActive() const
{
    return state.active;
}

int MineLevel::ExperienceForLevel(int level)
{
    return 30 * (level - 1) * level;
}

void MineLevel::AddExperience(int amount)
{
    auto &stats = state.player;
    stats.experience = (std::min)(297000, stats.experience + (std::max)(0, amount));
    int old = stats.level;
    while (stats.level < 100 && stats.experience >= ExperienceForLevel(stats.level + 1))
    {
        ++stats.level;
    }
    const auto &res = tutorial::Game::Get().GetState().residence;
    stats.maxHealth = 100 + (stats.level - 1) * 20 + res.armorTier * 20;
    stats.attack = 18 + (stats.level - 1) * 4 + res.weaponTier * 4;
    stats.defense = 2 + (stats.level - 1) * 2 + res.armorTier * 2;
    if (old != stats.level)
    {
        stats.health = stats.maxHealth;
        tutorial::Game::Get().ShowNotice(
            "성장 / 최대 체력·총기 피해·방어력이 상승했습니다. 조사를 계속하거나 사냥할 수 있습니다.");
    }
}

void MineLevel::Enter(bool debugEntry)
{
    auto &world = tutorial::Game::Get().GetState();
    const bool surfaceVisit = world.surfaceExploration;
    if (surfaceVisit && !tutorial::Game::Get().IsSurfaceMine())
    {
        return;
    }
    if (debugEntry)
    {
        GameLevels::PrepareTestEntry(tutorial::TestStage::Mine);
    }
    if (debugEntry && state.quest.GetStage() < MineQuestStage::TravelToMine)
    {
        state.quest.Advance(MineQuestStage::ShowRecord);
        state.quest.Advance(MineQuestStage::CheckCityRelay);
    }
    if (!surfaceVisit && !state.quest.BeginJourney())
    {
        tutorial::Game::Get().ShowNotice(
            "리아 / 신호 기록을 보여 주고 도시 수신망에서 광산 중계 흔적부터 확인하자.");
        return;
    }
    if (!surfaceVisit)
    {
        state.quest.Advance(MineQuestStage::TravelToMine);
    }
    // One physical mine per game world. Leaving suspends the live site instead of rerolling it.
    if (!state.generated)
    {
        const auto &planet =
            surfaceVisit ? tutorial::Game::Get().Surface()->Planet() : ::world::WorldCatalog::Erma();
        Map().Generate(
            std::uint32_t(::world::WorldIdentity::StreamSeed(planet, "mq00_mine", "mine_layout_v1")));
    }
    state.active = true;
    if (surfaceVisit)
    {
        SyncInvestigation();
    }
    world.isInsideHome = false;
    world.isInObservatory = false;
    world.isBikeMounted = false;
    world.StopMotion();
    world.playerPosition = state.entry;
    world.cameraPosition = state.entry;
    state.bullets.clear();
    state.tracers.clear();
    state.scannerSeconds = 0;
    state.scannerRadius = 0;
    state.scannerContacts.clear();
    ClearInput();
    state.invulnerability = 2;
    state.navigationCooldown = 0;
    const bool hideRiaIntro = surfaceVisit || story::StoryArc::Get().IsRiaMissing() ||
                              state.quest.GetStage() == MineQuestStage::Complete;
    tutorial::Game::Get().ShowNotice(
        hideRiaIntro
            ? "오르딘 광산 / F 구조 신호·광맥 스캔 · E 조사·채굴·구조 · V 임무 안내. 입구에서 E로 지상에 복귀합니다."
            : state.quest.GetRiaDialogue());
}

void MineLevel::Leave()
{
    auto &world = tutorial::Game::Get().GetState();
    if (world.surfaceExploration)
    {
        tutorial::Game::Get().LeaveSurfaceMine();
        return;
    }
    state.active = false;
    state.bullets.clear();
    state.tracers.clear();
    state.scannerSeconds = 0;
    state.scannerRadius = 0;
    state.scannerContacts.clear();
    ClearInput();
    world.isInsideHome = false;
    world.isInObservatory = false;
    world.playerPosition = world.mineReturnPosition;
    world.cameraPosition = world.playerPosition;
    if (state.quest.GetStage() == MineQuestStage::Complete)
    {
        GameLevels::Chapter().Unlock();
    }
    tutorial::Game::Get().ShowNotice(
        state.quest.GetStage() == MineQuestStage::ReturnToHalo
            ? "광산 입구 / 바이크로 헤일로에 돌아가 도시 수신망에서 중계 좌표를 보고하세요."
            : "광산 입구 / 갱도·발견한 길·현장 인원과 조사 기록을 유지합니다. 주차한 바이크로 이동하거나 "
              "입구에서 E로 재입장하세요.");
}

void MineLevel::Reset()
{
    auto &world = tutorial::Game::Get().GetState();
    state = MineState{};
    world.mouseFiring = world.mouseAiming = false;
}

void MineLevel::Restart()
{
    Reset();
    Enter(true);
}

float MineLevel::GetAimAngle()
{
    auto &world = tutorial::Game::Get().GetState();
    float height = models::WorldScale::aimHeightPixels;
    if (world.surfaceExploration && !tutorial::Game::Get().IsSurfaceMine())
    {
        const float isoZ = tutorial::WorldCamera::IsoZScale();
        height +=
            float(tutorial::Game::Get().Surface()->Local(tutorial::Game::Get().Surface()->Pose().origin).z /
                  2) *
                isoZ -
            world.surfaceCameraHeight * isoZ;
    }
    auto origin = Project(world.playerPosition, height);
    return std::atan2(world.cursorPosition.y - origin.y, world.cursorPosition.x - origin.x);
}

tutorial::Vector2 MineLevel::GetAimDirection(float angle)
{
    const float sx = std::cos(angle), sy = std::sin(angle);
    const float isoY2 = 2.f * tutorial::WorldCamera::IsoYScale();
    tutorial::Vector2 direction = {sx / 72 + sy / isoY2, sy / isoY2 - sx / 72};
    float length = std::sqrt(direction.x * direction.x + direction.y * direction.y);
    return {direction.x / length, direction.y / length};
}

bool MineLevel::PowerAvailable() const
{
    return state.powerBypassed || state.quest.IsPowerBypassed();
}
bool MineLevel::CanBypassPower() const
{
    const auto &w = tutorial::Game::Get().GetState();
    return !w.surfaceExploration ||
           (w.missions.Active(tutorial::MissionId::Mine) &&
            state.quest.GetStage() >= MineQuestStage::BypassPower && state.quest.IsRiaJoined());
}
void MineLevel::SyncInvestigation()
{
    const auto &world = tutorial::Game::Get().GetState();
    if (!world.surfaceExploration || !world.missions.Active(tutorial::MissionId::Mine))
    {
        return;
    }
    for (int step = 0; step < 5; ++step)
    {
        auto stage = state.quest.GetStage();
        bool ready = false;
        switch (stage)
        {
        case MineQuestStage::TravelToMine:
            ready = state.active && state.quest.IsRiaJoined();
            break;
        case MineQuestStage::BypassPower:
            ready = state.powerBypassed;
            break;
        case MineQuestStage::InvestigateSignal:
            ready = state.signalRecorded;
            break;
        case MineQuestStage::InvestigateGlyph:
            ready = state.glyphRecorded;
            break;
        case MineQuestStage::CollectCoordinates:
            ready = state.coordinatesRecorded;
            break;
        default:
            break;
        }
        if (!ready || !state.quest.Advance(stage))
        {
            break;
        }
    }
}
void MineLevel::Interact()
{
    const auto &world = tutorial::Game::Get().GetState();
    if (tutorial::HospitalRecovery::Active() || tutorial::Dialogue::Active() || world.mapVisible ||
        world.isPaused || world.journalVisible || world.dialogueHistoryVisible)
    {
        return;
    }
    if (!PowerAvailable() && !CanBypassPower() &&
        (IsNear(kPowerBypass) || IsNear(kRuinSignal) || IsNear(kObserverGlyph) || IsNear(kCoordinateTerminal)))
    {
        tutorial::Game::Get().ShowNotice("격벽 잠금 / 메인 스토리에서 광산 조사를 수락하고 리아와 합류하세요.");
        return;
    }
    if (IsNear(kCoordinateTerminal) && !state.bossDefeated &&
        (state.glyphRecorded || state.quest.GetStage() >= MineQuestStage::CollectCoordinates))
    {
        tutorial::Game::Get().ShowNotice("유적 단말 / 수호체의 공명장이 좌표 추출을 막고 있습니다. 문양을 조사하고 수호체를 제압하세요.");
        return;
    }
    if (world.surfaceExploration)
    {
        auto discovery = tutorial::MineDiscovery::Count;
        if (IsNear(kPowerBypass))
        {
            discovery = tutorial::MineDiscovery::Power;
        }
        else if (IsNear(kRuinSignal))
        {
            discovery = tutorial::MineDiscovery::Signal;
        }
        else if (IsNear(kObserverGlyph))
        {
            discovery = tutorial::MineDiscovery::Glyph;
        }
        else if (IsNear(kCoordinateTerminal))
        {
            discovery = tutorial::MineDiscovery::Coordinates;
        }
        if (const auto *key = tutorial::StoryDialogue::DiscoveryKey(discovery))
        {
            const bool riaPresent = tutorial::Game::Get().HasCompanion(tutorial::CompanionId::Ria,
                                                                       tutorial::CompanionPlace::Mine) &&
                                    state.riaCombat.health > 0;
            auto lines = tutorial::StoryDialogue::ObserveMine(discovery, state, riaPresent);
            switch (discovery)
            {
            case tutorial::MineDiscovery::Power:
                state.powerBypassed = true;
                state.navigationCooldown = 0;
                for (auto &enemy : state.enemies)
                {
                    if (enemy.health > 0 && enemy.position.x > 22.f)
                    {
                        enemy.decision = ai::Decision::Investigate;
                        enemy.threat.Remember(ai::Stimulus::Report, ai::PerceptionSettings::kReportMemorySeconds);
                    }
                }
                break;
            case tutorial::MineDiscovery::Signal:
                state.signalRecorded = true;
                break;
            case tutorial::MineDiscovery::Glyph:
                state.glyphRecorded = true;
                break;
            case tutorial::MineDiscovery::Coordinates:
                if (state.signalRecorded && state.glyphRecorded)
                {
                    state.coordinatesRecorded = true;
                }
                break;
            default:
                break;
            }
            SyncInvestigation();
            const auto event =
                world.missions.Active(tutorial::MissionId::Mine)
                    ? std::string("MQ00/mine/") + key + "/" + std::to_string(int(state.quest.GetStage()))
                    : std::string("surface/mine/record/") + key;
            if (discovery == tutorial::MineDiscovery::Glyph)
                RuinDialogue(event, std::move(lines));
            else
                tutorial::Dialogue::Start(event, std::move(lines));
            return;
        }
    }
    auto tell = [&](const std::string &message) {
        const char *action = IsNear(kPowerBypass)          ? "power"
                             : IsNear(kRuinSignal)         ? "signal"
                             : IsNear(kObserverGlyph)      ? "glyph"
                             : IsNear(kCoordinateTerminal) ? "coordinates"
                                                           : "ria";
        const auto event = std::string("MQ00/mine/") + action + "/" + std::to_string(int(state.quest.GetStage()));
        if (std::string(action) == "glyph" && state.quest.GetStage() >= MineQuestStage::CollectCoordinates)
            RuinDialogue(event, {{"record", "조사 기록", "", message, {}}});
        else tutorial::Dialogue::Say(event, message);
    };
    if (IsNear(kPowerBypass))
    {
        if (state.quest.Advance(MineQuestStage::BypassPower))
        {
            state.navigationCooldown = 0;
            // Opening the powered bulkhead echoes into the eastern ruin corridor, alerting nearby patrols.
            for (auto &enemy : state.enemies)
            {
                if (enemy.health > 0 && enemy.position.x > float(kMineGateX) && enemy.position.x < 96.f)
                {
                    enemy.threat.Remember(ai::Stimulus::Sound, 8.f);
                }
            }
            tell("리아 / 전력이 들어왔어. 동쪽 격벽도 열렸고 — 안쪽 유적에서 무언가가 깨어나는 소리가 들려. 스캐너(F)로 경로를 확인하며 전진하자.");
        }
        else
        {
            tell("배전반 / 비상 전력이 공급되고 있습니다. 동쪽 격벽은 열린 상태입니다.");
        }
        return;
    }
    if (IsNear(kRuinSignal))
    {
        if (state.quest.Advance(MineQuestStage::InvestigateSignal))
        {
            tell("리아 / 식별자는 오래전에 실종된 탐사선의 것이야. 그런데 통신선은 이 벽 앞에서 끊겨 있어. "
                 "신호는 벽 안쪽에서 오고 있고.");
        }
        else
        {
            tell("구조 신호 / 실종 탐사선 식별자. 신호의 원인과 발신자의 정체는 아직 미확인.");
        }
        return;
    }
    if (IsNear(kObserverGlyph))
    {
        if (state.quest.Advance(MineQuestStage::InvestigateGlyph))
        {
            state.glyphRecorded = true;
            tell("리아 / 이 문양, 너랑 닮았네. 그래도 널 새긴 거라고 단정하진 "
                 "말자. 기록해 둘게. 안쪽 단말도 확인해 보자.");
        }
        else
        {
            tell(state.quest.GetStage() < MineQuestStage::InvestigateGlyph
                     ? "벽면 문양 / 사람을 닮은 형상입니다. 먼저 옆에서 들리는 구조 신호를 조사하세요."
                     : "문양 조사 기록 / 당신과 닮은 형상입니다. 제작 시기와 의미는 알 수 없습니다. 조사 "
                       "기록에 보관했습니다.");
        }
        return;
    }
    if (IsNear(kCoordinateTerminal))
    {
        if (state.quest.Advance(MineQuestStage::CollectCoordinates))
        {
            state.coordinatesRecorded = true;
            tell("중계 좌표 저장 / 신호가 거쳐 간 좌표를 확보했습니다. 광산 입구로 나가 바이크로 헤일로에 "
                 "돌아가세요. 광장 수신망에서 좌표를 대조할 수 있습니다.");
        }
        else
        {
            tell(state.quest.AreCoordinatesFound() ? "단말 / 중계 좌표를 이미 확보했습니다."
                                                   : "리아 / 먼저 구조 신호와 관측자 문양을 조사하자.");
        }
        return;
    }
    if (Rescue().TryInteract())
    {
        return;
    }
    if (IsNear(state.entry))
    {
        Leave();
        return;
    }
    int collected = 0;
    auto &drops = state.drops;
    drops.erase(std::remove_if(drops.begin(), drops.end(),
                               [&](const Drop &drop) {
                                   if (!IsNear(drop.position))
                                   {
                                       return false;
                                   }
                                   if (drop.kind == ItemKind::RecoveryKit)
                                   {
                                       state.player.recoveryKits =
                                           (std::min)(999, state.player.recoveryKits + 1);
                                   }
                                   else
                                   {
                                       state.player.salvage = (std::min)(9999, state.player.salvage + kSalvageDropAmount);
                                   }
                                   ++collected;
                                   return true;
                               }),
                drops.end());
    if (collected > 0)
    {
        tutorial::Game::Get().ShowNotice("물자 회수 / 주변 물자를 챙겼습니다. 보유품에 반영했습니다.");
    }
    else if (tutorial::Game::Get().HasCompanion(tutorial::CompanionId::Kain,
                                                tutorial::CompanionPlace::Mine) &&
             IsNear(state.kain.position))
    {
        tell("카인 / 갱도 뒤쪽은 내가 살피겠소. 구조 신호가 닿는 곳부터 확인합시다.");
    }
    else if (tutorial::Game::Get().HasCompanion(tutorial::CompanionId::Ria, tutorial::CompanionPlace::Mine) &&
             IsNear(state.riaPosition))
    {
        tell(state.quest.GetRiaDialogue());
    }
    else
    {
        tutorial::Game::Get().ShowNotice(
            "E 조사·채굴·구조 / F 구조 신호·광맥 스캔. 불빛과 광산의 주 갱도를 따라 이동하세요.");
    }
}

void MineLevel::RuinDialogue(const std::string &event, std::vector<tutorial::DialogueLine> lines)
{
    const bool awaken = !state.bossAwakened && !state.bossDefeated;
    if (awaken)
    {
        const bool ria = tutorial::Game::Get().HasCompanion(tutorial::CompanionId::Ria, tutorial::CompanionPlace::Mine) && state.riaCombat.health > 0;
        lines.push_back({"guardian_echo", ria ? "리아" : "현장 기록", "현장 통신", ria
            ? "잠깐. 문양 안쪽에서 진동이… 신호 주기와 같아. 뭔가 우리 쪽으로 움직이고 있어."
            : "문양 안쪽의 진동이 구조 신호와 같은 주기로 뛰기 시작한다. 거대한 형체가 움직이고 있다.", {}});
        lines.push_back({"guardian_warning", ria ? "리아" : "현장 기록", "현장 통신", ria
            ? "뒤로 물러나! 바닥이 먼저 빛나. 돌진 경로를 보고 옆으로 피해. 저 코어가 멈출 때까지 단말엔 접근하지 마!"
            : "바닥에 공명선이 뻗는다. 돌진 경로를 옆으로 피해야 한다. 공명핵이 멈출 때까지 좌표 단말은 접근을 허용하지 않을 것 같다.", {}});
    }
    tutorial::Dialogue::Start(event + (awaken ? "/guardian_v1" : "/record"), std::move(lines),
        [this, awaken](const std::string &) { if (awaken) AwakenRuinBoss(); }, true);
}

void MineLevel::AwakenRuinBoss()
{
    if (state.bossAwakened || state.bossDefeated) return;
    state.bossAwakened = true;
    // Upgrade the final chamber in old saves as well; never regenerate the rest of the mine.
    for (int y = 82; y <= 111; ++y)
        for (int x = 93; x <= 117; ++x) state.tiles[size_t(y*kMapSize+x)] = Tile::Floor;
    state.mapRevision = ++generationRevision;
    state.navigationCooldown = 0;
    Enemy guardian;
    guardian.kind = MineEnemyKind::RuinBoss;
    guardian.position = {108.5f, 91.5f};
    guardian.health = guardian.maxHealth = kRuinBossHealth;
    guardian.sector = 3;
    guardian.patternCooldown = 1.5f;
    guardian.awakenedAt = tutorial::Game::Get().GetState().animationTimeSeconds;
    state.enemies.push_back(guardian);
    state.lights.push_back({{105.f, 96.f}, 14.f});
    tutorial::Game::Get().ShowNotice("고대 공명 수호자 / 돌진 경로 · 푸른 대피 구역을 확인하세요. 흡수 중에는 공격을 멈추세요.");
}

void MineLevel::ResourceFailure(size_t index)
{
    if (index >= state.resourceNodes.size() || state.resourceNodes[index].harvested) return;
    auto &node = state.resourceNodes[index];
    ++node.failures;
    node.failedAt = tutorial::Game::Get().GetState().animationTimeSeconds;
    const int damage = (node.kind == MineNodeKind::SupplyCrate ? 14 : 12) + node.failures * 6;
    state.player.health = (std::max)(0, state.player.health-damage);
    state.huntStreak = 0;
    state.huntStreakTimer = 0;
    AlertNearbyEnemies(node.position, 28.f);
    if (node.failures >= 3)
    {
        node.harvested = true;
        tutorial::FieldMinigame::Cancel();
    }
    tutorial::Game::Get().ShowNotice(node.failures >= 3
        ? "실패 누적 / 광맥이 붕괴하거나 보급함 회로가 타 버렸습니다. 자원을 회수할 수 없습니다."
        : "채굴·해제 실패 / 파편·역류 피해 " + std::to_string(damage) + " · 주변 경보 확대 · 3회 실패하면 자원 소실");
    if (state.player.health == 0)
    {
        tutorial::FieldMinigame::Cancel();
        tutorial::HospitalRecovery::Begin();
    }
}

void MineLevel::AlertNearbyEnemies(tutorial::Vector2 origin, float radius)
{
    int alerted = 0;
    for (auto &enemy : state.enemies)
    {
        if (enemy.health > 0 && tutorial::Game::Distance(enemy.position, origin) <= radius)
        {
            enemy.target = origin;
            enemy.threat.Remember(ai::Stimulus::Sound, ai::PerceptionSettings::kCombatMemorySeconds);
            enemy.teamwork = {ai::TeamTask::Investigate, 0, 0};
            enemy.searchRoute.clear();
            enemy.searchWaypoint = 0;
            ++alerted;
        }
    }
    if (alerted > 0)
    {
        tutorial::Game::Get().ShowNotice("채굴 소음 경보 / 주변 괴생명체 " + std::to_string(alerted) +
                                         "체가 소리를 듣고 접근합니다!");
    }
}

bool MineLevel::HarvestResourceNode(size_t index, bool perfect)
{
    if (index >= state.resourceNodes.size() || state.resourceNodes[index].harvested)
    {
        return false;
    }
    auto &node = state.resourceNodes[index];
    node.harvested = true;
    ++state.veinsHarvested;
    const int mult = perfect ? 2 : 1;
    if (node.kind == MineNodeKind::PrismCrystal)
    {
        const int salvage = node.richYield * mult;
        const int credits = 36 * mult;
        state.player.salvage = (std::min)(9999, state.player.salvage + salvage);
        state.player.credits = (std::min)(PlayerStats::kMaximumCredits, state.player.credits + credits);
        AddExperience(22 * mult);
        tutorial::Game::Get().ShowNotice(
            std::string(perfect ? "정밀 채굴 대성공 / 프리즘 수정맥 확보 (고철 +" : "수정맥 채굴 / 고철 +") +
            std::to_string(salvage) + " · " + std::to_string(credits) + " Cr)");
    }
    else if (node.kind == MineNodeKind::SupplyCrate)
    {
        const int kits = (perfect ? 2 : 1);
        const int salvage = 2 * mult;
        const int credits = 18 * mult;
        state.player.recoveryKits = (std::min)(999, state.player.recoveryKits + kits);
        state.player.salvage = (std::min)(9999, state.player.salvage + salvage);
        state.player.credits = (std::min)(PlayerStats::kMaximumCredits, state.player.credits + credits);
        AddExperience(12 * mult);
        tutorial::Game::Get().ShowNotice("광산 보급 상자 해제 / 회복 키트 +" + std::to_string(kits) +
                                         " · 고철 +" + std::to_string(salvage) + " · " +
                                         std::to_string(credits) + " Cr");
    }
    else
    {
        const int salvage = node.richYield * mult;
        const int credits = 14 * mult;
        state.player.salvage = (std::min)(9999, state.player.salvage + salvage);
        state.player.credits = (std::min)(PlayerStats::kMaximumCredits, state.player.credits + credits);
        AddExperience(10 * mult);
        tutorial::Game::Get().ShowNotice(
            std::string(perfect ? "정밀 채굴 / 고순도 철광맥 확보 (고철 +" : "광맥 채굴 / 고철 +") +
            std::to_string(salvage) + " · " + std::to_string(credits) + " Cr)");
    }
    return true;
}

std::string MineLevel::NearbyResourceLabel() const
{
    const auto &playerPos = tutorial::Game::Get().GetState().playerPosition;
    for (const auto &node : state.resourceNodes)
    {
        if (!node.harvested && tutorial::Game::Distance(playerPos, node.position) < 1.85f)
        {
            if (node.kind == MineNodeKind::PrismCrystal)
            {
                return "E 프리즘 수정맥 정밀 채굴";
            }
            if (node.kind == MineNodeKind::SupplyCrate)
            {
                return "E 광산 보급 상자 잠금 해제";
            }
            return "E 철광맥 정밀 채굴";
        }
    }
    return {};
}

void MineLevel::InteractInteractive()
{
    const auto &world = tutorial::Game::Get().GetState();
    if (tutorial::HospitalRecovery::Active() || tutorial::Dialogue::Active() || world.mapVisible ||
        world.isPaused || world.journalVisible || world.dialogueHistoryVisible ||
        tutorial::FieldMinigame::Active())
    {
        return;
    }
    if (!PowerAvailable() && !CanBypassPower() &&
        (IsNear(kPowerBypass) || IsNear(kRuinSignal) || IsNear(kObserverGlyph) || IsNear(kCoordinateTerminal)))
    {
        tutorial::Game::Get().ShowNotice("격벽 잠금 / 메인 스토리에서 광산 조사를 수락하고 리아와 합류하세요.");
        return;
    }
    if (IsNear(kPowerBypass) && !PowerAvailable())
    {
        tutorial::FieldMinigame::Begin(
            tutorial::FieldMinigameKind::CircuitBalance, "비상 배전반 회로 우회",
            "과부하 걸린 갱도 배선 3개를 목표 출력 구간으로 맞추세요.", 0x1101u ^ state.seed,
            [this](const tutorial::FieldMinigameOutcome &out) {
                Interact();
                if (out.perfect)
                {
                    state.player.credits =
                        (std::min)(PlayerStats::kMaximumCredits, state.player.credits + 25);
                    tutorial::Game::Get().ShowNotice("정밀 우회 보너스 / +25 Cr · 동쪽 격벽 전력 완전 안정화");
                }
            });
        return;
    }
    if (IsNear(kRuinSignal) && !state.signalRecorded &&
        state.quest.GetStage() < MineQuestStage::InvestigateGlyph)
    {
        tutorial::FieldMinigame::Begin(
            tutorial::FieldMinigameKind::SignalTuner, "탐사선 구조 신호 동조",
            "암벽 너머에서 울리는 구조 주파수에 수신 파형을 일치시키세요.", 0x2202u ^ state.seed,
            [this](const tutorial::FieldMinigameOutcome &out) {
                Interact();
                if (out.perfect)
                {
                    state.player.credits =
                        (std::min)(PlayerStats::kMaximumCredits, state.player.credits + 25);
                }
            });
        return;
    }
    if (IsNear(kObserverGlyph) && !state.glyphRecorded &&
        (world.surfaceExploration || state.quest.GetStage() >= MineQuestStage::InvestigateGlyph))
    {
        tutorial::FieldMinigame::Begin(
            tutorial::FieldMinigameKind::GlyphCipher, "관측자 벽면 문양 해독",
            "세 개의 동심 문양 고리를 12시 기준 표식에 정렬해 기록을 스캔하세요.", 0x3303u ^ state.seed,
            [this](const tutorial::FieldMinigameOutcome &out) {
                Interact();
                if (out.perfect)
                {
                    state.player.credits =
                        (std::min)(PlayerStats::kMaximumCredits, state.player.credits + 30);
                }
            });
        return;
    }
    if (IsNear(kCoordinateTerminal) && state.bossDefeated && !state.coordinatesRecorded &&
        ((world.surfaceExploration && state.signalRecorded && state.glyphRecorded) ||
         state.quest.GetStage() == MineQuestStage::CollectCoordinates))
    {
        tutorial::FieldMinigame::Begin(
            tutorial::FieldMinigameKind::GlyphCipher, "중계 좌표 단말 암호 해제",
            "중계망 좌표 암호 고리를 정렬해 헤일로 역추적 좌표를 추출하세요.", 0x4404u ^ state.seed,
            [this](const tutorial::FieldMinigameOutcome &out) {
                Interact();
                if (out.perfect)
                {
                    state.player.credits =
                        (std::min)(PlayerStats::kMaximumCredits, state.player.credits + 35);
                }
            });
        return;
    }
    // Check nearby unharvested resource nodes before fallback.
    for (size_t i = 0; i < state.resourceNodes.size(); ++i)
    {
        const auto &node = state.resourceNodes[i];
        if (!node.harvested && IsNear(node.position))
        {
            const std::string title = node.kind == MineNodeKind::PrismCrystal ? "프리즘 수정맥 정밀 채굴"
                                      : node.kind == MineNodeKind::SupplyCrate ? "광산 보급 상자 잠금 해제"
                                                                               : "고밀도 철광맥 정밀 채굴";
            const std::string sub = node.kind == MineNodeKind::SupplyCrate
                                        ? "안전 핀을 맞춰 보급함을 여세요. 실패 시 잠금 경보가 울립니다."
                                        : "핵심 절단 지점에 맞춰 드릴을 작동하세요. 빗나가면 소음에 적이 몰립니다.";
            const int strikes = node.kind == MineNodeKind::PrismCrystal ? 3 : 2;
            const tutorial::Vector2 pos = node.position;
            tutorial::FieldMinigame::Begin(
                tutorial::FieldMinigameKind::ExtractionTiming, title, sub, node.seed,
                [this, i](const tutorial::FieldMinigameOutcome &out) {
                    HarvestResourceNode(i, out.perfect);
                },
                [this, i]() { ResourceFailure(i); }, strikes, node.failures);
            return;
        }
    }
    Interact();
}

void MineLevel::UseRecoveryKit()
{
    if (tutorial::Dialogue::LocksWorld())
    {
        return;
    }
    auto &stats = state.player;
    if (stats.recoveryKits > 0 && stats.health < stats.maxHealth)
    {
        --stats.recoveryKits;
        int before = stats.health;
        stats.health = (std::min)(stats.maxHealth, stats.health + 45);
        tutorial::Game::Get().ShowNotice("회복 키트 / 체력 +" + std::to_string(stats.health - before));
    }
}

MineLevel::MineLevel() : map(*this), combat(*this), rescue(*this), lighting(*this)
{
}
MineState &MineLevel::GetState()
{
    return state;
}
MineMap &MineLevel::Map()
{
    return map;
}
MineCombat &MineLevel::Combat()
{
    return combat;
}
MineRescue &MineLevel::Rescue()
{
    return rescue;
}
MineLighting &MineLevel::Lighting()
{
    return lighting;
}
void MineLevel::Update(float deltaSeconds)
{
    profiling::Scope timer(profiling::Timer::Combat);
    const auto &playerPos = tutorial::Game::Get().GetState().playerPosition;
    map.Reveal(playerPos);
    if (state.huntStreakTimer > 0.f)
    {
        state.huntStreakTimer = (std::max)(0.f, state.huntStreakTimer - deltaSeconds);
        if (state.huntStreakTimer <= 0.f)
        {
            state.huntStreak = 0;
        }
    }
    // Magnetic proximity auto-pickup: nearby drops glide into the player and collect automatically without E.
    if (!state.drops.empty())
    {
        int autoKits = 0, autoSalvage = 0;
        auto &drops = state.drops;
        for (auto &drop : drops)
        {
            const float d = tutorial::Game::Distance(playerPos, drop.position);
            if (d > 0.05f && d < 2.65f)
            {
                const float pull = (std::min)(d, 6.2f * deltaSeconds);
                drop.position.x += (playerPos.x - drop.position.x) / d * pull;
                drop.position.y += (playerPos.y - drop.position.y) / d * pull;
            }
        }
        drops.erase(std::remove_if(drops.begin(), drops.end(),
                                   [&](const Drop &drop) {
                                       if (tutorial::Game::Distance(playerPos, drop.position) >= 1.45f)
                                       {
                                           return false;
                                       }
                                       if (drop.kind == ItemKind::RecoveryKit)
                                       {
                                           state.player.recoveryKits =
                                               (std::min)(999, state.player.recoveryKits + 1);
                                           ++autoKits;
                                       }
                                       else
                                       {
                                           state.player.salvage = (std::min)(9999, state.player.salvage + kSalvageDropAmount);
                                           autoSalvage += kSalvageDropAmount;
                                       }
                                       return true;
                                   }),
                    drops.end());
        if (autoKits > 0 || autoSalvage > 0)
        {
            std::string msg = "자동 회수 / ";
            if (autoKits > 0)
            {
                msg += "회복 키트 +" + std::to_string(autoKits);
            }
            if (autoSalvage > 0)
            {
                if (autoKits > 0)
                {
                    msg += " · ";
                }
                msg += "고철 +" + std::to_string(autoSalvage);
            }
            tutorial::Game::Get().ShowNotice(msg);
        }
    }
    combat.Update(deltaSeconds);
    combat.UpdateNpcs(deltaSeconds);
    rescue.Update(deltaSeconds);
    combat.UpdateEnemies(deltaSeconds);
}

// ============================================================================
// ChapterOneLevel : Level — Light of the Frontier
// ============================================================================
ChapterOneLevel::ChapterOneLevel() : map(*this), combat(*this), party(*this), surface(*this)
{
}
FrontierSurface::FrontierSurface(ChapterOneLevel &owner) : level(owner)
{
}
void ChapterOneLevel::PrepareSurface()
{
    if (!state.generated)
    {
        map.Generate();
    }
}
void ChapterOneLevel::SyncEvidence()
{
    const auto &world = tutorial::Game::Get().GetState();
    if (!world.surfaceExploration || !world.missions.Active(tutorial::MissionId::Frontier))
    {
        return;
    }
    state.generatorInspected |= (state.observedRecords & 1) != 0;
    state.receiverInspected |= (state.observedRecords & 2) != 0;
    state.tradeProofFound |= (state.observedRecords & 4) != 0;
    if (RelayClear())
    {
        state.ledgerFound |= (state.observedRecords & 8) != 0;
        state.detailLedgerFound |= (state.observedRecords & 16) != 0;
    }
    CommitConvoy();
}
void ChapterOneLevel::CommitConvoy()
{
    auto &world = tutorial::Game::Get().GetState();
    if (!state.convoyEvacuated || state.convoyRewardClaimed ||
        (world.surfaceExploration && !world.missions.Active(tutorial::MissionId::Frontier)))
    {
        return;
    }
    state.convoyRewardClaimed = state.convoyRescued = state.kainJoined = true;
    for (auto &threat : state.frontierThreats)
    {
        if (threat.kind == FrontierThreatKind::EscortAmbusher || threat.kind == FrontierThreatKind::ConvoyRaider)
        {
            threat.active = false;
            threat.health = 0;
        }
    }
    state.kain.combat.engaged = false;
    state.ria.combat.engaged = false;
    state.bullets.clear();
    auto &stats = GameLevels::Mine().GetState().player;
    stats.salvage = (std::min)(9999, stats.salvage + 3);
    state.receiverInspected = true;
    state.kain.position = {25.5f, 20.5f};
    tutorial::Dialogue::Say(
        "chapter1/convoy/received",
        "카인 / 다섯 명, 전원 확인했습니다. …그 기록에도 N-0이 있군요. 예전에 그 외곽에서 근무했습니다. 저도 "
        "동행하겠습니다. [구조 완료] 카인 합류 · 보급품 교환 가능 · 부품 3개 획득");
}
world::CityCore FrontierSurface::Describe()
{
    level.PrepareSurface();
    auto &state = level.GetState();
    // Keep Describe() idempotent when reloading a saved ChapterOneState during active surface play;
    // surfaceObstacles is rebuilt deterministically from the solid lots below.
    state.surfaceObstacles.clear();
    const auto &library = models::ModelLibrary::Get();
    world::CityCore core;
    core.regionId = "frontier";
    core.radiusMeters = 140;
    auto model = [&](std::string id, world::ContentForm form, unsigned variant, const models::Model &asset,
                     tutorial::Vector2 position, models::Point scale, bool solid,
                     models::Palette palette = {}, float yaw = 0.f) {
        if (!asset.resourceId)
        {
            return;
        }
        const auto &mesh = models::ResourceAssets::Get(asset.resourceId);
        world::CoreLot lot;
        lot.id = std::move(id);
        lot.form = form;
        lot.variant = std::uint16_t(variant);
        lot.use = world::ContentUse::Expedition;
        lot.solid = solid;
        lot.yaw = yaw;
        const double pivX = (mesh.minimum.x + mesh.maximum.x) * scale.x;
        const double pivY = (mesh.minimum.y + mesh.maximum.y) * scale.y;
        const double cy = std::cos(yaw), sy = std::sin(yaw);
        lot.positionMeters = {
            (position.x - kFrontierEntry.x) * 2 + pivX * cy - pivY * sy,
            (position.y - kFrontierEntry.y) * 2 + pivX * sy + pivY * cy,
            mesh.minimum.z * scale.z * 2};
        lot.sizeMeters = {(mesh.maximum.x - mesh.minimum.x) * scale.x * 2,
                          (mesh.maximum.y - mesh.minimum.y) * scale.y * 2,
                          (mesh.maximum.z - mesh.minimum.z) * scale.z * 2};
        lot.palette = world::SurfaceStructure::Palette{palette.body, palette.accent, palette.emission};
        if (lot.sizeMeters.x > .001 && lot.sizeMeters.y > .001 && lot.sizeMeters.z > .001)
        {
            core.lots.push_back(std::move(lot));
        }
    };
    using F = world::ContentForm;
    using S = models::SceneryType;
    for (size_t i = 0; i < state.structures.size(); ++i)
    {
        const auto &b = state.structures[i];
        model("facility_" + std::to_string(i), F::Building, unsigned(b.type),
              library.buildings[size_t(b.type)], {b.x, b.y}, {b.width, b.depth, b.height / 44}, true,
              b.palette);
    }
    auto prop = [&](std::string id, F form, const models::Model &asset, tutorial::Vector2 p, bool solid,
                    models::Point scale = {1, 1, 1}) {
        model(std::move(id), form, 0, asset, p, scale, solid);
    };
    for (int i = 0; i < 3; ++i)
    {
        if (i == 0)
        {
            model("generator_0", F::Scenery, unsigned(S::Transformer),
                  models::ModelLibrary::Scenery(S::Transformer), {9.5f, 9.7f}, {1, 1, 1}, true);
        }
        else
        {
            prop("generator_" + std::to_string(i), F::Generator, library.generator, {9.5f + i * .9f, 9.7f},
                 true);
        }
    }
    prop("generator_console", F::Console, library.console, {10.5f, 10.5f}, true, {.7f, .7f, .7f});
    prop("breaker", F::Breaker, library.breaker, {12.4f, 10.5f}, true);
    prop("workbench", F::Table, library.table, {9.5f, 13.5f}, true);
    prop("workbench_light", F::Lantern, library.lantern, {9.5f, 13.5f}, false, {.7f, .7f, .7f});
    // Place camp table on the SW grass shoulder beside the 4-way crossroad (never inside the intersection!).
    prop("camp", F::Table, library.table, {21.4f, 23.0f}, true);
    for (int i = 0; i < 2; ++i)
    {
        auto type = i ? models::VehicleType::Shuttle : models::VehicleType::Hauler;
        models::Palette palette;
        palette.body = {.57f, .43f, .27f, 1};
        model("convoy_" + std::to_string(i), F::Vehicle, unsigned(type), library.vehicles[size_t(type)].body,
              {32.5f + i * 3.5f, 9.5f}, {1, 1, 1}, true, palette);
    }
    // Improvised canyon barricade & disaster pocket cover props framing Kain's defense line without occluding Kain.
    model("convoy_shelter", F::Scenery, unsigned(S::FieldShelter), models::ModelLibrary::Scenery(S::FieldShelter),
          {28.2f, 9.2f}, {.85f, .85f, .85f}, true);
    model("convoy_cover_nw", F::Scenery, unsigned(S::CargoContainer),
          models::ModelLibrary::Scenery(S::CargoContainer), {28.8f, 6.8f}, {.72f, .72f, .72f}, true);
    model("convoy_cover_se", F::Scenery, unsigned(S::CargoContainer),
          models::ModelLibrary::Scenery(S::CargoContainer), {36.6f, 13.8f}, {.72f, .72f, .72f}, true);
    constexpr tutorial::Vector2 markers[] = {{38.5f, 6.5f}, {42.5f, 13.0f}, {37.5f, 19.5f}};
    for (unsigned i = 0; i < 3; ++i)
    {
        model("survey_" + std::to_string(i), F::Scenery, unsigned(S::SurveyTripod),
              models::ModelLibrary::Scenery(S::SurveyTripod), markers[i], {1, 1, 1}, false);
    }
    prop("trade", F::Salvage, library.salvage, {24.5f, 30.5f}, true);
    prop("ledger", F::Console, library.console, {33.5f, 32.5f}, true);
    prop("detail", F::Salvage, library.salvage, {35.5f, 33.5f}, true);
    {
        world::CoreLot pad;
        pad.id = "public_helipad";
        pad.form = F::Scenery;
        pad.variant = std::uint16_t(S::LandingPad);
        pad.use = world::ContentUse::Services;
        pad.positionMeters = {(14.5 - kFrontierEntry.x) * 2., (29.0 - kFrontierEntry.y) * 2., 0.};
        pad.sizeMeters = {16.0, 16.0, 0.45};
        pad.yaw = 0.0;
        pad.solid = false;
        core.lots.push_back(std::move(pad));
    }
    auto road = [&](unsigned from, unsigned to, tutorial::Vector2 a, tutorial::Vector2 b) {
        core.roads.push_back({from,
                              to,
                              {(a.x - kFrontierEntry.x) * 2, (a.y - kFrontierEntry.y) * 2, 0},
                              {(b.x - kFrontierEntry.x) * 2, (b.y - kFrontierEntry.y) * 2, 0},
                              2});
    };
    road(0, 1, {5.5f, -1.5f}, {5.5f, 20.5f});
    road(1, 2, {5.5f, 20.5f}, {5.5f, 43.5f});
    road(3, 1, {-1.5f, 20.5f}, {5.5f, 20.5f});
    road(1, 10, {5.5f, 20.5f}, {19.5f, 20.5f});
    road(10, 4, {19.5f, 20.5f}, {24.5f, 20.5f});
    // Keep the N-S road at x=19.5 well west of the collapsed fault gorge (x=26..27) while keeping the
    // main E-W corridor straight along y=20.5 for unobstructed vehicle traversal.
    road(6, 10, {19.5f, -1.5f}, {19.5f, 20.5f});
    road(4, 5, {24.5f, 20.5f}, {47.5f, 20.5f});
    road(4, 7, {24.5f, 20.5f}, {24.5f, 30.5f});
    road(7, 8, {24.5f, 30.5f}, {24.5f, 43.5f});
    road(7, 9, {24.5f, 30.5f}, {47.5f, 30.5f});
    // Frontier outskirts construction zones: terminate every outer road stub cleanly with barricades,
    // rubble/rock piles, excavation equipment, cargo containers, and buildings under construction.
    auto constructionStub = [&](std::string tag, tutorial::Vector2 endPos, float roadYaw, bool leaveVehicleGap) {
        const float c = std::cos(roadYaw), s = std::sin(roadYaw);
        const float nx = -s, ny = c;
        auto rel = [&](float fwd, float side) -> tutorial::Vector2 {
            return {endPos.x + c * fwd + nx * side, endPos.y + s * fwd + ny * side};
        };
        const auto &barrier = models::ModelLibrary::Scenery(S::CrashBarrier);
        const auto &bollard = models::ModelLibrary::Scenery(S::Bollard);
        const auto &container = models::ModelLibrary::Scenery(S::CargoContainer);
        const auto &pipe = models::ModelLibrary::Scenery(S::PipeRack);
        const auto &tripod = models::ModelLibrary::Scenery(S::SurveyTripod);
        const auto &shelter = models::ModelLibrary::Scenery(S::FieldShelter);
        const float perpYaw = roadYaw + tutorial::kPi * .5f;
        if (leaveVehicleGap)
        {
            // Staggered construction chicane: visually closes the unfinished road while leaving center clear for convoys.
            model(tag + "_bar_l", F::Scenery, unsigned(S::CrashBarrier), barrier, rel(-0.4f, 1.9f), {1, 1, 1}, true, {}, perpYaw);
            model(tag + "_bar_r", F::Scenery, unsigned(S::CrashBarrier), barrier, rel(0.4f, -1.9f), {1, 1, 1}, true, {}, perpYaw);
        }
        else
        {
            model(tag + "_bar_l", F::Scenery, unsigned(S::CrashBarrier), barrier, rel(0.2f, 1.15f), {1, 1, 1}, true, {}, perpYaw);
            model(tag + "_bar_r", F::Scenery, unsigned(S::CrashBarrier), barrier, rel(0.2f, -1.15f), {1, 1, 1}, true, {}, perpYaw);
            model(tag + "_rubble_c", F::Rock, 0, library.rock, rel(2.4f, 0.2f), {1.5f, 1.4f, 1.1f}, true, {}, roadYaw);
        }
        model(tag + "_bol_l", F::Scenery, unsigned(S::Bollard), bollard, rel(-1.1f, 2.3f), {1, 1, 1}, false, {}, roadYaw);
        model(tag + "_bol_r", F::Scenery, unsigned(S::Bollard), bollard, rel(-1.1f, -2.3f), {1, 1, 1}, false, {}, roadYaw);
        model(tag + "_rock_a", F::Rock, 0, library.rock, rel(3.8f, 2.4f), {1.6f, 1.4f, 1.2f}, true, {}, roadYaw + .4f);
        model(tag + "_rock_b", F::Rock, 0, library.rock, rel(2.8f, -3.0f), {1.4f, 1.6f, 1.0f}, true, {}, roadYaw - .5f);
        model(tag + "_cargo", F::Scenery, unsigned(S::CargoContainer), container, rel(1.4f, 5.4f), {.9f, .9f, .9f}, true, {}, roadYaw);
        model(tag + "_pipe", F::Scenery, unsigned(S::PipeRack), pipe, rel(1.0f, -4.1f), {.9f, .9f, .9f}, true, {}, roadYaw);
        model(tag + "_tripod", F::Scenery, unsigned(S::SurveyTripod), tripod, rel(-0.5f, 3.6f), {1, 1, 1}, false, {}, roadYaw);
        model(tag + "_shelter", F::Scenery, unsigned(S::FieldShelter), shelter, rel(3.6f, -4.4f), {.9f, .9f, .9f}, true, {}, perpYaw);
    };
    constructionStub("stub_nw", {5.5f, -1.5f}, -tutorial::kPi * .5f, false);
    constructionStub("stub_n", {19.5f, -1.5f}, -tutorial::kPi * .5f, true);
    constructionStub("stub_w", {-1.5f, 20.5f}, tutorial::kPi, true);
    constructionStub("stub_sw", {5.5f, 43.5f}, tutorial::kPi * .5f, false);
    constructionStub("stub_s", {24.5f, 43.5f}, tutorial::kPi * .5f, false);
    constructionStub("stub_e", {47.5f, 20.5f}, 0.f, true);
    constructionStub("stub_se", {47.5f, 30.5f}, 0.f, false);
    // Active pioneer development pockets: half-built workshops, mining conveyors & earthwork rubble plots.
    model("dev_conveyor_n", F::Scenery, unsigned(S::MiningConveyor),
          models::ModelLibrary::Scenery(S::MiningConveyor), {12.5f, 2.5f}, {.95f, .95f, .95f}, true);
    model("dev_workshop_s", F::MeasuredBuilding, unsigned(models::MeasuredBuildingType::FrontierFieldWorkshop),
          models::ModelLibrary::MeasuredBuilding(models::MeasuredBuildingType::FrontierFieldWorkshop),
          {13.5f, 38.0f}, {.85f, .85f, .72f}, true);
    model("dev_rubble_s1", F::Rock, 0, library.rock, {10.5f, 39.5f}, {1.6f, 1.5f, 1.1f}, true);
    model("dev_rubble_s2", F::Rock, 0, library.rock, {16.8f, 36.2f}, {1.4f, 1.3f, .95f}, true);
    model("dev_conveyor_e", F::Scenery, unsigned(S::MiningConveyor),
          models::ModelLibrary::Scenery(S::MiningConveyor), {43.0f, 25.5f}, {.9f, .9f, .9f}, true);
    auto onFrontierRoad = [&](tutorial::Vector2 p) -> bool {
        const double px = (p.x - kFrontierEntry.x) * 2., py = (p.y - kFrontierEntry.y) * 2.;
        for (const auto &r : core.roads)
        {
            const double dx = r.end.x - r.start.x, dy = r.end.y - r.start.y;
            const double len2 = dx * dx + dy * dy;
            const double t = len2 > 1e-4 ? std::clamp(((px - r.start.x) * dx + (py - r.start.y) * dy) / len2, 0., 1.) : 0.;
            const double distM = std::hypot(px - r.start.x - dx * t, py - r.start.y - dy * t);
            // 5.4m half road+sidewalk + 2.0m flora margin = 7.4m.
            if (distM < 7.4)
            {
                return true;
            }
            if (std::hypot(px - r.start.x, py - r.start.y) < 11.0 || std::hypot(px - r.end.x, py - r.end.y) < 11.0)
            {
                return true;
            }
        }
        return false;
    };
    for (unsigned i = 0; i < 75; ++i)
    {
        tutorial::Vector2 p{2.5f + float((i * 17) % 43), 3.5f + float((i * 13) % 37)};
        // Keep nature props well clear of ALL Frontier roads (including x=19.5 & y=30.5),
        // intersections, helipad zone ({14.5, 29.0}), and collapsed fault gorge.
        if (level.IsBlocked(p) || onFrontierRoad(p) ||
            std::hypot(p.x - 14.5f, p.y - 29.0f) < 6.5f ||
            (p.x >= 25.f && p.x <= 41.f && p.y >= 4.f && p.y <= 17.5f))
        {
            continue;
        }
        if (p.x >= 24)
        {
            prop("flora_" + std::to_string(i), F::Rock, library.rock, p, false, {.3f, .3f, .28f});
        }
        else if (i % 3)
        {
            prop("flora_" + std::to_string(i), F::Reeds, library.reeds, p, false, {.8f, .8f, .8f});
        }
        else
        {
            model("flora_" + std::to_string(i), F::Scenery, unsigned(S::PrismBloom),
                  models::ModelLibrary::Scenery(S::PrismBloom), p, {.8f, .8f, .8f}, false);
        }
    }
    state.surfaceObstacles.assign(kFrontierWidth * kFrontierHeight, 0);
    for (int y = 0; y < kFrontierHeight; ++y)
    {
        for (int x = 0; x < kFrontierWidth; ++x)
        {
            for (const auto &lot : core.lots)
            {
                if (lot.solid &&
                    std::fabs((x + .5 - kFrontierEntry.x) * 2 - lot.positionMeters.x) <
                        lot.sizeMeters.x * .5 + .35 &&
                    std::fabs((y + .5 - kFrontierEntry.y) * 2 - lot.positionMeters.y) <
                        lot.sizeMeters.y * .5 + .35)
                {
                    state.surfaceObstacles[size_t(y * kFrontierWidth + x)] = 1;
                }
            }
        }
    }
    return core;
}
tutorial::Vector2 FrontierSurface::Local(tutorial::Vector2 position) const
{
    const auto &session = *tutorial::Game::Get().Surface();
    const auto &region = session.Stream().Snapshot()->planet->Region("frontier");
    auto point = session.PointAt(position.x * 2, position.y * 2);
    auto local = world::SurfaceGeometry::ToLocal(region.frame, point, session.Planet().radiusMeters);
    return {kFrontierEntry.x + float(local.x / 2), kFrontierEntry.y + float(local.y / 2)};
}
world::SurfacePoint FrontierSurface::Point(tutorial::Vector2 p) const
{
    const auto &session = *tutorial::Game::Get().Surface();
    const auto &region = session.Stream().Snapshot()->planet->Region("frontier");
    auto point = world::SurfaceGeometry::FromLocal(
        region.frame, {(p.x - kFrontierEntry.x) * 2, (p.y - kFrontierEntry.y) * 2, 0},
        session.Planet().radiusMeters);
    auto plan = session.Stream().Snapshot()->planet;
    auto core = plan->cityCores ? plan->cityCores->Find("frontier") : nullptr;
    point.altitudeMeters =
        core && std::hypot((p.x - kFrontierEntry.x) * 2, (p.y - kFrontierEntry.y) * 2) <= core->radiusMeters
            ? core->elevationMeters
            : plan->terrain.Height(point);
    return point;
}
std::optional<tutorial::Vector2> FrontierSurface::Project(tutorial::Vector2 p, double distance) const
{
    const auto &session = *tutorial::Game::Get().Surface();
    auto point = Point(p);
    if (world::SurfaceGeometry::Distance(session.Planet().radiusMeters, point, session.Pose().origin) >
        distance)
    {
        return {};
    }
    auto local = session.Local(point);
    return tutorial::Vector2{float(local.x / 2), float(local.y / 2)};
}
float FrontierSurface::Yaw(float yaw) const
{
    const auto &session = *tutorial::Game::Get().Surface();
    auto v = world::SurfaceGeometry::TransformDirection(
        {std::cos(yaw), std::sin(yaw), 0}, session.Stream().Snapshot()->planet->Region("frontier").frame,
        session.Origin());
    return float(std::atan2(v.y, v.x));
}
void FrontierSurface::Refresh()
{
    auto &g = tutorial::Game::Get();
    auto &w = g.GetState();
    auto &state = level.GetState();
    bool active = false;
    if (w.surfaceExploration && g.IsStoryWorld() && g.Surface() && g.Surface()->Ready() &&
        !g.IsSurfaceMine() && !w.IsInsideAny())
    {
        const auto &session = *g.Surface();
        const auto &r = session.Stream().Snapshot()->planet->Region("frontier");
        if (world::SurfaceGeometry::Distance(session.Planet().radiusMeters, r.access.position,
                                             session.Pose().origin) < 240)
        {
            auto p = Local(w.playerPosition);
            active = p.x >= -12 && p.y >= -12 && p.x <= kFrontierWidth + 12 && p.y <= kFrontierHeight + 12;
        }
    }
    if (!active && state.active)
    {
        state.bullets.clear();
        state.tracers.clear();
        state.muzzleFlash = state.meleeSeconds = 0;
        auto stop = [](FrontierPerson &p) {
            p.facing.walking = false;
            p.combat.engaged = false;
            p.combat.muzzleFlash = 0;
        };
        stop(state.ria);
        stop(state.kain);
        for (auto &p : state.survivors)
        {
            stop(p);
        }
        for (auto &p : state.scrappers)
        {
            stop(p);
        }
    }
    state.active = active;
}
bool FrontierSurface::Blocked(tutorial::Vector2 position, bool driving) const
{
    const auto &g = tutorial::Game::Get();
    if (!g.IsStoryWorld() || !g.Surface() || !g.Surface()->Ready() || !level.GetState().generated)
    {
        return false;
    }
    const auto &r = g.Surface()->Stream().Snapshot()->planet->Region("frontier");
    if (world::SurfaceGeometry::Distance(g.Surface()->Planet().radiusMeters, r.access.position,
                                         g.Surface()->PointAt(position.x * 2, position.y * 2)) > 240)
    {
        return false;
    }
    auto p = Local(position);
    if (p.x < 0 || p.y < 0 || p.x >= kFrontierWidth || p.y >= kFrontierHeight)
    {
        return false;
    }
    const auto &state = level.GetState();
    // Collapsed fault gorge (Canal) blocks BOTH on-foot AND ground vehicles (bikes/cars) so players
    // must use the northern ridge / eastern bridgehead rather than driving straight across the chasm.
    if (BodyHitsTile(p, [&](int x, int y) {
            return x < 0 || y < 0 || x >= kFrontierWidth || y >= kFrontierHeight ||
                   state.tiles[size_t(y * kFrontierWidth + x)] != FrontierTile::Canal;
        }))
    {
        return true;
    }
    // Match DrawSurfaceFrontier v4 construction frames, convoy wreckage, high-voltage pillars & rubble persistently.
    {
        const float pad = driving ? .45f : .25f;
        auto hitBox = [&](float cx, float cy, float hx, float hy) {
            return std::fabs(p.x - cx) < hx + pad && std::fabs(p.y - cy) < hy + pad;
        };
        // Frontier_ConstructionFrame_v4_8x8 at {14.5, 14.5} & 12x10 (rotated 90deg -> 5x6 WU) at {29.5, 36.5}.
        if (hitBox(14.5f, 14.5f, 2.0f, 2.0f) || hitBox(29.5f, 36.5f, 2.5f, 3.0f))
        {
            return true;
        }
        // convoy_wreck_v4 at {27.6, 15.8}.
        if (tutorial::Game::Distance(p, {27.6f, 15.8f}) < 1.35f + pad)
        {
            return true;
        }
        // Exact rendered coordinates of the 4 tilted prop_high_voltage_pillar_v4 meshes in DrawSurfaceFrontier.
        constexpr tutorial::Vector2 kPillars[4] = {{26.2f, 8.2f}, {26.2f, 13.8f}, {30.5f, 15.2f}, {36.8f, 15.2f}};
        for (const auto &pp : kPillars)
        {
            if (tutorial::Game::Distance(p, pp) < .55f + pad)
            {
                return true;
            }
        }
        constexpr tutorial::Vector2 kRubble[6] = {{26.8f, 7.2f},  {27.1f, 11.4f}, {26.4f, 15.1f},
                                                  {29.2f, 16.2f}, {33.4f, 15.7f}, {37.8f, 16.0f}};
        for (const auto &rb : kRubble)
        {
            if (tutorial::Game::Distance(p, rb) < .75f + pad)
            {
                return true;
            }
        }
    }
    // A mounted bike resolves people through the swept contact pass, after static geometry.
    if (driving)
    {
        return false;
    }
    if ((!state.kainJoined || tutorial::Game::Get().HasCompanion(tutorial::CompanionId::Kain,
                                                                 tutorial::CompanionPlace::Frontier)) &&
        state.kain.combat.health > 0 && tutorial::Game::Distance(p, state.kain.position) < .36f)
    {
        return true;
    }
    if (tutorial::Game::Get().HasCompanion(tutorial::CompanionId::Ria, tutorial::CompanionPlace::Frontier) &&
        state.ria.combat.health > 0 && tutorial::Game::Distance(p, state.ria.position) < .36f)
    {
        return true;
    }
    for (const auto &person : state.survivors)
    {
        if (person.combat.health > 0 && tutorial::Game::Distance(p, person.position) < .36f)
        {
            return true;
        }
    }
    for (const auto &person : state.scrappers)
    {
        if (!(state.negotiated && person.arrived) && person.combat.health > 0 &&
            tutorial::Game::Distance(p, person.position) < .36f)
        {
            return true;
        }
    }
    return false;
}
void FrontierSurface::Observe(const std::function<void()> &operation)
{
    if (observing)
    {
        operation();
        return;
    }
    auto &g = tutorial::Game::Get();
    auto &w = g.GetState();
    if (!g.Surface() || !g.Surface()->Ready() || !level.IsActive())
    {
        return;
    }
    const auto &session = *g.Surface();
    auto source = session.Origin(), target = session.Stream().Snapshot()->planet->Region("frontier").frame;
    struct Restore
    {
        tutorial::GameState &w;
        bool &observing;
        tutorial::Vector2 player, camera, cursor;
        float yaw, height;
        ~Restore()
        {
            w.playerPosition = player;
            w.cameraPosition = camera;
            w.cursorPosition = cursor;
            w.facingYaw = yaw;
            w.surfaceCameraHeight = height;
            observing = false;
        }
    } restore{w,
              observing,
              w.playerPosition,
              w.cameraPosition,
              w.cursorPosition,
              w.facingYaw,
              w.surfaceCameraHeight};
    const float halfLogicalW = tutorial::WorldCamera::LogicalWidth() * .5f;
    const float isoY = tutorial::WorldCamera::IsoYScale();
    const float isoZ = tutorial::WorldCamera::IsoZScale();
    auto aimOrigin = tutorial::WorldCamera::ToViewport(
        {halfLogicalW +
             (w.playerPosition.x - w.playerPosition.y - w.cameraPosition.x + w.cameraPosition.y) * 36,
         tutorial::kCanvasHeight * .57f +
             (w.playerPosition.x + w.playerPosition.y - w.cameraPosition.x - w.cameraPosition.y) * isoY -
             models::WorldScale::aimHeightPixels + w.surfaceCameraHeight * isoZ -
             float(session.Local(session.Pose().origin).z / 2) * isoZ});
    auto aim = MineLevel::GetAimDirection(
        std::atan2(w.cursorPosition.y - aimOrigin.y, w.cursorPosition.x - aimOrigin.x));
    auto localAim = world::SurfaceGeometry::TransformDirection({aim.x, aim.y, 0}, source, target);
    auto facing = world::SurfaceGeometry::TransformDirection(
        {std::cos(w.facingYaw), std::sin(w.facingYaw), 0}, source, target);
    w.playerPosition = Local(restore.player);
    w.cameraPosition = Local(restore.camera);
    w.surfaceCameraHeight = 0;
    w.facingYaw = float(std::atan2(facing.y, facing.x));
    observing = true;
    auto p = w.playerPosition, c = w.cameraPosition;
    auto origin =
        tutorial::WorldCamera::ToViewport({halfLogicalW + (p.x - p.y - c.x + c.y) * 36,
                                           tutorial::kCanvasHeight * .57f + (p.x + p.y - c.x - c.y) * isoY -
                                               models::WorldScale::aimHeightPixels});
    w.cursorPosition = {origin.x + float(localAim.x - localAim.y) * 360,
                        origin.y + float(localAim.x + localAim.y) * isoY * 10.f};
    operation();
}
void FrontierSurface::Update(float dt)
{
    // Ground-only frontier combat must not apply its 2D contacts/damage to an airborne pilot.
    if (level.IsActive() && !tutorial::Game::Get().GetState().aircraft.mounted)
    {
        Observe([&] { level.Update(dt); });
    }
}
FrontierMap::FrontierMap(ChapterOneLevel &owner) : state(owner.GetState())
{
}
FrontierCombat::FrontierCombat(ChapterOneLevel &owner) : level(owner), state(owner.GetState())
{
}
FrontierParty::FrontierParty(ChapterOneLevel &owner) : level(owner), state(owner.GetState())
{
}
bool ChapterOneLevel::IsBlocked(tutorial::Vector2 p) const
{
    return map.IsBlocked(p);
}
bool ChapterOneLevel::HasLineOfSight(tutorial::Vector2 from, tutorial::Vector2 to) const
{
    return map.HasLineOfSight(from, to);
}
std::vector<tutorial::Vector2> ChapterOneLevel::FindRoute(tutorial::Vector2 from, tutorial::Vector2 to) const
{
    return map.FindRoute(from, to);
}
void ChapterOneLevel::Attack()
{
    if (tutorial::Game::Get().GetState().surfaceExploration && !surface.Observing())
    {
        surface.Observe([&] { combat.Attack(); });
        return;
    }
    combat.Attack();
}
void ChapterOneLevel::Melee()
{
    if (tutorial::Game::Get().GetState().surfaceExploration && !surface.Observing())
    {
        surface.Observe([&] { combat.Melee(); });
        return;
    }
    combat.Melee();
}
ChapterOneState &ChapterOneLevel::GetState()
{
    return state;
}
bool ChapterOneLevel::IsAvailable() const
{
    return state.unlocked || GameLevels::Mine().GetState().quest.GetStage() == MineQuestStage::Complete;
}
bool ChapterOneLevel::IsActive() const
{
    return state.active;
}
bool ChapterOneLevel::Unlock()
{
    if (!IsAvailable())
    {
        return false;
    }
    state.unlocked = true;
    return true;
}
void ChapterOneLevel::Reset()
{
    state = ChapterOneState{};
}
void FrontierMap::Generate()
{
    state.tiles.resize(kFrontierWidth * kFrontierHeight);
    for (int y = 0; y < kFrontierHeight; ++y)
    {
        for (int x = 0; x < kFrontierWidth; ++x)
        {
            auto tile = x < 24 ? FrontierTile::Grass : FrontierTile::Sand;
            if ((x >= 4 && x <= 6) || (y >= 19 && y <= 21) || (x >= 23 && x <= 25) ||
                (y >= 29 && y <= 31 && x >= 23))
            {
                tile = FrontierTile::Road;
            }
            // L-shaped collapsed fault gorge isolating the NE convoy pocket:
            // only the northern ridge pass (y=2..4) and eastern rock bridgehead (x=41..45) remain passable.
            if ((y >= 15 && y <= 16 && x >= 27 && x <= 40) || (x >= 26 && x <= 27 && y >= 5 && y <= 16))
            {
                tile = FrontierTile::Canal;
            }
            state.tiles[y * kFrontierWidth + x] = tile;
        }
    }
    state.structures = {
        {8, 7, 5, 2, 100, models::BuildingType::Workshop, {{.30f, .46f, .5f, 1}, {.7f, .74f, .5f, 1}}},
        {14, 7, 3, 4, 125, models::BuildingType::Habitat, {{.3f, .43f, .5f, 1}, {.65f, .5f, .32f, 1}}},
        // Positioned clear of the y=30.5 road corridor (y=27.8..33.2) and raider/quest anchors.
        {31, 24, 3, 2, 85, models::BuildingType::Workshop, {{.33f, .36f, .4f, 1}, {.68f, .39f, .2f, 1}}},
        {37, 34, 3, 4, 120, models::BuildingType::Terraced, {{.35f, .32f, .34f, 1}, {.5f, .42f, .29f, 1}}}};
    for (auto &b : state.structures)
    {
        // Fit imported proportions inside the authored foundations without blocking quest approaches.
        const auto &model = models::ModelLibrary::Get().buildings[size_t(b.type)];
        const auto &resource = models::ResourceAssets::Get(model.resourceId);
        const float scale = (std::min)(b.width / resource.physicalSize.x, b.depth / resource.physicalSize.y);
        b.width = resource.physicalSize.x * scale;
        b.depth = resource.physicalSize.y * scale;
        b.height = resource.physicalSize.z / resource.maximum.z * scale * 44.f;
        for (int y = int(b.y); y < int(b.y + b.depth); ++y)
        {
            for (int x = int(b.x); x < int(b.x + b.width); ++x)
            {
                state.tiles[y * kFrontierWidth + x] = FrontierTile::Foundation;
            }
        }
    }
    state.ria.position = {6.5f, 6.5f};
    state.kain.position = {30.5f, 10.5f};
    // 2 critically injured crew pinned behind Kain's burning barricade + 3 scattered survivors trapped across
    // 3 distinct disaster pockets in the fractured canyon.
    constexpr tutorial::Vector2 kSurvivorSpawns[5] = {
        {30.8f, 11.4f}, // Injured crew behind Kain's barricade
        {31.8f, 11.9f}, // Injured crew behind Kain's barricade
        {39.2f, 6.8f},  // Pocket 1: NE Wreckage Crater
        {43.2f, 13.4f}, // Pocket 2: Eastern Bridgehead Rockfall
        {38.2f, 19.0f}  // Pocket 3: SE Sunken Relay Trench
    };
    for (int i = 0; i < 5; ++i)
    {
        FrontierPerson survivor;
        survivor.position = kSurvivorSpawns[i];
        state.survivors.push_back(survivor);
    }
    for (tutorial::Vector2 p : {tutorial::Vector2{32.5f, 31.5f}, {34.5f, 29.5f}, {31.5f, 34.5f}})
    {
        FrontierPerson raider;
        raider.position = p;
        raider.combat.health = 60;
        state.scrappers.push_back(raider);
    }
    // Open-world Frontier set-piece threats (kept strictly separate from scrappers[3] & survivors[5]).
    state.frontierThreats.clear();
    state.raiderTransports.clear();
    state.frontierThreats.push_back({{11.4f, 12.6f}, {11.4f, 12.6f}, 36, 36, FrontierThreatKind::RogueDrone, 1.2f, 0.f, true});
    state.frontierThreats.push_back({{13.0f, 12.2f}, {13.0f, 12.2f}, 36, 36, FrontierThreatKind::RogueDrone, 1.8f, 3.1f, true});
    state.convoyAmbushTriggered = false;
    state.convoyWave2Spawned = false;
    state.convoyAmbushCleared = false;
    state.surveyScoutsSpawned = false;
    state.escortAmbushSpawned = false;
    state.escortAmbush2Spawned = false;
    state.distressFlareNoticed = false;
    state.generatorArcPhase = 0.f;
    state.hazardShockCooldown = 0.f;
    state.generated = true;
}
bool FrontierMap::IsWalkable(int x, int y) const
{
    if (x < 1 || y < 1 || x >= kFrontierWidth - 1 || y >= kFrontierHeight - 1 || state.tiles.empty())
    {
        return false;
    }
    auto tile = state.tiles[y * kFrontierWidth + x];
    if (tutorial::Game::Get().GetState().surfaceExploration &&
        state.surfaceObstacles.size() == state.tiles.size() &&
        state.surfaceObstacles[size_t(y * kFrontierWidth + x)])
    {
        return false;
    }
    return tile != FrontierTile::Canal && tile != FrontierTile::Foundation;
}
bool FrontierMap::IsBlocked(tutorial::Vector2 position) const
{
    return BodyHitsTile(position, [this](int x, int y) { return IsWalkable(x, y); });
}
bool FrontierMap::HasLineOfSight(tutorial::Vector2 from, tutorial::Vector2 to) const
{
    float distance = tutorial::Game::Distance(from, to);
    int steps = (std::max)(1, int(std::ceil(distance / .12f)));
    for (int i = 0; i <= steps; ++i)
    {
        float t = float(i) / steps;
        const int x = int(std::floor(from.x + (to.x - from.x) * t));
        const int y = int(std::floor(from.y + (to.y - from.y) * t));
        if (x < 0 || y < 0 || x >= kFrontierWidth || y >= kFrontierHeight)
        {
            return false;
        }
        // Open sunken fault gorge (Canal) does not block bullets or line of sight across the chasm;
        // only solid foundations and surface buildings/obstacles block shots.
        if (state.tiles[size_t(y * kFrontierWidth + x)] == FrontierTile::Foundation)
        {
            return false;
        }
        if (tutorial::Game::Get().GetState().surfaceExploration &&
            state.surfaceObstacles.size() == state.tiles.size() &&
            state.surfaceObstacles[size_t(y * kFrontierWidth + x)])
        {
            return false;
        }
    }
    return true;
}
std::vector<tutorial::Vector2> FrontierMap::FindRoute(tutorial::Vector2 from, tutorial::Vector2 to) const
{
    int sx = int(std::floor(from.x)), sy = int(std::floor(from.y)), tx = int(std::floor(to.x)),
        ty = int(std::floor(to.y));
    if (!IsWalkable(sx, sy) || !IsWalkable(tx, ty))
    {
        return {};
    }
    std::vector<int> previous(kFrontierWidth * kFrontierHeight, -1), queue;
    int start = sy * kFrontierWidth + sx, end = ty * kFrontierWidth + tx;
    previous[start] = start;
    queue.push_back(start);
    for (size_t i = 0; i < queue.size() && previous[end] < 0; ++i)
    {
        int cell = queue[i];
        for (auto direction : {tutorial::Vector2{1, 0}, {-1, 0}, {0, 1}, {0, -1}})
        {
            int x = cell % kFrontierWidth + int(direction.x), y = cell / kFrontierWidth + int(direction.y);
            if (!IsWalkable(x, y))
            {
                continue;
            }
            int next = y * kFrontierWidth + x;
            if (previous[next] >= 0)
            {
                continue;
            }
            previous[next] = cell;
            queue.push_back(next);
        }
    }
    if (previous[end] < 0)
    {
        return {};
    }
    std::vector<tutorial::Vector2> result;
    for (int cell = end; cell != start; cell = previous[cell])
    {
        result.push_back({cell % kFrontierWidth + .5f, cell / kFrontierWidth + .5f});
    }
    std::reverse(result.begin(), result.end());
    result.push_back(to);
    return result;
}
bool FrontierParty::Move(FrontierPerson &person, float amount, float dt)
{
    const auto previous = person.position;
    person.facing.walking = false;
    if (person.combat.health <= 0)
    {
        return false;
    }
    while (amount > 0 && person.waypoint < person.route.size())
    {
        auto to = person.route[person.waypoint];
        float distance = tutorial::Game::Distance(person.position, to);
        if (distance < .02f)
        {
            ++person.waypoint;
            continue;
        }
        float step = (std::min)(distance, amount);
        tutorial::Vector2 next = {person.position.x + (to.x - person.position.x) * step / distance,
                                  person.position.y + (to.y - person.position.y) * step / distance};
        if (level.IsBlocked(next) || !level.HasLineOfSight(person.position, next))
        {
            // Recompute around local obstacle or advance past pinched waypoint so escort never softlocks.
            const auto finalGoal = person.route.back();
            auto reroute = level.FindRoute(person.position, finalGoal);
            if (!reroute.empty())
            {
                person.route = std::move(reroute);
                person.waypoint = 0;
            }
            else if (person.waypoint + 1 < person.route.size())
            {
                ++person.waypoint;
            }
            break;
        }
        person.position = next;
        amount -= step;
        if (step >= distance)
        {
            ++person.waypoint;
        }
    }
    person.facing.Update(previous, person.position, dt);
    return person.waypoint >= person.route.size();
}
void ChapterOneLevel::Enter(bool debugEntry)
{
    if (tutorial::Game::Get().GetState().surfaceExploration)
    {
        tutorial::Game::Get().ShowNotice("빛나는 개척지 / 지도에 표시된 현장까지 직접 이동하세요.");
        return;
    }
    tutorial::WeaponWheel::Close();
    tutorial::Game::Get().GetState().mapVisible = false;
    if (debugEntry)
    {
        GameLevels::PrepareTestEntry(tutorial::TestStage::ChapterOne);
    }
    if (!Unlock())
    {
        tutorial::Game::Get().ShowNotice("리아 / 광산 중계 좌표를 확보하고 헤일로에 보고한 뒤 출발하자.");
        return;
    }
    if (!state.generated)
    {
        map.Generate();
    }
    GameLevels::Mine().GetState().active = false;
    state.active = true;
    state.invulnerability = 3;
    state.bullets.clear();
    state.tracers.clear();
    auto &world = tutorial::Game::Get().GetState();
    world.isBikeMounted = false;
    world.StopMotion();
    world.isInsideHome = world.isInObservatory = world.mouseFiring = world.mouseAiming = false;
    std::fill(std::begin(world.pressedKeys), std::end(world.pressedKeys), false);
    world.playerPosition = world.cameraPosition = kFrontierEntry;
    state.ria.position = {6.5f, 6.5f};
    state.ria.route.clear();
    state.ria.waypoint = 0;
    if (state.kainJoined)
    {
        state.kain.position = {6.5f, 7.5f};
        state.kain.route.clear();
        state.kain.waypoint = 0;
    }
    tutorial::Game::Get().ShowNotice(
        "1장 / 빛나는 개척지. 발전기·실종 운송대·폐설비를 원하는 순서로 조사하자. M 지도, J 기록. 북서쪽 "
        "통행 게이트에서 헤일로로 돌아갈 수 있다.");
}
void ChapterOneLevel::Leave()
{
    if (tutorial::Game::Get().GetState().surfaceExploration)
    {
        return;
    }
    tutorial::WeaponWheel::Close();
    tutorial::Game::Get().GetState().mapVisible = false;
    state.active = false;
    state.bullets.clear();
    state.tracers.clear();
    auto &world = tutorial::Game::Get().GetState();
    world.mouseFiring = world.mouseAiming = false;
    std::fill(std::begin(world.pressedKeys), std::end(world.pressedKeys), false);
    world.playerPosition = world.cameraPosition = tutorial::kLiaPosition;
    world.StopMotion();
    tutorial::Game::Get().ShowNotice(
        CompletedSites() == 3 && !state.recordsCompared
            ? "헤일로 / 세 현장의 기록이 모였습니다. 광장의 리아 또는 카인과 기록을 대조하세요. [E]"
            : "헤일로 / 조사 기록과 현장 상태는 유지됩니다.");
}
int ChapterOneLevel::CompletedSites() const
{
    return int(state.generatorRestored) + int(state.convoyRescued) + int(state.ledgerFound);
}
const char *ChapterOneLevel::Objective() const
{
    if (state.recordsCompared)
    {
        return "1장 완료 / 2장 외곽 수로 조사 가능";
    }
    if (state.comparisonStarted)
    {
        return "기록 대조 / N-0 외곽의 순차 점등을 관측 중";
    }
    if (CompletedSites() == 3)
    {
        return tutorial::Game::Get().GetState().surfaceExploration
                   ? "리아·카인 또는 헤일로 광장에서 세 현장 기록 대조 [E]"
                   : "헤일로의 리아·카인과 세 현장 기록 대조 [E]";
    }
    if (state.escortStarted && !state.convoyRescued)
    {
        return "운송대 5명이 측량 우회로를 따라 안전 지점으로 이동 중";
    }
    return "발전기 · 운송대 · 폐설비 / 원하는 순서로 조사";
}
bool ChapterOneLevel::RelayClear() const
{
    return state.negotiated || std::all_of(state.scrappers.begin(), state.scrappers.end(),
                                           [](const FrontierPerson &p) { return p.combat.health <= 0; });
}
bool ChapterOneLevel::IsOptionalConversation(ChapterAction action)
{
    return action == ChapterAction::RiaTalk || action == ChapterAction::KainTalk;
}
bool ChapterOneLevel::CompanionAvailable(tutorial::CompanionId companion) const
{
    const auto &person = companion == tutorial::CompanionId::Ria ? state.ria : state.kain;
    return person.combat.health > 0 &&
           tutorial::Game::Get().HasCompanion(companion, tutorial::CompanionPlace::Frontier);
}
std::vector<ChapterInteraction> ChapterOneLevel::Interactions() const
{
    auto appendConversations = [&](std::vector<ChapterInteraction> &points) {
        for (auto companion : {tutorial::CompanionId::Ria, tutorial::CompanionId::Kain})
        {
            if (tutorial::StoryDialogue::CanFollowUp(companion, state, CompanionAvailable(companion)))
            {
                const bool ria = companion == tutorial::CompanionId::Ria;
                points.push_back(
                    {ria ? ChapterAction::RiaTalk : ChapterAction::KainTalk,
                     ria ? state.ria.position : state.kain.position,
                     ria ? "선택 대화 / 리아 · 잠깐의 휴식 [E]" : "선택 대화 / 카인 · 대피 인원 확인 [E]"});
            }
        }
    };
    const bool planet = tutorial::Game::Get().GetState().surfaceExploration;
    if (planet && !tutorial::Game::Get().GetState().missions.Active(tutorial::MissionId::Frontier) &&
        tutorial::Game::Get().GetState().missions.Status(tutorial::MissionId::Frontier) !=
            tutorial::MissionStatus::Completed)
    {
        std::vector<ChapterInteraction> records = {
            {ChapterAction::Mission, kFrontierEntry, "현장 조사 / 제안·재개 [E]"}};
        if ((state.observedRecords & (1u << 0)) == 0)
        {
            records.push_back({ChapterAction::Generator, {10.5f, 10.5f}, "발전기 기록 / 사전 조사 [E]"});
        }
        if ((state.observedRecords & (1u << 1)) == 0)
        {
            records.push_back({ChapterAction::Receiver, {33.5f, 9.5f}, "수신기 기록 / 사전 조사 [E]"});
        }
        if ((state.observedRecords & (1u << 2)) == 0)
        {
            records.push_back({ChapterAction::TradeProof, {24.5f, 30.5f}, "거래 흔적 / 사전 조사 [E]"});
        }
        if (RelayClear())
        {
            if ((state.observedRecords & (1u << 3)) == 0)
            {
                records.push_back({ChapterAction::Ledger, {33.5f, 32.5f}, "장부 / 사전 기록 [E]"});
            }
            if ((state.observedRecords & (1u << 4)) == 0)
            {
                records.push_back({ChapterAction::DetailLedger, {35.5f, 33.5f}, "상세 장부 / 사전 기록 [E]"});
            }
        }
        appendConversations(records);
        return records;
    }
    std::vector<ChapterInteraction> result;
    if (!planet)
    {
        result.push_back({ChapterAction::Exit, kFrontierEntry, "헤일로 귀환 [E]"});
    }
    if (!state.generatorInspected)
    {
        result.push_back({ChapterAction::Generator, {10.5f, 10.5f}, "발전기 / 전력 유출 조사 [E]"});
    }
    else if (!state.generatorRestored)
    {
        result.push_back({ChapterAction::IsolateLine, {12.5f, 10.5f}, "폐쇄 선로 분리 [E]"});
    }
    if (state.generatorRestored && !state.portableLightRepaired)
    {
        result.push_back({ChapterAction::PortableLight, {9.5f, 13.5f}, "선택 / 휴대 조명 수리 [E]"});
    }
    if (!state.convoyBriefed && state.kain.combat.health > 0)
    {
        result.push_back({ChapterAction::Kain, {30.5f, 10.5f}, "카인 / 고립 방어선 합류 · 구조 작전 [E]"});
    }
    if (!state.receiverInspected)
    {
        result.push_back({ChapterAction::Receiver, {33.5f, 9.5f}, "끊어진 수신기 / 교신 확인 [E]"});
    }
    if (state.convoyBriefed && state.surveyMarkers < 3)
    {
        constexpr tutorial::Vector2 markers[] = {{38.5f, 6.5f}, {42.5f, 13.0f}, {37.5f, 19.5f}};
        constexpr const char *labels[] = {
            "고립 구역 1 / 북동 잔해 격벽 차단·대원 구출 [E]",
            "고립 구역 2 / 동쪽 교두보 잔해 해제·대원 구출 [E]",
            "고립 구역 3 / 남동 협곡 교란 차단·회랑 개방 [E]"};
        result.push_back({ChapterAction(int(ChapterAction::SurveyOne) + state.surveyMarkers),
                          markers[state.surveyMarkers], labels[state.surveyMarkers]});
    }
    if (state.surveyMarkers == 3 && !state.escortStarted)
    {
        result.push_back({ChapterAction::Escort, {32.5f, 12.5f}, "운송대 / 5명 전원 협곡 돌파 개시 [E]"});
    }
    if (state.convoyRescued && !state.vehicleRepaired)
    {
        result.push_back({ChapterAction::Vehicle, {34.5f, 10.5f}, "선택 / 운송 차량 수리 [E]"});
    }
    if (!state.tradeProofFound && !state.ledgerFound)
    {
        result.push_back({ChapterAction::TradeProof, {24.5f, 30.5f}, "적재함 / 거래 기록 확인 [E]"});
    }
    if (!RelayClear() && !state.ledgerFound)
    {
        result.push_back({ChapterAction::Scrappers,
                          {28.5f, 27.5f},
                          state.tradeProofFound ? "약탈자 / 거래 기록 제시 [E]" : "약탈자 / 대화 [E]"});
    }
    if (RelayClear() && !state.ledgerFound)
    {
        result.push_back({ChapterAction::Ledger, {33.5f, 32.5f}, "중계 단말 / 기본 장부 확보 [E]"});
    }
    if (RelayClear() && !state.detailLedgerFound)
    {
        result.push_back({ChapterAction::DetailLedger, {35.5f, 33.5f}, "선택 / 상세 구매 장부 [E]"});
    }
    if (state.convoyRescued)
    {
        result.push_back({ChapterAction::ConvoySupply, {21.4f, 23.0f}, "운송대 보급 / 회복 키트 교환 [E]"});
    }
    if (planet && CompletedSites() == 3 && !state.recordsCompared &&
        tutorial::Game::Get().CanCompleteMission(tutorial::MissionId::Frontier))
    {
        if (CompanionAvailable(tutorial::CompanionId::Ria))
        {
            result.push_back({ChapterAction::CompareRecords, state.ria.position, "리아 / 세 현장 기록 대조 [E]"});
        }
        if (CompanionAvailable(tutorial::CompanionId::Kain))
        {
            result.push_back({ChapterAction::CompareRecords, state.kain.position, "카인 / 세 현장 기록 대조 [E]"});
        }
        return result;
    }
    if (planet && state.recordsCompared && !story::StoryArc::Get().State().chapter2Reported)
    {
        if (CompanionAvailable(tutorial::CompanionId::Ria))
        {
            result.push_back({ChapterAction::CompareRecords, state.ria.position, "리아 / 2장 외곽 수로 조사 출발 [E]"});
        }
        if (CompanionAvailable(tutorial::CompanionId::Kain))
        {
            result.push_back({ChapterAction::CompareRecords, state.kain.position, "카인 / 2장 외곽 수로 조사 출발 [E]"});
        }
    }
    appendConversations(result);
    return result;
}
bool ChapterOneLevel::NearestInteraction(ChapterInteraction &result) const
{
    auto player = tutorial::Game::Get().GetState().playerPosition;
    if (tutorial::Game::Get().GetState().surfaceExploration && !surface.Observing())
    {
        if (!state.active)
        {
            return false;
        }
        player = surface.Local(player);
    }
    float best = 1.5f;
    bool found = false;
    for (const auto &point : Interactions())
    {
        float distance = tutorial::Game::Distance(player, point.position);
        if (distance < best)
        {
            best = distance;
            result = point;
            found = true;
        }
    }
    return found;
}
void ChapterOneLevel::Interact()
{
    if (tutorial::Game::Get().GetState().surfaceExploration && !surface.Observing())
    {
        surface.Observe([&] { Interact(); });
        return;
    }
    const auto &world = tutorial::Game::Get().GetState();
    if (tutorial::HospitalRecovery::Active() || tutorial::Dialogue::Active() || world.mapVisible ||
        world.isPaused || world.journalVisible || world.dialogueHistoryVisible)
    {
        return;
    }
    ChapterInteraction point{};
    if (!NearestInteraction(point))
    {
        return;
    }
    if (point.action == ChapterAction::CompareRecords)
    {
        InteractHub();
        return;
    }
    if (IsOptionalConversation(point.action))
    {
        if (tutorial::Dialogue::Danger())
        {
            tutorial::Game::Get().ShowNotice("동료 대화 / 안전을 확보한 뒤 다시 이야기하세요.");
            return;
        }
        const auto companion =
            point.action == ChapterAction::RiaTalk ? tutorial::CompanionId::Ria : tutorial::CompanionId::Kain;
        tutorial::Dialogue::Start(
            point.action == ChapterAction::RiaTalk ? "chapter1/followup/ria" : "chapter1/followup/kain",
            tutorial::StoryDialogue::FrontierFollowUp(companion, state, CompanionAvailable(companion)), {},
            true);
        return;
    }
    if (world.surfaceExploration && !world.missions.Active(tutorial::MissionId::Frontier) &&
        world.missions.Status(tutorial::MissionId::Frontier) != tutorial::MissionStatus::Completed)
    {
        if (point.action == ChapterAction::Mission)
        {
            tutorial::Game::Get().OfferMission(tutorial::MissionId::Frontier);
        }
        else
        {
            unsigned record = 0;
            const char *text = nullptr;
            switch (point.action)
            {
            case ChapterAction::Generator:
                record = 1;
                text = "발전기 사전 기록 / 폐쇄된 N-0 외곽 선로가 일정한 주기로 전력을 가져가고 있습니다. "
                       "조사 기록을 보관했습니다.";
                break;
            case ChapterAction::Receiver:
                record = 2;
                text = "수신기 사전 기록 / 현장 인원은 다섯 명인데 무전 응답은 여섯 명입니다. 추가 생존자의 "
                       "존재를 확인한 것은 아닙니다.";
                break;
            case ChapterAction::TradeProof:
                record = 4;
                text = "거래 사전 기록 / 익명의 구매자가 N-0/17 부품을 시세보다 비싸게 샀습니다. 구매자의 "
                       "신원은 알 수 없습니다.";
                break;
            case ChapterAction::Ledger:
                record = 8;
                text = "기본 장부 사전 기록 / 발주처는 지워져 있습니다. 좌표·전력 주기·교신 시각을 "
                       "보관했습니다.";
                break;
            case ChapterAction::DetailLedger:
                record = 16;
                text = "상세 장부 사전 기록 / 구매자를 추적할 단서를 보관했습니다. 발주처의 정체는 아직 "
                       "확인되지 않았습니다.";
                break;
            default:
                return;
            }
            state.observedRecords |= record;
            tutorial::Dialogue::Start("surface/frontier/evidence/" + std::to_string(record),
                                      {{"record", "조사 기록", "현장 기록", text, {}}});
        }
        return;
    }
    const bool carbineReward = point.action == ChapterAction::Ledger && !state.negotiated &&
        !state.scrappers.empty() && std::all_of(state.scrappers.begin(), state.scrappers.end(),
            [](const FrontierPerson &p) { return p.combat.health <= 0; }) &&
        GameLevels::Mine().GetState().loadout.GrantPrimary();
    auto evidence = [&](const std::string &event, const std::string &text) {
        std::vector<tutorial::DialogueLine> lines{{"record","조사 기록","현장 기록",text,{}}};
        if (carbineReward)
            lines.push_back({"carbine_reward", CompanionAvailable(tutorial::CompanionId::Kain) ? "카인" : "현장 보급 단말", "소탕 보상",
                CompanionAvailable(tutorial::CompanionId::Kain)
                    ? "더는 저들이 쓰게 둘 수 없소. 회수한 펄스 카빈이니 가져가시오. Q를 누른 채 위쪽 주 무장 칸에서 고를 수 있소."
                    : "무법자 소탕 기록 확인. 압수 물자에서 펄스 카빈 1정을 인계합니다. Q를 누른 채 위쪽 주 무장 칸에서 선택할 수 있습니다.", {}});
        tutorial::Dialogue::Start(event,std::move(lines));
    };
    if (carbineReward) tutorial::Game::Get().ShowNotice("무법자 소탕 보상 / 주 무장 펄스 카빈 획득 · Q 홀드 위쪽 선택");
    auto &game = tutorial::Game::Get();
    auto tell = [&](const std::string &message) {
        evidence("chapter1/action/" + std::to_string(int(point.action)) + "/" +
                                    std::to_string(state.generatorRestored) + "/" +
                                    std::to_string(state.convoyRescued) + "/" +
                                    std::to_string(state.negotiated),
                                message);
    };
    switch (point.action)
    {
    case ChapterAction::Mission:
        tutorial::Game::Get().OfferMission(tutorial::MissionId::Frontier);
        return;
    case ChapterAction::Exit:
        Leave();
        return;
    case ChapterAction::Generator:
        state.generatorInspected = true;
        tell(CompanionAvailable(tutorial::CompanionId::Ria)
                 ? "리아 · 무전 / 고장 난 게 아니야. 폐쇄된 N-0 외곽 선로가 일정한 박자로 전기를 빼먹고 있어. "
                   "오른쪽 차단기부터 내려서 끊어 버리자."
                 : "발전기 관찰 / 고장이 아니라 누전이다. 폐쇄된 N-0 외곽 선로가 일정한 주기로 전력을 빨아들이고 "
                   "있다. 오른쪽 차단기에서 선로를 분리할 수 있다.");
        break;
    case ChapterAction::IsolateLine:
        state.generatorRestored = true;
        for (auto &threat : state.frontierThreats)
        {
            if (threat.kind == FrontierThreatKind::RogueDrone)
            {
                threat.active = false;
                threat.health = 0;
            }
        }
        // Reveal Kain's SOS flare in the northeast canyon right after generator restoration,
        // while deferring Wave 1 assault transport spawn until the player approaches Site B so
        // Kain never solo-clears the siege off-screen!
        if (!state.convoyBriefed && !state.convoyRescued)
        {
            state.distressFlareNoticed = true;
            auto &game = tutorial::Game::Get();
            if (game.GetState().surfaceExploration && game.Surface() && game.Surface()->Ready())
            {
                game.FocusCamera(surface.Point({32.8f, 10.2f}), 4.2f);
            }
            else
            {
                game.FocusCameraLocal({32.8f, 10.2f}, 4.2f);
            }
        }
        tell(CompanionAvailable(tutorial::CompanionId::Ria)
                 ? "리아 · 무전 / 도시 쪽 전력은 돌아왔어! 오작동 드론도 멈췄고… 잠깐, 북동쪽 협곡 쪽을 봐! "
                   "교전 섬광과 구조 신호탄이 올라왔어. 카인 운송대가 약탈자들한테 포위당해 싸우고 있어! 당장 지원하러 가자!"
                 : "선로 분리 / 도시 전력은 안정됐고 오작동 드론도 정지했다. 그때 북동쪽 협곡에서 구조 신호탄과 총성이 "
                   "울려 퍼진다. 카인 운송대가 약탈자들과 교전 중이다. 즉시 북동쪽 방어선을 지원해야 한다.");
        break;
    case ChapterAction::PortableLight:
        state.portableLightRepaired = true;
        tell(CompanionAvailable(tutorial::CompanionId::Ria)
                 ? "리아 · 무전 / 됐다, 켜지네! 접점만 갈아 끼우면 멀쩡한 걸 버릴 뻔했어. 다음에 야영할 때 "
                   "꼭 챙겨 가자. [선택 의뢰 완료] 휴대 조명 수리 · 리아에게 다시 말 걸기 [E]"
                 : "휴대 조명 / 녹슨 접점을 갈아 끼우자 따뜻한 불빛이 들어온다. [선택 의뢰 완료] 휴대 조명 수리");
        break;
    case ChapterAction::Kain:
        state.convoyBriefed = true;
        tell(state.convoyAmbushTriggered
                 ? "카인 / 때맞춰 지원해 주셨군요. 북동쪽 단층 협곡이 무너져 서쪽·남쪽 직통로가 전부 고압 누전에 "
                   "끊겼습니다. 제 뒤에 부상자 둘이 있고, 흩어진 대원 셋이 협곡 동쪽 세 구역에 고립돼 있습니다. "
                   "끊긴 무전기에서 여섯 번째 목소리가 들려도 절대 따라가지 마십시오. 먼저 세 고립 구역의 장애를 "
                   "해제해 대원들을 빼낸 뒤 동쪽 교두보로 전원 돌파합시다."
                 : "카인 / 북동쪽 단층 협곡이 무너져 직통로가 전부 끊겼습니다. 제 뒤에 부상자 둘이 있고, 흩어진 "
                   "대원 셋이 협곡 동쪽 세 구역에 고립돼 있습니다. 끊긴 무전기에서 여섯 번째 목소리가 답해도 "
                   "절대 그쪽으로 들어가지 마십시오. 세 고립 구역의 대원부터 구출해 동쪽 교두보 돌파로를 엽시다.");
        break;
    case ChapterAction::Receiver:
        state.receiverInspected = true;
        tell("수신기 관찰 / 전선이 뜯겨 나갔는데도 똑같은 교신이 되감기듯 흘러나온다. 이상 발생 시각과 "
             "설비 번호 N-0/17을 단말에 옮겨 적었다.");
        break;
    case ChapterAction::SurveyOne:
    case ChapterAction::SurveyTwo:
    case ChapterAction::SurveyThree:
    {
        const int pocketIndex = state.surveyMarkers;
        ++state.surveyMarkers;
        if (pocketIndex >= 0 && pocketIndex < 3 && state.survivors.size() > size_t(2 + pocketIndex))
        {
            auto &rescued = state.survivors[size_t(2 + pocketIndex)];
            const tutorial::Vector2 rally =
                pocketIndex < 2 ? tutorial::Vector2{32.0f + float(pocketIndex) * 0.7f, 12.2f}
                                : tutorial::Vector2{37.0f, 19.5f};
            rescued.route = FindRoute(rescued.position, rally);
            rescued.waypoint = 0;
            rescued.arrived = false;
            rescued.departureDelay = 0.f;
        }
        if (state.surveyMarkers == 1)
        {
            tell("구출 완료 (1/3) / 북동 잔해 고압 격벽을 차단했습니다! 고립됐던 대원이 카인의 방어선으로 "
                 "복귀합니다. 동쪽 교두보(고립 구역 2)로 이동하세요.");
        }
        else if (state.surveyMarkers == 2)
        {
            tell("구출 완료 (2/3) / 동쪽 교두보 붕괴 잔해를 해제했습니다! 두 번째 대원이 합류하며 교두보 "
                 "진입로가 열렸습니다. 남동 협곡(고립 구역 3)의 마지막 대원을 구출하세요.");
        }
        else
        {
            tell("카인 · 무전 / 세 번째 대원까지 확보했고 남동 협곡 돌파 회랑이 완전히 열렸습니다! 방어선으로 "
                 "돌아와 전원 협곡 돌파를 개시하십시오.");
        }
        break;
    }
    case ChapterAction::Escort:
        for (size_t idx = 0; idx < state.survivors.size(); ++idx)
        {
            auto &person = state.survivors[idx];
            person.route.clear();
            person.arrived = false;
            auto from = person.position;
            std::vector<tutorial::Vector2> waypoints;
            if (from.y < 15.f)
            {
                // North canyon survivors break out across the cleared Eastern Rock Bridgehead.
                waypoints.push_back({42.5f, 13.0f});
                waypoints.push_back({42.5f, 18.5f});
                waypoints.push_back({37.5f, 19.5f});
            }
            else if (from.x > 38.f)
            {
                waypoints.push_back({37.5f, 19.5f});
            }
            waypoints.push_back({29.5f, 20.5f});
            waypoints.push_back({24.5f, 20.5f});
            for (const auto &to : waypoints)
            {
                auto leg = FindRoute(from, to);
                person.route.insert(person.route.end(), leg.begin(), leg.end());
                from = to;
            }
            const tutorial::Vector2 destination{23.5f + float(idx) * .55f, 20.5f + float(idx % 2) * .55f};
            auto lastLeg = FindRoute(from, destination);
            person.route.insert(person.route.end(), lastLeg.begin(), lastLeg.end());
            person.waypoint = 0;
            person.departureDelay = float(idx) * .65f;
        }
        state.escortStarted = true;
        if (state.hostile && !state.negotiated)
        {
            for (auto &scrapper : state.scrappers)
            {
                if (scrapper.combat.health > 0)
                {
                    scrapper.combat.threat.Remember(ai::Stimulus::Sound, 12.f);
                    scrapper.combat.lastThreat = {29.5f, 20.5f, 0.f};
                }
            }
        }
        tell("카인 / 전원 대열 유지! 동쪽 교두보를 넘어 안전 야영지까지 한 번에 돌파합니다! 매복에 대비해 "
             "측후방을 엄호해 주십시오.");
        break;
    case ChapterAction::Vehicle:
        state.vehicleRepaired = true;
        tell("운송 차량 수리 완료 / 구동계를 복구했습니다. [선택 의뢰 완료] 운송대가 차량을 "
             "회수할 수 있게 됐습니다.");
        break;
    case ChapterAction::TradeProof:
        state.tradeProofFound = true;
        tell("거래 기록 확보 / 이름을 숨긴 구매자가 N-0/17 부품을 시세보다 비싸게 샀습니다. 이 "
             "기록을 점거자들에게 보여 주고 거래 경위를 물을 수 있습니다.");
        break;
    case ChapterAction::Scrappers:
        if (!state.tradeProofFound)
        {
            tell("약탈자 / 우린 고철을 팔았을 뿐이야. 발주 내역은 입구 적재함에 있어. 확인하고 "
                 "와. 안쪽 경계선을 넘거나 먼저 쏘면 가만있지 않겠어.");
            break;
        }
        state.negotiated = true;
        state.hostile = false;
        state.bullets.clear();
        state.tracers.clear();
        for (auto &person : state.scrappers)
        {
            person.route = FindRoute(person.position, {44.5f, 39.5f});
            person.waypoint = 0;
        }
        tell("약탈자 / 주문자는 몰라. 부품을 빼고 나서 폐설비에 새 전원이 들어왔어. 장부는 단말에 "
             "있다. 우린 철수하지. 여기서 무슨 일이 일어나는지는 우리도 몰라.");
        break;
    case ChapterAction::Ledger:
        state.ledgerFound = true;
        tell("기본 장부 확보 / 발주처 이름은 지워졌습니다. 설비 N-0/17의 좌표·전력 사용 주기·교신 "
             "시각이 남아 있습니다. 다른 현장 기록도 모아 리아·카인과 함께 대조하세요.");
        break;
    case ChapterAction::ConvoySupply:
        if (tutorial::Dialogue::Danger())
        {
            game.ShowNotice("보급 교환 / 안전을 확보한 뒤 이용하세요.");
        }
        else
        {
            tutorial::Hud::OpenMenu(tutorial::UiScreen::Supply);
        }
        break;
    case ChapterAction::DetailLedger:
        state.detailLedgerFound = true;
        tell("상세 장부 확보 / 구매자 추적 단서를 보관합니다. 삭제된 발주처의 정체는 아직 "
             "확인되지 않았습니다.");
        break;
    case ChapterAction::RiaTalk:
    case ChapterAction::KainTalk:
        break; // Read-only conversations are handled before the mission participation branch.
    }
}

int ChapterOneLevel::ActiveThreatsNear(tutorial::Vector2 center, float radius) const
{
    int count = 0;
    for (const auto &t : state.frontierThreats)
    {
        if (t.active && t.health > 0 && tutorial::Game::Distance(t.position, center) <= radius)
        {
            ++count;
        }
    }
    for (const auto &tr : state.raiderTransports)
    {
        if (tr.active && !tr.dismounted && tutorial::Game::Distance(tr.stopPosition, center) <= radius)
        {
            count += int(tr.passengers.size());
        }
    }
    return count;
}

void ChapterOneLevel::InteractInteractive()
{
    auto &game = tutorial::Game::Get();
    const auto &world = game.GetState();
    if (tutorial::HospitalRecovery::Active() || tutorial::Dialogue::Active() || world.mapVisible ||
        world.isPaused || world.journalVisible || world.dialogueHistoryVisible ||
        tutorial::FieldMinigame::Active())
    {
        return;
    }
    if (world.surfaceExploration && !surface.Observing())
    {
        surface.Observe([&] { InteractInteractive(); });
        return;
    }
    ChapterInteraction point{};
    if (!NearestInteraction(point))
    {
        Interact();
        return;
    }
    // If Kain's perimeter ambush is active right beside the convoy, ask player to help clear raiders first.
    if (point.action == ChapterAction::Kain && state.convoyAmbushTriggered && !state.convoyAmbushCleared &&
        ActiveThreatsNear({31.f, 11.f}, 16.f) > 0)
    {
        game.ShowNotice("카인 / 지금 습격자들이 몰려오고 있습니다! 먼저 주변 위협부터 정리합시다!");
        return;
    }
    auto awardPerfect = [](int bonusCr) {
        auto &stats = GameLevels::Mine().GetState().player;
        stats.credits = (std::min)(PlayerStats::kMaximumCredits, stats.credits + bonusCr);
    };
    auto finishOnSurface = [this, awardPerfect](int bonusCr, const tutorial::FieldMinigameOutcome &out) {
        Interact();
        if (out.perfect && bonusCr > 0)
        {
            awardPerfect(bonusCr);
        }
    };
    switch (point.action)
    {
    case ChapterAction::IsolateLine:
        tutorial::FieldMinigame::Begin(
            tutorial::FieldMinigameKind::CircuitBalance, "N-0 누전 선로 차단 회로",
            "과부하 걸린 개척지 발전 배선 3개를 목표 구간에 맞춰 선로를 분리하세요.", 0x5101u,
            [finishOnSurface](const tutorial::FieldMinigameOutcome &out) { finishOnSurface(30, out); });
        return;
    case ChapterAction::PortableLight:
        tutorial::FieldMinigame::Begin(
            tutorial::FieldMinigameKind::CircuitBalance, "휴대 조명 접점 복구",
            "부식된 조명 배선 출력을 안정 구간에 맞춰 야영 불빛을 복구하세요.", 0x5102u,
            [finishOnSurface](const tutorial::FieldMinigameOutcome &out) { finishOnSurface(20, out); });
        return;
    case ChapterAction::Vehicle:
        tutorial::FieldMinigame::Begin(
            tutorial::FieldMinigameKind::CircuitBalance, "운송 차량 구동계 복구",
            "운송 차량 동력 배선 3개를 균형 맞춰 구동계를 재가동하세요.", 0x5103u,
            [finishOnSurface](const tutorial::FieldMinigameOutcome &out) { finishOnSurface(25, out); });
        return;
    case ChapterAction::Receiver:
        tutorial::FieldMinigame::Begin(
            tutorial::FieldMinigameKind::SignalTuner, "운송대 무전기 잔여 교신 동조",
            "끊긴 무전기에서 흘러나오는 N-0/17 교신 주파수에 파형을 일치시키세요.", 0x5201u,
            [finishOnSurface](const tutorial::FieldMinigameOutcome &out) { finishOnSurface(25, out); });
        return;
    case ChapterAction::SurveyOne:
        tutorial::FieldMinigame::Begin(
            tutorial::FieldMinigameKind::CircuitBalance, "북동 잔해 고압 격벽 차단",
            "폭주한 잔해 배선 3개를 안전 구간으로 낮춰 고립된 대원을 구출하세요.", 0x5210u,
            [finishOnSurface](const tutorial::FieldMinigameOutcome &out) { finishOnSurface(25, out); });
        return;
    case ChapterAction::SurveyTwo:
        tutorial::FieldMinigame::Begin(
            tutorial::FieldMinigameKind::ExtractionTiming, "동쪽 교두보 붕괴 잔해 해제",
            "무너진 수송 격벽 잠금 핀을 정밀 타이밍에 맞춰 해제하고 대원을 구출하세요.", 0x5211u,
            [finishOnSurface](const tutorial::FieldMinigameOutcome &out) { finishOnSurface(25, out); }, {}, 2);
        return;
    case ChapterAction::SurveyThree:
        tutorial::FieldMinigame::Begin(
            tutorial::FieldMinigameKind::SignalTuner, "남동 협곡 교란 중계기 차단",
            "협곡 퇴로를 막는 교란 파형에 동조해 안전 돌파 회랑을 개방하세요.", 0x5212u,
            [finishOnSurface](const tutorial::FieldMinigameOutcome &out) { finishOnSurface(25, out); });
        return;
    case ChapterAction::TradeProof:
        tutorial::FieldMinigame::Begin(
            tutorial::FieldMinigameKind::ExtractionTiming, "적재함 잠금장치 해제",
            "약탈자 적재함 잠금 핀을 정밀 타이밍에 맞춰 거래 기록을 추출하세요.", 0x5301u,
            [finishOnSurface](const tutorial::FieldMinigameOutcome &out) { finishOnSurface(20, out); }, {}, 2);
        return;
    case ChapterAction::Ledger:
    case ChapterAction::DetailLedger:
        tutorial::FieldMinigame::Begin(
            tutorial::FieldMinigameKind::GlyphCipher, "폐설비 발주 단말 암호 해독",
            "삭제된 발주 기록의 암호 고리 3개를 정렬해 설비 장부를 복원하세요.",
            point.action == ChapterAction::Ledger ? 0x5401u : 0x5402u,
            [finishOnSurface](const tutorial::FieldMinigameOutcome &out) { finishOnSurface(30, out); });
        return;
    default:
        Interact();
        return;
    }
}
void ChapterOneLevel::InteractHub()
{
    using tutorial::Dialogue;
    auto &world = tutorial::Game::Get().GetState();
    if (world.surfaceExploration && !world.missions.Active(tutorial::MissionId::Frontier) &&
        world.missions.Status(tutorial::MissionId::Frontier) != tutorial::MissionStatus::Completed)
    {
        tutorial::Game::Get().OfferMission(tutorial::MissionId::Frontier);
        return;
    }
    if (!Unlock() || Dialogue::Active() || tutorial::HospitalRecovery::Active())
    {
        return;
    }
    if (world.surfaceExploration ? tutorial::Game::Get().CanCompleteMission(tutorial::MissionId::Frontier)
                                 : CompletedSites() == 3 && !state.recordsCompared)
    {
        auto available = [&](tutorial::CompanionId companion) {
            if (!world.surfaceExploration)
            {
                return companion == tutorial::CompanionId::Ria
                           ? state.ria.combat.health > 0 &&
                                 !tutorial::CivicCombat::LandmarkDown(tutorial::kLiaPosition)
                           : state.kainJoined && state.kain.combat.health > 0 &&
                                 !tutorial::CivicCombat::LandmarkDown(tutorial::kCityKainPosition);
            }
            const auto *party = tutorial::Game::Get().SurfaceParty();
            return party && party->Joined(companion) &&
                   party->State().members.at(size_t(companion)).place != tutorial::CompanionPlace::Mine &&
                   party->State().members.at(size_t(companion)).combat.health > 0;
        };
        bool started = Dialogue::Start(
            "MQ01D/comparison",
            tutorial::StoryDialogue::FrontierComparison(available(tutorial::CompanionId::Ria),
                                                        available(tutorial::CompanionId::Kain)),
            [this](const std::string &) {
                auto &world = tutorial::Game::Get().GetState();
                if (world.surfaceExploration)
                {
                    if (!tutorial::Game::Get().CompleteMission(tutorial::MissionId::Frontier))
                    {
                        return;
                    }
                }
                else
                {
                    state.recordsCompared = state.waterwayUnlocked = true;
                }
                tutorial::Game::Get().ShowNotice(
                    "1장 완료 / 외곽 수로 경로 확보 및 공용 비행체 해금! 리아·카인 또는 N-0 외곽에서 2장을 시작할 수 있습니다.");
            },
            true); // A rejected completion can be retried; the story contract rejects duplicate commits.
        if (started && !state.comparisonStarted)
        {
            state.comparisonStarted = true;
            state.comparisonSeconds = 0;
        }
        return;
    }
    if (state.recordsCompared)
    {
        const auto &arc = story::StoryArc::Get().State();
        if (arc.returnBeaconPlaced || arc.veilHypothesisFound || arc.chapter2Reported || arc.chapter3Committed ||
            arc.sectorLossTriggered || arc.chapter4Complete || arc.nereusSignalReceived)
        {
            story::StoryArc::Get().InteractHaloReceiver();
            return;
        }
        Dialogue::Start(
            "chapter1/return", tutorial::StoryDialogue::FrontierReturn(state),
            [this](const std::string &choice) {
                if (choice == "waterway" && state.recordsCompared && state.waterwayUnlocked)
                {
                    story::StoryArc::Get().EnterZone(story::OperationZone::Waterway, false);
                    return;
                }
                if (choice != "revisit" || !state.recordsCompared)
                {
                    return;
                }
                auto &g = tutorial::Game::Get();
                if (g.GetState().surfaceExploration)
                {
                    if (!g.IsStoryWorld() || !g.Surface() || !g.Surface()->Ready())
                    {
                        return;
                    }
                    g.GetState().planetDestination = surface.Point(kFrontierEntry);
                    g.ShowNotice(
                        "빛나는 개척지 / 재방문 위치를 지도에 표시했습니다. 현장 기록은 유지됩니다.");
                }
                else
                {
                    Enter();
                }
            },
            true);
        return;
    }
    if (tutorial::Game::Get().GetState().surfaceExploration)
    {
        tutorial::Game::Get().ShowNotice("빛나는 개척지 / 지도에 현장 위치를 표시했습니다. 직접 이동해 "
                                         "발전기·운송대·폐설비를 조사할 수 있습니다.");
        tutorial::Game::Get().GetState().planetDestination = surface.Point(kFrontierEntry);
        return;
    }
    Dialogue::Start(
        "chapter1/departure",
        {{"confirm",
          "리아",
          "현장",
          "현장으로 출발할까? 헤일로 수신망으로 다시 돌아올 수 있어.",
          {{"depart", "현장으로 출발한다"}, {"prepare", "아직 준비한다"}}}},
        [this](const std::string &choice) {
            if (choice == "depart")
            {
                Enter();
            }
        },
        true);
}
float ChapterOneLevel::GetAimAngle() const
{
    const auto &world = tutorial::Game::Get().GetState();
    auto p = world.playerPosition, c = world.cameraPosition;
    auto origin = tutorial::WorldCamera::ToViewport(
        {tutorial::WorldCamera::LogicalWidth() * .5f + (p.x - p.y - c.x + c.y) * 36,
         tutorial::kCanvasHeight * .57f + (p.x + p.y - c.x - c.y) * tutorial::WorldCamera::IsoYScale() -
             models::WorldScale::aimHeightPixels});
    return std::atan2(world.cursorPosition.y - origin.y, world.cursorPosition.x - origin.x);
}
void FrontierCombat::Attack()
{
    auto &g = tutorial::Game::Get();
    auto &mine = GameLevels::Mine().GetState();
    if (!mine.loadout.IsFirearmEquipped())
    {
        Melee();
        return;
    }
    if (!combat::PlayerCombat::Allow(combat::CombatAction::Fire, combat::CombatArea::Frontier))
    {
        return;
    }
    combat::Shot shot;
    const float aimAngle = GameLevels::FireAngle();
    if (!g.ActiveFirearm().TryFire(aimAngle, shot))
    {
        return;
    }
    const bool focused = g.GetState().playerMotion.mobility.ConsumeFocus();
    if (focused)
    {
        shot.angle = aimAngle + (shot.angle - aimAngle) * .45f;
    }
    const int finalDamage = int((shot.damage + (mine.player.level - 1) * 4) * (focused ? 1.3f : 1.f));
    ChapterProjectile projectile{
        {g.GetState().playerPosition, MineLevel::GetAimDirection(shot.angle), shot.speed, shot.range,
         finalDamage, true},
        ChapterTeam::Player};
    g.GetState().playerAnimation.Fire();
    g.GetState().AddCameraImpulse({-projectile.shot.direction.x * .038f, -projectile.shot.direction.y * .038f}, .12f);
    auto muzzle = models::ModelRig::Muzzle(g.PlayerPose(1));
    Advance(projectile, std::hypot(muzzle.x, muzzle.y) * models::WorldScale::characterScale);
    if (projectile.shot.remaining > 0)
    {
        state.bullets.push_back(projectile);
    }
    state.muzzleFlash = .055f;
}
void FrontierCombat::Melee()
{
    auto &world = tutorial::Game::Get().GetState();
    if (!combat::PlayerCombat::Allow(combat::CombatAction::Melee, combat::CombatArea::Frontier))
    {
        return;
    }
    state.meleeSeconds = .65f;
    const bool focused = world.playerMotion.mobility.ConsumeFocus();
    const int meleeDamage =
        int((30 + (GameLevels::Mine().GetState().player.level - 1) * 4) * (focused ? 1.3f : 1.f));
    auto aim = MineLevel::GetAimDirection(GameLevels::FireAngle());
    tutorial::Vector2 impulse{aim.x * (focused ? 5.2f : 4.f), aim.y * (focused ? 5.2f : 4.f)};
    if (world.surfaceExploration)
    {
        for (int i = 1; i <= 14; ++i)
        {
            tutorial::Vector2 p{world.playerPosition.x + aim.x * i * .1f,
                                world.playerPosition.y + aim.y * i * .1f};
            if (!level.HasLineOfSight(world.playerPosition, p))
            {
                break;
            }
            if (tutorial::PlanetSecurity::Hit({p.x, p.y, models::WorldScale::aimHeightPixels / 44},
                                              meleeDamage, true, false, impulse))
            {
                return;
            }
        }
    }
    // Check melee hits against open-world Frontier threats (drones, convoy raiders, escort ambushers).
    for (auto &threat : state.frontierThreats)
    {
        if (!threat.active || threat.health <= 0)
        {
            continue;
        }
        const float dx = threat.position.x - world.playerPosition.x;
        const float dy = threat.position.y - world.playerPosition.y;
        const float distance = std::hypot(dx, dy);
        if (distance < 1.15f && (distance < .38f || dx * aim.x + dy * aim.y > distance * .45f))
        {
            threat.health = (std::max)(0, threat.health - meleeDamage);
            threat.damagedAt = tutorial::Game::Get().GetState().animationTimeSeconds;
            if (threat.health == 0)
            {
                threat.active = false;
                auto &stats = GameLevels::Mine().GetState().player;
                stats.credits = (std::min)(PlayerStats::kMaximumCredits, stats.credits + 14);
                GameLevels::Mine().AddExperience(15);
            }
            return;
        }
    }
    if (state.negotiated)
    {
        return;
    }
    FrontierPerson *closest = nullptr;
    float best = 1.05f;
    for (auto &person : state.scrappers)
    {
        float dx = person.position.x - world.playerPosition.x,
              dy = person.position.y - world.playerPosition.y;
        float distance = std::hypot(dx, dy);
        if (person.combat.health > 0 && distance < best &&
            (distance < .35f || dx * aim.x + dy * aim.y > distance * .5f) &&
            level.HasLineOfSight(world.playerPosition, person.position))
        {
            closest = &person;
            best = distance;
        }
    }
    if (closest)
    {
        state.hostile = true;
        closest->combat.health = (std::max)(0, closest->combat.health - meleeDamage);
        if (closest->combat.health == 0)
        {
            closest->impact.StartRagdoll(impulse, closest->facing.yaw);
            GameLevels::Mine().AddExperience(kExperiencePerKill);
        }
    }
}
void FrontierCombat::Fire(FrontierPerson &person, tutorial::Vector2 target, ChapterTeam team)
{
    auto &combat = person.combat;
    combat.engaged = true;
    combat.aimYaw = std::atan2(target.y - person.position.y, target.x - person.position.x);
    combat.threat.Observe(true, ai::PerceptionSettings::kCombatMemorySeconds);
    combat.lastThreat = {target.x, target.y, 0};
    profiling::Count(profiling::Counter::NpcVisualDetections);
    if (FriendlyFireBlocked(person, target, team))
    {
        combat.teamwork.task = ai::TeamTask::HoldFire;
        profiling::Count(profiling::Counter::NpcFriendlyFireHolds);
        return;
    }
    if (combat.pistol.GetRounds() == 0)
    {
        combat.pistol.Reload();
    }
    if (combat.cooldown > 0 || state.bullets.size() >= 128)
    {
        return;
    }
    float x = target.x - person.position.x, y = target.y - person.position.y;
    const float isoScale = tutorial::WorldCamera::IsoYScale() / 36.f;
    combat::Shot shot;
    if (!combat.pistol.TryFire(std::atan2((x + y) * isoScale, x - y), shot))
    {
        return;
    }
    ChapterProjectile projectile{{person.position, MineLevel::GetAimDirection(shot.angle), shot.speed, 9,
                                  team == ChapterTeam::Companion ? 10 : 8, false},
                                 team};
    Advance(projectile, .38f);
    if (projectile.shot.remaining > 0)
    {
        state.bullets.push_back(projectile);
    }
    combat.cooldown = team == ChapterTeam::Companion ? .6f : .8f;
    combat.muzzleFlash = .055f;
    if (team == ChapterTeam::Companion)
    {
        profiling::Count(profiling::Counter::NpcShots);
    }
}
void FrontierCombat::Advance(ChapterProjectile &projectile, float distance)
{
    auto &shot = projectile.shot;
    int steps = (std::max)(1, int(std::ceil(distance / .08f)));
    float step = distance / steps;
    auto damagePerson = [&](FrontierPerson &person) {
        if (person.combat.health <= 0 || person.combat.hitGrace > 0 ||
            tutorial::Game::Distance(shot.position, person.position) > .35f)
        {
            return false;
        }
        person.combat.health = (std::max)(0, person.combat.health - shot.damage);
        person.combat.hitGrace = .25f;
        if (!person.combat.health)
        {
            person.combat.downedSeconds = 12;
            person.combat.engaged = false;
        }
        return true;
    };
    for (int i = 0; i < steps && shot.remaining > 0; ++i)
    {
        shot.position.x += shot.direction.x * step;
        shot.position.y += shot.direction.y * step;
        shot.remaining = (std::max)(0.f, shot.remaining - step);
        if (!level.HasLineOfSight(shot.position, shot.position))
        {
            shot.remaining = 0;
            break;
        }
        if (tutorial::Game::Get().GetState().surfaceExploration && shot.playerOwned &&
            tutorial::PlanetSecurity::Hit(
                {shot.position.x, shot.position.y, models::WorldScale::aimHeightPixels / 44}, shot.damage,
                true))
        {
            shot.remaining = 0;
            break;
        }
        if (projectile.team == ChapterTeam::Scrapper)
        {
            auto &world = tutorial::Game::Get().GetState();
            if (state.invulnerability <= 0 && !world.playerMotion.mobility.Invulnerable() &&
                tutorial::Game::Distance(shot.position, world.playerPosition) < .35f)
            {
                auto &stats = GameLevels::Mine().GetState().player;
                stats.health -= (std::max)(1, shot.damage - stats.defense);
                world.InterruptDodge();
                state.invulnerability = .45f;
                shot.remaining = 0;
            }
            else if (((tutorial::Game::Get().HasCompanion(tutorial::CompanionId::Ria,
                                                          tutorial::CompanionPlace::Frontier)) &&
                      damagePerson(state.ria)) ||
                     (tutorial::Game::Get().HasCompanion(tutorial::CompanionId::Kain,
                                                         tutorial::CompanionPlace::Frontier) &&
                      damagePerson(state.kain)))
            {
                shot.remaining = 0;
            }
        }
        else
        {
            bool hitThreat = false;
            for (auto &threat : state.frontierThreats)
            {
                if (threat.active && threat.health > 0 &&
                    tutorial::Game::Distance(shot.position, threat.position) < .46f)
                {
                    threat.health = (std::max)(0, threat.health - shot.damage);
                    threat.damagedAt = tutorial::Game::Get().GetState().animationTimeSeconds;
                    if (threat.health == 0)
                    {
                        threat.active = false;
                        if (projectile.team == ChapterTeam::Player)
                        {
                            auto &stats = GameLevels::Mine().GetState().player;
                            stats.credits = (std::min)(PlayerStats::kMaximumCredits, stats.credits + 14);
                            GameLevels::Mine().AddExperience(15);
                        }
                    }
                    shot.remaining = 0;
                    hitThreat = true;
                    break;
                }
            }
            if (!hitThreat && !state.negotiated)
            {
                for (auto &person : state.scrappers)
                {
                    if (person.combat.health > 0 &&
                        tutorial::Game::Distance(shot.position, person.position) < .4f)
                    {
                        state.hostile = true;
                        person.combat.health = (std::max)(0, person.combat.health - shot.damage);
                        if (person.combat.health == 0)
                        {
                            person.impact.StartRagdoll({shot.direction.x * 2.6f, shot.direction.y * 2.6f},
                                                       person.facing.yaw);
                            if (projectile.team == ChapterTeam::Player)
                            {
                                GameLevels::Mine().AddExperience(kExperiencePerKill);
                            }
                        }
                        shot.remaining = 0;
                        break;
                    }
                }
            }
        }
    }
}
void FrontierCombat::Update(float deltaSeconds)
{
    profiling::Scope cooperationTimer(profiling::Timer::NpcCooperation);
    auto &world = tutorial::Game::Get().GetState();
    auto &mine = GameLevels::Mine().GetState();
    mine.pistol.Update(deltaSeconds);
    mine.carbine.Update(deltaSeconds);
    state.meleeSeconds = (std::max)(0.f, state.meleeSeconds - deltaSeconds);
    state.invulnerability = (std::max)(0.f, state.invulnerability - deltaSeconds);
    state.muzzleFlash = (std::max)(0.f, state.muzzleFlash - deltaSeconds);
    for (auto &tracer : state.tracers)
    {
        tracer.remaining -= deltaSeconds;
    }
    state.tracers.erase(std::remove_if(state.tracers.begin(), state.tracers.end(),
                                       [](const Tracer &t) { return t.remaining <= 0; }),
                        state.tracers.end());
    if (world.mouseFiring)
    {
        Attack();
    }
    state.generatorArcPhase += deltaSeconds * 3.2f;
    // Advance ragdoll physics for any fallen Frontier scrappers/survivors so they arc & settle naturally.
    auto stepFrontierRagdoll = [&](FrontierPerson &p) {
        if (p.combat.health <= 0 && p.impact.ragdoll && p.impact.seconds > 0.f)
        {
            const float hSpd = std::hypot(p.impact.velocity.x, p.impact.velocity.y);
            if (hSpd > .02f)
            {
                const tutorial::Vector2 next{p.position.x + p.impact.velocity.x * deltaSeconds,
                                             p.position.y + p.impact.velocity.y * deltaSeconds};
                if (!level.IsBlocked(next))
                {
                    p.position = next;
                }
                else
                {
                    p.impact.velocity.x *= -.42f;
                    p.impact.velocity.y *= -.42f;
                }
            }
            p.impact.StepRagdollVertical(deltaSeconds);
        }
    };
    for (auto &p : state.scrappers)
        stepFrontierRagdoll(p);
    for (auto &p : state.survivors)
        stepFrontierRagdoll(p);
    stepFrontierRagdoll(state.kain);
    stepFrontierRagdoll(state.ria);
    // Peaceful pre-mission open-world exploration: do not trigger combat ambushes or hostile scrappers
    // until Chapter 1 (Frontier) has been formally accepted (or completed).
    if (world.surfaceExploration && !world.missions.Active(tutorial::MissionId::Frontier) &&
        world.missions.Status(tutorial::MissionId::Frontier) != tutorial::MissionStatus::Completed)
    {
        return;
    }
    // Repaired portable camp light radiates a gentle recovery aura around the generator workbench & camp table.
    static float healAccum = 0.f;
    if (!state.portableLightRepaired || deltaSeconds <= 0.f)
    {
        healAccum = 0.f;
    }
    else if (mine.player.health > 0 && mine.player.health < mine.player.maxHealth &&
             (tutorial::Game::Distance(world.playerPosition, {9.5f, 13.5f}) < 3.2f ||
              tutorial::Game::Distance(world.playerPosition, {21.4f, 23.0f}) < 3.2f))
    {
        healAccum += deltaSeconds * 4.f;
        if (healAccum >= 1.f)
        {
            const int gain = int(healAccum);
            healAccum -= float(gain);
            mine.player.health = (std::min)(mine.player.maxHealth, mine.player.health + gain);
        }
    }
    // Retire dismounted raider transport hulks once the convoy rescue is complete.
    if (state.convoyRescued)
    {
        for (auto &tr : state.raiderTransports)
        {
            if (tr.dismounted)
            {
                tr.active = false;
            }
        }
    }
    // Kain's first encounter: SOS distress flare -> perilous 2-wave canyon siege alongside Kain.
    const float distToKain = tutorial::Game::Distance(world.playerPosition, state.kain.position);
    if (!state.convoyBriefed && !state.distressFlareNoticed && distToKain < 22.f)
    {
        state.distressFlareNoticed = true;
        tutorial::Game::Get().ShowNotice(
            "긴급 구조 신호 / 북동쪽 단층 협곡에 운송대가 고립됐습니다! 북쪽 능선이나 동쪽 교두보로 진입해 지원하세요!");
    }
    auto dispatchRaiderTransport = [&](tutorial::Vector2 approachDir, tutorial::Vector2 stopPos,
                                       models::VehicleType vType, std::vector<FrontierThreat> squad) {
        const float len = (std::max)(0.01f, std::hypot(approachDir.x, approachDir.y));
        const tutorial::Vector2 unit{approachDir.x / len, approachDir.y / len};
        // Start comfortably off-screen (>= 24 tiles from player) and race in at high speed.
        float launchDist = 24.f;
        tutorial::Vector2 startPos{stopPos.x + unit.x * launchDist, stopPos.y + unit.y * launchDist};
        if (tutorial::Game::Distance(startPos, world.playerPosition) < 22.f)
        {
            launchDist += 10.f;
            startPos = {stopPos.x + unit.x * launchDist, stopPos.y + unit.y * launchDist};
        }
        RaiderTransport tr;
        tr.position = startPos;
        tr.stopPosition = stopPos;
        tr.yaw = std::atan2(stopPos.y - startPos.y, stopPos.x - startPos.x);
        tr.speed = 17.5f;
        tr.throttle = 1.f;
        tr.vehicleType = vType;
        tr.active = true;
        tr.dismounted = false;
        tr.passengers = std::move(squad);
        state.raiderTransports.push_back(std::move(tr));
    };
    if (!state.convoyBriefed && !state.convoyAmbushTriggered && distToKain < 14.f)
    {
        state.convoyAmbushTriggered = true;
        dispatchRaiderTransport(
            {1.f, -0.45f}, {35.2f, 8.2f}, models::VehicleType::Hauler,
            {{{34.2f, 7.6f}, {30.5f, 10.5f}, 48, 48, FrontierThreatKind::ConvoyRaider, 0.8f, 0.f, true},
             {{35.0f, 11.4f}, {30.5f, 10.5f}, 48, 48, FrontierThreatKind::ConvoyRaider, 1.1f, 1.5f, true}});
        tutorial::Game::Get().ShowNotice(
            "카인 · 무전 / 북동쪽에서 약탈자 돌격 차량이 고속 접근 중입니다! 하차하기 전에 사격 준비하십시오!");
    }
    if (state.convoyAmbushTriggered && !state.convoyWave2Spawned && !state.convoyBriefed &&
        level.ActiveThreatsNear({31.f, 11.f}, 14.f) <= 1)
    {
        state.convoyWave2Spawned = true;
        dispatchRaiderTransport(
            {1.f, 0.15f}, {36.8f, 11.2f}, models::VehicleType::Patrol,
            {{{36.2f, 9.6f}, {30.5f, 10.5f}, 64, 64, FrontierThreatKind::ConvoyRaider, 0.9f, 0.4f, true},
             {{33.2f, 12.8f}, {30.5f, 10.5f}, 64, 64, FrontierThreatKind::ConvoyRaider, 1.2f, 2.2f, true}});
        tutorial::Game::Get().ShowNotice(
            "카인 · 무전 / 경계하십시오! 동쪽 협곡 밖에서 중무장 습격 차량이 추가 돌입합니다!");
    }
    if (state.convoyAmbushTriggered && state.convoyWave2Spawned && !state.convoyAmbushCleared &&
        level.ActiveThreatsNear({31.f, 11.f}, 15.f) == 0)
    {
        state.convoyAmbushCleared = true;
        if (!state.convoyBriefed)
        {
            tutorial::Game::Get().ShowNotice(
                "운송대 방어선 안정 / 협곡 습격조를 격퇴했습니다. 방어선 앞의 카인과 구출 작전을 논의하세요 [E]");
        }
    }
    // Advance incoming raider assault vehicles along waypoints: race in along roads, brake hard, and dismount squad.
    for (auto &tr : state.raiderTransports)
    {
        if (!tr.active || tr.dismounted)
        {
            continue;
        }
        if (tr.waypoints.empty())
        {
            tr.waypoints.push_back(tr.stopPosition);
            tr.waypointIndex = 0;
        }
        const tutorial::Vector2 goal = tr.waypoints[(std::min)(tr.waypointIndex, tr.waypoints.size() - 1)];
        const bool finalLeg = tr.waypointIndex + 1 >= tr.waypoints.size();
        const float rem = tutorial::Game::Distance(tr.position, goal);
        if (!finalLeg && rem <= 1.25f)
        {
            ++tr.waypointIndex;
            continue;
        }
        if (finalLeg && rem <= 0.35f)
        {
            tr.position = tr.stopPosition;
            tr.speed = 0.f;
            tr.throttle = 0.f;
            tr.dismounted = true;
            const float perpX = -std::sin(tr.yaw), perpY = std::cos(tr.yaw);
            for (size_t idx = 0; idx < tr.passengers.size(); ++idx)
            {
                auto raider = tr.passengers[idx];
                const float side = (idx % 2 == 0) ? 1.f : -1.f;
                const tutorial::Vector2 dismountPos{tr.stopPosition.x + perpX * (1.4f * side),
                                                    tr.stopPosition.y + perpY * (1.4f * side)};
                // Keep distinct pocket-guard authored positions when far from stopPosition (e.g., Pocket 2 {41.5, 11.8}).
                const bool keepAuthoredPost =
                    tutorial::Game::Distance(raider.anchor, tr.stopPosition) > 4.5f && !level.IsBlocked(raider.anchor);
                raider.position = keepAuthoredPost
                                      ? raider.anchor
                                      : (level.IsBlocked(dismountPos) ? tr.stopPosition : dismountPos);
                raider.yaw = std::atan2(world.playerPosition.y - raider.position.y,
                                        world.playerPosition.x - raider.position.x);
                raider.walking = true;
                state.frontierThreats.push_back(raider);
            }
            tr.passengers.clear();
            continue;
        }
        const float targetSpeed = finalLeg ? (rem < 5.5f ? (std::max)(2.2f, rem * 3.1f) : 16.5f) : 15.5f;
        tr.speed += (targetSpeed - tr.speed) * (std::min)(1.f, deltaSeconds * 7.f);
        tr.throttle = (finalLeg && rem < 3.5f) ? 0.15f : 1.f;
        const float step = (std::min)(rem, tr.speed * deltaSeconds);
        const float dx = (goal.x - tr.position.x) / (std::max)(0.001f, rem);
        const float dy = (goal.y - tr.position.y) / (std::max)(0.001f, rem);
        tr.position.x += dx * step;
        tr.position.y += dy * step;
        const float desiredYaw = std::atan2(dy, dx);
        const float diff = std::remainder(desiredYaw - tr.yaw, 2.f * tutorial::kPi);
        tr.yaw = std::remainder(tr.yaw + diff * (std::min)(1.f, deltaSeconds * 8.f), 2.f * tutorial::kPi);
    }
    // Deploy pocket-guard raider squads by road-following assault vehicles once Kain briefs the player (never pop-in!).
    if (state.convoyBriefed && !state.surveyScoutsSpawned && !state.escortStarted && !state.convoyRescued)
    {
        state.surveyScoutsSpawned = true;
        auto dispatchRoute = [&](std::vector<tutorial::Vector2> route, models::VehicleType vType,
                                 std::vector<FrontierThreat> squad) {
            if (route.size() < 2)
            {
                return;
            }
            RaiderTransport tr;
            tr.position = route.front();
            tr.stopPosition = route.back();
            tr.waypoints.assign(route.begin() + 1, route.end());
            tr.waypointIndex = 0;
            tr.yaw = std::atan2(route[1].y - route[0].y, route[1].x - route[0].x);
            tr.speed = 15.5f;
            tr.throttle = 1.f;
            tr.vehicleType = vType;
            tr.active = true;
            tr.dismounted = false;
            tr.passengers = std::move(squad);
            state.raiderTransports.push_back(std::move(tr));
        };
        // Vehicle 1: races west down the y=20.5 main Frontier road, halting near the south/east pockets.
        dispatchRoute(
            {{52.0f, 20.5f}, {42.5f, 20.5f}, {36.8f, 19.6f}}, models::VehicleType::Patrol,
            {{{35.5f, 19.8f}, {35.5f, 19.8f}, 52, 52, FrontierThreatKind::ConvoyRaider, 1.1f, 0.4f, true},
             {{41.5f, 11.8f}, {41.5f, 11.8f}, 50, 50, FrontierThreatKind::ConvoyRaider, 1.2f, 1.4f, true}});
        // Vehicle 2: enters from the northern x=19.5 corridor and skirts north of the fault gorge to deploy pocket guard.
        dispatchRoute(
            {{19.5f, -4.0f}, {19.5f, 3.6f}, {34.5f, 3.8f}, {37.2f, 7.2f}}, models::VehicleType::Hauler,
            {{{37.2f, 7.6f}, {37.2f, 7.6f}, 46, 46, FrontierThreatKind::ConvoyRaider, 1.0f, 0.f, true}});
        tutorial::Game::Get().ShowNotice(
            "카인 · 무전 / 약탈자 증원 차량 2대가 동쪽·북쪽 진입로로 들어오고 있습니다! 하차하기 전에 요격하십시오!");
    }
    // High-voltage rift leak hazard zones along the collapsed L-shaped fault gorge.
    state.hazardShockCooldown = (std::max)(0.f, state.hazardShockCooldown - deltaSeconds);
    if (!state.convoyRescued && mine.player.health > 0 && state.hazardShockCooldown <= 0.f)
    {
        constexpr tutorial::Vector2 kCanalHazards[3] = {{26.5f, 10.5f}, {30.5f, 15.5f}, {36.5f, 15.5f}};
        for (const auto &hz : kCanalHazards)
        {
            if (tutorial::Game::Distance(world.playerPosition, hz) < 1.65f)
            {
                if (!world.playerMotion.mobility.Invulnerable())
                {
                    mine.player.health = (std::max)(1, mine.player.health - 6);
                }
                state.hazardShockCooldown = 0.95f;
                tutorial::Game::Get().ShowNotice(
                    "고압 누전 단층 / 협곡 직통로가 고압 방전 중입니다! 북쪽 능선이나 동쪽 교두보로 우회하세요!");
                break;
            }
        }
    }
    // Update open-world Frontier threats (rogue generator drones, convoy raiders, escort ambushers).
    for (auto &threat : state.frontierThreats)
    {
        if (!threat.active || threat.health <= 0)
        {
            continue;
        }
        if (threat.kind == FrontierThreatKind::RogueDrone && state.generatorRestored)
        {
            threat.active = false;
            threat.health = 0;
            continue;
        }
        threat.fireCooldown = (std::max)(0.f, threat.fireCooldown - deltaSeconds);
        const float distPlayer = tutorial::Game::Distance(threat.position, world.playerPosition);
        if (threat.kind == FrontierThreatKind::RogueDrone)
        {
            const float nextPhase = threat.patrolPhase + deltaSeconds * 1.25f;
            const tutorial::Vector2 orbit{threat.anchor.x + std::cos(nextPhase) * 1.15f,
                                          threat.anchor.y + std::sin(nextPhase) * 0.90f};
            const auto before = threat.position;
            const float dx = orbit.x - before.x;
            const float dy = orbit.y - before.y;
            const float distToOrbit = std::hypot(dx, dy);
            const float maxStep = 2.0f * deltaSeconds;
            tutorial::Vector2 next = before;
            if (distToOrbit > 1e-4f)
            {
                const float move = (std::min)(distToOrbit, maxStep);
                next = {before.x + dx / distToOrbit * move, before.y + dy / distToOrbit * move};
            }
            if (!level.IsBlocked(next))
            {
                threat.position = next;
                threat.patrolPhase = nextPhase;
            }
            else
            {
                // Advance phase gently toward current position's angle instead of accumulating an unreachable gap.
                const float curAngle = std::atan2(before.y - threat.anchor.y, before.x - threat.anchor.x);
                threat.patrolPhase = curAngle + 0.35f;
            }
            const auto delta = tutorial::Vector2{world.playerPosition.x - threat.position.x,
                                                  world.playerPosition.y - threat.position.y};
            const float droneDistance = std::hypot(delta.x, delta.y);
            if (droneDistance < 5.2f)
                threat.yaw = std::atan2(delta.y, delta.x);
            else if (tutorial::Game::Distance(before, threat.position) > .001f)
                threat.yaw = std::atan2(threat.position.y - before.y, threat.position.x - before.x);
            if (droneDistance < 5.2f && threat.fireCooldown <= 0.f && state.bullets.size() < 128 &&
                level.HasLineOfSight(threat.position, world.playerPosition))
            {
                const float distance = (std::max)(.1f, droneDistance);
                const tutorial::Vector2 dir{delta.x / distance, delta.y / distance};
                state.bullets.push_back({{threat.position, dir, 7.6f, 8.f, 7, false}, ChapterTeam::Scrapper});
                threat.fireCooldown = 1.65f;
                threat.attackedAt = world.animationTimeSeconds;
            }
        }
        else
        {
            threat.muzzleFlash = (std::max)(0.f, threat.muzzleFlash - deltaSeconds);
            const float distKain = tutorial::Game::Distance(threat.position, state.kain.position);
            const tutorial::Vector2 target =
                (distPlayer < distKain + 1.5f || state.kain.combat.health <= 0) ? world.playerPosition
                                                                                : state.kain.position;
            const float dist = tutorial::Game::Distance(threat.position, target);
            if (dist > 0.05f)
            {
                threat.yaw = std::atan2(target.y - threat.position.y, target.x - threat.position.x);
            }
            bool moved = false;
            if (dist > 3.2f && dist < 16.f)
            {
                const float step = 1.85f * deltaSeconds;
                const tutorial::Vector2 next{threat.position.x + (target.x - threat.position.x) / dist * step,
                                             threat.position.y + (target.y - threat.position.y) / dist * step};
                if (!level.IsBlocked(next))
                {
                    threat.position = next;
                    moved = true;
                }
            }
            threat.walking = moved;
            if (dist < 8.5f && threat.fireCooldown <= 0.f && state.bullets.size() < 128 &&
                level.HasLineOfSight(threat.position, target))
            {
                const tutorial::Vector2 dir{(target.x - threat.position.x) / (std::max)(0.1f, dist),
                                            (target.y - threat.position.y) / (std::max)(0.1f, dist)};
                state.bullets.push_back({{threat.position, dir, 8.2f, 9.f, 7, false}, ChapterTeam::Scrapper});
                threat.fireCooldown = 1.35f;
                threat.muzzleFlash = 0.055f;
            }
        }
    }
    // Kain & Ria actively support the player against open-world Frontier threats (even before Kain joins!).
    // Run AFTER updatePerson so engaged & aimYaw persist cleanly across cooldown frames and never get wiped!
    auto assistAgainstThreats = [&](FrontierPerson &ally) {
        if (ally.combat.health <= 0)
        {
            return;
        }
        const FrontierThreat *nearestThreat = nullptr;
        float bestDist = 7.5f;
        for (const auto &threat : state.frontierThreats)
        {
            if (!threat.active || threat.health <= 0)
            {
                continue;
            }
            const float d = tutorial::Game::Distance(ally.position, threat.position);
            if (d < bestDist && level.HasLineOfSight(ally.position, threat.position))
            {
                bestDist = d;
                nearestThreat = &threat;
            }
        }
        if (nearestThreat)
        {
            const float aimYaw = std::atan2(nearestThreat->position.y - ally.position.y,
                                            nearestThreat->position.x - ally.position.x);
            ally.combat.engaged = true;
            ally.combat.aimYaw = aimYaw;
            ally.facing.yaw = aimYaw;
            if (ally.combat.cooldown <= 0.f && state.bullets.size() < 128)
            {
                Fire(ally, nearestThreat->position, ChapterTeam::Companion);
            }
        }
    };
    if (!state.ledgerFound && !state.negotiated &&
        tutorial::Game::Distance(world.playerPosition, {33, 32}) < 3.8f)
    {
        state.hostile = true;
    }
    std::vector<unsigned> friendlyClaims(state.scrappers.size());
    std::array<unsigned, 3> hostileClaims{};
    auto updatePerson = [&](FrontierPerson &person, bool friendly) {
        auto &combat = person.combat;
        combat.pistol.Update(deltaSeconds);
        combat.cooldown = (std::max)(0.f, combat.cooldown - deltaSeconds);
        combat.hitGrace = (std::max)(0.f, combat.hitGrace - deltaSeconds);
        combat.muzzleFlash = (std::max)(0.f, combat.muzzleFlash - deltaSeconds);
        combat.engaged = false;
        combat.teamwork = {};
        const bool remembered = combat.threat.Known();
        combat.threat.Advance(deltaSeconds);
        if (remembered && !combat.threat.Known())
        {
            profiling::Count(profiling::Counter::NpcMemoriesExpired);
        }
        combat.threat.Observe(false, ai::PerceptionSettings::kCombatMemorySeconds);
        if (combat.health <= 0)
        {
            combat.threat.Forget();
            person.facing.walking = false;
            if (friendly)
            {
                combat.downedSeconds -= deltaSeconds;
                if (combat.downedSeconds <= 0)
                {
                    combat.health = 50;
                    combat.hitGrace = 3;
                }
            }
            return;
        }
        if (!state.hostile || state.negotiated)
        {
            combat.threat.Forget();
            return;
        }
        if (ai::Support::Busy(combat.support))
        {
            return;
        }
        if (friendly)
        {
            const FrontierPerson *target = nullptr;
            float bestScore = (std::numeric_limits<float>::max)();
            for (const auto &enemy : state.scrappers)
            {
                float distance = tutorial::Game::Distance(person.position, enemy.position);
                const auto index = size_t(&enemy - state.scrappers.data());
                const bool protecting = std::any_of(
                    state.survivors.begin(), state.survivors.end(), [&](const FrontierPerson &civilian) {
                        return !civilian.arrived &&
                               tutorial::Game::Distance(enemy.position, civilian.position) <
                                   ai::CooperationSettings::kProtectedRange;
                    });
                const float score = ai::Cooperation::TargetScore(distance, friendlyClaims[index], protecting);
                if (enemy.combat.health > 0 && distance < 7 && score < bestScore &&
                    level.HasLineOfSight(person.position, enemy.position))
                {
                    bestScore = score;
                    target = &enemy;
                }
            }
            if (target)
            {
                const auto index = size_t(target - state.scrappers.data());
                ++friendlyClaims[index];
                combat.teamwork = {ai::TeamTask::Defend, index + 1, 0};
                profiling::Count(profiling::Counter::NpcTeamAssignments);
                Fire(person, target->position, ChapterTeam::Companion);
            }
        }
        else
        {
            const auto sight = [&](tutorial::Vector2 candidate) {
                const float dist = tutorial::Game::Distance(person.position, candidate);
                if (dist > 9.5f || !level.HasLineOfSight(person.position, candidate))
                {
                    return false;
                }
                const bool seen =
                    ai::Perception::InSight({person.position.x, person.position.y, 0}, person.facing.yaw,
                                            {candidate.x, candidate.y, 0},
                                            {9.5f, 1.25f, 2.5f, 2.f});
                return seen || (combat.threat.Known() && dist < 8.5f);
            };
            tutorial::Vector2 target = world.playerPosition;
            size_t targetSlot = 0;
            float bestScore =
                sight(target)
                    ? ai::Cooperation::TargetScore(tutorial::Game::Distance(person.position, target),
                                                   hostileClaims[0], false)
                    : (std::numeric_limits<float>::max)();
            for (const auto *ally : {&state.ria, &state.kain})
            {
                if (ally == &state.kain &&
                    !tutorial::Game::Get().HasCompanion(tutorial::CompanionId::Kain,
                                                        tutorial::CompanionPlace::Frontier))
                {
                    continue;
                }
                if (ally == &state.ria && !tutorial::Game::Get().HasCompanion(
                                              tutorial::CompanionId::Ria, tutorial::CompanionPlace::Frontier))
                {
                    continue;
                }
                float distance = tutorial::Game::Distance(person.position, ally->position);
                const size_t slot = ally == &state.ria ? 1 : 2;
                const float score = ai::Cooperation::TargetScore(distance, hostileClaims[slot], false);
                if (ally->combat.health > 0 && sight(ally->position) && score < bestScore)
                {
                    target = ally->position;
                    targetSlot = slot;
                    bestScore = score;
                }
            }
            const bool seesTarget = bestScore < (std::numeric_limits<float>::max)();
            combat.threat.Observe(seesTarget, ai::PerceptionSettings::kCombatMemorySeconds);
            if (seesTarget)
            {
                combat.lastThreat = {target.x, target.y, 0};
                // Share sighting with nearby scrappers so squads react cohesively.
                for (auto &mate : state.scrappers)
                {
                    if (&mate != &person && mate.combat.health > 0 && !mate.combat.threat.Known() &&
                        tutorial::Game::Distance(person.position, mate.position) <=
                            ai::CooperationSettings::kReportRange)
                    {
                        mate.combat.lastThreat = combat.lastThreat;
                        mate.combat.threat.Remember(ai::Stimulus::Report,
                                                    ai::PerceptionSettings::kCombatMemorySeconds);
                        profiling::Count(profiling::Counter::NpcReportsShared);
                    }
                }
                ++hostileClaims[targetSlot];
                combat.teamwork = {ai::TeamTask::Defend, targetSlot + 1, 0};
                profiling::Count(profiling::Counter::NpcTeamAssignments);
                Fire(person, target, ChapterTeam::Scrapper);
                // Tactical combat movement: close in from afar or strafe laterally instead of standing frozen.
                const float dist = tutorial::Game::Distance(person.position, target);
                const float dx = target.x - person.position.x, dy = target.y - person.position.y;
                if (dist > .01f)
                {
                    const float ux = dx / dist, uy = dy / dist;
                    const float side = (size_t(&person - state.scrappers.data()) % 2 == 0) ? 1.f : -1.f;
                    tutorial::Vector2 dir = dist > 6.2f ? tutorial::Vector2{ux, uy}
                                            : dist < 3.2f ? tutorial::Vector2{-ux, -uy}
                                                          : tutorial::Vector2{-uy * side, ux * side};
                    const float step = 1.65f * deltaSeconds;
                    const tutorial::Vector2 next{person.position.x + dir.x * step,
                                                 person.position.y + dir.y * step};
                    if (!level.IsBlocked(next))
                    {
                        person.facing.Update(person.position, next, deltaSeconds);
                        person.position = next;
                    }
                }
            }
            else if (combat.threat.Known())
            {
                // Advance toward last known threat position while investigating.
                const float dx = combat.lastThreat.x - person.position.x,
                            dy = combat.lastThreat.y - person.position.y;
                const float dist = std::hypot(dx, dy);
                if (dist > 1.2f)
                {
                    const float step = (std::min)(dist - 1.f, 1.9f * deltaSeconds);
                    const tutorial::Vector2 next{person.position.x + (dx / dist) * step,
                                                 person.position.y + (dy / dist) * step};
                    if (!level.IsBlocked(next))
                    {
                        person.facing.Update(person.position, next, deltaSeconds);
                        person.position = next;
                    }
                }
            }
        }
        if (!combat.engaged && combat.threat.Known())
        {
            combat.aimYaw =
                std::atan2(combat.lastThreat.y - person.position.y, combat.lastThreat.x - person.position.x);
            person.facing.yaw = combat.aimYaw;
        }
    };
    if (tutorial::Game::Get().HasCompanion(tutorial::CompanionId::Ria, tutorial::CompanionPlace::Frontier))
    {
        updatePerson(state.ria, true);
        if (!state.ria.combat.engaged)
        {
            assistAgainstThreats(state.ria);
        }
    }
    if (tutorial::Game::Get().HasCompanion(tutorial::CompanionId::Kain, tutorial::CompanionPlace::Frontier))
    {
        updatePerson(state.kain, true);
        if (!state.kain.combat.engaged)
        {
            assistAgainstThreats(state.kain);
        }
    }
    else if (state.convoyAmbushTriggered || state.escortStarted || state.kainJoined)
    {
        state.kain.combat.pistol.Update(deltaSeconds);
        state.kain.combat.cooldown = (std::max)(0.f, state.kain.combat.cooldown - deltaSeconds);
        state.kain.combat.muzzleFlash = (std::max)(0.f, state.kain.combat.muzzleFlash - deltaSeconds);
        state.kain.combat.engaged = false;
        assistAgainstThreats(state.kain);
    }
    for (auto &person : state.scrappers)
    {
        updatePerson(person, false);
    }
    for (auto &projectile : state.bullets)
    {
        auto start = projectile.shot.position;
        Advance(projectile, (std::min)(projectile.shot.remaining, projectile.shot.speed * deltaSeconds));
        state.tracers.push_back(
            {start, projectile.shot.position, .12f, projectile.team == ChapterTeam::Companion});
    }
    state.bullets.erase(std::remove_if(state.bullets.begin(), state.bullets.end(),
                                       [](const ChapterProjectile &p) { return p.shot.remaining <= 0; }),
                        state.bullets.end());
    if (state.tracers.size() > 256)
    {
        state.tracers.erase(state.tracers.begin(), state.tracers.end() - 256);
    }
    if (mine.player.health <= 0)
    {
        tutorial::HospitalRecovery::Begin();
    }
}
void FrontierParty::Update(float deltaSeconds)
{
    auto &world = tutorial::Game::Get().GetState();
    const auto supported = UpdateSupport(deltaSeconds);
    auto follow = [&](FrontierPerson &person, float spacing) {
        if (person.combat.health <= 0)
        {
            person.facing.walking = false;
            return;
        }
        const float distance = tutorial::Game::Distance(person.position, world.playerPosition);
        const bool seesPlayer = level.HasLineOfSight(person.position, world.playerPosition);
        if (person.facing.Follow(distance, spacing, seesPlayer))
        {
            if (person.waypoint >= person.route.size() ||
                tutorial::Game::Distance(person.route.back(), world.playerPosition) > 2)
            {
                person.route = level.FindRoute(person.position, world.playerPosition);
                person.waypoint = 0;
            }
            Move(person,
                 seesPlayer ? (std::min)(4 * deltaSeconds, (std::max)(0.f, distance - spacing))
                            : 4 * deltaSeconds,
                 deltaSeconds);
        }
        else
        {
            person.facing.Update(person.position, person.position, deltaSeconds);
            person.facing.walking = false;
            person.route.clear();
            person.waypoint = 0;
        }
    };
    if (tutorial::Game::Get().HasCompanion(tutorial::CompanionId::Ria, tutorial::CompanionPlace::Frontier))
    {
        if (!supported[0])
        {
            follow(state.ria, 1.6f);
        }
    }
    if (tutorial::Game::Get().HasCompanion(tutorial::CompanionId::Kain, tutorial::CompanionPlace::Frontier))
    {
        if (!supported[1])
        {
            follow(state.kain, 2.4f);
        }
    }
    // Advance individual rescued pocket survivors rallying back to Kain's barricade before full breakout.
    if (!state.escortStarted && !state.convoyRescued && state.surveyMarkers > 0)
    {
        for (size_t i = 2; i < state.survivors.size() && int(i - 2) < state.surveyMarkers; ++i)
        {
            auto &person = state.survivors[i];
            if (!person.route.empty() && !person.arrived)
            {
                if (Move(person, 3.1f * deltaSeconds, deltaSeconds))
                {
                    person.route.clear();
                    person.waypoint = 0;
                    person.facing.walking = false;
                }
            }
        }
    }
    if (state.escortStarted && !state.convoyRescued)
    {
        bool all = true;
        tutorial::Vector2 escortFocus = {30.5f, 10.5f};
        bool foundWalker = false;
        bool reachedBridgehead = false;
        for (auto &person : state.survivors)
        {
            if (person.departureDelay > 0)
            {
                person.departureDelay = (std::max)(0.f, person.departureDelay - deltaSeconds);
                person.facing.walking = false;
            }
            else if (!person.arrived)
            {
                person.arrived = Move(person, 3.1f * deltaSeconds, deltaSeconds);
            }
            if (person.arrived)
            {
                person.facing.walking = false;
            }
            else
            {
                escortFocus = person.position;
                foundWalker = true;
                if (person.position.x > 39.5f && person.position.y > 14.0f)
                {
                    reachedBridgehead = true;
                }
            }
            all = all && person.arrived;
        }
        // Kain actively escorts and guards the rear flank of the 5-survivor column.
        if (foundWalker && !state.kainJoined && state.kain.combat.health > 0)
        {
            const float kainDist = tutorial::Game::Distance(state.kain.position, escortFocus);
            if (kainDist > 1.8f)
            {
                if (state.kain.waypoint >= state.kain.route.size() ||
                    tutorial::Game::Distance(state.kain.route.back(), escortFocus) > 2.2f)
                {
                    state.kain.route = level.FindRoute(state.kain.position, escortFocus);
                    state.kain.waypoint = 0;
                }
                Move(state.kain, 3.6f * deltaSeconds, deltaSeconds);
            }
            else
            {
                state.kain.facing.walking = false;
            }
        }
        // Spawn two-stage canyon breakout ambushers arriving via high-speed raider assault vehicles from off-screen.
        auto dispatchEscortTruck = [&](tutorial::Vector2 approachDir, tutorial::Vector2 stopPos,
                                       models::VehicleType vType, std::vector<FrontierThreat> squad) {
            const float len = (std::max)(0.01f, std::hypot(approachDir.x, approachDir.y));
            const tutorial::Vector2 unit{approachDir.x / len, approachDir.y / len};
            float launchDist = 24.f;
            tutorial::Vector2 startPos{stopPos.x + unit.x * launchDist, stopPos.y + unit.y * launchDist};
            if (tutorial::Game::Distance(startPos, world.playerPosition) < 22.f)
            {
                launchDist += 10.f;
                startPos = {stopPos.x + unit.x * launchDist, stopPos.y + unit.y * launchDist};
            }
            RaiderTransport tr;
            tr.position = startPos;
            tr.stopPosition = stopPos;
            tr.yaw = std::atan2(stopPos.y - startPos.y, stopPos.x - startPos.x);
            tr.speed = 17.5f;
            tr.throttle = 1.f;
            tr.vehicleType = vType;
            tr.active = true;
            tr.dismounted = false;
            tr.passengers = std::move(squad);
            state.raiderTransports.push_back(std::move(tr));
        };
        if (reachedBridgehead && !state.escortAmbushSpawned &&
            tutorial::Game::Distance(world.playerPosition, escortFocus) < 13.f)
        {
            state.escortAmbushSpawned = true;
            dispatchEscortTruck(
                {1.f, 0.35f}, {41.2f, 18.2f}, models::VehicleType::Shuttle,
                {{{41.2f, 17.8f}, {41.2f, 17.8f}, 48, 48, FrontierThreatKind::EscortAmbusher, 0.9f, 0.f, true},
                 {{39.2f, 19.6f}, {39.2f, 19.6f}, 48, 48, FrontierThreatKind::EscortAmbusher, 1.3f, 2.f, true}});
            tutorial::Game::Get().ShowNotice(
                "돌파 경보 1차 / 남동쪽에서 약탈자 차단 차량이 고속 접근합니다! 카인과 함께 돌파하세요!");
        }
        if (escortFocus.x < 31.5f && escortFocus.y > 17.5f && !state.escortAmbush2Spawned &&
            tutorial::Game::Distance(world.playerPosition, escortFocus) < 13.f)
        {
            state.escortAmbush2Spawned = true;
            dispatchEscortTruck(
                {-0.15f, 1.f}, {27.8f, 20.6f}, models::VehicleType::Patrol,
                {{{27.8f, 18.6f}, {27.8f, 18.6f}, 54, 54, FrontierThreatKind::EscortAmbusher, 0.9f, 0.8f, true},
                 {{28.2f, 22.0f}, {28.2f, 22.0f}, 54, 54, FrontierThreatKind::EscortAmbusher, 1.2f, 2.5f, true}});
            tutorial::Game::Get().ShowNotice(
                "돌파 경보 2차 / 안전 야영지 남쪽에서 최종 약탈자 차량이 돌입합니다! 전원 무사히 엄호하세요!");
        }
        if (all)
        {
            state.convoyEvacuated = true;
            level.CommitConvoy();
        }
    }
    if (state.negotiated)
    {
        for (auto &person : state.scrappers)
        {
            if (person.combat.health > 0 && !person.arrived)
            {
                person.arrived = Move(person, 2.7f * deltaSeconds, deltaSeconds);
            }
            else
            {
                person.facing.walking = false;
            }
        }
    }
}
void ChapterOneLevel::Update(float deltaSeconds)
{
    // Cosmetic lamps never commit story progress. Reading the final page commits MQ01D.
    if (state.comparisonStarted)
    {
        state.comparisonSeconds = (std::min)(12.5f, state.comparisonSeconds + deltaSeconds);
    }
    if (tutorial::Dialogue::LocksWorld())
    {
        return;
    }
    if (!state.active)
    {
        return;
    }
    combat.Update(deltaSeconds);
    party.Update(deltaSeconds);
}

// ============================================================================
// GameLevels
// ============================================================================

GameLevels &GameLevels::Get()
{
    static GameLevels levels;
    return levels;
}
MineLevel &GameLevels::Mine()
{
    return Get().mine;
}
ChapterOneLevel &GameLevels::Chapter()
{
    return Get().chapter;
}
bool GameLevels::IsCombatActive()
{
    return Mine().IsActive() || Chapter().IsActive() || story::StoryArc::Get().IsActive();
}
float GameLevels::AimAngle()
{
    return Chapter().IsActive() ? Chapter().GetAimAngle() : Mine().GetAimAngle();
}
float GameLevels::FireAngle()
{
    auto &game = tutorial::Game::Get();
    if (game.IsAiming())
    {
        return AimAngle();
    }
    float yaw = game.GetState().facingYaw;
    float x = std::cos(yaw), y = std::sin(yaw);
    return std::atan2((x + y) * (tutorial::WorldCamera::IsoYScale() / 36.f), x - y);
}
float GameLevels::MuzzleFlash()
{
    if (story::StoryArc::Get().IsStandaloneInteriorActive())
    {
        return story::StoryArc::Get().State().muzzleFlash;
    }
    return Chapter().IsActive() ? Chapter().GetState().muzzleFlash : Mine().GetState().muzzleFlash;
}
Level *GameLevels::Active()
{
    if (Chapter().IsActive())
    {
        return &Chapter();
    }
    if (Mine().IsActive())
    {
        return &Mine();
    }
    return nullptr;
}
void GameLevels::Reset()
{
    for (Level *level : {static_cast<Level *>(&Mine()), static_cast<Level *>(&Chapter())})
    {
        level->Reset();
    }
}
void GameLevels::PrepareTestEntry(tutorial::TestStage stage)
{
    auto &w = tutorial::Game::Get().GetState();
    auto &mine = Mine().GetState();
    if (stage >= tutorial::TestStage::Observatory)
    {
        w.homeMessageRead = true;
        w.missions.Accept(tutorial::MissionId::Signal, true);
        w.mainQuestStage = tutorial::MainQuestStage::ReadGateSignal;
    }
    if (stage >= tutorial::TestStage::BikeUnlocked)
    {
        w.missions.Complete(tutorial::MissionId::Signal);
        w.missions.Accept(tutorial::MissionId::Mine, true);
        w.gateSignalHeard = w.hasDescendedObservatory = true;
        w.mainQuestStage = tutorial::MainQuestStage::MountJetBike;
        w.dialogue.scenes["MQ00/observatory"].phase = tutorial::DialoguePhase::Completed;
        w.dialogue.events.insert("MQ00/observatory/complete");
        mine.quest.Advance(MineQuestStage::ShowRecord);
        mine.quest.Advance(MineQuestStage::CheckCityRelay);
        mine.quest.BeginJourney();
    }
    if (stage >= tutorial::TestStage::WeaponUnlocked)
    {
        mine.loadout.GrantPistol();
        w.dialogue.scenes["MQ00/mine-weapon"].phase = tutorial::DialoguePhase::Completed;
        w.dialogue.events.insert("MQ00/mine-weapon/complete");
        mine.quest.BeginJourney();
    }
    if (stage >= tutorial::TestStage::ChapterOne)
    {
        mine.powerBypassed = mine.signalRecorded = mine.glyphRecorded = mine.coordinatesRecorded = true;
        mine.bossAwakened = mine.bossDefeated = true;
        w.missions.Complete(tutorial::MissionId::Mine);
        w.missions.Accept(tutorial::MissionId::Frontier, true);
        while (mine.quest.GetStage() != MineQuestStage::Complete)
        {
            mine.quest.Advance(mine.quest.GetStage());
        }
        w.isComplete = true;
        w.mainQuestStage = tutorial::MainQuestStage::Complete;
        Chapter().Unlock();
    }
}
} // namespace game
