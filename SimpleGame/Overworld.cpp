#include "stdafx.h"
#include "Overworld.h"
#include "CityFacilities.h"
#include "Civic.h"
#include "Level.h"
#include "StoryArc.h"
#include "ResidentAI.h"
#include "ResourceAssets.h"
#include "TransitLayout.h"
#include "Profiler.h"
#include <algorithm>
#include <cmath>
#include <iterator>
#include <limits>
#include <set>
#include <stdexcept>
#include <utility>

namespace tutorial
{
// ============================================================================
// PlanetParty — persistent companions and explicit physical handoff between local simulations
// ============================================================================
PlanetParty::PlanetParty(PlanetPartyState initial) : state(std::move(initial))
{
}
void PlanetParty::Bind(std::shared_ptr<const world::GeneratedPlanet> plan)
{
    if (!plan || planet == plan)
    {
        return;
    }
    Validate(state, plan->terrain.Planet());
    planet = std::move(plan);
    state.worldKey = world::WorldIdentity::ContentKey(planet->terrain.Planet(), "overworld", "party_v1");
}
bool PlanetParty::Joined(CompanionId id) const
{
    if (id == CompanionId::Ria && story::StoryArc::Get().IsRiaMissing())
    {
        return false;
    }
    return state.members.at(size_t(id)).joined;
}
bool PlanetParty::Owns(CompanionId id, CompanionPlace place) const
{
    if (id == CompanionId::Ria && story::StoryArc::Get().IsRiaMissing())
    {
        return false;
    }
    const auto &member = state.members.at(size_t(id));
    return member.joined && member.place == place;
}
bool PlanetParty::Damage(CompanionId id, int amount, bool playerOwned)
{
    auto &m = state.members.at(size_t(id));
    if (!m.joined || amount <= 0 || m.combat.health <= 0 || (!playerOwned && m.combat.hitGrace > 0))
    {
        return false;
    }
    m.combat.health = (std::max)(0, m.combat.health - amount);
    m.combat.hitGrace = .45f;
    if (m.combat.health <= 0)
    {
        m.combat.downedSeconds = 12;
        m.walking = false;
    }
    if (playerOwned)
    {
        PlanetSecurity::Report(m.combat.health > 0 ? Offense::Assault : Offense::AggravatedAssault,
                               m.position);
    }
    Publish();
    return true;
}
void PlanetParty::RecoverAll()
{
    for (auto &member : state.members)
    {
        if (!member.joined)
        {
            continue;
        }
        member.combat.health = (std::max)(member.combat.health, 100);
        member.combat.downedSeconds = 0;
        member.combat.hitGrace = 0;
        member.combat.engaged = false;
    }
    Publish();
}
void PlanetParty::Defend(CompanionId id, float yaw, std::uint64_t targetId, bool blocked)
{
    auto &m = state.members.at(size_t(id));
    m.combat.engaged = true;
    m.combat.aimYaw = yaw;
    m.combat.teamwork = {blocked ? ai::TeamTask::HoldFire : ai::TeamTask::Defend, targetId, 0};
    const auto &officers = CivicJustice::State().officers;
    const auto observed = std::find_if(officers.begin(), officers.end(), [&](const SecurityOfficer &officer) {
        return officer.id == targetId;
    });
    if (observed != officers.end())
    {
        m.combat.threat.Observe(true, ai::PerceptionSettings::kCombatMemorySeconds);
        profiling::Count(profiling::Counter::NpcVisualDetections);
        m.threatPosition = Game::Get().Surface()->PointAt(observed->position.x * 2, observed->position.y * 2);
        m.threatPosition->altitudeMeters =
            Game::Get().Surface()->Stream().Contact(*m.threatPosition).heightMeters;
    }
    const auto &frame = Game::Get().Surface()->Origin();
    m.heading =
        world::SurfaceGeometry::Unit({frame.right.x * std::cos(yaw) + frame.forward.x * std::sin(yaw),
                                      frame.right.y * std::cos(yaw) + frame.forward.y * std::sin(yaw),
                                      frame.right.z * std::cos(yaw) + frame.forward.z * std::sin(yaw)});
    if (blocked)
    {
        profiling::Count(profiling::Counter::NpcFriendlyFireHolds);
        return;
    }
    if (m.combat.pistol.GetRounds() == 0)
    {
        m.combat.pistol.Reload();
    }
    combat::Shot shot;
    if (m.combat.pistol.TryFire(yaw, shot))
    {
        auto p = PlanetSecurity::Local(m.position);
        auto &law = CivicJustice::State();
        if (law.bullets.size() < 128)
        {
            law.bullets.push_back(
                {p,
                 {std::cos(shot.angle), std::sin(shot.angle)},
                 shot.speed,
                 shot.range,
                 shot.damage,
                 false,
                 true,
                 PlanetSecurity::Elevation(m.position) + models::WorldScale::aimHeightPixels / 44});
            m.combat.muzzleFlash = .06f;
        }
    }
}
world::TangentFrame PlanetParty::Frame(CompanionPlace place) const
{
    return place == CompanionPlace::Surface
               ? Game::Get().Surface()->Origin()
               : planet->Region(place == CompanionPlace::Mine ? "mq00_mine" : "frontier").frame;
}
world::SurfacePoint PlanetParty::MinePoint(Vector2 local) const
{
    auto entry = game::GameLevels::Mine().GetState().entry;
    return world::SurfaceGeometry::FromLocal(Frame(CompanionPlace::Mine),
                                             {(local.x - entry.x) * 2, (local.y - entry.y) * 2, 0},
                                             planet->terrain.Planet().radiusMeters);
}
Vector2 PlanetParty::MineLocal(const world::SurfacePoint &point) const
{
    auto local = world::SurfaceGeometry::ToLocal(Frame(CompanionPlace::Mine), point,
                                                 planet->terrain.Planet().radiusMeters);
    auto entry = game::GameLevels::Mine().GetState().entry;
    return {entry.x + float(local.x / 2), entry.y + float(local.y / 2)};
}
void PlanetParty::Join()
{
    if (!planet || !planet->terrain.Planet().storyPlanet)
    {
        return;
    }
    auto &g = Game::Get();
    auto &mine = game::GameLevels::Mine().GetState();
    auto &field = game::GameLevels::Chapter().GetState();
    for (size_t i = 0; i < state.members.size(); ++i)
    {
        auto &member = state.members[i];
        if (i == 0 && story::StoryArc::Get().IsRiaMissing())
        {
            member.joined = false;
            continue;
        }
        if (member.joined || !(i == 0 ? mine.quest.IsRiaJoined() : field.kainJoined))
        {
            continue;
        }
        member.joined = true;
        if (g.IsSurfaceMine() && mine.generated)
        {
            member.place = CompanionPlace::Mine;
            member.position = MinePoint(i == 0 ? mine.riaPosition : mine.kain.position);
            member.combat = i == 0 ? mine.riaCombat : mine.kain.combat;
        }
        else if (field.generated && (field.active || i == 1))
        {
            member.place = CompanionPlace::Frontier;
            const auto &person = i == 0 ? field.ria : field.kain;
            member.position = game::GameLevels::Chapter().Surface().Point(person.position);
            member.combat = person.combat;
        }
        else
        {
            member.position =
                *g.SurfaceCities()->Point(*g.Surface(), 0, i == 0 ? kLiaPosition : kCityKainPosition);
            member.combat.health = CivicJustice::State().landmarkHealth[i == 0 ? 0 : 2];
            member.combat.downedSeconds = member.combat.health <= 0 ? 12.f : 0.f;
        }
        member.heading = Frame(member.place).right;
    }
}
void PlanetParty::Capture()
{
    if (!planet)
    {
        return;
    }
    Join();
    const auto &mine = game::GameLevels::Mine().GetState();
    const auto &field = game::GameLevels::Chapter().GetState();
    for (size_t i = 0; i < state.members.size(); ++i)
    {
        auto &member = state.members[i];
        if (!member.joined || member.place == CompanionPlace::Surface)
        {
            continue;
        }
        MovementFacing facing;
        if (member.place == CompanionPlace::Mine)
        {
            member.position = MinePoint(i == 0 ? mine.riaPosition : mine.kain.position);
            member.combat = i == 0 ? mine.riaCombat : mine.kain.combat;
            facing = i == 0 ? mine.riaFacing : mine.kain.facing;
        }
        else
        {
            const auto &person = i == 0 ? field.ria : field.kain;
            member.position = game::GameLevels::Chapter().Surface().Point(person.position);
            member.combat = person.combat;
            facing = person.facing;
        }
        member.combat.downedSeconds = (std::max)(0.f, member.combat.downedSeconds);
        auto frame = Frame(member.place);
        member.heading = world::SurfaceGeometry::Unit(
            {frame.right.x * std::cos(facing.yaw) + frame.forward.x * std::sin(facing.yaw),
             frame.right.y * std::cos(facing.yaw) + frame.forward.y * std::sin(facing.yaw),
             frame.right.z * std::cos(facing.yaw) + frame.forward.z * std::sin(facing.yaw)});
        member.walking = facing.walking;
        member.motion = facing;
    }
}
void PlanetParty::Publish()
{
    if (!planet)
    {
        return;
    }
    auto &mine = game::GameLevels::Mine().GetState();
    auto &field = game::GameLevels::Chapter().GetState();
    for (size_t i = 0; i < state.members.size(); ++i)
    {
        const auto &member = state.members[i];
        if (!member.joined || member.place == CompanionPlace::Surface)
        {
            continue;
        }
        auto frame = Frame(member.place);
        float yaw = float(std::atan2(world::SurfaceGeometry::Dot(member.heading, frame.forward),
                                     world::SurfaceGeometry::Dot(member.heading, frame.right)));
        MovementFacing facing = member.motion;
        facing.yaw = yaw;
        facing.walking = member.walking;
        if (member.place == CompanionPlace::Mine)
        {
            if (i == 0)
            {
                mine.riaPosition = MineLocal(member.position);
                mine.riaCombat = member.combat;
                mine.riaFacing = facing;
            }
            else
            {
                mine.kain.position = MineLocal(member.position);
                mine.kain.combat = member.combat;
                mine.kain.facing = facing;
            }
        }
        else
        {
            auto local = world::SurfaceGeometry::ToLocal(frame, member.position,
                                                         planet->terrain.Planet().radiusMeters);
            auto &person = i == 0 ? field.ria : field.kain;
            person.position = {game::kFrontierEntry.x + float(local.x / 2),
                               game::kFrontierEntry.y + float(local.y / 2)};
            person.combat = member.combat;
            person.facing = facing;
        }
    }
}
void PlanetParty::ChangeOwner(size_t index, CompanionPlace place, const world::SurfacePoint &position)
{
    profiling::Count(profiling::Counter::CompanionHandoffs);
    auto &member = state.members[index];
    member.place = place;
    member.position = position;
    member.walking = false;
    member.motion.walking = member.motion.following = false;
    member.combat.engaged = member.combat.evading = false;
    member.combat.muzzleFlash = 0;
    member.combat.teamwork = {};
    member.combat.support = {};
    member.combat.threat = {};
    member.combat.lastThreat = {};
    member.threatPosition.reset();
    member.combat.aimYaw = 0; // Reacquire a target in the new adapter, never transport a stale aim.
    auto &mine = game::GameLevels::Mine().GetState();
    if (index == 0)
    {
        mine.riaRoute.clear();
        mine.riaRouteIndex = 0;
        mine.riaNavigationCooldown = 0;
    }
    else
    {
        mine.kain.route.clear();
        mine.kain.routeIndex = 0;
        mine.kain.navigationCooldown = 0;
    }
    auto &person =
        index == 0 ? game::GameLevels::Chapter().GetState().ria : game::GameLevels::Chapter().GetState().kain;
    person.route.clear();
    person.waypoint = 0;
}
bool PlanetParty::Blocked(const world::SurfacePoint &point, double clearance, int except) const
{
    if (!planet)
    {
        return false;
    }
    auto &g = Game::Get();
    const auto &aircraft = g.GetState().aircraft;
    for (size_t i = 0; i < state.members.size(); ++i)
    {
        const auto &m = state.members[i];
        if (m.joined && m.place != CompanionPlace::Mine && aircraft.mounted && aircraft.position &&
            std::abs(m.position.altitudeMeters - aircraft.position->altitudeMeters) < 3 &&
            world::SurfaceGeometry::Distance(planet->terrain.Planet().radiusMeters, m.position,
                                             *aircraft.position) < PlayerAircraft::RadiusMeters() + .72)
        {
            continue; // Existing follower overlaps separate on the ground without pinning the pilot.
        }
        if (int(i) != except && m.joined && m.place != CompanionPlace::Mine &&
            world::SurfaceGeometry::Distance(planet->terrain.Planet().radiusMeters, point, m.position) <
                clearance + .32)
        {
            return true;
        }
    }
    return false;
}
bool PlanetParty::Clear(const world::SurfacePoint &point, int except, bool leavingAircraft) const
{
    auto &g = Game::Get();
    const auto &from = state.members[size_t(except)].position;
    const double radius = planet->terrain.Planet().radiusMeters;
    for (size_t i = 0; i < state.members.size(); ++i)
    {
        const auto &other = state.members[i];
        const double distance = world::SurfaceGeometry::Distance(radius, point, other.position);
        if (int(i) != except && other.joined && other.place != CompanionPlace::Mine && distance < .64 &&
            distance <= world::SurfaceGeometry::Distance(radius, from, other.position))
        {
            return false;
        }
    }
    const auto &field = game::GameLevels::Chapter().GetState();
    if (field.generated && world::SurfaceGeometry::Distance(planet->terrain.Planet().radiusMeters, point,
                                                            planet->Region("frontier").center.position) < 150)
    {
        auto local = world::SurfaceGeometry::ToLocal(Frame(CompanionPlace::Frontier), point,
                                                     planet->terrain.Planet().radiusMeters);
        Vector2 p{game::kFrontierEntry.x + float(local.x / 2), game::kFrontierEntry.y + float(local.y / 2)};
        if (p.x >= 0 && p.y >= 0 && p.x < game::kFrontierWidth && p.y < game::kFrontierHeight &&
            field.tiles[size_t(int(p.y) * game::kFrontierWidth + int(p.x))] == game::FrontierTile::Canal)
        {
            return false;
        }
        auto occupied = [&](const game::FrontierPerson &person) {
            return person.combat.health > 0 && Game::Distance(p, person.position) < .65f;
        };
        if ((!field.kainJoined && occupied(field.kain)) ||
            std::any_of(field.survivors.begin(), field.survivors.end(), occupied) ||
            std::any_of(field.scrappers.begin(), field.scrappers.end(), [&](const auto &person) {
                return !(field.negotiated && person.arrived) && occupied(person);
            }))
        {
            return false;
        }
    }
    return g.Surface()->LandingClear(point, .32) &&
           (leavingAircraft || !g.GetState().aircraft.Contains(*g.Surface(), point, .4)) &&
           !PlanetSecurity::OfficerBlocked(point, .32) &&
           (!g.SurfaceBike() || world::SurfaceGeometry::Distance(planet->terrain.Planet().radiusMeters,
                                                                 *g.SurfaceBike(), point) >= 1) &&
           (!g.SurfaceTraffic() || !g.SurfaceTraffic()->Blocked(point, .32)) &&
           (!g.SurfaceCommunity() || !g.SurfaceCommunity()->Blocked(point, .32)) &&
           (!g.SurfaceCities() ||
            !g.SurfaceCities()->OccupiedAt(g.GetState(), *g.Surface(), point, -1, true, &from));
}
void PlanetParty::Update(float seconds)
{
    profiling::Scope timer(profiling::Timer::PlanetParty);
    seconds = std::isfinite(seconds) ? std::clamp(seconds, 0.f, .05f) : 0.f;
    if (!planet || !planet->terrain.Planet().storyPlanet)
    {
        return;
    }
    using G = world::SurfaceGeometry;
    auto &g = Game::Get();
    auto &mine = game::GameLevels::Mine();
    auto &field = game::GameLevels::Chapter();
    Join();
    const double radius = planet->terrain.Planet().radiusMeters;
    const auto &door = planet->Region("mq00_mine").access.position;
    for (size_t i = 0; i < state.members.size(); ++i)
    {
        auto &member = state.members[i];
        routeCooldown[i] = (std::max)(0.f, routeCooldown[i] - seconds);
        if (!member.joined)
        {
            continue;
        }
        if (member.place == CompanionPlace::Frontier &&
            (!field.IsActive() || g.GetState().aircraft.mounted || g.GetState().car.mounted))
        {
            ChangeOwner(i, CompanionPlace::Surface, member.position);
        }
        if (g.GetState().car.mounted && g.Surface() && member.place == CompanionPlace::Surface &&
            member.combat.health > 0)
        {
            member.position = g.Surface()->Pose().origin;
            member.walking = false;
            member.combat.engaged = false;
            continue;
        }
        if (member.place == CompanionPlace::Surface && g.IsSurfaceMine() && member.combat.health > 0 &&
            G::Distance(radius, member.position, door) <= 45)
        {
            Vector2 entry = mine.GetState().entry;
            Vector2 candidate{entry.x + 1, entry.y + (i == 0 ? 1.f : -1.f)};
            if (!mine.Map().IsBlocked(candidate))
            {
                ChangeOwner(i, CompanionPlace::Mine, MinePoint(candidate));
            }
        }
        if (member.place == CompanionPlace::Surface && !g.GetState().aircraft.mounted &&
            !g.GetState().car.mounted && field.IsActive() &&
            G::Distance(radius, member.position, planet->Region("frontier").access.position) < 240)
        {
            auto local = G::ToLocal(Frame(CompanionPlace::Frontier), member.position, radius);
            const double x = game::kFrontierEntry.x + local.x / 2, y = game::kFrontierEntry.y + local.y / 2;
            if (x >= 0 && y >= 0 && x < game::kFrontierWidth && y < game::kFrontierHeight)
            {
                ChangeOwner(i, CompanionPlace::Frontier, member.position);
            }
        }
        bool simulated = (member.place == CompanionPlace::Mine && g.IsSurfaceMine()) ||
                         (member.place == CompanionPlace::Frontier && field.IsActive());
        if (simulated)
        {
            continue;
        }
        if (seconds <= 0)
        {
            member.walking = false;
            continue;
        }
        auto &combat = member.combat;
        combat.pistol.Update(seconds);
        combat.cooldown = (std::max)(0.f, combat.cooldown - seconds);
        combat.hitGrace = (std::max)(0.f, combat.hitGrace - seconds);
        combat.muzzleFlash = 0;
        combat.engaged = combat.evading = false;
        combat.teamwork = {};
        const bool remembered = combat.threat.Known();
        combat.threat.Advance(seconds);
        if (remembered && !combat.threat.Known())
        {
            profiling::Count(profiling::Counter::NpcMemoriesExpired);
        }
        combat.threat.Observe(false, ai::PerceptionSettings::kCombatMemorySeconds);
        member.walking = false;
        if (combat.health <= 0)
        {
            combat.threat.Forget();
            member.threatPosition.reset();
            combat.downedSeconds = (std::max)(0.f, combat.downedSeconds - seconds);
            if (combat.downedSeconds <= 0)
            {
                combat.health = 50;
                combat.hitGrace = 3;
            }
            continue;
        }
        if (member.place == CompanionPlace::Mine)
        {
            auto position = MineLocal(member.position);
            const auto entry = mine.GetState().entry;
            if (Game::Distance(position, entry) <= 1.8f)
            {
                auto frame = G::Frame(door);
                auto candidate = G::Advance(frame, (i == 0 ? -2. : 2.), -2., radius).origin;
                if (Clear(candidate, int(i)))
                {
                    candidate.altitudeMeters = g.Surface()->Stream().Contact(candidate).heightMeters;
                    ChangeOwner(i, CompanionPlace::Surface, candidate);
                }
            }
            else
            {
                // Only two actors; cache a path until its end rather than rerunning a map search per frame.
                auto &s = mine.GetState();
                auto &route = i == 0 ? s.riaRoute : s.kain.route;
                auto &index = i == 0 ? s.riaRouteIndex : s.kain.routeIndex;
                if (!route.empty() && Game::Distance(route.back(), entry) > .1f)
                {
                    route.clear();
                    index = 0;
                    routeCooldown[i] = 0;
                }
                if (index >= route.size() && routeCooldown[i] <= 0)
                {
                    route = mine.Map().FindRoute(position, entry);
                    index = 0;
                    routeCooldown[i] = .8f;
                }
                if (index < route.size())
                {
                    auto next = route[index];
                    float d = Game::Distance(position, next), step = (std::min)(4.f * seconds, d);
                    if (d > .001f)
                    {
                        const float yaw = std::atan2(next.y - position.y, next.x - position.x);
                        auto frame = Frame(CompanionPlace::Mine);
                        member.heading =
                            G::Unit({frame.right.x * std::cos(yaw) + frame.forward.x * std::sin(yaw),
                                     frame.right.y * std::cos(yaw) + frame.forward.y * std::sin(yaw),
                                     frame.right.z * std::cos(yaw) + frame.forward.z * std::sin(yaw)});
                        position = {position.x + (next.x - position.x) * step / d,
                                    position.y + (next.y - position.y) * step / d};
                        member.position = MinePoint(position);
                        member.walking = true;
                        member.motion.Update({}, {step, 0}, seconds);
                    }
                    if (d <= step + .01f)
                    {
                        ++index;
                    }
                }
            }
            continue;
        }
        const auto &aircraft = g.GetState().aircraft;
        const bool waitingForPilot = aircraft.mounted && aircraft.position;
        // Surface companion support: revive a downed teammate on the surface before following.
        const size_t otherIdx = 1 - i;
        auto &other = state.members[otherIdx];
        const bool aidingTeammate = !waitingForPilot && !g.IsSurfaceMine() && other.joined &&
                                    other.place == CompanionPlace::Surface && other.combat.health <= 0 &&
                                    G::Distance(radius, member.position, other.position) < 28.;
        if (aidingTeammate)
        {
            const double aidDist = G::Distance(radius, member.position, other.position);
            member.combat.support.task = ai::SupportTask::Aid;
            if (aidDist <= 2.4)
            {
                member.combat.support.performing = true;
                member.combat.support.progressSeconds += seconds;
                if (member.combat.support.progressSeconds >= 2.5f)
                {
                    other.combat.health = 50;
                    other.combat.downedSeconds = 0;
                    member.combat.support = {};
                    profiling::Count(profiling::Counter::NpcSupportAids);
                    g.ShowNotice("동료 구조 / " + std::string(i == 0 ? "리아가 카인을" : "카인이 리아를") +
                                 " 현장 응급 처치했습니다.");
                }
                continue;
            }
        }
        else if (member.combat.support.task == ai::SupportTask::Aid)
        {
            member.combat.support = {};
        }
        auto target = aidingTeammate      ? other.position
                      : waitingForPilot   ? *aircraft.position
                      : g.IsSurfaceMine() ? door
                                          : g.Surface()->Pose().origin;
        // During active combat, take tactical flank spacing around the player instead of clumping.
        if (!aidingTeammate && !waitingForPilot && !g.IsSurfaceMine() &&
            CivicJustice::State().wanted > 0 && CivicJustice::State().identified)
        {
            const double flankAngle = double(g.GetState().facingYaw) + (i == 0 ? 1.25 : -1.25);
            target = G::Advance(g.Surface()->Pose(), std::cos(flankAngle) * 3.4, std::sin(flankAngle) * 3.4,
                                radius)
                         .origin;
        }
        const double distance = G::Distance(radius, member.position, target);
        const double aircraftClearance = PlayerAircraft::RadiusMeters() + 1;
        const double stopDistance = aidingTeammate ? 1.8 : (i == 0 ? 3.2 : 4.8);
        if (waitingForPilot)
        {
            member.motion.following = false;
        }
        if (waitingForPilot ? (distance >= aircraftClearance ||
                               std::abs(member.position.altitudeMeters - target.altitudeMeters) > 3)
                            : !member.motion.Follow(float(distance / 2), float(stopDistance / 2)))
        {
            member.motion.Update({}, {}, seconds);
            continue;
        }
        auto frame = G::Frame(member.position);
        // Scale companion catch-up speed when player rides the Jet Bike so companions never get stranded
        // 300m behind en route to Ordin Mine or Halo Plaza.
        const double maxSpeed = (g.GetState().isBikeMounted && !waitingForPilot && distance > 12.)
                                    ? 24.
                                    : (distance > 35. && !waitingForPilot ? 16. : 8.);
        double angle = std::atan2(G::Dot(target.normal, frame.forward), G::Dot(target.normal, frame.right)),
               step = (std::min)(maxSpeed * seconds,
                                 waitingForPilot ? aircraftClearance - distance : distance - stopDistance);
        if (waitingForPilot)
        {
            angle += G::Pi;
        }
        // Bounded steps and steering check local obstacles without per-frame global pathfinding.
        // Only accept a lateral sidestep if it actually makes progress toward the goal so companions
        // never pace in place against walls/vehicles with walking animation stuck on.
        bool stepped = false;
        for (double turn : {0., -.45, .45, -.9, .9, -G::Pi / 2, G::Pi / 2})
        {
            auto candidate =
                G::Advance(frame, std::cos(angle + turn) * step, std::sin(angle + turn) * step, radius)
                    .origin;
            const double candDist = G::Distance(radius, candidate, target);
            const bool makesProgress = waitingForPilot ? (candDist > distance + step * .15)
                                                       : (candDist < distance - step * .15);
            if (!makesProgress && std::abs(turn) > .5)
            {
                continue;
            }
            const bool leavingAircraft = waitingForPilot &&
                                         aircraft.Contains(*g.Surface(), member.position, .4) &&
                                         candDist > distance;
            if (Clear(candidate, int(i), leavingAircraft))
            {
                candidate.altitudeMeters = g.Surface()->Stream().Contact(candidate).heightMeters;
                member.heading = G::Unit(
                    {frame.right.x * std::cos(angle + turn) + frame.forward.x * std::sin(angle + turn),
                     frame.right.y * std::cos(angle + turn) + frame.forward.y * std::sin(angle + turn),
                     frame.right.z * std::cos(angle + turn) + frame.forward.z * std::sin(angle + turn)});
                member.position = candidate;
                member.walking = true;
                member.motion.Update({}, {float(step / 2), 0}, seconds);
                stepped = true;
                break;
            }
        }
        if (!stepped)
        {
            member.walking = false;
            member.motion.Update({}, {}, seconds);
        }
    }
    Publish();
}
InteractionTarget PlanetParty::Nearby(float *distance) const
{
    auto &g = Game::Get();
    InteractionTarget result = InteractionTarget::None;
    double best = 3.8;
    for (size_t i = 0; planet && i < state.members.size(); ++i)
    {
        const auto &m = state.members[i];
        if (m.joined && m.place == CompanionPlace::Surface && m.combat.health > 0)
        {
            double d = world::SurfaceGeometry::Distance(planet->terrain.Planet().radiusMeters, m.position,
                                                        g.Surface()->Pose().origin);
            if (d < best)
            {
                best = d;
                result = i == 0 ? InteractionTarget::Lia : InteractionTarget::Kain;
            }
        }
    }
    if (distance)
    {
        *distance = result == InteractionTarget::None ? 1000000.f : float(best / 2);
    }
    return result;
}
std::array<bool, 2> PlanetParty::NearbyTravelers() const
{
    std::array<bool, 2> result = {};
    auto &g = Game::Get();
    for (size_t i = 0; planet && i < state.members.size(); ++i)
    {
        const auto &m = state.members[i];
        result[i] = m.joined && m.place != CompanionPlace::Mine && m.combat.health > 0 &&
                    world::SurfaceGeometry::Distance(planet->terrain.Planet().radiusMeters, m.position,
                                                     g.Surface()->Pose().origin) <= 12;
    }
    return result;
}
void PlanetParty::Arrive(const std::array<bool, 2> &travelers)
{
    auto &g = Game::Get();
    for (size_t i = 0; planet && i < travelers.size(); ++i)
    {
        if (!travelers[i])
        {
            continue;
        }
        bool placed = false;
        // Prefer flanking and rear offsets over directly in front (+X) so arriving companions
        // do not immediately block the player's forward path or mounted vehicle.
        const unsigned order0[8] = {2, 6, 3, 5, 4, 1, 7, 0};
        const unsigned order1[8] = {6, 2, 5, 3, 4, 7, 1, 0};
        const unsigned *order = (i % 2 == 0) ? order0 : order1;
        auto tryRing = [&](unsigned ring) {
            for (unsigned step = 0; step < 8; ++step)
            {
                const unsigned j = order[step];
                auto candidate = world::SurfaceGeometry::Advance(
                                     g.Surface()->Pose(), ring * std::cos(j * world::SurfaceGeometry::Pi / 4),
                                     ring * std::sin(j * world::SurfaceGeometry::Pi / 4),
                                     planet->terrain.Planet().radiusMeters)
                                     .origin;
                if (Clear(candidate, int(i)))
                {
                    candidate.altitudeMeters = g.Surface()->Stream().Contact(candidate).heightMeters;
                    ChangeOwner(i, CompanionPlace::Surface, candidate);
                    placed = true;
                    return;
                }
            }
        };
        for (unsigned ring = 2; ring <= 8 && !placed; ++ring)
        {
            tryRing(ring);
        }
        if (!placed)
        {
            tryRing(1);
            for (unsigned ring = 9; ring <= 12 && !placed; ++ring)
            {
                tryRing(ring);
            }
        }
        if (!placed)
        {
            const double angle = (i == 0 ? 0.5 : -0.5) * world::SurfaceGeometry::Pi;
            auto fallback = world::SurfaceGeometry::Advance(
                                g.Surface()->Pose(), 1.6 * std::cos(angle), 1.6 * std::sin(angle),
                                planet->terrain.Planet().radiusMeters)
                                .origin;
            fallback.altitudeMeters = g.Surface()->Stream().Contact(fallback).heightMeters;
            ChangeOwner(i, CompanionPlace::Surface, fallback);
        }
    }
    Publish();
}
void PlanetParty::Validate(const PlanetPartyState &value, const world::PlanetDefinition &definition)
{
    using G = world::SurfaceGeometry;
    if (!value.worldKey.empty() &&
        value.worldKey != world::WorldIdentity::ContentKey(definition, "overworld", "party_v1"))
    {
        throw std::runtime_error("동료 기록의 행성이 다릅니다.");
    }
    for (const auto &m : value.members)
    {
        if (!m.joined)
        {
            continue;
        }
        if (!definition.storyPlanet || value.worldKey.empty() || unsigned(m.place) > 2 ||
            m.combat.health < 0 || m.combat.health > 100 || !std::isfinite(m.combat.downedSeconds) ||
            m.combat.downedSeconds < 0 || m.combat.downedSeconds > 120 || !std::isfinite(m.heading.x) ||
            !std::isfinite(m.heading.y) || !std::isfinite(m.heading.z) ||
            std::abs(G::Dot(m.heading, m.heading) - 1) > .01)
        {
            throw std::runtime_error("저장된 동료 상태가 올바르지 않습니다.");
        }
        for (float timer : {m.combat.cooldown, m.combat.hitGrace})
        {
            if (!std::isfinite(timer) || timer < 0 || timer > 120)
            {
                throw std::runtime_error("동료의 전투 대기 시간이 올바르지 않습니다.");
            }
        }
        if (!std::isfinite(m.combat.aimYaw))
        {
            throw std::runtime_error("동료의 조준 방향이 올바르지 않습니다.");
        }
        G::Validate(m.position);
    }
}

namespace
{
Vector2 Add(Vector2 a, Vector2 b)
{
    return {a.x + b.x, a.y + b.y};
}
Vector2 Sub(Vector2 a, Vector2 b)
{
    return {a.x - b.x, a.y - b.y};
}
Vector2 Mul(Vector2 a, float s)
{
    return {a.x * s, a.y * s};
}
float Dot(Vector2 a, Vector2 b)
{
    return a.x * b.x + a.y * b.y;
}
float Cross(Vector2 a, Vector2 b)
{
    return a.x * b.y - a.y * b.x;
}
Vector2 Unit(Vector2 v)
{
    return Mul(v, 1.f / (std::max)(.001f, std::sqrt(Dot(v, v))));
}
TrafficTurn ClassifyTurn(Vector2 in, Vector2 out)
{
    return Dot(in, out) > .82f   ? TrafficTurn::Straight
           : Cross(in, out) <= 0 ? TrafficTurn::Left
                                 : TrafficTurn::Right;
}
float SegmentDistance(Vector2 p, Vector2 a, Vector2 b)
{
    auto d = Sub(b, a);
    return Game::Distance(
        p, Add(a, Mul(d, Game::Clamp(Dot(Sub(p, a), d) / (std::max)(.0001f, Dot(d, d)), 0, 1))));
}
Vector2 Bezier(Vector2 a, Vector2 c, Vector2 d, Vector2 b, float t)
{
    float s = 1 - t;
    return Add(Add(Mul(a, s * s * s), Mul(c, 3 * s * s * t)), Add(Mul(d, 3 * s * t * t), Mul(b, t * t * t)));
}
Vector2 TurnPoint(const TrafficVehicle &car, float t)
{
    const auto &net = RoadNetwork::Get();
    const auto &in = net.lanes[car.lane], &out = net.lanes[car.nextLane];
    const float dot = Dot(in.direction, out.direction);
    const float chord = Game::Distance(in.end, out.start);
    // Quarter-circle control points match the native 90-degree road module's lane arcs.
    float handle = chord * (std::fabs(dot) < .001f ? .3905243f
                            : dot > .99f           ? 1.f / 3
                            : dot < -.8f           ? 2.f / 3
                                                   : .45f);
    return Bezier(in.end, Add(in.end, Mul(in.direction, handle)), Sub(out.start, Mul(out.direction, handle)),
                  out.start, t);
}
bool Signalized(const RoadJunction &j)
{
    const auto &net = RoadNetwork::Get();
    int roads = 0, last = -1;
    for (int lane : j.outgoing)
    {
        if (net.lanes[lane].road != last)
        {
            ++roads;
            last = net.lanes[lane].road;
        }
    }
    return roads >= 3;
}
} // namespace

// ============================================================================
// RoadNetwork — split every crossing so geometry and vehicle routes agree
// ============================================================================
const RoadNetwork &RoadNetwork::Get()
{
    static const RoadNetwork network;
    return network;
}
RoadNetwork::RoadNetwork()
{
    struct Source
    {
        Vector2 a, b;
        int lanes;
        float speed, heightA, heightB;
    };
    std::vector<Source> sources;
    auto add = [&](Vector2 a, Vector2 b, int lanes, float speed, float heightA = 0, float heightB = 0) {
        sources.push_back({a, b, lanes, speed, heightA, heightB});
    };
    // Streets are the primary plan: one collector with spaced T junctions, then local access loops.
    // No automatic nearby-node welding: a short link must be redesigned, never folded into a mega-junction.
    for (int city = 0; city < Overworld::kCityCount; ++city)
    {
        auto center = Overworld::Cities()[city].center;
        auto p = [center](float x, float y) { return Add(center, {x, y}); };
        int collector = city <= 1 || city == 4 ? 4 : 2;
        add(p(-90, -17), p(60, -17), collector, 6);
        add(p(-32, -17), p(-32, 32), 2, 3.5f);
        add(p(30, -17), p(30, 32), 2, 3.5f);
        add(p(-32, 32), p(30, 32), 2, 3.5f);
        add(p(-32, 10), p(30, 10), 2, 3);
        add(p(-12, 10), p(-12, 32), 2, 3);
    }
    // Four independent regional portals preserve the scattered city positions without funneling all
    // traffic through one intersection. Narrow two-lane links remain subordinate to local collectors.
    auto cinder = Overworld::Cities()[1].center;
    add({60, -17}, {128, -17}, 2, 8);
    add({128, -17}, {180, -17}, 2, 8);
    add({180, -17}, Add(cinder, {-90, -17}), 2, 8);
    add({128, -17}, Overworld::kMineEntrance, 2, 4);
    auto south = Overworld::Cities()[2].center;
    add({30, 32}, {30, 100}, 2, 5);
    add({30, 100}, {48, 103.5f}, 2, 5);
    add({30, 100}, {-40, 150}, 2, 8);
    add({-40, 150}, Add(south, {-90, -17}), 2, 8);
    auto west = Overworld::Cities()[3].center;
    add({-90, -17}, {-155, -70}, 2, 8);
    add({-155, -70}, Add(west, {60, -17}), 2, 8);
    auto north = Overworld::Cities()[4].center;
    add({-60, -17}, {-60, -75}, 2, 5);
    add({-60, -75}, {48, -103.5f}, 2, 7);
    add({48, -103.5f}, Add(north, {-90, -17}), 2, 8);
    // Eight-metre clearance over the eastern collector. The 110 m ramps keep the usable driving grade below
    // 9%. The crossing at (48,-17) has no graph node: traffic above and below is independent.
    add({48, -103.5f}, {48, -45}, 2, 6, 0, 4.2f);
    add({48, -45}, {48, 45}, 2, 7, 4.2f, 4.2f);
    add({48, 45}, {48, 103.5f}, 2, 6, 4.2f, 0);
    auto halo = Overworld::Cities()[0].center;
    for (int city = 1; city < Overworld::kCityCount; ++city)
    {
        auto c = Overworld::Cities()[city].center;
        auto airDirection = Unit(Sub(c, halo));
        Vector2 airNormal = {-airDirection.y, airDirection.x};
        auto hub = Add(halo, {0, 8});
        airCorridors.push_back({Sub(hub, Mul(airDirection, 28)),
                                Add(Add(hub, Mul(airDirection, 30)), Mul(airNormal, 12)), Add(c, {12, 8}),
                                8.f + city * 3.f});
    }
    std::vector<std::vector<float>> cuts(sources.size(), {0, 1});
    for (size_t i = 0; i < sources.size(); ++i)
    {
        for (size_t j = i + 1; j < sources.size(); ++j)
        {
            auto r = Sub(sources[i].b, sources[i].a), s = Sub(sources[j].b, sources[j].a);
            float denominator = Cross(r, s);
            if (std::fabs(denominator) < .001f)
            {
                continue;
            }
            auto delta = Sub(sources[j].a, sources[i].a);
            float t = Cross(delta, s) / denominator, u = Cross(delta, r) / denominator;
            if (t >= -.0001f && t <= 1.0001f && u >= -.0001f && u <= 1.0001f)
            {
                float hi = sources[i].heightA + (sources[i].heightB - sources[i].heightA) * t;
                float hj = sources[j].heightA + (sources[j].heightB - sources[j].heightA) * u;
                if (std::fabs(hi - hj) < .05f)
                {
                    cuts[i].push_back(Game::Clamp(t, 0, 1));
                    cuts[j].push_back(Game::Clamp(u, 0, 1));
                }
            }
        }
    }
    auto node = [&](Vector2 p, float height) {
        for (size_t i = 0; i < junctions.size(); ++i)
        {
            if (Game::Distance(p, junctions[i].position) < .12f &&
                std::fabs(height - junctions[i].altitude) < .05f)
            {
                return int(i);
            }
        }
        junctions.push_back({p, 3, {}, height});
        return int(junctions.size() - 1);
    };
    for (size_t i = 0; i < sources.size(); ++i)
    {
        auto &split = cuts[i];
        std::sort(split.begin(), split.end());
        for (size_t j = 1; j < split.size(); ++j)
        {
            auto a = Add(sources[i].a, Mul(Sub(sources[i].b, sources[i].a), split[j - 1]));
            auto b = Add(sources[i].a, Mul(Sub(sources[i].b, sources[i].a), split[j]));
            if (Game::Distance(a, b) < .2f)
            {
                continue;
            }
            auto height = [&](float t) {
                return sources[i].heightA + (sources[i].heightB - sources[i].heightA) * t;
            };
            int from = node(a, height(split[j - 1])), to = node(b, height(split[j]));
            if (from == to)
            {
                continue;
            }
            roads.push_back({from, to, sources[i].lanes, sources[i].speed});
        }
    }
    std::vector<int> remap(junctions.size(), -1);
    std::vector<RoadJunction> compact;
    for (const auto &r : roads)
    {
        for (int node : {r.from, r.to})
        {
            if (remap[node] < 0)
            {
                remap[node] = int(compact.size());
                compact.push_back(junctions[node]);
            }
        }
    }
    for (auto &r : roads)
    {
        r.from = remap[r.from];
        r.to = remap[r.to];
    }
    junctions.swap(compact);
    TransitLayout::ConfigureJunctions(*this);
    for (size_t i = 0; i < roads.size(); ++i)
    {
        const auto &road = roads[i];
        for (int direction = 0; direction < 2; ++direction)
        {
            int from = direction ? road.to : road.from, to = direction ? road.from : road.to;
            auto d = Unit(Sub(junctions[to].position, junctions[from].position));
            Vector2 right = RightOf(d);
            for (int slot = 0; slot < road.lanes / 2; ++slot)
            {
                auto offset = Mul(right, (slot + .5f) * kLaneWidth);
                auto start = Add(Add(junctions[from].position, Mul(d, junctions[from].radius)), offset);
                auto end = Add(Sub(junctions[to].position, Mul(d, junctions[to].radius)), offset);
                junctions[from].outgoing.push_back(int(lanes.size()));
                lanes.push_back(
                    {int(i), from, to, slot, start, end, d, Game::Distance(start, end), road.speedLimit});
            }
        }
    }
    // Broad phase shared by collision, zoning and pedestrian graph construction.
    auto insert = [&](Vector2 a, Vector2 b, int index, bool junction) {
        for (int x = int(std::floor((std::min)(a.x, b.x) / 16));
             x <= int(std::floor((std::max)(a.x, b.x) / 16)); ++x)
        {
            for (int y = int(std::floor((std::min)(a.y, b.y) / 16));
                 y <= int(std::floor((std::max)(a.y, b.y) / 16)); ++y)
            {
                (junction ? cells[{x, y}].junctions : cells[{x, y}].roads).push_back(index);
            }
        }
    };
    for (size_t i = 0; i < roads.size(); ++i)
    {
        auto a = junctions[roads[i].from].position, b = junctions[roads[i].to].position;
        insert({(std::min)(a.x, b.x) - 8, (std::min)(a.y, b.y) - 8},
               {(std::max)(a.x, b.x) + 8, (std::max)(a.y, b.y) + 8}, int(i), false);
    }
    for (size_t i = 0; i < junctions.size(); ++i)
    {
        auto p = junctions[i].position;
        float r = junctions[i].radius + 12;
        insert({p.x - r, p.y - r}, {p.x + r, p.y + r}, int(i), true);
    }
}
bool RoadNetwork::Contains(Vector2 position, float margin) const
{
    auto roadContains = [&](int index) {
        const auto &road = roads[index];
        auto a = junctions[road.from].position, b = junctions[road.to].position;
        auto direction = Unit(Sub(b, a));
        auto start = Add(a, Mul(direction, junctions[road.from].radius));
        float span = Game::Distance(a, b) - junctions[road.from].radius - junctions[road.to].radius;
        auto offset = Sub(position, start);
        float along = Dot(offset, direction);
        if (RoadElevation(index, along / span) > 1.4f)
        {
            return false; // Keep low ramp mouths reserved; the clear span can be walked below.
        }
        return along >= -margin && along <= span + margin &&
               std::fabs(Cross(offset, direction)) <= road.lanes * kLaneWidth * .5f + margin;
    };
    if (margin <= 2)
    {
        auto found = cells.find({int(std::floor(position.x / 16)), int(std::floor(position.y / 16))});
        if (found == cells.end())
        {
            return false;
        }
        for (int road : found->second.roads)
        {
            if (roadContains(road))
            {
                return true;
            }
        }
        for (int junction : found->second.junctions)
        {
            if (junctions[junction].altitude < .1f &&
                TransitLayout::ContainsJunction(junction, position, margin))
            {
                return true;
            }
        }
    }
    else
    {
        for (size_t i = 0; i < roads.size(); ++i)
        {
            if (roadContains(int(i)))
            {
                return true;
            }
        }
        for (size_t i = 0; i < junctions.size(); ++i)
        {
            if (junctions[i].altitude < .1f && TransitLayout::ContainsJunction(int(i), position, margin))
            {
                return true;
            }
        }
    }
    return false;
}
Vector2 RoadNetwork::LanePosition(int lane, float distance) const
{
    return Add(lanes[lane].start, Mul(lanes[lane].direction, Game::Clamp(distance, 0, lanes[lane].length)));
}
bool RoadNetwork::ContainsFootprint(Vector2 position, float margin) const
{
    for (const auto &road : roads)
    {
        auto a = junctions[road.from].position, b = junctions[road.to].position;
        if (SegmentDistance(position, a, b) <= road.lanes * kLaneWidth * .5f + margin)
        {
            return true;
        }
    }
    for (size_t j = 0; j < junctions.size(); ++j)
    {
        if (TransitLayout::ContainsJunction(int(j), position, margin))
        {
            return true;
        }
    }
    return false;
}
float RoadNetwork::RoadElevation(int index, float fraction) const
{
    const auto &road = roads[index];
    float t = Game::Clamp(fraction, 0, 1);
    const float a = junctions[road.from].altitude, b = junctions[road.to].altitude;
    if (std::fabs(a - b) > .1f)
    {
        // The delivered 110m ramp has 16m parabolic end curves and 78m constant grade.
        // Its actual surface is faceted at 0.5m authoring intervals: interpolate those
        // same heights so wheels cannot sink into the authored vertical curves.
        auto profile = [](float x) {
            constexpr float grade = 8.4f / 94.f;
            return x < 16   ? grade * x * x / 32
                   : x > 94 ? 8.4f - grade * (110 - x) * (110 - x) / 32
                            : grade * (x - 8);
        };
        float x = t * 110, low = std::floor(x * 2) * .5f;
        t = (profile(low) + (profile((std::min)(110.f, low + .5f)) - profile(low)) * (x - low) * 2) / 8.4f;
    }
    return a + (b - a) * t;
}
bool RoadNetwork::ContainsSurface(Vector2 position, float height, float margin) const
{
    for (size_t index = 0; index < roads.size(); ++index)
    {
        const auto &r = roads[index];
        auto a = junctions[r.from].position, b = junctions[r.to].position, d = Unit(Sub(b, a));
        a = Add(a, Mul(d, junctions[r.from].radius));
        b = Sub(b, Mul(d, junctions[r.to].radius));
        float span = Game::Distance(a, b), along = Dot(Sub(position, a), d);
        if (along >= -margin && along <= span + margin &&
            std::fabs(Cross(Sub(position, a), d)) <= r.lanes * kLaneWidth * .5f + margin &&
            std::fabs(RoadElevation(int(index), along / span) - height) < .15f)
        {
            return true;
        }
    }
    for (size_t j = 0; j < junctions.size(); ++j)
    {
        if (std::fabs(junctions[j].altitude - height) < .15f &&
            TransitLayout::ContainsJunction(int(j), position, margin))
        {
            return true;
        }
    }
    return false;
}
float RoadNetwork::DriveElevation(Vector2 position, float previousHeight) const
{
    float result = 0, best = 10000;
    for (size_t index = 0; index < roads.size(); ++index)
    {
        const auto &road = roads[index];
        auto a = junctions[road.from].position, b = junctions[road.to].position, d = Unit(Sub(b, a));
        a = Add(a, Mul(d, junctions[road.from].radius));
        b = Sub(b, Mul(d, junctions[road.to].radius));
        float t = Game::Clamp(Dot(Sub(position, a), Sub(b, a)) / Dot(Sub(b, a), Sub(b, a)), 0, 1);
        float distance = Game::Distance(position, Add(a, Mul(Sub(b, a), t)));
        float height = RoadElevation(int(index), t);
        if (distance > road.lanes * kLaneWidth * .5f + .2f || std::fabs(height - previousHeight) > .6f)
        {
            continue;
        }
        float score = distance + std::fabs(height - previousHeight) * 8;
        if (score < best)
        {
            best = score;
            result = height;
        }
    }
    for (size_t j = 0; j < junctions.size(); ++j)
    {
        if (std::fabs(junctions[j].altitude - previousHeight) < .6f &&
            TransitLayout::ContainsJunction(int(j), position, 0) && best > 1)
        {
            return junctions[j].altitude;
        }
    }
    return result;
}
bool RoadNetwork::CanTurn(int index, TrafficTurn turn) const
{
    const auto &lane = lanes[index];
    bool straight = false, left = false, right = false;
    int arms = 0;
    for (int outIndex : junctions[lane.to].outgoing)
    {
        const auto &out = lanes[outIndex];
        if (out.slot == 0)
        {
            ++arms;
        }
        if (out.road == lane.road)
        {
            continue;
        }
        auto direction = ClassifyTurn(lane.direction, out.direction);
        straight |= direction == TrafficTurn::Straight;
        left |= direction == TrafficTurn::Left;
        right |= direction == TrafficTurn::Right;
    }
    if (arms == 1)
    {
        return turn == TrafficTurn::Left;
    }
    bool exists = turn == TrafficTurn::Straight ? straight : turn == TrafficTurn::Left ? left : right;
    if (!exists)
    {
        return false;
    }
    if (arms == 2 || turn == TrafficTurn::Straight)
    {
        return true;
    }
    int count = roads[lane.road].lanes / 2;
    if (turn == TrafficTurn::Left)
    {
        return lane.slot == 0 || (!straight && (!right || lane.slot < count - 1));
    }
    return lane.slot == count - 1 || (!straight && !left);
}

Vector2 RoadNetwork::RightOf(Vector2 direction)
{
    // The screen's downward Y axis makes this the displayed driver's right.
    return {-direction.y, direction.x};
}
bool RoadNetwork::IsSignalized(int junction) const
{
    return junction >= 0 && junction < int(junctions.size()) && Signalized(junctions[junction]);
}
int RoadNetwork::SignalAxis(int index, int atJunction) const
{
    const auto &lane = lanes[index];
    const auto &junction = junctions[atJunction < 0 ? lane.to : atJunction];
    int reference = junction.outgoing.front();
    for (int candidate : junction.outgoing)
    {
        if (roads[lanes[candidate].road].lanes > roads[lanes[reference].road].lanes)
        {
            reference = candidate;
        }
    }
    return std::fabs(Dot(lane.direction, lanes[reference].direction)) >= .7071f ? 0 : 1;
}

// ============================================================================
// TrafficSystem — simulation is bounded; rendering never advances vehicle state
// ============================================================================
TrafficSystem &Overworld::Traffic()
{
    if (auto cities = Game::Get().SurfaceCities())
    {
        if (auto active = cities->ActiveTraffic())
        {
            return *active;
        }
    }
    static TrafficSystem traffic;
    return traffic;
}
bool TrafficSystem::CoreLane(int index, int city)
{
    const auto &net = RoadNetwork::Get();
    if (city < -1 || city >= Overworld::kCityCount || index < 0 || size_t(index) >= net.lanes.size())
    {
        return false;
    }
    if (city == -1)
    {
        return true;
    }
    const auto &lane = net.lanes[size_t(index)];
    auto center = Overworld::Cities()[size_t(city)].center;
    const auto &a = net.junctions[size_t(lane.from)], &b = net.junctions[size_t(lane.to)];
    return a.altitude == 0 && b.altitude == 0 && Game::Distance(a.position, center) <= 110 &&
           Game::Distance(b.position, center) <= 110;
}
void TrafficSystem::SetCityFilter(int city)
{
    if (city < -1 || city >= Overworld::kCityCount)
    {
        throw std::invalid_argument("Invalid traffic city");
    }
    cityFilter = city;
    Reset();
}
unsigned int TrafficSystem::Random()
{
    randomState ^= randomState << 13;
    randomState ^= randomState >> 17;
    randomState ^= randomState << 5;
    return randomState;
}
void TrafficSystem::Reset()
{
    vehicles.clear();
    const auto &net = RoadNetwork::Get();
    signals.assign(net.junctions.size(), {});
    randomState = 0x71b39a5u;
    nextId = 0;
    accumulator = spawnTimer = impactCooldown = 0;
    for (size_t i = 0; i < signals.size(); ++i)
    {
        // CQ-04B: Green Wave arterial coordination along each city's main collector axis
        // instead of arbitrary i % 4 phase scattering.
        const auto pos = net.junctions[i].position;
        const float offset = std::fmod(std::fabs(pos.x) * .16f, 10.f);
        signals[i].phase =
            (std::fabs(std::fmod(pos.y + 17.f, 100.f)) < 6.f) ? SignalPhase::MainThrough
                                                              : static_cast<SignalPhase>(int(i % 4) * 3);
        signals[i].elapsed = (signals[i].phase == SignalPhase::MainThrough) ? offset : 0.f;
    }
}
bool TrafficSystem::OutsideView(Vector2 p, Vector2 camera, float padding, float altitude)
{
    const float width = WorldCamera::LogicalWidth();
    Vector2 screen = WorldCamera::ToViewport(
        {width * .5f + (p.x - p.y - camera.x + camera.y) * 36,
         kCanvasHeight * .57f + (p.x + p.y - camera.x - camera.y) * WorldCamera::IsoYScale() -
             altitude * WorldCamera::IsoZScale()});
    return screen.x < -padding || screen.x > width + padding || screen.y < -padding ||
           screen.y > kCanvasHeight + padding;
}
Vector2 TrafficSystem::RenderPosition(size_t index) const
{
    const auto &car = vehicles[index];
    return Add(car.previousPosition, Mul(Sub(car.position, car.previousPosition), accumulator * 30));
}
float TrafficSystem::RenderYaw(size_t index) const
{
    const auto &car = vehicles[index];
    return car.previousYaw + std::remainder(car.yaw - car.previousYaw, 2 * kPi) * accumulator * 30;
}
float TrafficSystem::RenderElevation(size_t index) const
{
    const auto &car = vehicles[index];
    const auto &net = RoadNetwork::Get();
    const auto &lane = net.lanes[car.lane];
    if (car.turnDistance >= 0)
    {
        return net.junctions[lane.to].altitude;
    }
    float fraction = car.distance / (std::max)(.001f, lane.length);
    if (lane.from != net.roads[lane.road].from)
    {
        fraction = 1 - fraction;
    }
    return net.RoadElevation(lane.road, fraction);
}
bool VehicleWreck::ShouldRetire(float age, bool hidden, bool grounded, float hiddenSeconds)
{
    return grounded && (age >= RetireSeconds || (hidden && age >= hiddenSeconds));
}
float VehicleWreck::Opacity(float age, bool grounded)
{
    return grounded ? Game::Clamp((RetireSeconds - age) / (RetireSeconds - FadeStartSeconds), 0, 1) : 1;
}
const char *VehicleWreck::Phase(int health, float age, bool grounded)
{
    if (health > 0)
    {
        return "operational";
    }
    if (!grounded)
    {
        return "falling";
    }
    return age >= FadeStartSeconds ? "fading" : "wreck";
}
models::Palette VehicleWreck::Appearance(float opacity)
{
    return {{.12f, .13f, .14f, opacity}, {.17f, .18f, .19f, opacity}, {0, 0, 0, opacity}};
}
double VehicleWreck::Fall(double altitude, float &fallSpeed, double floorHeight, double gravity, float dt)
{
    const double next = altitude - (fallSpeed + .5 * gravity * dt) * dt;
    if (next <= floorHeight)
    {
        fallSpeed = 0;
        return floorHeight;
    }
    fallSpeed += float(gravity * dt);
    return next;
}
bool TrafficSystem::DamageVehicle(std::uint64_t id, int damage, bool playerOwned)
{
    auto car =
        std::find_if(vehicles.begin(), vehicles.end(), [=](const TrafficVehicle &v) { return v.id == id; });
    if (car == vehicles.end() || car->health <= 0 || damage <= 0)
    {
        return false;
    }
    car->health = (std::max)(0, car->health - damage);
    car->hitFlash = .15f;
    const bool report = playerOwned && car->occupied && car->health == 0;
    if (car->health <= 0)
    {
        car->speed = 0;
        car->knockVelocity = {};
        car->knockYawSpeed = 0.f;
        car->reservedFrom = car->reservedTo = -1;
        car->occupied = false;
        auto &ws = Game::Get().GetState();
        const float dist = Game::Distance(car->position, ws.playerPosition);
        if (dist < 28.f)
        {
            const float proximity = 1.f - dist / 28.f;
            ws.AddCameraImpulse({0.f, .06f * proximity}, Game::Clamp(.85f * proximity * proximity + .12f * proximity, .08f, .90f));
        }
    }
    if (Game::Get().SurfaceTraffic())
    {
        Game::Get().SurfaceTraffic()->SyncDamage(*car);
    }
    if (report)
    {
        CivicJustice::Report(Offense::VehicleDestruction, car->position);
    }
    return true;
}
void TrafficSystem::StopForImpact(std::uint64_t id)
{
    auto car =
        std::find_if(vehicles.begin(), vehicles.end(), [=](const TrafficVehicle &v) { return v.id == id; });
    if (car == vehicles.end())
    {
        return;
    }
    car->speed = 0;
    car->impactCooldown = (std::max)(car->impactCooldown, .6f);
}
void TrafficSystem::ApplyImpulse(std::uint64_t id, Vector2 impulseVel, float yawImpulse, float pitchKick,
                                 float rollKick)
{
    auto car =
        std::find_if(vehicles.begin(), vehicles.end(), [=](const TrafficVehicle &v) { return v.id == id; });
    if (car == vehicles.end() || car->health <= 0)
    {
        return;
    }
    car->knockVelocity.x = Game::Clamp(car->knockVelocity.x + impulseVel.x, -9.f, 9.f);
    car->knockVelocity.y = Game::Clamp(car->knockVelocity.y + impulseVel.y, -9.f, 9.f);
    car->knockYawSpeed = Game::Clamp(car->knockYawSpeed + yawImpulse, -3.2f, 3.2f);
    car->pitch = Game::Clamp(car->pitch + pitchKick, -.18f, .18f);
    car->roll = Game::Clamp(car->roll + rollKick, -.18f, .18f);
    car->impactCooldown = (std::max)(car->impactCooldown, .35f);
}
TrafficLight TrafficSystem::Light(int laneIndex, TrafficTurn turn) const
{
    const auto &net = RoadNetwork::Get();
    const auto &lane = net.lanes[laneIndex];
    if (!Allows(laneIndex, turn))
    {
        return TrafficLight::Red;
    }
    if (!Signalized(net.junctions[lane.to]))
    {
        return TrafficLight::Green;
    }
    if (signals.empty())
    {
        return TrafficLight::Red;
    }
    int phase = int(signals[lane.to].phase);
    int axis = net.SignalAxis(laneIndex) * 6;
    int greenPhase = axis + (turn == TrafficTurn::Left ? 3 : 0);
    if (phase == greenPhase)
    {
        return TrafficLight::Green;
    }
    return phase == greenPhase + 1 ? TrafficLight::Amber : TrafficLight::Red;
}
bool TrafficSystem::Allows(int index, TrafficTurn turn) const
{
    const auto &net = RoadNetwork::Get();
    if (cityFilter < 0)
    {
        return net.CanTurn(index, turn);
    }
    if (!CoreLane(index, cityFilter))
    {
        return false;
    }
    const auto &lane = net.lanes[size_t(index)];
    bool straight = false, left = false, right = false;
    int arms = 0;
    for (int outgoing : net.junctions[size_t(lane.to)].outgoing)
    {
        if (!CoreLane(outgoing, cityFilter))
        {
            continue;
        }
        const auto &out = net.lanes[size_t(outgoing)];
        if (out.slot == 0)
        {
            ++arms;
        }
        if (out.road == lane.road)
        {
            continue;
        }
        auto direction = ClassifyTurn(lane.direction, out.direction);
        straight |= direction == TrafficTurn::Straight;
        left |= direction == TrafficTurn::Left;
        right |= direction == TrafficTurn::Right;
    }
    if (arms == 1)
    {
        return turn == TrafficTurn::Left;
    }
    bool exists = turn == TrafficTurn::Straight ? straight : turn == TrafficTurn::Left ? left : right;
    if (!exists)
    {
        return false;
    }
    if (arms == 2 || turn == TrafficTurn::Straight)
    {
        return true;
    }
    int count = net.roads[size_t(lane.road)].lanes / 2;
    return turn == TrafficTurn::Left ? lane.slot == 0 || (!straight && (!right || lane.slot < count - 1))
                                     : lane.slot == count - 1 || (!straight && !left);
}
bool TrafficSystem::HasRightTurnSignal(int lane) const
{
    const auto &net = RoadNetwork::Get();
    return net.IsSignalized(net.lanes[lane].to) && net.roads[net.lanes[lane].road].lanes >= 6;
}
bool TrafficSystem::PedestrianGreen(int junction, int road) const
{
    if (junction < 0 || junction >= int(signals.size()) || signals[junction].phase != SignalPhase::Walk)
    {
        return false;
    }
    const auto &net = RoadNetwork::Get();
    if (!net.IsSignalized(junction))
    {
        return false;
    }
    std::vector<int> arms;
    int width = 0;
    for (int lane : net.junctions[junction].outgoing)
    {
        if (net.lanes[lane].slot != 0)
        {
            continue;
        }
        arms.push_back(lane);
        width = (std::max)(width, net.roads[net.lanes[lane].road].lanes);
    }
    if (road < 0 || width >= 6)
    {
        return true;
    }
    // Local streets serve one crossing per cycle; collectors serve an opposing pair.
    const auto cycle = signals[junction].walkCycle;
    if (width <= 2)
    {
        return net.lanes[arms[cycle % arms.size()]].road == road;
    }
    bool hasAxis[2] = {false, false};
    for (int lane : arms)
    {
        hasAxis[net.SignalAxis(lane, junction)] = true;
    }
    int selected = hasAxis[0] && hasAxis[1] ? int(cycle % 2) : hasAxis[0] ? 0 : 1;
    for (int lane : arms)
    {
        if (net.lanes[lane].road == road)
        {
            return net.SignalAxis(lane, junction) == selected;
        }
    }
    return false;
}
unsigned int TrafficSystem::PedestrianGroups(int junction) const
{
    const auto &net = RoadNetwork::Get();
    unsigned int arms = 0;
    int width = 0;
    bool axes[2] = {false, false};
    for (int lane : net.junctions[junction].outgoing)
    {
        if (net.lanes[lane].slot != 0)
        {
            continue;
        }
        ++arms;
        width = (std::max)(width, net.roads[net.lanes[lane].road].lanes);
        axes[net.SignalAxis(lane, junction)] = true;
    }
    return width >= 6 ? 1 : width <= 2 ? arms : unsigned(axes[0]) + unsigned(axes[1]);
}
int TrafficSystem::CrossingRoad(int junction, Vector2 position) const
{
    const auto &net = RoadNetwork::Get();
    if (junction < 0 || junction >= int(net.junctions.size()))
    {
        return -1;
    }
    int result = -1;
    float best = 1.e9f;
    const auto &j = net.junctions[junction];
    for (int index : j.outgoing)
    {
        const auto &lane = net.lanes[index];
        if (lane.slot != 0)
        {
            continue;
        }
        auto center = Add(j.position, Mul(lane.direction, j.radius + 1.f));
        auto normal = RoadNetwork::RightOf(lane.direction);
        float half = net.roads[lane.road].lanes * RoadNetwork::kLaneWidth * .5f + 1.f;
        float distance =
            SegmentDistance(position, Add(center, Mul(normal, half)), Sub(center, Mul(normal, half)));
        if (distance < best)
        {
            best = distance;
            result = lane.road;
        }
    }
    return result;
}
float TrafficSystem::PhaseDuration(int junction) const
{
    const auto phase = signals.at(size_t(junction)).phase;
    if (phase == SignalPhase::Walk)
    {
        float width = 0;
        const auto &net = RoadNetwork::Get();
        for (int lane : net.junctions[junction].outgoing)
        {
            if (PedestrianGreen(junction, net.lanes[lane].road))
            {
                width = (std::max)(width, net.roads[net.lanes[lane].road].lanes * RoadNetwork::kLaneWidth);
            }
        }
        return (std::max)(8.f, (width + 1.9f) / .5f + 3.f);
    }
    if (phase == SignalPhase::WalkClear)
    {
        return 2;
    }
    // CQ-04B: Realistic Korean signal timing — 10s through, 5s protected left, 3.0s amber, 1.5s all-red clearance.
    if (int(phase) % 3 == 0)
    {
        return int(phase) % 6 == 0 ? 10.f : 5.f;
    }
    return int(phase) % 3 == 1 ? 3.f : 1.5f;
}
bool TrafficSystem::PedestrianFlashing(int junction, int road) const
{
    if (!PedestrianGreen(junction, road))
    {
        return false;
    }
    const float remaining = PhaseDuration(junction) - signals[size_t(junction)].elapsed;
    return remaining <= 4.f;
}
bool TrafficSystem::CanStartCrossing(int junction, float travelSeconds, int road) const
{
    return PedestrianGreen(junction, road) && !PedestrianFlashing(junction, road) &&
           PhaseDuration(junction) - signals[junction].elapsed >= travelSeconds + 1.f;
}
bool TrafficSystem::CrossingOccupied(const GameState &world, int junction) const
{
    if (!world.isBikeMounted)
    {
        const auto &net = RoadNetwork::Get();
        const auto &j = net.junctions[junction];
        for (int index : j.outgoing)
        {
            const auto &lane = net.lanes[index];
            if (lane.slot != 0)
            {
                continue;
            }
            auto center = Add(j.position, Mul(lane.direction, j.radius + 1));
            auto offset = Sub(world.playerPosition, center);
            if (std::fabs(Dot(offset, lane.direction)) <= 1.05f &&
                std::fabs(Cross(offset, lane.direction)) <=
                    net.roads[lane.road].lanes * RoadNetwork::kLaneWidth * .5f + .25f)
            {
                return true;
            }
        }
    }
    return std::any_of(world.residents.begin(), world.residents.end(),
                       [&world, junction, this](const Resident &resident) {
                           if (&resident - world.residents.data() == Overworld::kKainResidentSlot &&
                               game::GameLevels::Chapter().GetState().kainJoined)
                           {
                               return false;
                           }
                           return (cityFilter < 0 || resident.cityIndex == cityFilter) &&
                                  resident.crossingJunction == junction;
                       });
}
int TrafficSystem::NearbyCrossing(Vector2 position) const
{
    const auto &net = RoadNetwork::Get();
    int result = -1;
    float best = 3.2f;
    for (size_t i = 0; i < net.junctions.size(); ++i)
    {
        const auto &j = net.junctions[i];
        if (!Signalized(j))
        {
            continue;
        }
        for (int index : j.outgoing)
        {
            const auto &lane = net.lanes[index];
            auto across = Add(j.position, Mul(lane.direction, j.radius + 1.f));
            Vector2 normal = {-lane.direction.y, lane.direction.x};
            float half = net.roads[lane.road].lanes * RoadNetwork::kLaneWidth * .5f + .7f;
            float distance =
                SegmentDistance(position, Add(across, Mul(normal, half)), Sub(across, Mul(normal, half)));
            if (distance < best)
            {
                best = distance;
                result = int(i);
            }
        }
    }
    return result;
}
bool TrafficSystem::SweptHit(Vector2 from, Vector2 to, float yaw, Vector2 p, float padding)
{
    // Minkowski-expanded vehicle footprint, swept through this fixed simulation step.
    Vector2 direction = {std::cos(yaw), std::sin(yaw)}, side = {-direction.y, direction.x};
    auto a = Sub(p, from), delta = Sub(to, from);
    float minT = 0, maxT = 1;
    for (int axis = 0; axis < 2; ++axis)
    {
        auto basis = axis ? side : direction;
        float extent = (axis ? .58f : 1.45f) + padding;
        float origin = Dot(a, basis), speed = -Dot(delta, basis);
        if (std::fabs(speed) < .00001f)
        {
            if (std::fabs(origin) > extent)
            {
                return false;
            }
            continue;
        }
        float t0 = (-extent - origin) / speed, t1 = (extent - origin) / speed;
        if (t0 > t1)
        {
            std::swap(t0, t1);
        }
        minT = (std::max)(minT, t0);
        maxT = (std::min)(maxT, t1);
        if (minT > maxT)
        {
            return false;
        }
    }
    return true;
}
void TrafficSystem::ChooseExit(TrafficVehicle &car)
{
    const auto &net = RoadNetwork::Get();
    const auto &lane = net.lanes[car.lane];
    std::vector<int> candidates;
    for (int index : net.junctions[lane.to].outgoing)
    {
        if (!CoreLane(index, cityFilter))
        {
            continue;
        }
        const auto &out = net.lanes[index];
        if (out.road == lane.road)
        {
            continue;
        }
        TrafficTurn turn = ClassifyTurn(lane.direction, out.direction);
        if (!Allows(car.lane, turn))
        {
            continue;
        }
        int targetSlot = turn == TrafficTurn::Right && Signalized(net.junctions[lane.to])
                             ? net.roads[out.road].lanes / 2 - 1
                             : (std::min)(lane.slot, net.roads[out.road].lanes / 2 - 1);
        if (out.slot == targetSlot)
        {
            candidates.push_back(index);
        }
    }
    if (candidates.empty())
    {
        // A terminal or a lane drop has a continuous, reserved U-turn; no teleport/wrap.
        for (int index : net.junctions[lane.to].outgoing)
        {
            if (!CoreLane(index, cityFilter))
            {
                continue;
            }
            if (net.lanes[index].road == lane.road && net.lanes[index].slot == 0)
            {
                candidates.push_back(index);
                break;
            }
        }
    }
    car.nextLane = candidates[Random() % candidates.size()];
    const auto &out = net.lanes[car.nextLane];
    car.turn = ClassifyTurn(lane.direction, out.direction);
    car.turnLength = 0;
    auto previous = TurnPoint(car, 0);
    for (int i = 1; i <= 24; ++i)
    {
        auto p = TurnPoint(car, i / 24.f);
        car.turnLength += Game::Distance(p, previous);
        previous = p;
    }
    car.turnLength = (std::max)(.1f, car.turnLength);
}
void TrafficSystem::Populate(const GameState &world)
{
    const auto &net = RoadNetwork::Get();
    float localLength = 0;
    for (const auto &lane : net.lanes)
    {
        if (!CoreLane(int(&lane - net.lanes.data()), cityFilter))
        {
            continue;
        }
        float projection = Dot(Sub(world.playerPosition, lane.start), lane.direction);
        auto nearest =
            net.LanePosition(int(&lane - net.lanes.data()), Game::Clamp(projection, 0, lane.length));
        if (Game::Distance(nearest, world.playerPosition) < 100)
        {
            localLength += (std::min)(lane.length, 120.f);
        }
    }
    const auto desired = (std::min)(kVehicleLimit, size_t((std::max)(12.f, localLength / 22)));
    // Leave queue storage between adjacent junctions; short links are populated only by incoming cars.
    for (int attempt = 0; attempt < 100 && vehicles.size() < desired; ++attempt)
    {
        int laneIndex = int(Random() % net.lanes.size());
        if (!CoreLane(laneIndex, cityFilter))
        {
            continue;
        }
        const auto &lane = net.lanes[laneIndex];
        float projection = Dot(Sub(world.playerPosition, lane.start), lane.direction);
        float distance =
            Game::Clamp(projection + (int(Random() % 181) - 90), 2, (std::max)(2.f, lane.length - 5));
        if (lane.length < 18)
        {
            continue;
        }
        auto p = net.LanePosition(laneIndex, distance);
        float range = Game::Distance(p, world.playerPosition);
        float fraction = distance / lane.length;
        if (lane.from != net.roads[lane.road].from)
        {
            fraction = 1 - fraction;
        }
        float height = net.RoadElevation(lane.road, fraction);
        if (range < 28 || range > 100 || !OutsideView(p, world.cameraPosition, 240, height) ||
            !OutsideView(p, world.playerPosition, 240, height))
        {
            continue;
        }
        bool crowded = false;
        for (const auto &car : vehicles)
        {
            if (Game::Distance(p, car.position) < 7 || (car.reservedTo == laneIndex && distance < 7))
            {
                crowded = true;
                break;
            }
        }
        if (crowded)
        {
            continue;
        }
        TrafficVehicle car;
        car.id = nextId++;
        car.lane = laneIndex;
        car.distance = distance;
        car.position = car.previousPosition = p;
        car.speed = lane.speedLimit * .65f;
        car.yaw = car.previousYaw = std::atan2(lane.direction.y, lane.direction.x);
        ChooseExit(car);
        vehicles.push_back(car);
    }
}
void TrafficSystem::Update(GameState &world, float dt)
{
    if (signals.empty())
    {
        Reset();
    }
    accumulator += Game::Clamp(dt, 0, .1f);
    // 30 Hz decisions; motion follows the lane continuously between decision boundaries.
    constexpr float step = 1.f / 30;
    while (accumulator >= step)
    {
        Step(world, step);
        accumulator -= step;
    }
}
size_t TrafficSystem::AdvanceDormant(float dt)
{
    dt = Game::Clamp(dt, 0, .05f);
    if (dt <= 0)
    {
        return 0;
    }
    accumulator = 0;
    spawnTimer = (std::max)(0.f, spawnTimer - dt);
    impactCooldown = (std::max)(0.f, impactCooldown - dt);
    for (auto &car : vehicles)
    {
        car.previousPosition = car.position;
        car.previousYaw = car.yaw;
        car.impactCooldown = (std::max)(0.f, car.impactCooldown - dt);
        car.hitFlash = (std::max)(0.f, car.hitFlash - dt);
        if (car.health <= 0)
        {
            car.speed = 0;
            car.occupied = false;
            car.wreckSeconds += dt;
        }
    }
    auto before = vehicles.size();
    vehicles.erase(std::remove_if(vehicles.begin(), vehicles.end(),
                                  [](const auto &car) {
                                      return car.health <= 0 &&
                                             VehicleWreck::ShouldRetire(car.wreckSeconds, true, true,
                                                                        VehicleWreck::CityCleanupSeconds);
                                  }),
                   vehicles.end());
    // Live vehicles, crossing reservations and signal phases stay consistent while hidden.
    // We never replay missed routing/contacts or manufacture traffic on re-entry.
    return before - vehicles.size();
}
void TrafficSystem::Step(GameState &world, float dt)
{
    const auto &net = RoadNetwork::Get();
    const auto &game = Game::Get();
    const auto *surface = game.Surface();
    const auto *cities = game.SurfaceCities();
    std::optional<Vector2> servicePosition;
    if (cityFilter >= 0 && world.surfaceExploration && world.car.position && surface && cities)
    {
        const auto &city = Overworld::Cities()[size_t(cityFilter)];
        const auto &frame = surface->Stream().Snapshot()->planet->Region(city.id).frame;
        const auto radius = surface->Planet().radiusMeters;
        if (world::SurfaceGeometry::Distance(radius, frame.origin, *world.car.position) < 300)
        {
            const auto local = world::SurfaceGeometry::ToLocal(frame, *world.car.position, radius);
            servicePosition = Add(city.center, {float(local.x / 2), float(local.y / 2)});
        }
    }
    impactCooldown = (std::max)(0.f, impactCooldown - dt);
    for (size_t i = 0; i < signals.size(); ++i)
    {
        if (cityFilter >= 0 &&
            Game::Distance(net.junctions[i].position, Overworld::Cities()[size_t(cityFilter)].center) > 110)
        {
            continue;
        }
        auto &signal = signals[i];
        signal.elapsed += dt;
        float duration = PhaseDuration(int(i));
        // CQ-04B: Emergency Preemption — wanted >= 2 security responders within 17.5 world units (35m)
        // shorten conflicting green after a minimum 4s green so patrol units clear junctions smoothly.
        if (CivicJustice::State().wanted >= 2 && int(signal.phase) < 12 && int(signal.phase) % 3 == 0 &&
            signal.elapsed >= 4.f)
        {
            const auto &officers = CivicJustice::State().officers;
            const bool urgentNear = std::any_of(officers.begin(), officers.end(), [&](const SecurityOfficer &o) {
                return o.health > 0 && Game::Distance(o.position, net.junctions[i].position) <= 17.5f;
            });
            if (urgentNear)
            {
                duration = (std::min)(duration, 4.f);
            }
        }
        if (signal.elapsed < duration)
        {
            continue;
        }
        bool occupied = false;
        for (const auto &car : vehicles)
        {
            if (car.reservedFrom >= 0 && net.lanes[car.reservedFrom].to == int(i))
            {
                occupied = true;
                break;
            }
        }
        const bool clearance = signal.phase == SignalPhase::WalkClear || int(signal.phase) % 3 == 2;
        auto next = static_cast<SignalPhase>((int(signal.phase) + 1) % 14);
        for (int skipped = 0; skipped < 4 && int(next) < 12 && int(next) % 3 == 0; ++skipped)
        {
            bool available = false;
            int axis = int(next) / 6;
            bool left = int(next) % 6 == 3;
            for (size_t lane = 0; lane < net.lanes.size(); ++lane)
            {
                if (!CoreLane(int(lane), cityFilter))
                {
                    continue;
                }
                if (net.lanes[lane].to == int(i) && net.SignalAxis(int(lane)) == axis &&
                    (left
                         ? Allows(int(lane), TrafficTurn::Left)
                         : Allows(int(lane), TrafficTurn::Straight) || Allows(int(lane), TrafficTurn::Right)))
                {
                    available = true;
                    break;
                }
            }
            if (available)
            {
                break;
            }
            next = static_cast<SignalPhase>((int(next) + 3) % 14);
        }
        if (clearance && occupied)
        {
            continue;
        }
        if (signal.phase == SignalPhase::WalkClear)
        {
            // Serve every crossing group within this cycle, not one group every several minutes.
            if (++signal.walkCycle < PedestrianGroups(int(i)))
            {
                next = SignalPhase::Walk;
            }
            else
            {
                signal.walkCycle = 0;
            }
        }
        signal.phase = next;
        signal.elapsed = 0;
    }
    // Reservations cover intersecting paths, rather than locking every lane of a junction.
    auto conflicts = [&](int from, int to, const TrafficVehicle &other) {
        if (other.reservedFrom < 0 || net.lanes[other.reservedFrom].to != net.lanes[from].to)
        {
            return false;
        }
        if (from == other.reservedFrom && to == other.reservedTo)
        {
            // Allow same-lane platoons to follow smoothly through a green light once the lead car
            // has moved forward (only hold if the lead car is stalled inside the box).
            const bool leadMoving = other.health > 0 && other.speed > .3f;
            const bool leadClearedEntry = other.lane == to || other.turnDistance >= 2.2f;
            return !(leadMoving && leadClearedEntry);
        }
        if (to == other.reservedTo)
        {
            return true;
        }
        TrafficVehicle candidate, existing;
        candidate.lane = from;
        candidate.nextLane = to;
        existing.lane = other.reservedFrom;
        existing.nextLane = other.reservedTo;
        for (int a = 0; a < 12; ++a)
        {
            auto p = TurnPoint(candidate, a / 12.f), q = TurnPoint(candidate, (a + 1) / 12.f);
            for (int b = 0; b < 12; ++b)
            {
                auto r = TurnPoint(existing, b / 12.f), t = TurnPoint(existing, (b + 1) / 12.f);
                auto pq = Sub(q, p), rt = Sub(t, r);
                float denom = Cross(pq, rt);
                if (std::fabs(denom) > .00001f)
                {
                    auto delta = Sub(r, p);
                    float u = Cross(delta, rt) / denom, v = Cross(delta, pq) / denom;
                    if (u >= 0 && u <= 1 && v >= 0 && v <= 1)
                    {
                        return true;
                    }
                }
                if ((std::min)({SegmentDistance(p, r, t), SegmentDistance(q, r, t), SegmentDistance(r, p, q),
                                SegmentDistance(t, p, q)}) < 1.35f)
                {
                    return true;
                }
            }
        }
        return false;
    };
    for (auto &car : vehicles)
    {
        if (car.reservedFrom >= 0 && car.lane != car.reservedFrom && car.turnDistance < 0 &&
            car.distance >= 2)
        {
            car.reservedFrom = car.reservedTo = -1;
        }
    }
    for (auto &car : vehicles)
    {
        car.impactCooldown = (std::max)(0.f, car.impactCooldown - dt);
        car.hitFlash = (std::max)(0.f, car.hitFlash - dt);
        if (car.health <= 0)
        {
            car.previousPosition = car.position;
            car.speed = 0;
            car.knockVelocity = {};
            car.knockYawSpeed = 0.f;
            car.occupied = false;
            car.wreckSeconds += dt;
            car.reservedFrom = car.reservedTo = -1;
            const float decay = std::exp(-8.f * dt);
            car.pitch *= decay;
            car.roll *= decay;
            car.previousSpeed = 0.f;
            continue;
        }
        car.previousPosition = car.position;
        car.previousYaw = car.yaw;
        // Integrate transient mass-based collision knockback & spin with tire scrub friction.
        const float knockSpd = std::hypot(car.knockVelocity.x, car.knockVelocity.y);
        if (knockSpd > .03f || std::fabs(car.knockYawSpeed) > .02f)
        {
            const Vector2 shifted{car.position.x + car.knockVelocity.x * dt,
                                  car.position.y + car.knockVelocity.y * dt};
            if (!CivicJustice::Solid(shifted, .55f))
            {
                car.position = shifted;
                const auto &ln = net.lanes[car.lane];
                const float proj = (car.knockVelocity.x * ln.direction.x + car.knockVelocity.y * ln.direction.y) * dt;
                if (car.turnDistance < 0)
                {
                    car.distance = Game::Clamp(car.distance + proj, 0.f, ln.length);
                }
            }
            else
            {
                car.knockVelocity.x *= -.35f;
                car.knockVelocity.y *= -.35f;
            }
            car.yaw = std::remainder(car.yaw + car.knockYawSpeed * dt, 2 * kPi);
            const float drag = std::exp(-6.2f * dt);
            car.knockVelocity.x *= drag;
            car.knockVelocity.y *= drag;
            car.knockYawSpeed *= std::exp(-7.5f * dt);
            if (std::hypot(car.knockVelocity.x, car.knockVelocity.y) < .03f)
            {
                car.knockVelocity = {};
            }
            if (std::fabs(car.knockYawSpeed) < .02f)
            {
                car.knockYawSpeed = 0.f;
            }
        }
        const auto &lane = net.lanes[car.lane];
        float target = car.impactCooldown > 0 ? 0 : lane.speedLimit;
        float gap = 10000;
        bool permissiveRight = false;
        bool committed = car.reservedFrom == car.lane;
        if (committed && car.yieldingRight)
        {
            target = (std::min)(target, 1.5f);
        }
        for (const auto &other : vehicles)
        {
            if (car.id == other.id)
            {
                continue;
            }
            if (other.lane == car.lane && other.turnDistance < 0 && other.distance > car.distance)
            {
                gap = (std::min)(gap, other.distance - car.distance - 3.5f);
            }
        }
        if (car.turnDistance < 0)
        {
            bool exitBlocked = false;
            float minExitDist = net.lanes[car.nextLane].length;
            int incomingToExit = 0;
            for (const auto &other : vehicles)
            {
                if (other.id == car.id)
                {
                    continue;
                }
                if (other.lane == car.nextLane && other.turnDistance < 0)
                {
                    minExitDist = (std::min)(minExitDist, other.distance);
                }
                else if (other.reservedTo == car.nextLane && other.lane != car.nextLane)
                {
                    ++incomingToExit;
                }
            }
            if (minExitDist - float(incomingToExit) * 5.8f < 6.5f)
            {
                exitBlocked = true;
            }
            bool red = !committed && Light(car.lane, car.turn) != TrafficLight::Green;
            if (car.distance >= lane.length - 4.1f && car.speed < .08f)
            {
                car.stoppedSeconds += dt;
            }
            else if (car.distance < lane.length - 4.1f)
            {
                car.stoppedSeconds = 0;
            }
            // Ordinary Korean right turns: stop on red, then creep only after yielding.
            // Six-lane arterials have a dedicated right-turn signal instead.
            permissiveRight =
                red && car.turn == TrafficTurn::Right && !HasRightTurnSignal(car.lane) &&
                car.stoppedSeconds >= .8f && Light(car.lane, TrafficTurn::Right) == TrafficLight::Red &&
                int(signals[lane.to].phase) % 3 == 0 && signals[lane.to].phase != SignalPhase::WalkClear &&
                !PedestrianGreen(lane.to, lane.road) &&
                !PedestrianGreen(lane.to, net.lanes[car.nextLane].road) && !CrossingOccupied(world, lane.to);
            if (permissiveRight)
            {
                for (const auto &other : vehicles)
                {
                    const auto &approach = net.lanes[other.lane];
                    if (other.id != car.id && approach.to == lane.to && other.turnDistance < 0 &&
                        approach.length - other.distance < 18 &&
                        Light(other.lane, other.turn) == TrafficLight::Green)
                    {
                        permissiveRight = false;
                        break;
                    }
                }
            }
            red &= !permissiveRight;
            if (permissiveRight)
            {
                target = (std::min)(target, 1.5f);
            }
            bool reserved = false;
            if (!committed && car.distance >= lane.length - 8)
            {
                for (const auto &other : vehicles)
                {
                    if (other.id != car.id && conflicts(car.lane, car.nextLane, other))
                    {
                        reserved = true;
                        break;
                    }
                }
            }
            if (committed)
            {
                exitBlocked = false;
            }
            if (red || reserved || exitBlocked)
            {
                gap = (std::min)(gap, lane.length - car.distance - 3.6f);
            }
            if (gap < 15)
            {
                target = (std::min)(target, std::sqrt((std::max)(0.f, 2 * 5.f * (gap - .25f))));
            }
            // Legal pedestrian crossings have an exclusive phase. Drivers also yield to a person
            // who remains on the crossing as it closes; a jaywalker in a live lane can be struck.
            if (!committed &&
                (PedestrianGreen(lane.to) ||
                 (signals[lane.to].phase == SignalPhase::WalkClear && CrossingOccupied(world, lane.to)) ||
                 std::any_of(world.residents.begin(), world.residents.end(), [&](const Resident &r) {
                     return (cityFilter < 0 || r.cityIndex == cityFilter) && r.crossingJunction == lane.to;
                 })))
            {
                gap = (std::min)(gap, lane.length - car.distance - 3.6f);
                target = (std::min)(target, (std::max)(0.f, gap * 2));
            }
            // CQ-04B: Defensive braking if a fast player vehicle/bike runs a red into the junction.
            if (!committed && world.isBikeMounted && std::fabs(world.bikeSpeed) > 2.5f &&
                Game::Distance(world.playerPosition, net.junctions[lane.to].position) <
                    net.junctions[lane.to].radius + 3.5f &&
                lane.length - car.distance < 9.f)
            {
                gap = (std::min)(gap, lane.length - car.distance - 3.6f);
                target = (std::min)(target, (std::max)(0.f, gap * 1.5f));
            }
        }
        else
        {
            target = (std::min)(lane.speedLimit, car.yieldingRight                   ? 1.5f
                                                 : car.turn == TrafficTurn::Straight ? 5.f
                                                                                     : 3.2f);
        }
        if (car.turnDistance < 0 && !committed && car.distance >= lane.length - 4.8f &&
            gap >= lane.length - car.distance - .05f && target > .1f)
        {
            car.reservedFrom = car.lane;
            car.reservedTo = car.nextLane;
            car.yieldingRight = permissiveRight;
        }
        if (car.turn != TrafficTurn::Straight && (car.turnDistance >= 0 || car.distance > lane.length - 7))
        {
            target = (std::min)(target, 4.5f);
        }
        car.speed += Game::Clamp(target - car.speed, -7.f * dt, 3.f * dt);
        float travel = car.speed * dt;
        if (surface && cities && world.aircraft.position)
        {
            const auto next =
                car.turnDistance < 0
                    ? net.LanePosition(car.lane, (std::min)(car.distance + travel, lane.length))
                    : TurnPoint(car, Game::Clamp((car.turnDistance + travel) / car.turnLength, 0, 1));
            if (auto point = cities->Point(*surface, cityFilter, next))
            {
                point->altitudeMeters += RenderElevation(size_t(&car - vehicles.data())) * 2;
                if (world.aircraft.Contains(*surface, *point, 2))
                {
                    car.speed = travel = 0;
                }
            }
        }
        if (servicePosition && Game::Distance(*servicePosition, car.position) < 5)
        {
            const auto next =
                car.turnDistance < 0
                    ? net.LanePosition(car.lane, (std::min)(car.distance + travel, lane.length))
                    : TurnPoint(car, Game::Clamp((car.turnDistance + travel) / car.turnLength, 0, 1));
            auto point = cities->Point(*surface, cityFilter, next);
            if (point)
            {
                point->altitudeMeters += RenderElevation(size_t(&car - vehicles.data())) * 2;
                if (world.car.Contains(*surface, *point, 1.2f) &&
                    Game::Distance(*servicePosition, next) <= Game::Distance(*servicePosition, car.position))
                {
                    car.speed = travel = 0;
                }
            }
        }
        if (car.turnDistance < 0)
        {
            travel = (std::min)(travel, (std::max)(0.f, gap));
            if (travel < car.speed * dt - .0001f)
            {
                car.speed = travel / dt;
            }
            car.distance += travel;
            if (car.distance >= lane.length)
            {
                car.position = net.LanePosition(car.lane, lane.length);
                if (cityFilter >= 0 && Game::Get().GetState().surfaceExploration &&
                    Game::Get().SurfaceTraffic() && Game::Get().SurfaceTraffic()->Depart(cityFilter, car))
                {
                    continue;
                }
                car.turnDistance = car.distance - lane.length;
            }
            else
            {
                car.position = net.LanePosition(car.lane, car.distance);
            }
        }
        else
        {
            car.turnDistance += travel;
        }
        if (car.turnDistance >= 0)
        {
            float t = Game::Clamp(car.turnDistance / car.turnLength, 0, 1);
            car.position = TurnPoint(car, t);
            auto tangent =
                Sub(TurnPoint(car, (std::min)(1.f, t + .005f)), TurnPoint(car, (std::max)(0.f, t - .005f)));
            car.yaw = MotionMath::Turn(car.yaw, std::atan2(tangent.y, tangent.x), 2.8f * dt);
            if (t >= 1)
            {
                car.lane = car.nextLane;
                car.distance = 0;
                car.turnDistance = -1;
                car.stoppedSeconds = 0;
                car.yieldingRight = false;
                ChooseExit(car);
            }
        }
        else
        {
            car.yaw = MotionMath::Turn(car.yaw, std::atan2(lane.direction.y, lane.direction.x), 2.8f * dt);
        }
        // Subtle chassis brake dive (+pitch), acceleration squat (-pitch), and outward cornering roll (+roll on right turn).
        const float accel = dt > 1e-4f ? (car.speed - car.previousSpeed) / dt : 0.f;
        const float yawRate = dt > 1e-4f ? std::remainder(car.yaw - car.previousYaw, 2 * kPi) / dt : 0.f;
        const float targetPitch = car.speed < .05f && std::fabs(accel) < .2f
                                      ? 0.f
                                      : Game::Clamp(-accel * .0032f, -.032f, .038f);
        const float targetRoll = car.speed < .1f ? 0.f : Game::Clamp(yawRate * car.speed * .0075f, -.055f, .055f);
        const float attBlend = 1.f - std::exp(-8.5f * dt);
        car.pitch += (targetPitch - car.pitch) * attBlend;
        car.roll += (targetRoll - car.roll) * attBlend;
        if (std::fabs(car.pitch) < 1e-4f && targetPitch == 0.f)
            car.pitch = 0.f;
        if (std::fabs(car.roll) < 1e-4f && targetRoll == 0.f)
            car.roll = 0.f;
        car.previousSpeed = car.speed;
    }
    vehicles.erase(
        std::remove_if(vehicles.begin(), vehicles.end(), [](const auto &car) { return car.departed; }),
        vehicles.end());
    // Oriented hulls are a final physical constraint even when routing normally avoids contact.
    for (size_t a = 0; a < vehicles.size(); ++a)
    {
        for (size_t b = a + 1; b < vehicles.size(); ++b)
        {
            auto &first = vehicles[a], &second = vehicles[b];
            if (first.impactCooldown > 0 || second.impactCooldown > 0 ||
                Game::Distance(first.position, second.position) > 4 ||
                std::fabs(RenderElevation(a) - RenderElevation(b)) > .7f)
            {
                continue;
            }
            auto extents = [](const TrafficVehicle &car) {
                auto &mesh = models::ResourceAssets::Get(
                    models::ModelLibrary::Get().vehicles[size_t(car.id % 4)].body.resourceId);
                return Vector2{mesh.physicalSize.x * .5f, mesh.physicalSize.y * .5f};
            };
            auto ha = extents(first), hb = extents(second);
            Vector2 ax = {std::cos(first.yaw), std::sin(first.yaw)}, ay = {-ax.y, ax.x};
            Vector2 bx = {std::cos(second.yaw), std::sin(second.yaw)}, by = {-bx.y, bx.x};
            bool overlap = true;
            for (auto axis : {ax, ay, bx, by})
            {
                float ra = std::fabs(Dot(ax, axis)) * ha.x + std::fabs(Dot(ay, axis)) * ha.y;
                float rb = std::fabs(Dot(bx, axis)) * hb.x + std::fabs(Dot(by, axis)) * hb.y;
                overlap &= std::fabs(Dot(Sub(first.position, second.position), axis)) < ra + rb - .02f;
            }
            if (!overlap)
            {
                continue;
            }
            float speed = std::hypot(first.speed * ax.x - second.speed * bx.x,
                                     first.speed * ax.y - second.speed * bx.y);
            if (speed < .15f)
            {
                continue;
            }
            // Mass-based 2D momentum resolution between colliding traffic vehicles.
            const float massA = VehicleMass(first.id), massB = VehicleMass(second.id);
            const float invA = 1.f / massA, invB = 1.f / massB;
            Vector2 sep = Sub(second.position, first.position);
            const float sepLen = std::hypot(sep.x, sep.y);
            const Vector2 normal = sepLen > 1e-4f ? Vector2{sep.x / sepLen, sep.y / sepLen} : ax;
            const Vector2 vA{first.speed * ax.x + first.knockVelocity.x, first.speed * ax.y + first.knockVelocity.y};
            const Vector2 vB{second.speed * bx.x + second.knockVelocity.x, second.speed * bx.y + second.knockVelocity.y};
            const float relN = (vB.x - vA.x) * normal.x + (vB.y - vA.y) * normal.y;
            const float impulseMag = relN < 0.f ? -(1.32f * relN) / (invA + invB) : speed * .45f / (invA + invB);
            const float dvA = Game::Clamp(impulseMag * invA, 0.f, 6.5f);
            const float dvB = Game::Clamp(impulseMag * invB, 0.f, 6.5f);
            first.knockVelocity = {first.knockVelocity.x - normal.x * dvA, first.knockVelocity.y - normal.y * dvA};
            second.knockVelocity = {second.knockVelocity.x + normal.x * dvB, second.knockVelocity.y + normal.y * dvB};
            first.knockYawSpeed = Game::Clamp((ax.x * normal.y - ax.y * normal.x) * dvA * .45f, -2.2f, 2.2f);
            second.knockYawSpeed = Game::Clamp(-(bx.x * normal.y - bx.y * normal.x) * dvB * .45f, -2.2f, 2.2f);
            first.pitch = Game::Clamp(first.pitch + .04f * (dvA / 3.f), -.16f, .16f);
            second.pitch = Game::Clamp(second.pitch + .04f * (dvB / 3.f), -.16f, .16f);
            const float distToPlayer = (std::min)(Game::Distance(first.position, world.playerPosition),
                                                  Game::Distance(second.position, world.playerPosition));
            if (speed > 2.5f && distToPlayer < 22.f)
            {
                const float prox = 1.f - distToPlayer / 22.f;
                Game::Get().GetState().AddCameraImpulse(
                    {normal.x * .03f * prox, normal.y * .03f * prox},
                    Game::Clamp((speed / 12.f) * prox * .55f, .06f, .52f));
            }
            for (auto *car : {&first, &second})
            {
                car->impactCooldown = .8f;
                car->speed = 0;
                car->position = car->previousPosition;
                if (car->turnDistance >= 0)
                {
                    car->turnDistance = (std::max)(0.f, car->turnDistance - .25f);
                }
                else
                {
                    car->distance = (std::max)(0.f, car->distance - .25f);
                }
                if (speed > 3)
                {
                    DamageVehicle(car->id, int(speed * 6), false);
                }
            }
        }
    }
    BodyCollision::VehicleContacts(dt);

    vehicles.erase(
        std::remove_if(vehicles.begin(), vehicles.end(),
                       [&](const TrafficVehicle &car) {
                           if (car.health <= 0)
                           {
                               const bool hidden = car.wreckSeconds >= VehicleWreck::CityCleanupSeconds &&
                                                   car.wreckSeconds < VehicleWreck::RetireSeconds &&
                                                   OutsideView(car.position, world.cameraPosition, 180) &&
                                                   OutsideView(car.position, world.playerPosition, 180);
                               return VehicleWreck::ShouldRetire(car.wreckSeconds, hidden, true,
                                                                 VehicleWreck::CityCleanupSeconds);
                           }
                           return !car.globalId &&
                                  Game::Distance(car.position, world.playerPosition) > kDespawnDistance &&
                                  Game::Distance(car.position, world.cameraPosition) > kDespawnDistance &&
                                  OutsideView(car.position, world.cameraPosition, 320);
                       }),
        vehicles.end());
    spawnTimer -= dt;
    if (spawnTimer <= 0)
    {
        Populate(world);
        spawnTimer = .5f;
    }
}

// ============================================================================
// AirTraffic — extrapolate beyond route ends until the entire craft is offscreen
// ============================================================================
AirTraffic &Overworld::Flights()
{
    static AirTraffic traffic;
    return traffic;
}
void AirTraffic::Reset()
{
    aircraft.clear();
    nextId = 0;
    randomState = 0x85ab32u;
    spawnTimer = 0;
}
Vector2 AirTraffic::Tangent(int index, float t)
{
    const auto &route = RoadNetwork::Get().airCorridors.at(size_t(index));
    t = Game::Clamp(t, 0, 1);
    return Mul(Add(Mul(Sub(route.control, route.start), 1 - t), Mul(Sub(route.end, route.control), t)), 2);
}
Vector2 AirTraffic::Position(int index, float t)
{
    const auto &route = RoadNetwork::Get().airCorridors.at(size_t(index));
    float clamped = Game::Clamp(t, 0, 1), s = 1 - clamped;
    auto point = Add(Add(Mul(route.start, s * s), Mul(route.control, 2 * s * clamped)),
                     Mul(route.end, clamped * clamped));
    return Add(point, Mul(Tangent(index, clamped), t - clamped));
}
bool AirTraffic::OutsideVisibleFootprint(const AircraftActor &craft, Vector2 camera, float padding,
                                         float groundElevation)
{
    const auto &model = models::ModelLibrary::Aircraft(craft.type, craft.alternate);
    const auto &resource = models::ResourceAssets::Get(model.resourceId);
    models::Transform3D transform;
    transform.yaw = craft.yaw;
    transform.roll = craft.bank;
    transform.position.z = craft.altitude;
    float minX = 1.e20f, minY = 1.e20f, maxX = -1.e20f, maxY = -1.e20f;
    // Include banked hull, moving gear and the renderer's projected, blurred ground shadow.
    for (int corner = 0; corner < 8; ++corner)
    {
        auto p = transform.Apply({corner & 1 ? resource.maximum.x + 1 : resource.minimum.x - 1,
                                  corner & 2 ? resource.maximum.y + 1 : resource.minimum.y - 1,
                                  corner & 4 ? resource.maximum.z + 1 : resource.minimum.z - 1});
        for (int shadow = 0; shadow < 2; ++shadow)
        {
            const float aboveGround = p.z - groundElevation;
            float x = p.x + (shadow ? .38f * aboveGround : 0), y = p.y + (shadow ? .55f * aboveGround : 0),
                  z = shadow ? groundElevation : p.z;
            auto screen = WorldCamera::ToViewport(
                {kCanvasWidth * .5f +
                     (craft.position.x + x - craft.position.y - y - camera.x + camera.y) * 36,
                 kCanvasHeight * .57f +
                     (craft.position.x + x + craft.position.y + y - camera.x - camera.y) * 18 - z * 44});
            minX = (std::min)(minX, screen.x);
            maxX = (std::max)(maxX, screen.x);
            minY = (std::min)(minY, screen.y);
            maxY = (std::max)(maxY, screen.y);
        }
    }
    return maxX < -padding || minX > kCanvasWidth + padding || maxY < -padding ||
           minY > kCanvasHeight + padding;
}
bool AirTraffic::Contains(const AircraftActor &craft, models::Point p)
{
    const auto &mesh =
        models::ResourceAssets::Get(models::ModelLibrary::Aircraft(craft.type, craft.alternate).resourceId);
    float x = p.x - craft.position.x, y = p.y - craft.position.y, z = p.z - craft.altitude;
    float localX = x * std::cos(craft.yaw) + y * std::sin(craft.yaw);
    float localY = -x * std::sin(craft.yaw) + y * std::cos(craft.yaw);
    float unbankedY = localY * std::cos(craft.bank) + z * std::sin(craft.bank);
    float unbankedZ = -localY * std::sin(craft.bank) + z * std::cos(craft.bank);
    return localX >= mesh.minimum.x - .04f && localX <= mesh.maximum.x + .04f &&
           unbankedY >= mesh.minimum.y - .04f && unbankedY <= mesh.maximum.y + .04f &&
           unbankedZ >= mesh.minimum.z - .04f && unbankedZ <= mesh.maximum.z + .04f;
}
bool AirTraffic::DamageAircraft(std::uint64_t id, int damage, bool playerOwned)
{
    auto found =
        std::find_if(aircraft.begin(), aircraft.end(), [=](const AircraftActor &c) { return c.id == id; });
    if (found == aircraft.end() || found->health <= 0 || damage <= 0)
    {
        return false;
    }
    found->health = (std::max)(0, found->health - damage);
    if (found->health == 0)
    {
        const bool report = playerOwned && found->occupied;
        found->speed = 0;
        found->occupied = false;
        auto &ws = Game::Get().GetState();
        const float dist = Game::Distance(found->position, ws.playerPosition);
        if (dist < 42.f)
        {
            const float prox = 1.f - dist / 42.f;
            ws.AddCameraImpulse({0.f, .09f * prox}, Game::Clamp(.82f * prox * prox + .12f * prox, .10f, .86f));
        }
        if (report)
        {
            CivicJustice::Report(Offense::VehicleDestruction, found->position);
        }
    }
    return true;
}
void AirTraffic::Update(const GameState &world, float dt)
{
    dt = Game::Clamp(dt, 0, .05f);
    for (auto &craft : aircraft)
    {
        if (craft.health <= 0)
        {
            craft.occupied = false;
            craft.wreckSeconds += dt;
            craft.altitude = float(VehicleWreck::Fall(craft.altitude, craft.fallSpeed, .2f, 4.9, dt));
            continue;
        }
        auto oldDirection = Unit(Mul(Tangent(craft.route, craft.parameter), float(craft.direction)));
        auto tangent = Tangent(craft.route, craft.parameter);
        craft.parameter +=
            craft.direction * craft.speed * dt / (std::max)(1.f, std::sqrt(Dot(tangent, tangent)));
        craft.position = Position(craft.route, craft.parameter);
        auto direction = Unit(Mul(Tangent(craft.route, craft.parameter), float(craft.direction)));
        craft.yaw = std::atan2(direction.y, direction.x);
        float targetBank = dt > 0 ? Game::Clamp(-Cross(oldDirection, direction) / dt * .25f, -.18f, .18f) : 0;
        craft.bank += (targetBank - craft.bank) * (1 - std::exp(-4 * dt));
    }
    aircraft.erase(std::remove_if(aircraft.begin(), aircraft.end(),
                                  [&](const AircraftActor &craft) {
                                      if (craft.health <= 0)
                                      {
                                          const bool hidden =
                                              craft.altitude <= .2f &&
                                              craft.wreckSeconds >= VehicleWreck::WorldCleanupSeconds &&
                                              craft.wreckSeconds < VehicleWreck::RetireSeconds &&
                                              OutsideVisibleFootprint(craft, world.cameraPosition, 80) &&
                                              OutsideVisibleFootprint(craft, world.playerPosition, 80);
                                          return VehicleWreck::ShouldRetire(
                                              craft.wreckSeconds, hidden, craft.altitude <= .2f,
                                              VehicleWreck::WorldCleanupSeconds);
                                      }
                                      return Game::Distance(craft.position, world.playerPosition) > 180 &&
                                             Game::Distance(craft.position, world.cameraPosition) > 180 &&
                                             OutsideVisibleFootprint(craft, world.cameraPosition, 340) &&
                                             OutsideVisibleFootprint(craft, world.playerPosition, 340);
                                  }),
                   aircraft.end());
    spawnTimer -= dt;
    if (spawnTimer > 0 || dt <= 0)
    {
        return;
    }
    spawnTimer = 1;
    auto random = [&]() {
        randomState ^= randomState << 13;
        randomState ^= randomState >> 17;
        randomState ^= randomState << 5;
        return randomState;
    };
    for (int attempt = 0; attempt < 96 && aircraft.size() < kAircraftLimit; ++attempt)
    {
        int route = int(random() % RoadNetwork::Get().airCorridors.size());
        float t = float(random() % 1400) / 1000.f - .2f;
        auto position = Position(route, t);
        float altitude = RoadNetwork::Get().airCorridors[route].altitude;
        bool crowded = std::any_of(aircraft.begin(), aircraft.end(), [&](const AircraftActor &craft) {
            return std::fabs(craft.altitude - altitude) < 2.5f &&
                   Game::Distance(craft.position, position) < 14;
        });
        if (crowded)
        {
            continue;
        }
        AircraftActor craft;
        craft.id = nextId;
        craft.route = route;
        craft.parameter = t;
        // Each corridor is one way; its altitude separates it from the other routes.
        craft.direction = route % 2 ? -1 : 1;
        craft.type = static_cast<models::AircraftType>((craft.id / 2) % size_t(models::AircraftType::Count));
        craft.alternate = craft.id % 2 != 0;
        craft.speed = craft.type == models::AircraftType::Skycrane ? 14.f : 20.f;
        craft.position = position;
        craft.altitude = altitude;
        auto heading = Mul(Tangent(route, t), float(craft.direction));
        craft.yaw = std::atan2(heading.y, heading.x);
        if (Game::Distance(position, world.playerPosition) > 115 ||
            !OutsideVisibleFootprint(craft, world.cameraPosition, 280) ||
            !OutsideVisibleFootprint(craft, world.playerPosition, 280))
        {
            continue;
        }
        ++nextId;
        aircraft.push_back(craft);
    }
}

// ============================================================================
// PlanetTraffic — route geometry is immutable; persistent actors own spherical metres and stable IDs
// ============================================================================
namespace
{
using TG = world::SurfaceGeometry;
world::Vector3d TransitAdd(world::Vector3d a, world::Vector3d b, double scale = 1)
{
    return {a.x + b.x * scale, a.y + b.y * scale, a.z + b.z * scale};
}
world::SurfacePoint TransitArc(world::SurfacePoint a, world::SurfacePoint b, double t)
{
    double dot = std::clamp(TG::Dot(a.normal, b.normal), -1., 1.);
    double angle = std::acos(dot);
    auto tangent = TransitAdd(b.normal, a.normal, -dot);
    if (TG::Dot(tangent, tangent) < 1.e-16)
    {
        tangent = TG::Frame(a).right;
    }
    tangent = TG::Unit(tangent);
    return {TG::Unit(TransitAdd({a.normal.x * std::cos(angle * t), a.normal.y * std::cos(angle * t),
                                 a.normal.z * std::cos(angle * t)},
                                tangent, std::sin(angle * t))),
            a.altitudeMeters + (b.altitudeMeters - a.altitudeMeters) * t};
}
double TransitNearest(const PlanetTrafficRoute &route, const world::SurfacePoint &point, double radius)
{
    double best = 1.e100, progress = 0;
    for (size_t i = 1; i < route.points.size(); ++i)
    {
        const auto &a = route.points[i - 1], &b = route.points[i];
        const auto middle = route.caps[i - 1];
        const double length = route.distances[i] - route.distances[i - 1];
        if (TG::Dot(middle, point.normal) < route.capDots[i - 1])
        {
            continue;
        }
        const auto plane = TG::Cross(a.normal, b.normal);
        if (TG::Dot(plane, plane) < 1.e-18)
        {
            continue;
        }
        auto n = TG::Unit(plane);
        auto projected = TransitAdd(point.normal, n, -TG::Dot(point.normal, n));
        if (TG::Dot(projected, projected) < 1.e-18)
        {
            continue;
        }
        projected = TG::Unit(projected);
        if (TG::Dot(projected, middle) < 0)
        {
            projected = {-projected.x, -projected.y, -projected.z};
        }
        double fraction =
            std::atan2(TG::Dot(TG::Cross(a.normal, projected), n), TG::Dot(a.normal, projected)) * radius /
            length;
        fraction = std::clamp(fraction, 0., 1.);
        const auto sample = TransitArc(a, b, fraction);
        double distance = TG::Distance(radius, sample, point);
        if (distance < best)
        {
            best = distance;
            progress = route.distances[i - 1] + fraction * length;
        }
    }
    return best <= 800 ? progress : -1;
}
const models::Model &TransitModel(const PlanetTrafficActor &actor)
{
    return actor.airborne ? models::ModelLibrary::Aircraft(
                                models::AircraftType((actor.id / 2) % size_t(models::AircraftType::Count)),
                                actor.id % 2 != 0)
                          : models::ModelLibrary::Get().vehicles[size_t(actor.id % 4)].body;
}
bool TransitHull(const PlanetTrafficActor &actor, const world::SurfacePoint &point, double radius,
                 double padding)
{
    if (TG::Distance(radius, actor.position, point) > 45 + padding)
    {
        return false;
    }
    const auto &mesh = models::ResourceAssets::Get(TransitModel(actor).resourceId);
    auto frame = TG::Frame(actor.position);
    frame.forward = TG::Unit(TG::Cross(actor.position.normal, actor.heading));
    frame.right = TG::Unit(TG::Cross(frame.forward, actor.position.normal));
    const auto local = TG::ToLocal(frame, point, radius);
    return local.x >= mesh.minimum.x * 2 - padding && local.x <= mesh.maximum.x * 2 + padding &&
           local.y >= mesh.minimum.y * 2 - padding && local.y <= mesh.maximum.y * 2 + padding;
}
std::string TransitKey(const world::PlanetDefinition &p)
{
    return world::WorldIdentity::ContentKey(p, "overworld",
                                            "planet_traffic." + std::to_string(PlanetTraffic::Revision));
}
} // namespace
PlanetTraffic::PlanetTraffic(PlanetTrafficState state) : state(std::move(state))
{
}
unsigned PlanetTraffic::Random()
{
    state.randomState ^= state.randomState << 13;
    state.randomState ^= state.randomState >> 17;
    state.randomState ^= state.randomState << 5;
    return state.randomState;
}
void PlanetTraffic::Validate(const PlanetTrafficState &s, const world::PlanetDefinition &p,
                             std::uint64_t digest)
{
    p.Validate();
    auto require = [](bool ok) {
        if (!ok)
        {
            throw std::invalid_argument("행성 교통 기록의 월드/경로/개체 상태가 올바르지 않습니다.");
        }
    };
    if (s.worldKey.empty())
    {
        require(s.actors.empty() && s.manifestDigest == 0 && s.nextId == 1 && s.randomState == 1 &&
                s.spawnSeconds == 0);
        return;
    }
    require(s.worldKey == TransitKey(p) && s.manifestDigest == digest && s.nextId > 0 && s.randomState != 0 &&
            s.actors.size() <= GroundLimit + AirLimit && std::isfinite(s.spawnSeconds) &&
            s.spawnSeconds >= 0 && s.spawnSeconds <= 1);
    std::set<std::uint64_t> ids;
    size_t ground = 0, air = 0;
    for (const auto &actor : s.actors)
    {
        TG::Validate(actor.position);
        const auto magnitude = TG::Dot(actor.heading, actor.heading);
        require(
            actor.id > 0 && actor.id < s.nextId && ids.insert(actor.id).second && !actor.routeId.empty() &&
            actor.routeId.size() <= 512 && (actor.direction == 1 || actor.direction == -1) &&
            actor.health >= 0 && actor.health <= (actor.airborne ? 180 : 140) && std::isfinite(magnitude) &&
            std::fabs(magnitude - 1) < 1.e-5 &&
            std::fabs(TG::Dot(actor.heading, actor.position.normal)) < 1.e-5 &&
            std::isfinite(actor.distanceMeters) && actor.distanceMeters >= -1.e8 &&
            actor.distanceMeters <= 1.e8 && std::isfinite(actor.speedMeters) && actor.speedMeters >= 0 &&
            actor.speedMeters <= 120 && std::isfinite(actor.altitudeMeters) && actor.altitudeMeters >= 0 &&
            actor.altitudeMeters <= 100 && std::isfinite(actor.bank) && std::fabs(actor.bank) <= .35f &&
            std::isfinite(actor.wreckSeconds) && actor.wreckSeconds >= 0 && actor.wreckSeconds <= 1.e6 &&
            std::isfinite(actor.fallSpeed) && actor.fallSpeed >= 0 && actor.fallSpeed <= 1000 &&
            std::isfinite(actor.farSeconds) && actor.farSeconds >= 0 && actor.farSeconds < .6f &&
            actor.city >= -1 && actor.city < Overworld::kCityCount &&
            (actor.city < 0 ? actor.cityVehicle == 0 : !actor.airborne) &&
            (actor.airborne ? (!actor.health || !actor.collisionReady)
                            : (actor.collisionReady && actor.altitudeMeters == 0 && actor.fallSpeed == 0 &&
                               actor.bank == 0)));
        actor.airborne ? ++air : ++ground;
    }
    require(ground <= GroundLimit && air <= AirLimit);
}
void PlanetTraffic::Bind(std::shared_ptr<const world::GeneratedPlanet> input)
{
    BindLayout(std::move(input), false);
}
void PlanetTraffic::MigrateLanes(PlanetTrafficState &record,
                                 std::shared_ptr<const world::GeneratedPlanet> input)
{
    // Some old-format files already contain corrected positions (including legacy test exports).
    try
    {
        PlanetTraffic current(record);
        current.Bind(input);
        record = current.State();
        return;
    }
    catch (const std::invalid_argument &)
    {
    }
    PlanetTraffic previous(record), current;
    previous.BindLayout(input, true); // Validate the old lane geometry before migrating it.
    current.Bind(input);
    auto migrated = previous.State();
    for (auto &actor : migrated.actors)
    {
        if (actor.airborne)
        {
            continue;
        }
        const auto *oldRoute = previous.Find(actor.routeId), *route = current.Find(actor.routeId);
        if (!oldRoute || !route)
        {
            throw std::invalid_argument("교통 차선 이전 경로가 없습니다.");
        }
        if (route->portalCity >= 0)
        {
            actor.distanceMeters *= route->lengthMeters / oldRoute->lengthMeters;
        }
        if (actor.city >= 0)
        {
            continue;
        }
        actor.position = current.Position(*route, actor.distanceMeters, actor.direction);
        actor.position.altitudeMeters =
            (std::max)(world::PlanetTerrain::SeaLevelMeters, input->terrain.Height(actor.position));
        actor.heading = TG::Unit(
            TransitAdd(actor.heading, actor.position.normal, -TG::Dot(actor.heading, actor.position.normal)));
    }
    PlanetTraffic verified(migrated);
    verified.Bind(input);
    record = verified.State();
}
void PlanetTraffic::BindLayout(std::shared_ptr<const world::GeneratedPlanet> input, bool legacyLeft)
{
    if (!input)
    {
        throw std::invalid_argument("Missing traffic world");
    }
    if (planet == input)
    {
        return;
    }
    populateCollision.Clear();
    populateCollision.SetStructureFilter([](const world::GeneratedPlanet &pl, const world::SurfaceStructure &s) {
        return Game::ShouldRenderAndCollideStructure(pl, s);
    });
    profiling::Scope prepareTimer(profiling::Timer::PlanetTrafficPrepare);
    const auto &p = input->terrain.Planet();
    const auto digest = input->Digest();
    const bool plannedRoads = input->HasSurfaceRoadNetwork();
    const double side = legacyLeft ? 1. : -1.;
    Validate(state, p, digest);
    auto prepared = std::make_shared<std::vector<PlanetTrafficRoute>>();
    auto add = [&](PlanetTrafficRoute route, double minimumLength = 10.) {
        route.distances = {0};
        for (size_t i = 1; i < route.points.size(); ++i)
        {
            const double length = TG::Distance(p.radiusMeters, route.points[i - 1], route.points[i]);
            route.lengthMeters += length;
            route.distances.push_back(route.lengthMeters);
            route.caps.push_back(TransitArc(route.points[i - 1], route.points[i], .5).normal);
            route.capDots.push_back(std::cos((length * .5 + 800) / p.radiusMeters));
        }
        if (route.lengthMeters > minimumLength)
        {
            prepared->push_back(std::move(route));
        }
    };
    struct TrafficSettlementClip
    {
        world::Vector3d normal;
        double cosInner;
    };
    std::vector<TrafficSettlementClip> settlementClips;
    std::vector<const world::GeneratedRegion *> clipSettlements;
    const bool rev5Traffic = input->layoutRevision >= 5 && !input->regions.empty();
    if (rev5Traffic && !plannedRoads)
    {
        for (const auto &region : input->regions)
        {
            if (region.center.space != world::SpaceKind::Surface)
            {
                continue;
            }
            if (region.definition.kind == world::RegionKind::Settlement)
            {
                clipSettlements.push_back(&region);
            }
            else if (region.definition.kind == world::RegionKind::Outlaw ||
                     region.definition.kind == world::RegionKind::AncientRuins ||
                     region.definition.kind == world::RegionKind::Wilderness)
            {
                // Match WorldStreaming.cpp: stop outskirts traffic cleanly at the 26m paved road edge
                // so vehicles never drive off-road into camps/ruins/N-0 outskirts and pile up.
                constexpr double kCampClearMeters = 26.;
                settlementClips.push_back({region.access.position.normal,
                                           std::cos(kCampClearMeters / p.radiusMeters)});
            }
        }
    }
    auto insideBuiltCity = [&](const world::SurfacePoint &pt) {
        for (const auto &clip : settlementClips)
        {
            if (TG::Dot(pt.normal, clip.normal) > clip.cosInner)
            {
                return true;
            }
        }
        for (const auto *reg : clipSettlements)
        {
            if (world::ContentLayout::InsideSettlementGrid(*input, *reg, pt, 10.))
            {
                return true;
            }
        }
        return false;
    };
    // Reserve node IDs well past macro nodes + CityCore portal markers (nodes.size() + kCityCount * 2).
    unsigned nextSyntheticNode = unsigned(plannedRoads ? input->roadJunctions.size() : input->nodes.size()) +
                                 unsigned(Overworld::kCityCount * 4) + 16u;

    // CQ-04B (Rev 5+): Populate urban Ring Roads and arterials first so incoming highways can
    // stitch directly onto the nearest Ring Road portal roundabout node.
    struct PortalStitchNode
    {
        unsigned nodeId = 0;
        world::SurfacePoint point;
        double roundabout = 0.;
    };
    std::vector<PortalStitchNode> portalNodes;
    if (rev5Traffic)
    {
        for (std::size_t rIdx = 0; rIdx < input->regions.size(); ++rIdx)
        {
            auto urbanRoutes = world::ContentLayout::TrafficRoutes(*input, rIdx);
            if (urbanRoutes.empty())
            {
                continue;
            }
            const auto &region = input->regions[rIdx];
            const auto &regId = region.definition.id;
            const auto gridInfo = world::ContentLayout::SettlementGrid(*input, region);
            auto isCardinalGateway = [&](const world::SurfacePoint &pt) {
                for (const auto &cp : gridInfo.cardinalPortals)
                {
                    if (std::hypot(cp.x, cp.y) < 30.)
                        continue;
                    const auto wp = TG::FromLocal(region.frame, cp, p.radiusMeters);
                    if (TG::Distance(p.radiusMeters, pt, wp) < 28.)
                        return true;
                }
                return false;
            };
            const unsigned baseNode = nextSyntheticNode;
            unsigned maxLocal = 0;
            for (auto &ur : urbanRoutes)
            {
                maxLocal = (std::max)(maxLocal, (std::max)(ur.fromNode, ur.toNode));
                auto rid = world::WorldIdentity::ContentKey(p, regId, "traffic5." + ur.suffix);
                PlanetTrafficRoute route{std::move(rid), baseNode + ur.fromNode, baseNode + ur.toNode,
                                         false, std::move(ur.points)};
                route.roundaboutFrom = ur.roundaboutFrom;
                route.roundaboutTo = ur.roundaboutTo;
                if (!route.points.empty())
                {
                    if (route.roundaboutFrom >= 18. || isCardinalGateway(route.points.front()))
                    {
                        portalNodes.push_back({route.from, route.points.front(), route.roundaboutFrom});
                    }
                    if (route.roundaboutTo >= 18. || isCardinalGateway(route.points.back()))
                    {
                        portalNodes.push_back({route.to, route.points.back(), route.roundaboutTo});
                    }
                }
                add(std::move(route));
            }
            nextSyntheticNode = baseNode + maxLocal + 2u;
        }
    }
    auto findPortalStitch = [&](const world::SurfacePoint &endPt, double &rbOut,
                                world::SurfacePoint &snappedOut) -> std::optional<unsigned> {
        unsigned bestNode = 0;
        double bestDist = 42.;
        double bestRb = 0.;
        world::SurfacePoint bestPt = endPt;
        for (const auto &pn : portalNodes)
        {
            const double d = TG::Distance(p.radiusMeters, endPt, pn.point);
            if (d < bestDist)
            {
                bestDist = d;
                bestNode = pn.nodeId;
                bestRb = pn.roundabout;
                bestPt = pn.point;
            }
        }
        if (bestDist < 42.)
        {
            rbOut = bestRb;
            snappedOut = bestPt;
            return bestNode;
        }
        return std::nullopt;
    };

    if (plannedRoads)
    {
        const auto &routes = input->SurfaceRoutes();
        for (size_t i = 0; i < routes.size(); ++i)
        {
            const auto &edge = routes[i];
            if (edge.mode != world::RouteMode::Road || edge.serviceRoad) continue;
            auto id = world::WorldIdentity::ContentKey(p, "overworld", "traffic1.surface." + std::to_string(i));
            PlanetTrafficRoute route{std::move(id), edge.from, edge.to, false, edge.points};
            auto attach = [&](unsigned &node, bool atStart, double &roundabout) {
                if (!input->roadJunctions[node].joinsSettlement) return;
                const auto end = atStart ? route.points.front() : route.points.back();
                world::SurfacePoint snapped = end;
                if (auto portal = findPortalStitch(end, roundabout, snapped))
                {
                    node = *portal;
                    if (TG::Distance(p.radiusMeters, end, snapped) <= .05) return;
                    if (atStart) route.points.insert(route.points.begin(), snapped);
                    else route.points.push_back(snapped);
                }
            };
            attach(route.from, true, route.roundaboutFrom);
            attach(route.to, false, route.roundaboutTo);
            add(std::move(route), .05);
        }
    }
    for (size_t i = 0; i < input->connections.size(); ++i)
    {
        const auto &edge = input->connections[i];
        if (edge.points.size() < 2)
        {
            continue;
        }
        auto id = world::WorldIdentity::ContentKey(p, "overworld", "traffic1.edge." + std::to_string(i));
        if (edge.mode == world::RouteMode::Road && !plannedRoads)
        {
            if (rev5Traffic)
            {
                // Skip removed intra-settlement logical edges; clip intercity highways outside built Ring Roads
                // and unpaved camp perimeters with fine 8m substeps matching WorldStreaming.
                bool intraSettlement = false;
                bool relaySpur = false;
                if (edge.from < input->nodes.size() && edge.to < input->nodes.size())
                {
                    relaySpur = input->nodes[edge.from].relay || input->nodes[edge.to].relay;
                    if (input->nodes[edge.from].regionId == input->nodes[edge.to].regionId)
                    {
                        const auto &reg = input->Region(input->nodes[edge.from].regionId);
                        intraSettlement = (reg.definition.kind == world::RegionKind::Settlement &&
                                           reg.center.space == world::SpaceKind::Surface);
                    }
                }
                if (!intraSettlement && !relaySpur)
                {
                    std::vector<world::SurfacePoint> seg;
                    bool clippedStart = false;
                    unsigned partIdx = 0;
                    auto flushSeg = [&](bool clippedEnd) {
                        if (seg.size() >= 2)
                        {
                            double rbFrom = 0., rbTo = 0.;
                            unsigned fNode = edge.from;
                            if (clippedStart)
                            {
                                world::SurfacePoint snapped = seg.front();
                                if (auto stitched = findPortalStitch(seg.front(), rbFrom, snapped))
                                {
                                    fNode = *stitched;
                                    if (TG::Distance(p.radiusMeters, seg.front(), snapped) > 0.5)
                                    {
                                        seg.insert(seg.begin(), snapped);
                                    }
                                    else
                                    {
                                        seg.front() = snapped;
                                    }
                                }
                                else
                                {
                                    fNode = nextSyntheticNode++;
                                }
                            }
                            unsigned tNode = edge.to;
                            if (clippedEnd)
                            {
                                world::SurfacePoint snapped = seg.back();
                                if (auto stitched = findPortalStitch(seg.back(), rbTo, snapped))
                                {
                                    tNode = *stitched;
                                    if (TG::Distance(p.radiusMeters, seg.back(), snapped) > 0.5)
                                    {
                                        seg.push_back(snapped);
                                    }
                                    else
                                    {
                                        seg.back() = snapped;
                                    }
                                }
                                else
                                {
                                    tNode = nextSyntheticNode++;
                                }
                            }
                            const std::string suffix =
                                partIdx == 0 ? ".road" : (".road." + std::to_string(partIdx));
                            ++partIdx;
                            PlanetTrafficRoute route{id + suffix, fNode, tNode, false, std::move(seg)};
                            route.roundaboutFrom = rbFrom;
                            route.roundaboutTo = rbTo;
                            add(std::move(route));
                        }
                        seg.clear();
                    };
                    for (std::size_t k = 1; k < edge.points.size(); ++k)
                    {
                        const auto &pa = edge.points[k - 1];
                        const auto &pb = edge.points[k];
                        const double segLen = TG::Distance(p.radiusMeters, pa, pb);
                        const unsigned subSteps = (std::max)(1u, unsigned(std::ceil(segLen / 8.)));
                        for (unsigned s = 0; s < subSteps; ++s)
                        {
                            const auto qa = TransitArc(pa, pb, double(s) / subSteps);
                            const auto qb = TransitArc(pa, pb, double(s + 1) / subSteps);
                            const auto qm = TransitArc(pa, pb, (s + .5) / subSteps);
                            if (insideBuiltCity(qm))
                            {
                                flushSeg(true);
                                clippedStart = true;
                                continue;
                            }
                            if (seg.empty())
                            {
                                seg.push_back(qa);
                            }
                            seg.push_back(qb);
                        }
                    }
                    flushSeg(false);
                }
            }
            else
            {
                add({id + ".road", edge.from, edge.to, false, edge.points});
            }
        }
        PlanetTrafficRoute flight{id + ".air", edge.from, edge.to, true};
        const auto a = edge.points.front(), b = edge.points.back();
        auto middle = TransitArc(a, b, .5);
        auto tangent = TransitAdd(b.normal, a.normal, -TG::Dot(a.normal, b.normal));
        if (TG::Dot(tangent, tangent) < 1.e-16)
        {
            continue;
        }
        auto right = TG::Unit(TG::Cross(TG::Unit(tangent), middle.normal));
        auto frame = TG::Frame(middle);
        double offset = std::clamp(TG::Distance(p.radiusMeters, a, b) * .18, 80., 4000.) * (i % 2 ? 1 : -1);
        auto control = TG::Advance(frame, TG::Dot(right, frame.right) * offset,
                                   TG::Dot(right, frame.forward) * offset, p.radiusMeters)
                           .origin;
        for (unsigned n = 0; n <= 32; ++n)
        {
            double t = n / 32.;
            flight.points.push_back(TransitArc(TransitArc(a, control, t), TransitArc(control, b, t), t));
        }
        add(std::move(flight));
    }
    // The macro planner ends each authored city's roads at its first real approach join.
    // Add two directed lane-centre paths on that existing pavement; never invent a bridge across lots.
    std::array<std::string, Overworld::kCityCount> preparedExits;
    if (p.storyPlanet && input->cityCores)
    {
        const auto &net = RoadNetwork::Get();
        for (int city = 0; city < Overworld::kCityCount; ++city)
        {
            const auto &info = Overworld::Cities()[size_t(city)];
            const auto *core = input->cityCores->Find(info.id);
            if (!core || core->approaches.empty())
            {
                continue;
            }
            const auto &approach = core->approaches.front();
            if (approach.points.size() < 2)
            {
                continue;
            }
            auto node = std::find_if(input->nodes.begin(), input->nodes.end(),
                                     [&](const auto &v) { return v.id == "site_" + std::string(info.id); });
            if (node == input->nodes.end())
            {
                continue;
            }
            const unsigned nodeId = unsigned(node - input->nodes.begin());
            if (!rev5Traffic && std::none_of(prepared->begin(), prepared->end(), [&](const auto &v) {
                    return !v.airborne && (v.from == nodeId || v.to == nodeId);
                }))
            {
                continue;
            }
            const auto &region = input->Region(info.id);
            auto at = [&](world::Vector3d local) {
                auto point = TG::FromLocal(region.frame, local, p.radiusMeters);
                point.altitudeMeters = input->terrain.Height(point);
                return point;
            };
            if (TG::Distance(p.radiusMeters, at(approach.join), node->location.position) > .25)
            {
                continue;
            }
            int outgoing = -1, incoming = -1;
            for (size_t lane = 0; lane < net.lanes.size(); ++lane)
            {
                const auto &v = net.lanes[lane];
                if (!TrafficSystem::CoreLane(int(lane), city) || v.slot != 0)
                {
                    continue;
                }
                if (v.from == int(approach.from))
                {
                    outgoing = int(lane);
                }
                if (v.to == int(approach.from))
                {
                    incoming = int(lane);
                }
            }
            if (outgoing < 0 || incoming < 0)
            {
                continue;
            }
            auto lanePoint = [&](Vector2 v) {
                return at({(v.x - info.center.x) * 2, (v.y - info.center.y) * 2, 0});
            };
            auto build = [&](bool entry, int lane) {
                PlanetTrafficRoute route;
                route.id = world::WorldIdentity::ContentKey(
                    p, info.id, entry ? "traffic1.portal.in" : "traffic1.portal.out");
                route.portalCity = city;
                route.lane = lane;
                route.entry = entry;
                const unsigned marker = unsigned(input->nodes.size()) + unsigned(city * 2);
                route.from = entry ? nodeId : marker;
                route.to = entry ? marker + 1 : nodeId;
                auto points = approach.points;
                if (entry)
                {
                    std::reverse(points.begin(), points.end());
                }
                route.points.push_back(entry ? node->location.position
                                             : lanePoint(net.lanes[size_t(lane)].end));
                auto joinLane = [&] {
                    const auto join = entry ? points.front() : points.back();
                    const auto neighbor = entry ? points[1] : points[points.size() - 2];
                    const double dx = neighbor.x - join.x, dy = neighbor.y - join.y,
                                 length = std::hypot(dx, dy);
                    if (length < .001)
                    {
                        return at(join);
                    }
                    const double reach = (std::min)(24., length * .5);
                    return at({join.x + dx / length * reach + side * (entry ? 1 : -1) * dy / length * 1.5,
                               join.y + dy / length * reach - side * (entry ? 1 : -1) * dx / length * 1.5,
                               0});
                };
                if (entry)
                {
                    route.points.push_back(joinLane());
                }
                for (size_t i = 0; i < points.size(); ++i)
                {
                    if ((entry && i == 0) || (!entry && i + 1 == points.size()))
                    {
                        continue;
                    }
                    auto a = points[i == 0 ? 0 : i - 1], b = points[i + 1 < points.size() ? i + 1 : i];
                    const double dx = b.x - a.x, dy = b.y - a.y, length = std::hypot(dx, dy);
                    auto point = points[i];
                    if (length > .001)
                    {
                        point.x += side * dy / length * 1.5;
                        point.y -= side * dx / length * 1.5;
                    }
                    route.points.push_back(at(point));
                }
                if (!entry)
                {
                    route.points.push_back(joinLane());
                }
                route.points.push_back(entry ? lanePoint(net.lanes[size_t(lane)].start)
                                             : node->location.position);
                // Remove zero-length joints before distance/cap preparation.
                route.points.erase(std::unique(route.points.begin(), route.points.end(),
                                               [&](const auto &a, const auto &b) {
                                                   return TG::Distance(p.radiusMeters, a, b) < .01;
                                               }),
                                   route.points.end());
                if (!entry)
                {
                    preparedExits[size_t(city)] = route.id;
                }
                add(std::move(route));
            };
            build(false, incoming);
            build(true, outgoing);
        }
    }
    std::map<std::string, size_t, std::less<>> index;
    std::map<unsigned, std::vector<size_t>> adjacency;
    for (size_t i = 0; i < prepared->size(); ++i)
    {
        index.emplace((*prepared)[i].id, i);
        if (!(*prepared)[i].airborne)
        {
            adjacency[(*prepared)[i].from].push_back(i);
            adjacency[(*prepared)[i].to].push_back(i);
        }
    }
    // A changed procedural frontage may remove a background road. Retire its transient traffic,
    // while keeping player vehicles, aircraft and authored-city traffic on their own saved records.
    const auto procedural = [](const PlanetTrafficActor &actor) {
        return actor.city < 0 && !actor.airborne && actor.routeId.find("/e/traffic5.") != std::string::npos;
    };
    state.actors.erase(std::remove_if(state.actors.begin(), state.actors.end(), [&](const auto &actor) {
        const auto found = index.find(actor.routeId);
        return procedural(actor) && (found == index.end() || actor.distanceMeters > prepared->at(found->second).lengthMeters);
    }), state.actors.end());
    for (const auto &actor : state.actors)
    {
        const auto found = index.find(actor.routeId);
        if (found == index.end())
        {
            throw std::invalid_argument("저장된 행성 교통 경로가 존재하지 않습니다.");
        }
        const auto &route = (*prepared)[found->second];
        if (actor.airborne != route.airborne || (route.portalCity >= 0 && actor.direction != 1) ||
            (actor.city >= 0 && (route.portalCity != actor.city || !route.entry)) ||
            actor.distanceMeters >
                route.lengthMeters + (actor.airborne ? TG::Circumference(p.radiusMeters) * 4 : 0) ||
            (!actor.airborne && actor.distanceMeters < 0) ||
            (actor.airborne && actor.distanceMeters < -TG::Circumference(p.radiusMeters) * 4))
        {
            throw std::invalid_argument("저장된 교통 경로 진행 값이 올바르지 않습니다.");
        }
    }
    PlanetTraffic probe;
    probe.planet = input;
    probe.leftTraffic = legacyLeft;
    state.actors.erase(std::remove_if(state.actors.begin(), state.actors.end(), [&](auto &actor) {
        if (actor.city >= 0)
            return false;
        const auto &route = (*prepared)[index.at(actor.routeId)];
        auto expected = probe.Position(route, actor.distanceMeters, actor.direction);
        const double nominalGround = (std::max)(::world::PlanetTerrain::SeaLevelMeters, input->terrain.Height(expected));
        if (!procedural(actor) || std::abs(expected.altitudeMeters - nominalGround) < 1.25)
            expected.altitudeMeters = nominalGround;
        expected.altitudeMeters += actor.altitudeMeters;
        const double displacement = TG::Distance(p.radiusMeters, actor.position, expected);
        if (procedural(actor))
        {
            if (displacement > 2.1)
                return true;
            actor.position = expected;
        }
        else if (displacement > .25 || std::fabs(actor.position.altitudeMeters - expected.altitudeMeters) > .25)
        {
            throw std::invalid_argument("교통 개체 위치가 저장된 경로 진행 값과 다릅니다.");
        }
        return false;
    }), state.actors.end());
    planet = std::move(input);
    leftTraffic = legacyLeft;
    routes = std::move(prepared);
    routeIndex = std::move(index);
    groundConnections = std::move(adjacency);
    exits = std::move(preparedExits);
    if (state.worldKey.empty())
    {
        state.worldKey = TransitKey(p);
        state.manifestDigest = digest;
        state.randomState = unsigned(world::WorldIdentity::StreamSeed(p, "overworld", "planet_traffic")) | 1u;
    }
}
const PlanetTrafficRoute *PlanetTraffic::Find(std::string_view id) const
{
    auto found = routeIndex.find(id);
    return found == routeIndex.end() ? nullptr : &routes->at(found->second);
}
world::SurfacePoint PlanetTraffic::Position(const PlanetTrafficRoute &route, double distance,
                                            int direction) const
{
    if (!planet || route.points.size() < 2 || route.distances.size() != route.points.size() ||
        route.lengthMeters <= 0 || !std::isfinite(distance) || std::fabs(distance) > 1.e8 ||
        (direction != 1 && direction != -1))
    {
        throw std::invalid_argument("Invalid spherical traffic route sample");
    }
    const double clamped = std::clamp(distance, 0., route.lengthMeters);
    auto upper = std::upper_bound(route.distances.begin(), route.distances.end(), clamped);
    size_t i = std::clamp(size_t(upper - route.distances.begin()), size_t(1), route.points.size() - 1);
    double segment = route.distances[i] - route.distances[i - 1];
    auto point = TransitArc(route.points[i - 1], route.points[i],
                            segment > 0 ? (clamped - route.distances[i - 1]) / segment : 0);
    const double radius = planet->terrain.Planet().radiusMeters;
    auto frame = TG::Frame(point);
    auto tangent = TransitAdd(route.points[i].normal, route.points[i - 1].normal,
                              -TG::Dot(route.points[i - 1].normal, route.points[i].normal));
    if (planet->layoutRevision >= 8 && !route.airborne && route.portalCity < 0 &&
        route.id.find("/e/traffic5.") == std::string::npos)
    {
        // The offset lane must stay continuous where curved centerline samples meet.
        auto centerline = [&](double progress) {
            progress = std::clamp(progress, 0., route.lengthMeters);
            auto next = std::upper_bound(route.distances.begin(), route.distances.end(), progress);
            const auto n = std::clamp(size_t(next - route.distances.begin()), size_t(1), route.points.size() - 1);
            const double span = route.distances[n] - route.distances[n - 1];
            return TransitArc(route.points[n - 1], route.points[n], span > 0 ? (progress - route.distances[n - 1]) / span : 0.);
        };
        const auto from = centerline(clamped - 1.5), to = centerline(clamped + 1.5);
        tangent = TransitAdd(to.normal, from.normal, -TG::Dot(from.normal, to.normal));
    }
    if (TG::Dot(tangent, tangent) < 1.e-18)
    {
        return point;
    }
    tangent = TG::Unit(TransitAdd(tangent, point.normal, -TG::Dot(tangent, point.normal)));
    if (route.airborne && distance != clamped)
    {
        point = TG::Advance(frame, TG::Dot(tangent, frame.right) * (distance - clamped),
                            TG::Dot(tangent, frame.forward) * (distance - clamped), radius)
                    .origin;
    }
    else if (!route.airborne && route.portalCity < 0)
    {
        // The game uses downward local Y: match RoadNetwork::RightOf({x,y}) == {-y,x}.
        auto right =
            TG::Unit(leftTraffic ? TG::Cross(tangent, point.normal) : TG::Cross(point.normal, tangent));
        // Keep full two-way lane separation all the way to highway endpoints so opposing traffic
        // never collapses to a single head-on deadlock point in outskirts zones.
        const double lane = 1.5 * direction;
        point = TG::Advance(frame, TG::Dot(right, frame.right) * lane, TG::Dot(right, frame.forward) * lane,
                            radius)
                    .origin;
    }
    return point;
}
static bool IsProceduralCityTraffic(const PlanetTrafficRoute &route)
{
    return route.id.find("/e/traffic5.") != std::string::npos;
}

static size_t RuralTrafficLimit(bool mixed)
{
    const auto previous = mixed ? PlanetTraffic::GroundLimit / 3 : PlanetTraffic::GroundLimit;
    return (previous * 7 + 5) / 10;
}

bool PlanetTraffic::InsideCore(const world::SurfacePoint &point) const
{
    if (!planet->cityCores)
    {
        return false;
    }
    for (const auto &core : planet->cityCores->cities)
    {
        if (TG::Distance(planet->terrain.Planet().radiusMeters, point,
                         planet->Region(core.regionId).center.position) < core.radiusMeters + 30)
        {
            return true;
        }
    }
    return false;
}
bool PlanetTraffic::Blocked(const world::SurfacePoint &point, double clearance) const
{
    if (!std::isfinite(clearance) || clearance < 0 || clearance > 8)
    {
        throw std::invalid_argument("Invalid traffic clearance");
    }
    if (!planet)
    {
        return false;
    }
    for (const auto &actor : state.actors)
    {
        if (actor.city < 0 && actor.collisionReady &&
            (!actor.airborne || (actor.health <= 0 && actor.altitudeMeters == 0)) &&
            std::abs(actor.position.altitudeMeters - point.altitudeMeters) < 1.55 + clearance &&
            TransitHull(actor, point, planet->terrain.Planet().radiusMeters, clearance))
        {
            return true;
        }
    }
    return false;
}
std::optional<double> PlanetTraffic::NearestGroundDistance(const world::SurfacePoint &origin,
                                                           double rangeMeters) const
{
    if (!planet)
    {
        return std::nullopt;
    }
    const double radius = planet->terrain.Planet().radiusMeters;
    double best = rangeMeters;
    bool found = false;
    for (const auto &actor : state.actors)
    {
        if (actor.city >= 0 || actor.airborne || !actor.collisionReady || actor.health <= 0 ||
            std::abs(actor.position.altitudeMeters - origin.altitudeMeters) >= 1.3)
        {
            continue;
        }
        const double dist = TG::Distance(radius, actor.position, origin);
        if (dist < best)
        {
            best = dist;
            found = true;
        }
    }
    return found ? std::optional<double>(best) : std::nullopt;
}
bool PlanetTraffic::CommandeerNearest(const world::SurfacePoint &origin, double rangeMeters,
                                      world::SurfacePoint &outPos, world::Vector3d &outHeading,
                                      int &outHealth, bool &outOccupied, std::uint64_t *outActorId,
                                      const std::function<bool(const PlanetTrafficActor &)> &canBoard)
{
    if (!planet)
    {
        return false;
    }
    const double radius = planet->terrain.Planet().radiusMeters;
    size_t bestIndex = state.actors.size();
    double bestDist = rangeMeters;
    for (size_t i = 0; i < state.actors.size(); ++i)
    {
        const auto &actor = state.actors[i];
        if (actor.city >= 0 || actor.airborne || !actor.collisionReady || actor.health <= 0 ||
            std::abs(actor.position.altitudeMeters - origin.altitudeMeters) >= 1.3)
        {
            continue;
        }
        const double dist = TG::Distance(radius, actor.position, origin);
        if (dist < bestDist)
        {
            bestDist = dist;
            bestIndex = i;
        }
    }
    if (bestIndex >= state.actors.size())
    {
        return false;
    }
    const auto actor = state.actors[bestIndex];
    if (canBoard && !canBoard(actor))
    {
        return false;
    }
    state.actors.erase(state.actors.begin() + std::ptrdiff_t(bestIndex));
    outPos = actor.position;
    outHeading = actor.heading;
    outHealth = (std::min)(GroundVehicle::MaxHealth, (std::max)(20, actor.health));
    outOccupied = actor.occupied;
    if (outActorId)
    {
        *outActorId = actor.id;
    }
    return true;
}
bool PlanetTraffic::Damage(std::uint64_t id, int amount, bool playerOwned)
{
    const auto found = std::find_if(state.actors.begin(), state.actors.end(),
                                    [&](const auto &actor) { return actor.id == id; });
    if (found == state.actors.end() || found->health <= 0 || amount <= 0)
    {
        return false;
    }
    if (found->city >= 0)
    {
        auto *cities = Game::Get().SurfaceCities();
        if (!cities)
        {
            return false;
        }
        bool hit = false;
        cities->Observe(Game::Get().GetState(), *Game::Get().Surface(), found->city, [&] {
            hit = cities->Traffic(found->city).DamageVehicle(found->cityVehicle, amount, playerOwned);
        });
        return hit;
    }
    found->health = (std::max)(0, found->health - amount);
    if (found->health == 0)
    {
        const bool report = playerOwned && found->occupied;
        found->speedMeters = 0;
        found->knockVelocity = {};
        found->knockYawSpeed = 0.f;
        found->farSeconds = 0;
        found->occupied = false;
        if (const auto *surf = Game::Get().Surface(); surf && surf->Ready())
        {
            const double dist = TG::Distance(surf->Planet().radiusMeters, found->position, surf->Pose().origin);
            if (dist < 56.0)
            {
                const float prox = float(1.0 - dist / 56.0);
                Game::Get().GetState().AddCameraImpulse(
                    {0.f, .07f * prox}, Game::Clamp(.90f * prox * prox + .12f * prox, .08f, .92f));
            }
        }
        if (report)
        {
            PlanetSecurity::Report(Offense::VehicleDestruction, found->position);
        }
    }
    return true;
}
void PlanetTraffic::ApplyImpulse(std::uint64_t id, Vector2 localImpulseMetersPerSec, float yawImpulse,
                                 float pitchKick, float rollKick, const world::SurfaceSession &session)
{
    const auto found = std::find_if(state.actors.begin(), state.actors.end(),
                                    [&](const auto &actor) { return actor.id == id; });
    if (found == state.actors.end() || found->health <= 0 || found->airborne || found->city >= 0)
    {
        return;
    }
    found->knockVelocity.x = Game::Clamp(found->knockVelocity.x + localImpulseMetersPerSec.x, -16.f, 16.f);
    found->knockVelocity.y = Game::Clamp(found->knockVelocity.y + localImpulseMetersPerSec.y, -16.f, 16.f);
    found->knockYawSpeed = Game::Clamp(found->knockYawSpeed + yawImpulse, -3.5f, 3.5f);
    found->pitch = Game::Clamp(found->pitch + pitchKick, -.18f, .18f);
    found->bank = Game::Clamp(found->bank + rollKick, -.18f, .18f);
    found->speedMeters = (std::min)(found->speedMeters, 1.5);
    (void)session;
}
bool PlanetTraffic::PushByPlayerVehicle(const world::SurfaceSession &session, Vector2 playerLocalPos,
                                        Vector2 &playerVelocity, float playerMassKg, float playerRadiusUnits, float dt)
{
    if (!planet || dt <= 0.f)
    {
        return false;
    }
    const double radius = planet->terrain.Planet().radiusMeters;
    const auto &hero = session.Pose().origin;
    const double playerSpeedUnits = std::hypot(playerVelocity.x, playerVelocity.y);
    if (playerSpeedUnits < .25)
    {
        return false;
    }
    bool collided = false;
    for (auto &actor : state.actors)
    {
        if (actor.city >= 0 || actor.airborne || actor.health <= 0)
        {
            continue;
        }
        if (std::abs(actor.position.altitudeMeters - hero.altitudeMeters) > 2.2 ||
            TG::Distance(radius, actor.position, hero) > 14.0)
        {
            continue;
        }
        const auto aLocal = session.Local(actor.position);
        const Vector2 actorPos{float(aLocal.x / 2.), float(aLocal.y / 2.)};
        const Vector2 delta{actorPos.x - playerLocalPos.x, actorPos.y - playerLocalPos.y};
        const float dist = std::hypot(delta.x, delta.y);
        const float minSep = playerRadiusUnits + 1.05f;
        if (dist >= minSep || dist < 1e-4f)
        {
            continue;
        }
        const Vector2 n{delta.x / dist, delta.y / dist};
        // Convert actor heading/velocity into session.Origin() units/s (1 unit = 2 meters).
        const float aYaw = float(std::atan2(TG::Dot(actor.heading, session.Origin().forward),
                                            TG::Dot(actor.heading, session.Origin().right)));
        const Vector2 vActorUnits{float(std::cos(aYaw) * actor.speedMeters * .5) + actor.knockVelocity.x * .5f,
                                  float(std::sin(aYaw) * actor.speedMeters * .5) + actor.knockVelocity.y * .5f};
        const Vector2 vRel{playerVelocity.x - vActorUnits.x, playerVelocity.y - vActorUnits.y};
        const float vApproach = vRel.x * n.x + vRel.y * n.y;
        if (vApproach <= .15f)
        {
            continue;
        }
        const float actorMass = VehicleMass(actor.id, false);
        const float invP = 1.f / (std::max)(50.f, playerMassKg);
        const float invA = 1.f / actorMass;
        const float restitution = .32f;
        const float j = (1.f + restitution) * vApproach / (invP + invA);
        // Player velocity impulse (in world units/s).
        const float dvPlayer = j * invP;
        playerVelocity.x -= n.x * dvPlayer;
        playerVelocity.y -= n.y * dvPlayer;
        // Traffic actor impulse (converted to meters/s = 2 * units/s).
        const float dvActorMeters = Game::Clamp(j * invA * 2.f, 0.f, 15.f);
        const float cross = std::cos(aYaw) * n.y - std::sin(aYaw) * n.x;
        ApplyImpulse(actor.id, {n.x * dvActorMeters, n.y * dvActorMeters},
                     Game::Clamp(-cross * dvActorMeters * .28f, -2.6f, 2.6f),
                     Game::Clamp(dvActorMeters * .008f, -.08f, .08f),
                     Game::Clamp(cross * dvActorMeters * .014f, -.10f, .10f), session);
        if (vApproach > 3.5f)
        {
            Damage(actor.id, int((vApproach - 2.f) * (playerMassKg / 320.f)), true);
        }
        Game::Get().GetState().AddCameraImpulse(
            {-n.x * Game::Clamp(dvPlayer * .035f, .02f, .18f),
             -n.y * Game::Clamp(dvPlayer * .035f, .02f, .18f)},
            Game::Clamp(vApproach / 11.f, .18f, .88f));
        collided = true;
    }
    return collided;
}
bool PlanetTraffic::Contains(const PlanetTrafficActor &actor, const world::SurfacePoint &point,
                             double padding) const
{
    if (!planet || actor.city >= 0 ||
        !TransitHull(actor, point, planet->terrain.Planet().radiusMeters, padding))
    {
        return false;
    }
    const auto &mesh = models::ResourceAssets::Get(TransitModel(actor).resourceId);
    return point.altitudeMeters >= actor.position.altitudeMeters + mesh.minimum.z * 2 - padding &&
           point.altitudeMeters <= actor.position.altitudeMeters + mesh.maximum.z * 2 + padding;
}
bool PlanetTraffic::Outside(const PlanetTrafficActor &actor, const GameState &world,
                            const world::SurfaceSession &session, float padding) const
{
    const double radius = session.Planet().radiusMeters;
    const auto camera = session.PointAt(world.cameraPosition.x * 2, world.cameraPosition.y * 2);
    if (TG::Distance(radius, actor.position, session.Pose().origin) > 2000 &&
        TG::Distance(radius, actor.position, camera) > 2000)
    {
        return true;
    }
    auto base = actor.position;
    base.altitudeMeters -= actor.altitudeMeters;
    const auto local = session.Local(base);
    Vector2 position{float(local.x / 2), float(local.y / 2)};
    auto viewCamera = [&](Vector2 camera) {
        const float offset =
            world.surfaceCameraHeight * WorldCamera::IsoZScale() / (2.f * WorldCamera::IsoYScale());
        return Vector2{camera.x - offset, camera.y - offset};
    };
    if (actor.airborne)
    {
        AircraftActor projected;
        projected.id = actor.id;
        projected.type = models::AircraftType((actor.id / 2) % size_t(models::AircraftType::Count));
        projected.alternate = actor.id % 2 != 0;
        projected.position = position;
        projected.altitude = float((local.z + actor.altitudeMeters) / 2);
        projected.yaw = float(std::atan2(TG::Dot(actor.heading, session.Origin().forward),
                                         TG::Dot(actor.heading, session.Origin().right)));
        projected.bank = actor.bank;
        return AirTraffic::OutsideVisibleFootprint(projected, viewCamera(world.cameraPosition), padding,
                                                   float(local.z / 2)) &&
               AirTraffic::OutsideVisibleFootprint(projected, viewCamera(world.playerPosition), padding,
                                                   float(local.z / 2));
    }
    return TrafficSystem::OutsideView(position, viewCamera(world.cameraPosition), padding,
                                      float(local.z / 2)) &&
           TrafficSystem::OutsideView(position, viewCamera(world.playerPosition), padding,
                                      float(local.z / 2));
}
std::vector<PlanetTrafficLink> PlanetTraffic::Links() const
{
    std::vector<PlanetTrafficLink> links;
    for (const auto &actor : state.actors)
    {
        if (actor.city >= 0)
        {
            links.push_back({actor.id, actor.cityVehicle, actor.city});
        }
    }
    return links;
}
void PlanetTraffic::SyncDamage(const TrafficVehicle &car)
{
    if (!car.globalId)
    {
        return;
    }
    auto actor = std::find_if(state.actors.begin(), state.actors.end(),
                              [&](const auto &v) { return v.id == car.globalId; });
    if (actor != state.actors.end() && actor->city >= 0)
    {
        actor->health = car.health;
        actor->occupied = car.occupied;
        actor->speedMeters = car.speed * 2;
        actor->wreckSeconds = car.wreckSeconds;
    }
}
void PlanetTraffic::SyncCity(int city, const TrafficSystem &traffic, const world::SurfaceSession &session)
{
    auto &g = Game::Get();
    if (!g.SurfaceCities() || !session.Ready() || city < 0 || city >= Overworld::kCityCount ||
        std::none_of(state.actors.begin(), state.actors.end(), [&](const auto &v) { return v.city == city; }))
    {
        return;
    }
    const auto &frame =
        session.Stream().Snapshot()->planet->Region(Overworld::Cities()[size_t(city)].id).frame;
    state.actors.erase(
        std::remove_if(state.actors.begin(), state.actors.end(),
                       [&](auto &actor) {
                           if (actor.city != city)
                           {
                               return false;
                           }
                           auto car = std::find_if(traffic.Vehicles().begin(), traffic.Vehicles().end(),
                                                   [&](const auto &v) { return v.globalId == actor.id; });
                           if (car == traffic.Vehicles().end())
                           {
                               return true; // The city retired the real wreck, not a second copy.
                           }
                           actor.cityVehicle = car->id;
                           actor.position = *g.SurfaceCities()->Point(session, city, car->position);
                           auto h = world::Vector3d{
                               frame.right.x * std::cos(car->yaw) + frame.forward.x * std::sin(car->yaw),
                               frame.right.y * std::cos(car->yaw) + frame.forward.y * std::sin(car->yaw),
                               frame.right.z * std::cos(car->yaw) + frame.forward.z * std::sin(car->yaw)};
                           actor.heading = TG::Unit(
                               TransitAdd(h, actor.position.normal, -TG::Dot(h, actor.position.normal)));
                           actor.health = car->health;
                           actor.occupied = car->occupied;
                           actor.speedMeters = car->speed * 2;
                           actor.wreckSeconds = car->wreckSeconds;
                           actor.farSeconds = 0;
                           return false;
                       }),
        state.actors.end());
}
bool PlanetTraffic::Depart(int city, TrafficVehicle &car)
{
    if (!planet || city < 0 || city >= Overworld::kCityCount || car.health <= 0 || car.turnDistance >= 0)
    {
        return false;
    }
    const auto *exit = Find(exits[size_t(city)]);
    if (!exit || exit->lane != car.lane)
    {
        return false;
    }
    const auto &lane = RoadNetwork::Get().lanes[size_t(car.lane)];
    if (car.distance < lane.length - .001f)
    {
        return false;
    }
    auto actor = std::find_if(state.actors.begin(), state.actors.end(),
                              [&](const auto &v) { return car.globalId && v.id == car.globalId; });
    if (car.globalId && (actor == state.actors.end() || actor->city != city || actor->cityVehicle != car.id))
    {
        return false;
    }
    if (!car.globalId && (std::count_if(state.actors.begin(), state.actors.end(),
                                        [](const auto &v) { return !v.airborne; }) >= GroundLimit ||
                          state.nextId > std::numeric_limits<std::uint64_t>::max() - 4))
    {
        return false;
    }
    auto point = Position(*exit, 0, 1);
    point.altitudeMeters = planet->terrain.Height(point);
    // Do not merge into a queued portal vehicle or a blocked approach.
    const auto *session = Game::Get().Surface();
    if (!session || !session->LandingClear(point, .8))
    {
        return false;
    }
    for (const auto &other : state.actors)
    {
        if (other.id != car.globalId && other.city < 0 && !other.airborne &&
            TG::Distance(planet->terrain.Planet().radiusMeters, point, other.position) < 7)
        {
            return false;
        }
    }
    if (!car.globalId)
    {
        const auto id = state.nextId + (car.id % 4 + 4 - state.nextId % 4) % 4;
        state.nextId = id + 1;
        PlanetTrafficActor created;
        created.id = id;
        state.actors.push_back(created);
        actor = std::prev(state.actors.end());
    }
    actor->city = -1;
    actor->cityVehicle = 0;
    actor->routeId = exit->id;
    actor->distanceMeters = 0;
    actor->direction = 1;
    actor->position = point;
    actor->speedMeters = car.speed * 2;
    actor->farSeconds = 0;
    actor->health = car.health;
    actor->occupied = car.occupied;
    actor->wreckSeconds = car.wreckSeconds;
    auto ahead = Position(*exit, .25, 1);
    actor->heading = TG::Unit(TransitAdd(ahead.normal, point.normal, -TG::Dot(ahead.normal, point.normal)));
    car.departed = true;
    profiling::Count(profiling::Counter::TrafficHandoffs);
    return true;
}
bool PlanetTraffic::Arrive(PlanetTrafficActor &actor, const PlanetTrafficRoute &route,
                           const world::SurfaceSession &session)
{
    auto *cities = Game::Get().SurfaceCities();
    if (!cities || route.portalCity < 0 || !route.entry || actor.health <= 0)
    {
        return false;
    }
    auto &traffic = cities->Traffic(route.portalCity);
    if (traffic.vehicles.size() >= TrafficSystem::kVehicleLimit ||
        traffic.nextId > std::numeric_limits<std::uint64_t>::max() - 4 ||
        std::count_if(state.actors.begin(), state.actors.end(),
                      [&](const auto &v) { return v.city == route.portalCity; }) >= CityLimit)
    {
        return false;
    }
    const auto &lane = RoadNetwork::Get().lanes[size_t(route.lane)];
    for (const auto &car : traffic.vehicles)
    {
        if (Game::Distance(car.position, lane.start) < 4 ||
            (car.reservedTo == route.lane && car.turnDistance >= 0))
        {
            return false;
        }
    }
    auto point = *cities->Point(session, route.portalCity, lane.start);
    if (!session.LandingClear(point, .8) ||
        cities->OccupiedAt(Game::Get().GetState(), session, point, route.portalCity) ||
        (CivicJustice::IsExterior() &&
         TG::Distance(session.Planet().radiusMeters, point, session.Pose().origin) < 3) ||
        (Game::Get().SurfaceParty() && Game::Get().SurfaceParty()->Blocked(point, .8)) ||
        PlanetSecurity::OfficerBlocked(point, .8))
    {
        return false;
    }
    TrafficVehicle car;
    car.id = traffic.nextId + (actor.id % 4 + 4 - traffic.nextId % 4) % 4;
    car.globalId = actor.id;
    car.lane = route.lane;
    car.distance = 0;
    car.position = car.previousPosition = lane.start;
    car.yaw = car.previousYaw = std::atan2(lane.direction.y, lane.direction.x);
    car.speed = (std::min)(float(actor.speedMeters / 2), lane.speedLimit);
    car.health = actor.health;
    car.occupied = actor.occupied;
    car.wreckSeconds = actor.wreckSeconds;
    traffic.ChooseExit(car); // Prepare before either ownership record changes.
    traffic.vehicles.push_back(car);
    traffic.nextId = car.id + 1;
    actor.city = route.portalCity;
    actor.cityVehicle = car.id;
    actor.position = point;
    actor.distanceMeters = route.lengthMeters;
    actor.farSeconds = 0;
    actor.speedMeters = car.speed * 2;
    const auto &frame =
        session.Stream().Snapshot()->planet->Region(Overworld::Cities()[size_t(route.portalCity)].id).frame;
    const world::Vector3d heading{frame.right.x * std::cos(car.yaw) + frame.forward.x * std::sin(car.yaw),
                                  frame.right.y * std::cos(car.yaw) + frame.forward.y * std::sin(car.yaw),
                                  frame.right.z * std::cos(car.yaw) + frame.forward.z * std::sin(car.yaw)};
    actor.heading = TG::Unit(TransitAdd(heading, point.normal, -TG::Dot(heading, point.normal)));
    profiling::Count(profiling::Counter::TrafficHandoffs);
    return true;
}
ProceduralSignalState IntersectionSignalController::Evaluate(const world::SurfaceIntersection &intersection,
                                                             double worldTimeSeconds, bool mainLeftDemand,
                                                             bool sideLeftDemand, bool pedestrianDemand,
                                                             int emergencyAxis)
{
    ProceduralSignalState s;
    if (intersection.control != world::IntersectionControl::Signalized)
    {
        // Unsignalized (2x2), Yield, Roundabout, and GradeSeparated junctions have no traffic lights.
        s.mainThrough = s.mainLeft = s.sideThrough = s.sideLeft = TrafficLight::Green;
        s.cycleSeconds = 0.;
        return s;
    }
    const bool sixLane = intersection.maxLanes >= 6;
    const double dMain = sixLane ? 14. : 12.;
    const double dMainAmb = 3.;
    const double dClear = 1.5;
    const double dMainLeft = mainLeftDemand ? (sixLane ? 6. : 5.) : 0.;
    const double dMainLeftAmb = mainLeftDemand ? 2.5 : 0.;
    const double dMainLeftClear = mainLeftDemand ? 1.5 : 0.;
    const double dSide = sixLane ? 11. : 10.;
    const double dSideAmb = 3.;
    const double dSideClear = 1.5;
    const double dSideLeft = sideLeftDemand ? 5. : 0.;
    const double dSideLeftAmb = sideLeftDemand ? 2.5 : 0.;
    const double dSideLeftClear = sideLeftDemand ? 1.5 : 0.;
    const double dAllWalk = (intersection.hasAllWalk && pedestrianDemand) ? 8. : 0.;
    const double dAllWalkClear = dAllWalk > 0. ? 1.5 : 0.;

    const double cycle = dMain + dMainAmb + dClear + dMainLeft + dMainLeftAmb + dMainLeftClear + dSide +
                         dSideAmb + dSideClear + dSideLeft + dSideLeftAmb + dSideLeftClear + dAllWalk +
                         dAllWalkClear;
    s.cycleSeconds = cycle;

    if (emergencyAxis == 0 || emergencyAxis == 1)
    {
        s.emergencyPreempted = true;
        s.mainThrough = (emergencyAxis == 0) ? TrafficLight::Green : TrafficLight::Red;
        s.sideThrough = (emergencyAxis == 1) ? TrafficLight::Green : TrafficLight::Red;
        s.mainLeft = s.sideLeft = TrafficLight::Red;
        s.mainWalkGreen = s.sideWalkGreen = false;
        s.rightTurnBlockedMain = sixLane && s.mainThrough != TrafficLight::Green;
        s.rightTurnBlockedSide = sixLane && s.sideThrough != TrafficLight::Green;
        return s;
    }

    double t = std::fmod(worldTimeSeconds + intersection.greenWaveOffsetSeconds, cycle);
    if (t < 0.)
    {
        t += cycle;
    }
    s.mainThrough = s.mainLeft = s.sideThrough = s.sideLeft = TrafficLight::Red;

    auto consume = [&](double dur) -> bool {
        if (dur <= 0.)
        {
            return false;
        }
        if (t < dur)
        {
            return true;
        }
        t -= dur;
        return false;
    };
    if (consume(dMain))
    {
        s.mainThrough = TrafficLight::Green;
        if (pedestrianDemand && !intersection.hasAllWalk)
        {
            s.mainWalkGreen = true;
            s.mainWalkFlashing = (dMain - t) <= 4.;
        }
    }
    else if (consume(dMainAmb))
    {
        s.mainThrough = TrafficLight::Amber;
    }
    else if (consume(dClear))
    {
    }
    else if (consume(dMainLeft))
    {
        // Protected left turn: all pedestrian crosswalks strictly Red (zero conflict).
        s.mainLeft = TrafficLight::Green;
    }
    else if (consume(dMainLeftAmb))
    {
        s.mainLeft = TrafficLight::Amber;
    }
    else if (consume(dMainLeftClear))
    {
    }
    else if (consume(dSide))
    {
        s.sideThrough = TrafficLight::Green;
        if (pedestrianDemand && !intersection.hasAllWalk)
        {
            s.sideWalkGreen = true;
            s.sideWalkFlashing = (dSide - t) <= 4.;
        }
    }
    else if (consume(dSideAmb))
    {
        s.sideThrough = TrafficLight::Amber;
    }
    else if (consume(dSideClear))
    {
    }
    else if (consume(dSideLeft))
    {
        s.sideLeft = TrafficLight::Green;
    }
    else if (consume(dSideLeftAmb))
    {
        s.sideLeft = TrafficLight::Amber;
    }
    else if (consume(dSideLeftClear))
    {
    }
    else if (consume(dAllWalk))
    {
        s.mainWalkGreen = s.sideWalkGreen = true;
        s.mainWalkFlashing = s.sideWalkFlashing = (dAllWalk - t) <= 4.;
    }
    s.rightTurnBlockedMain = sixLane && s.mainThrough != TrafficLight::Green;
    s.rightTurnBlockedSide = sixLane && s.sideThrough != TrafficLight::Green;
    return s;
}
TrafficLight IntersectionSignalController::ApproachLight(const world::SurfaceIntersection &intersection,
                                                         double approachYaw, TrafficTurn turn,
                                                         double worldTimeSeconds, int emergencyAxis)
{
    if (intersection.control != world::IntersectionControl::Signalized)
    {
        return TrafficLight::Green;
    }
    const auto state = Evaluate(intersection, worldTimeSeconds, true, true, true, emergencyAxis);
    const double diff = std::remainder(approachYaw - intersection.mainAxisYaw, kPi);
    const bool isMainAxis = std::fabs(diff) < kPi * .25;
    if (turn == TrafficTurn::Left)
    {
        // Shared single-lane procedural approaches allow permissive left turns on through-green
        // (yielding to oncoming straight/right traffic via Conflicts) so lead left-turners
        // never stall the entire lane during a green gantry light.
        const TrafficLight leftLight = isMainAxis ? state.mainLeft : state.sideLeft;
        const TrafficLight throughLight = isMainAxis ? state.mainThrough : state.sideThrough;
        return (leftLight == TrafficLight::Green || throughLight == TrafficLight::Green)
                   ? TrafficLight::Green
                   : leftLight;
    }
    if (turn == TrafficTurn::Right && intersection.maxLanes >= 6)
    {
        return isMainAxis ? state.mainThrough : state.sideThrough;
    }
    return isMainAxis ? state.mainThrough : state.sideThrough;
}

const PlanetTrafficRoute *PlanetTraffic::NextRoad(const PlanetTrafficRoute &route, int direction, std::uint64_t actor) const
{
    const unsigned node = direction > 0 ? route.to : route.from;
    const PlanetTrafficRoute *next = nullptr;
    unsigned best = 0;
    const auto adjacent = groundConnections.find(node);
    if (adjacent != groundConnections.end())
    {
        for (const size_t index : adjacent->second)
        {
            const auto &candidate = routes->at(index);
            if (candidate.id == route.id ||
                (candidate.portalCity >= 0 && (candidate.from != node ||
                 (route.portalCity >= 0 && candidate.portalCity == route.portalCity))))
                continue;
            // A driver must keep the same intended turn while approaching a signal.
            const unsigned choice = unsigned(index + 1) * 2654435761u ^ unsigned(actor) * 2246822519u;
            const unsigned score = (choice ^ (choice >> 16)) * 3266489917u;
            if (!next || score > best)
            {
                next = &candidate;
                best = score;
            }
        }
    }
    return next;
}
world::Vector3d PlanetTraffic::JunctionPath::Sample(double t) const
{
    auto cubic = [](const auto &points, double t) {
        const double u = 1. - std::clamp(t, 0., 1.);
        t = 1. - u;
        return TransitAdd(TransitAdd(TransitAdd(
            {points[0].x * u*u*u, points[0].y * u*u*u, points[0].z * u*u*u},
            points[1], 3*u*u*t), points[2], 3*u*t*t), points[3], t*t*t);
    };
    if (ringRadius <= 0.)
    {
        const double blend = 4 * t * (1 - t);
        return TransitAdd(cubic(control, t), shoulderOffset, blend * blend);
    }
    constexpr double approach = .23;
    if (t < approach)
        return cubic(control, t / approach);
    if (t > 1. - approach)
        return cubic(exitControl, (t - 1. + approach) / approach);
    const double angle = ringStart - ringSweep * (t - approach) / (1. - approach * 2.);
    return {ringRadius * std::cos(angle), ringRadius * std::sin(angle), ringHeight};
}
bool PlanetTraffic::JunctionPath::Conflicts(const JunctionPath &other, double radius) const
{
    constexpr int segments = 10;
    std::array<Vector2, segments + 1> one{}, two{};
    for (int i = 0; i <= segments; ++i)
    {
        const auto a = Sample(double(i) / segments);
        const auto b = TG::ToLocal(frame, TG::FromLocal(other.frame, other.Sample(double(i) / segments), radius), radius);
        one[i] = {float(a.x), float(a.y)};
        two[i] = {float(b.x), float(b.y)};
    }
    for (int a = 0; a < segments; ++a)
        for (int b = 0; b < segments; ++b)
        {
            const auto u = Sub(one[a + 1], one[a]), v = Sub(two[b + 1], two[b]);
            const auto d = Sub(two[b], one[a]);
            const float den = Cross(u, v);
            if (std::abs(den) > .0001f)
            {
                const float s = Cross(d, v) / den, t = Cross(d, u) / den;
                if (s >= 0 && s <= 1 && t >= 0 && t <= 1)
                    return true;
            }
            if ((std::min)({SegmentDistance(one[a], two[b], two[b+1]),
                            SegmentDistance(one[a+1], two[b], two[b+1]),
                            SegmentDistance(two[b], one[a], one[a+1]),
                            SegmentDistance(two[b+1], one[a], one[a+1])}) < 1.95f)
                return true;
        }
    return false;
}
PlanetTraffic::JunctionPath PlanetTraffic::Connect(const PlanetTrafficRoute &from, int forward,
                                                    const PlanetTrafficRoute &to, int onward, double offset) const
{
    JunctionPath path;
    path.frame = TG::Frame(forward > 0 ? from.points.back() : from.points.front());
    const double radius = planet->terrain.Planet().radiusMeters;
    const double circle = forward > 0 ? from.roundaboutTo : from.roundaboutFrom;
    const double cutoff = circle > 0 ? circle + 4. : 12.;
    path.entering = (std::min)(cutoff, from.lengthMeters * .39);
    path.leaving = (std::min)(cutoff, to.lengthMeters * .39);
    auto read = [&](const PlanetTrafficRoute &r, double progress, int direction) {
        return TG::ToLocal(path.frame, Position(r, progress, direction), radius);
    };
    const double begin = forward > 0 ? from.lengthMeters - path.entering : path.entering;
    const double end = onward > 0 ? path.leaving : to.lengthMeters - path.leaving;
    auto &c = path.control;
    c[0] = read(from, begin, forward);
    c[3] = read(to, end, onward);
    const auto p = read(from, begin - forward * .5, forward), q = read(to, end + onward * .5, onward);
    const auto in = TG::Unit(TransitAdd(c[0], p, -1));
    const auto out = TG::Unit(TransitAdd(q, c[3], -1));
    const double turn = std::atan2(in.x * out.y - in.y * out.x, in.x * out.x + in.y * out.y);
    if (std::abs(turn) > .52)
        path.turn = turn < 0 ? TrafficTurn::Left : TrafficTurn::Right;
    const double tangent = path.turn == TrafficTurn::Straight ? .67 : .58;
    c[1] = TransitAdd(c[0], in, path.entering * tangent);
    c[2] = TransitAdd(c[3], out, -path.leaving * tangent);
    const double acrossX = c[0].y - c[3].y, acrossY = c[3].x - c[0].x;
    const double chord = std::hypot(acrossX, acrossY);
    if (offset != 0. && chord > .01)
        path.shoulderOffset = {acrossX * offset / chord, acrossY * offset / chord, 0.};
    if (circle > 0 && path.entering > circle && path.leaving > circle)
    {
        path.ringRadius = circle * .76;
        path.ringHeight = (c[0].z + c[3].z) * .5;
        constexpr double mergeAngle = .21;
        const double a = std::atan2(c[0].y, c[0].x), b = std::atan2(c[3].y, c[3].x);
        path.ringStart = a - mergeAngle;
        path.ringSweep = std::fmod(a - b + 2. * TG::Pi, 2. * TG::Pi) - 2. * mergeAngle;
        if (path.ringSweep <= 0.)
            path.ringSweep += 2. * TG::Pi;
        const double finish = path.ringStart - path.ringSweep;
        auto ring = [&](double angle) {
            return world::Vector3d{path.ringRadius * std::cos(angle), path.ringRadius * std::sin(angle), path.ringHeight};
        };
        auto forwardRing = [](double angle) {
            return world::Vector3d{std::sin(angle), -std::cos(angle), 0.};
        };
        const double entryBlend = (path.entering - path.ringRadius) * .55;
        const double exitBlend = (path.leaving - path.ringRadius) * .55;
        const auto endPoint = c[3];
        c[1] = TransitAdd(c[0], in, entryBlend);
        c[3] = ring(path.ringStart);
        c[2] = TransitAdd(c[3], forwardRing(path.ringStart), -entryBlend);
        auto &exit = path.exitControl;
        exit[0] = ring(finish);
        exit[1] = TransitAdd(exit[0], forwardRing(finish), exitBlend);
        exit[2] = TransitAdd(endPoint, out, -exitBlend);
        exit[3] = endPoint;
    }
    return path;
}
bool PlanetTraffic::BypassClear(const PlanetTrafficActor &actor, const PlanetTrafficRoute &from,
                                const PlanetTrafficRoute &exit, int onward, const JunctionPath &path,
                                const GameState &world, const world::SurfaceSession &session) const
{
    const double radius = session.Planet().radiusMeters;
    const double remaining = actor.direction > 0 ? from.lengthMeters - actor.distanceMeters : actor.distanceMeters;
    const double span = path.entering + path.leaving;
    const double begin = path.entering - remaining;
    const double end = (std::min)(span + 5., path.entering + exit.lengthMeters);
    const auto &mesh = models::ResourceAssets::Get(TransitModel(actor).resourceId);
    const double width = 2 * (std::max)(std::abs(mesh.minimum.y), std::abs(mesh.maximum.y));
    const double nose = (std::max)(1.5, double(mesh.maximum.x) * 2.);
    auto along = [&](double meters) {
        if (meters < 0.)
            return Position(from, actor.distanceMeters + (meters - begin) * actor.direction, actor.direction);
        if (meters <= span)
            return TG::FromLocal(path.frame, path.Sample(meters / span), radius);
        const double passed = meters - path.entering;
        return Position(exit, onward > 0 ? passed : exit.lengthMeters - passed, onward);
    };
    if (TG::Distance(radius, actor.position, along(begin)) > .55)
        return false;

    const auto people = [&](const world::SurfacePoint &p) {
        const auto &g = Game::Get();
        return (g.SurfaceParty() && g.SurfaceParty()->Blocked(p, width + .35)) ||
               (g.SurfaceCommunity() && g.SurfaceCommunity()->Blocked(p, width + .35)) ||
               PlanetSecurity::OfficerBlocked(p, width + .35);
    };
    auto last = actor.position;
    const auto steps = (std::max)(1u, unsigned(std::ceil((end - begin) / .8)));
    for (unsigned i = 1; i <= steps; ++i)
    {
        const double meters = begin + (end - begin) * i / steps;
        auto point = along(meters);
        const auto floor = session.Stream().Contact(point);
        point.altitudeMeters = floor.heightMeters;
        const double distance = TG::Distance(radius, last, point);
        if (std::abs(point.altitudeMeters - last.altitudeMeters) > .12 + distance * .30)
            return false;
        const auto frame = TG::Frame(point);
        const auto previous = TG::ToLocal(frame, last, radius);
        const double step = std::hypot(previous.x, previous.y);
        auto front = point;
        if (step > .01)
            front = TG::Advance(frame, -nose * previous.x / step, -nose * previous.y / step, radius).origin;
        for (const auto &p : {point, front})
        {
            if (!session.LandingClear(p, width + .18) || InsideCore(p) || world.aircraft.Contains(session, p, width) ||
                world.car.Contains(session, p, float(width)) || people(p) ||
                (std::abs(session.Pose().origin.altitudeMeters - p.altitudeMeters) < 1.8 &&
                 TG::Distance(radius, session.Pose().origin, p) < width + .6) ||
                (Game::Get().SurfaceCities() && Game::Get().SurfaceCities()->OccupiedAt(world, session, p, -1)))
                return false;
            for (const auto &other : state.actors)
            {
                if (other.id != actor.id && !other.airborne && other.city < 0 &&
                    std::abs(other.position.altitudeMeters - p.altitudeMeters) < 2.5 &&
                    TransitHull(other, p, radius, width + (other.speedMeters > .5 ? .65 : .25)))
                    return false;
            }
        }
        last = point;
    }
    return true;
}
PlanetTrafficState PlanetTraffic::CaptureState() const
{
    auto copy = state;
    for (auto &actor : copy.actors)
    {
        if (const auto *r = Find(actor.routeId); r && actor.city < 0 && !actor.airborne)
        {
            actor.position = Position(*r, actor.distanceMeters, actor.direction);
            const auto heading = TransitAdd(actor.heading, actor.position.normal,
                                            -TG::Dot(actor.heading, actor.position.normal));
            actor.heading = TG::Unit(heading);
            const double ground = (std::max)(::world::PlanetTerrain::SeaLevelMeters, planet->terrain.Height(actor.position));
            if (!IsProceduralCityTraffic(*r) || std::abs(actor.position.altitudeMeters - ground) < 1.25)
                actor.position.altitudeMeters = ground + actor.altitudeMeters;
            actor.incomingRoute.clear();
            actor.bypassRoute.clear();
            actor.bypassOffset = actor.incomingOffset = actor.stalledSeconds = 0.;
        }
    }
    return copy;
}
void PlanetTraffic::Advance(PlanetTrafficActor &actor, float seconds, const GameState &world,
                            const world::SurfaceSession &session, bool exterior)
{
    const auto *route = Find(actor.routeId);
    const auto *originalRoute = route;
    if (!route)
    {
        return;
    }
    const double radius = session.Planet().radiusMeters;
    if (actor.health <= 0)
    {
        if (actor.airborne && (actor.altitudeMeters > 0 || actor.fallSpeed > 0))
        {
            if (actor.altitudeMeters > 0)
            {
                actor.collisionReady = false;
            }
            actor.altitudeMeters = VehicleWreck::Fall(actor.altitudeMeters, actor.fallSpeed, 0, 9.8, seconds);
            actor.position.altitudeMeters =
                (std::max)(::world::PlanetTerrain::SeaLevelMeters, planet->terrain.Height(actor.position)) +
                actor.altitudeMeters;
        }
        return;
    }
    const double edge = (std::min)(actor.distanceMeters, route->lengthMeters - actor.distanceMeters);
    double target = actor.airborne ? 40. + actor.id % 4 * 6
                                   : (std::min)(12. + actor.id % 4 * 2, (std::max)(3., 4 + edge * .6));
    if (route->portalCity >= 0)
    {
        target = (std::min)(target, 6.);
    }
    double nodeTravel = std::numeric_limits<double>::infinity();
    const unsigned junction = actor.direction > 0 ? route->to : route->from;
    const double remaining = actor.direction > 0 ? route->lengthMeters - actor.distanceMeters : actor.distanceMeters;
    const double traveled = route->lengthMeters - remaining;
    const auto *planned = actor.airborne ? nullptr : NextRoad(*route, actor.direction, actor.id);
    if (!actor.airborne && route->portalCity < 0 && !IsProceduralCityTraffic(*route) && remaining > 14. &&
        planet->layoutRevision >= 8 && route->points.size() > 2)
    {
        const auto frame = TG::Frame(actor.position);
        const auto middle = TG::ToLocal(frame, Position(*route, actor.distanceMeters + actor.direction * 7., actor.direction), radius);
        const auto end = TG::ToLocal(frame, Position(*route, actor.distanceMeters + actor.direction * 14., actor.direction), radius);
        const double dx = end.x - middle.x, dy = end.y - middle.y;
        const double turn = std::abs(std::atan2(middle.x * dy - middle.y * dx, middle.x * dx + middle.y * dy));
        if (turn > .1)
            target = std::clamp(std::sqrt(3.5 * 7. / turn), 3., target);
    }
    if (!actor.airborne && edge < 30)
    {
        const bool portalNode = std::any_of(routes->begin(), routes->end(), [&](const auto &v) {
            return v.portalCity >= 0 && v.entry && v.from == junction;
        });
        const bool ruralJunction = !portalNode && !IsProceduralCityTraffic(*route) && route->portalCity < 0;
        if (portalNode || ruralJunction)
        {
            const double clearMeters = portalNode ? 24. : 17.;
            const double detectMeters = portalNode ? 30. : 24.;
            bool queued = false, activeCrossing = false, following = false;
            for (const auto &other : state.actors)
            {
                if (other.id == actor.id || other.airborne || other.city >= 0)
                {
                    continue;
                }
                const auto *r = Find(other.routeId);
                if (!r)
                {
                    continue;
                }
                const unsigned end = other.direction > 0 ? r->to : r->from,
                               start = other.direction > 0 ? r->from : r->to;
                const double otherRemaining =
                    other.direction > 0 ? r->lengthMeters - other.distanceMeters : other.distanceMeters;
                const double traveled =
                    other.direction > 0 ? other.distanceMeters : r->lengthMeters - other.distanceMeters;
                const bool sameApproachQueue = r == route && other.direction == actor.direction;
                const bool sameApproachLead = other.incomingRoute == actor.routeId &&
                                              other.incomingDirection == actor.direction && other.health > 0 &&
                                              other.speedMeters >= .4;
                const bool crossing = start == junction && traveled >= 0 && traveled < clearMeters && !sameApproachLead;
                const bool ahead =
                    !sameApproachQueue && end == junction && otherRemaining >= 0 && otherRemaining < detectMeters &&
                    (otherRemaining < remaining - .1 || (std::abs(otherRemaining - remaining) <= .1 && other.id < actor.id));
                const bool otherOnRouteAhead =
                    sameApproachQueue && end == junction && otherRemaining >= 0 && otherRemaining < remaining - .1 &&
                    otherRemaining < detectMeters;
                queued |= crossing || ahead;
                following |= otherOnRouteAhead && other.health > 0;
                activeCrossing |= other.health > 0 && other.speedMeters > .5 &&
                                  (crossing || (ahead && r != route && otherRemaining < 12.));
            }
            const auto ruralExit = [](const PlanetTrafficRoute &r) {
                return r.portalCity < 0 && !IsProceduralCityTraffic(r);
            };
            const bool canBypass = ruralJunction && planned && ruralExit(*planned) && planet->layoutRevision >= 5 &&
                                   remaining < 27. && TG::Distance(radius, session.Pose().origin, actor.position) < DetailedMeters;
            if (canBypass && !following && !activeCrossing && actor.speedMeters < .5)
            {
                actor.stalledSeconds += seconds;
                if (actor.stalledSeconds >= 1.75)
                {
                    actor.stalledSeconds = 1.25; // Retry with fresh traffic and terrain after half a second.
                    auto tryExit = [&](const PlanetTrafficRoute &exit, double offset) {
                        const int onward = exit.from == junction ? 1 : -1;
                        if (!BypassClear(actor, *route, exit, onward,
                                         Connect(*route, actor.direction, exit, onward, offset), world, session))
                            return false;
                        actor.bypassRoute = exit.id;
                        actor.bypassOffset = offset;
                        return true;
                    };
                    const auto *selected = Find(actor.bypassRoute);
                    if (!(selected && tryExit(*selected, actor.bypassOffset)) && !tryExit(*planned, 0.))
                    {
                        bool found = false;
                        for (const auto index : groundConnections.at(junction))
                        {
                            const auto &exit = routes->at(index);
                            if (&exit != route && &exit != planned && ruralExit(exit) && tryExit(exit, 0.))
                            {
                                found = true;
                                break;
                            }
                        }
                        if (!found && !tryExit(*planned, -4.5))
                            tryExit(*planned, 4.5);
                    }
                }
            }
            else
            {
                actor.stalledSeconds = 0.;
            }
            if (!actor.bypassRoute.empty())
            {
                planned = Find(actor.bypassRoute);
                target = (std::min)(target, 4.);
            }
            if (queued && (actor.bypassRoute.empty() || following || activeCrossing))
            {
                nodeTravel = (std::max)(0., remaining - clearMeters);
                target = (std::min)(target, nodeTravel * 1.5);
            }
        }
    }
    int plannedDirection = planned && planned->from != junction ? -1 : 1;
    const auto hasJunctionCurves = [&](const PlanetTrafficRoute &r) {
        return IsProceduralCityTraffic(r) || (planet && planet->layoutRevision >= 5 && r.portalCity < 0);
    };
    std::optional<JunctionPath> incoming, upcoming;
    if (!actor.airborne && hasJunctionCurves(*route))
    {
        if (traveled < 30. && !actor.incomingRoute.empty())
            if (const auto *previous = Find(actor.incomingRoute))
                if (hasJunctionCurves(*previous))
                    incoming = Connect(*previous, actor.incomingDirection, *route, actor.direction, actor.incomingOffset);
        if (planned && remaining < 43. && hasJunctionCurves(*planned))
            upcoming = Connect(*route, actor.direction, *planned, plannedDirection, actor.bypassOffset);
        if (!IsProceduralCityTraffic(*route) && upcoming && upcoming->turn != TrafficTurn::Straight &&
            remaining < upcoming->entering + 7.)
            target = (std::min)(target, 7.);
        if (incoming && traveled < incoming->leaving && actor.incomingOffset != 0.)
            target = (std::min)(target, 4.);
    }
    if (!actor.airborne)
    {
        const auto snapshot = session.Stream().Snapshot();
        const bool policeActive = CivicJustice::State().wanted >= 2 && !PlanetSecurity::State().officers.empty();
        const double nose = (std::max)(1.6, double(models::ResourceAssets::Get(TransitModel(actor).resourceId).maximum.x) * 2);
        for (const auto &chunk : snapshot->chunks)
        {
            if (TG::Distance(radius, chunk->frame.origin, actor.position) > chunk->radiusMeters + 72.)
                continue;
            for (const auto &inter : chunk->intersections)
            {
                if (inter.control == world::IntersectionControl::GradeSeparated ||
                    std::abs(actor.position.altitudeMeters - inter.center.altitudeMeters) > 3.0)
                    continue;
                const auto local = TG::ToLocal(inter.frame, actor.position, radius);
                const double dist = std::hypot(local.x, local.y);
                if (dist < inter.radiusMeters - .15 || dist > inter.radiusMeters + 32.)
                    continue; // A vehicle already circulating inside the junction must be able to clear it.
                const double hx = TG::Dot(actor.heading, inter.frame.right), hy = TG::Dot(actor.heading, inter.frame.forward);
                const double forward = -(local.x * hx + local.y * hy);
                const double cross = std::abs(local.x * hy - local.y * hx);
                if (forward < dist * .68 || cross > inter.radiusMeters * .78)
                    continue;
                const auto &endPoint = actor.direction > 0 ? route->points.back() : route->points.front();
                const bool ownJunction = upcoming && TG::Distance(radius, endPoint, inter.center) < 6.;
                const auto turn = ownJunction ? upcoming->turn : TrafficTurn::Straight;
                const bool isRoundabout = inter.control == world::IntersectionControl::Roundabout;
                const double boxStop = std::sqrt((std::max)(0., inter.radiusMeters * inter.radiusMeters - cross * cross)) + nose;
                const double stop = isRoundabout ? (std::max)(boxStop, inter.radiusMeters + nose + .6) : boxStop;
                const double gap = (std::max)(0., forward - stop);
                // Commit ONLY once physically crossing the stop/rim boundary (never 4m before the stop line!).
                if (ownJunction && dist < inter.radiusMeters + .35 && remaining < inter.radiusMeters + .5)
                    continue;
                int urgentAxis = -1;
                if (policeActive)
                {
                    const auto &civicOfficers = CivicJustice::State().officers;
                    for (const auto &off : PlanetSecurity::State().officers)
                    {
                        const bool alive = std::any_of(civicOfficers.begin(), civicOfficers.end(),
                                                       [&](const auto &co) { return co.id == off.id && co.health > 0; });
                        if (alive && TG::Distance(radius, off.position, inter.center) < 140.)
                        {
                            urgentAxis = 0;
                            break;
                        }
                    }
                }
                bool wait = IntersectionSignalController::ApproachLight(inter, std::atan2(hy, hx), turn,
                              double(world.animationTimeSeconds), urgentAxis) != TrafficLight::Green;
                if (!wait && isRoundabout)
                {
                    // Roundabout Right-of-Way Rule: vehicles ALREADY circulating inside the roundabout ring
                    // ALWAYS have absolute priority over entering vehicles.
                    const double entryAng = std::atan2(local.y, local.x);
                    for (const auto &other : state.actors)
                    {
                        if (other.id == actor.id || other.airborne || other.city >= 0 || other.health <= 0 ||
                            std::abs(other.position.altitudeMeters - inter.center.altitudeMeters) > 3.)
                            continue;
                        const auto oLoc = TG::ToLocal(inter.frame, other.position, radius);
                        const double oDist = std::hypot(oLoc.x, oLoc.y);
                        if (oDist > inter.radiusMeters + 5.0)
                            continue;
                        const bool otherCirculating = oDist < inter.radiusMeters + 1.1;
                        if (otherCirculating)
                        {
                            // Connect() circulates with decreasing angle (ringStart - ringSweep * t),
                            // so upstream circulating vehicles sit at larger angles (oAng > entryAng).
                            const double oAng = std::atan2(oLoc.y, oLoc.x);
                            const double upstreamDiff = std::fmod(oAng - entryAng + 4. * TG::Pi, 2. * TG::Pi);
                            const double directDist = std::hypot(oLoc.x - local.x, oLoc.y - local.y);
                            if ((upstreamDiff >= -0.15 && upstreamDiff <= 2.55) ||
                                directDist < inter.radiusMeters * .95)
                            {
                                wait = true;
                                break;
                            }
                        }
                        else if (gap < 2.2 && oDist < inter.radiusMeters + 3.2 && other.id < actor.id)
                        {
                            // Tie-break only when both entering vehicles are right at the yield line.
                            const double ohx = TG::Dot(other.heading, inter.frame.right),
                                         ohy = TG::Dot(other.heading, inter.frame.forward);
                            const double oFwd = -(oLoc.x * ohx + oLoc.y * ohy);
                            if (oFwd > oDist * .65 && std::hypot(oLoc.x - local.x, oLoc.y - local.y) > 4.0)
                            {
                                wait = true;
                                break;
                            }
                        }
                    }
                }
                else if (!wait && ownJunction)
                {
                    for (const auto &other : state.actors)
                    {
                        if (other.id == actor.id || other.airborne || other.city >= 0 || other.health <= 0 ||
                            std::abs(other.position.altitudeMeters - inter.center.altitudeMeters) > 3. ||
                            TG::Distance(radius, other.position, inter.center) > inter.radiusMeters + 14.)
                            continue;
                        const auto *otherRoad = Find(other.routeId);
                        if (!otherRoad || !hasJunctionCurves(*otherRoad))
                            continue;
                        if (!other.incomingRoute.empty() &&
                            (other.direction > 0 ? otherRoad->from : otherRoad->to) == junction)
                        {
                            const bool sameApproachPlatoon =
                                other.incomingRoute == actor.routeId && other.incomingDirection == actor.direction;
                            if (sameApproachPlatoon)
                            {
                                // Allow following vehicles from the same green-phase lane to enter right behind
                                // the lead car as a multi-car platoon, holding only if the lead car is stalled
                                // inside the box (prevent gridlock) or too close ahead.
                                const double distToLead = TG::Distance(radius, actor.position, other.position);
                                const bool leadStalledInBox =
                                    other.speedMeters < .45 &&
                                    TG::Distance(radius, other.position, inter.center) < inter.radiusMeters + 1.5;
                                if (leadStalledInBox)
                                {
                                    wait = true;
                                    break;
                                }
                                if (distToLead < 14.)
                                {
                                    nodeTravel = (std::min)(nodeTravel, (std::max)(0., distToLead - 6.0));
                                    target = (std::min)(target, (std::max)(0., (distToLead - 6.5) * 1.35));
                                }
                                continue;
                            }
                            if (const auto *previous = Find(other.incomingRoute))
                            {
                                const auto path = Connect(*previous, other.incomingDirection, *otherRoad, other.direction);
                                const double passed = other.direction > 0 ? other.distanceMeters
                                                                            : otherRoad->lengthMeters - other.distanceMeters;
                                if (passed < path.leaving + 2. && upcoming->Conflicts(path, radius))
                                {
                                    wait = true;
                                    break;
                                }
                            }
                        }
                        const unsigned otherEnd = other.direction > 0 ? otherRoad->to : otherRoad->from;
                        if (otherEnd != junction || (otherRoad == route && other.direction == actor.direction))
                            continue;
                        const auto *exit = NextRoad(*otherRoad, other.direction, other.id);
                        if (!exit || !hasJunctionCurves(*exit))
                            continue;
                        const auto path = Connect(*otherRoad, other.direction, *exit, exit->from == junction ? 1 : -1);
                        const double otherRemaining = other.direction > 0 ? otherRoad->lengthMeters - other.distanceMeters
                                                                           : other.distanceMeters;
                        const double yaw = std::atan2(TG::Dot(other.heading, inter.frame.forward),
                                                      TG::Dot(other.heading, inter.frame.right));
                        const auto otherLight = IntersectionSignalController::ApproachLight(
                            inter, yaw, path.turn, double(world.animationTimeSeconds), urgentAxis);
                        const bool otherInsideBox =
                            TG::Distance(radius, other.position, inter.center) < inter.radiusMeters + .5;
                        const bool otherCommitted =
                            otherRemaining < path.entering - .10 && otherInsideBox &&
                            (other.speedMeters > .25 || otherLight == TrafficLight::Green);
                        const bool permissiveYield =
                            turn == TrafficTurn::Left && path.turn != TrafficTurn::Left &&
                            otherLight == TrafficLight::Green && otherRemaining <= path.entering + 8.;
                        const bool otherHasPriority =
                            otherRemaining <= path.entering + .05 && other.id < actor.id &&
                            otherLight == TrafficLight::Green;
                        if ((otherCommitted || otherHasPriority || permissiveYield) && upcoming->Conflicts(path, radius))
                        {
                            wait = true;
                            break;
                        }
                    }
                }
                if (wait)
                {
                    const double stopGap = gap;
                    nodeTravel = (std::min)(nodeTravel, stopGap);
                    target = (std::min)(target, stopGap * 1.6);
                }
                else
                {
                    target = (std::min)(target, inter.control == world::IntersectionControl::Roundabout ? 5.5 : 8.);
                }
            }
        }
    }
    if (!actor.airborne)
    {
        for (const auto &other : state.actors)
        {
            if (other.id == actor.id || other.city >= 0 || other.airborne || other.routeId != actor.routeId ||
                other.direction != actor.direction || (other.health <= 0 && !actor.bypassRoute.empty()))
            {
                continue;
            }
            double gap = (other.distanceMeters - actor.distanceMeters) * actor.direction;
            if (gap > 0 && gap < 24)
            {
                nodeTravel = (std::min)(nodeTravel, (std::max)(0., gap - 6.));
                target = (std::min)(target, (std::max)(0., (gap - 8) * 1.3));
            }
        }
    }
    actor.speedMeters += std::clamp(target - actor.speedMeters, -12. * seconds, 5. * seconds);
    double progress =
        actor.distanceMeters + (std::min)(actor.speedMeters * seconds, nodeTravel) * actor.direction;
    if (nodeTravel < actor.speedMeters * seconds)
    {
        actor.speedMeters = 0;
    }
    int direction = actor.direction;
    if (route->entry && route->portalCity >= 0 && progress >= route->lengthMeters)
    {
        if (!Arrive(actor, *route, session))
        {
            actor.speedMeters = 0;
        }
        return;
    }

    if (!actor.airborne && (progress < 0 || progress > route->lengthMeters))
    {
        const unsigned node = junction;
        const auto *next = planned;
        if (!next)
        {
            progress = std::clamp(progress, 0., route->lengthMeters);
            if (planet && planet->layoutRevision >= 5)
            {
                if (route->portalCity >= 0 && !route->entry)
                {
                    // In Rev 5+, return city portal departures smoothly onto the inbound portal lane
                    // rather than permanently halting on top of the dead-end join node.
                    const std::string inId = world::WorldIdentity::ContentKey(
                        planet->terrain.Planet(), Overworld::Cities()[size_t(route->portalCity)].id,
                        "traffic1.portal.in");
                    if (const auto *inbound = Find(inId))
                    {
                        route = inbound;
                        direction = 1;
                        progress = 0.;
                    }
                    else
                    {
                        direction = -direction;
                    }
                }
                else
                {
                    direction = -direction;
                }
            }
            else
            {
                actor.speedMeters = 0;
            }
        }
        else
        {
            const double excess = actor.direction > 0 ? progress - route->lengthMeters : -progress;

            direction = next->from == node ? 1 : -1;
            route = next;
            progress = direction > 0 ? excess : route->lengthMeters - excess;
        }
    }
    if (actor.airborne)
    {
        const double circumference = TG::Circumference(radius);
        if (progress > route->lengthMeters + circumference * 2)
        {
            progress = route->lengthMeters + std::fmod(progress - route->lengthMeters, circumference);
        }
        else if (progress < -circumference * 2)
        {
            progress = -std::fmod(-progress, circumference);
        }
    }
    auto next = Position(*route, progress, direction);
    bool onJunctionCurve = false;
    auto junctionAhead = next;
    if (upcoming && route == planned)
    {
        const double passed = direction > 0 ? progress : route->lengthMeters - progress;
        if (passed < upcoming->leaving)
        {
            const double span = (std::max)(.01, upcoming->entering + upcoming->leaving);
            const double t = (upcoming->entering + passed) / span;
            next = TG::FromLocal(upcoming->frame, upcoming->Sample(t), radius);
            junctionAhead =
                TG::FromLocal(upcoming->frame, upcoming->Sample((std::min)(1., t + .25 / span)), radius);
            onJunctionCurve = true;
        }
    }
    else if (upcoming && route == originalRoute && direction == actor.direction)
    {
        const double left = direction > 0 ? route->lengthMeters - progress : progress;
        if (left < upcoming->entering)
        {
            const double span = (std::max)(.01, upcoming->entering + upcoming->leaving);
            const double t = (upcoming->entering - left) / span;
            next = TG::FromLocal(upcoming->frame, upcoming->Sample(t), radius);
            junctionAhead =
                TG::FromLocal(upcoming->frame, upcoming->Sample((std::min)(1., t + .25 / span)), radius);
            onJunctionCurve = true;
        }
    }
    if (!onJunctionCurve && incoming && route == originalRoute && direction == actor.direction)
    {
        const double passed = direction > 0 ? progress : route->lengthMeters - progress;
        if (passed < incoming->leaving)
        {
            const double span = (std::max)(.01, incoming->entering + incoming->leaving);
            const double t = (incoming->entering + passed) / span;
            next = TG::FromLocal(incoming->frame, incoming->Sample(t), radius);
            junctionAhead =
                TG::FromLocal(incoming->frame, incoming->Sample((std::min)(1., t + .25 / span)), radius);
            onJunctionCurve = true;
        }
    }
    const double nominalGround = planet->terrain.Height(next);
    const bool nearDetail = TG::Distance(radius, next, session.Pose().origin) < DetailedMeters + 40.;
    const auto surfaceContact = nearDetail ? session.Stream().Contact(next) : world::GroundContact{};
    const double groundHeight = nearDetail
        ? surfaceContact.heightMeters
        : !actor.airborne && IsProceduralCityTraffic(*route) && std::abs(next.altitudeMeters - nominalGround) >= 1.25
            ? next.altitudeMeters : nominalGround;
    next.altitudeMeters = (std::max)(::world::PlanetTerrain::SeaLevelMeters, groundHeight) +
                          actor.altitudeMeters;
    // Compute true road grade directly from planet-space surface contact normal projected onto heading.
    // On flat roads contact.normal == next.normal perpendicular to heading -> exact 0.0 pitch.
    // Uphill tilts contact.normal backward (dot < 0) -> negative pitch lifts vehicle nose (+X) up.
    float roadSlopePitch = 0.f;
    if (!actor.airborne && nearDetail)
    {
        const float nFwd = float(TG::Dot(surfaceContact.normal, actor.heading));
        roadSlopePitch = std::fabs(nFwd) < .025f ? 0.f : std::clamp(nFwd * .80f, -.22f, .22f);
    }
    auto settleGroundStop = [&]() {
        if (!actor.airborne && seconds > 1e-4f)
        {
            const float ab = 1.f - std::exp(-9.f * seconds);
            actor.pitch += (roadSlopePitch - actor.pitch) * ab;
            actor.bank += (0.f - actor.bank) * ab;
            if (std::fabs(actor.pitch - roadSlopePitch) < 1e-4f)
                actor.pitch = roadSlopePitch;
            if (std::fabs(actor.bank) < 1e-4f)
                actor.bank = 0.f;
        }
        actor.previousSpeedMeters = actor.speedMeters;
    };
    if (world.aircraft.Contains(session, next, actor.airborne ? 3 : 2))
    {
        actor.speedMeters = 0;
        settleGroundStop();
        return;
    }
    if (!actor.airborne)
    {
        profiling::Scope contactTimer(profiling::Timer::PlanetTrafficContacts);
        const bool inDetailedRange = TG::Distance(radius, next, session.Pose().origin) < DetailedMeters;
        const bool blockedRoad =
            inDetailedRange &&
            (IsProceduralCityTraffic(*route) ? session.ContentBlocked(next, 1.05) : !session.LandingClear(next, .8));
        bool brokenOrDeadEndRoad = false;
        if (inDetailedRange && IsProceduralCityTraffic(*route))
        {
            const auto snap = session.Stream().Snapshot();
            bool foundChunk = false, onPhysicalRoad = false;
            const auto key = world::CubeSphere::Address(session.Planet(), next,
                                                        session.Stream().Settings().Level(session.Planet()));
            for (const auto &ch : snap->chunks)
            {
                if (TG::Distance(radius, ch->frame.origin, next) > ch->radiusMeters + 16.)
                    continue;
                for (const auto &rd : ch->roads)
                {
                    if (rd.points.size() < 2)
                        continue;
                    auto checkDeadEnd = [&](bool flagged, const world::SurfacePoint &ep) {
                        if (!flagged)
                            return false;
                        const double d = TG::Distance(radius, next, ep);
                        if (d > 5.5)
                            return false;
                        const auto toEp = TG::ToLocal(TG::Frame(actor.position), ep, radius);
                        const double fwd = toEp.x * TG::Dot(actor.heading, TG::Frame(actor.position).right) +
                                           toEp.y * TG::Dot(actor.heading, TG::Frame(actor.position).forward);
                        return fwd > -0.5;
                    };
                    if (checkDeadEnd(rd.startDeadEnd, rd.points.front()) ||
                        checkDeadEnd(rd.endDeadEnd, rd.points.back()))
                    {
                        brokenOrDeadEndRoad = true;
                        break;
                    }
                }
                if (brokenOrDeadEndRoad)
                    break;
                if (ch->key == key)
                {
                    foundChunk = true;
                    const auto loc = TG::ToLocal(ch->frame, next, radius);
                    for (const auto &cr : ch->contactRoads)
                    {
                        const double dx = cr.b.x - cr.a.x, dy = cr.b.y - cr.a.y;
                        const double l2 = dx * dx + dy * dy;
                        if (l2 < 1e-4)
                            continue;
                        const double t = std::clamp(((loc.x - cr.a.x) * dx + (loc.y - cr.a.y) * dy) / l2, 0., 1.);
                        const double px = cr.a.x + dx * t, py = cr.a.y + dy * t;
                        const double halfW = (std::max)(cr.halfWidth, cr.startHalfWidth) + cr.sidewalk + 3.0;
                        if (std::hypot(loc.x - px, loc.y - py) <= halfW)
                        {
                            onPhysicalRoad = true;
                            break;
                        }
                    }
                    if (!onPhysicalRoad)
                    {
                        const auto &jList =
                            ch->contactIntersections.empty() ? ch->intersections : ch->contactIntersections;
                        for (const auto &inter : jList)
                        {
                            if (TG::Distance(radius, next, inter.center) <= inter.radiusMeters + 5.5)
                            {
                                onPhysicalRoad = true;
                                break;
                            }
                        }
                    }
                }
            }
            if (foundChunk && !onPhysicalRoad)
            {
                brokenOrDeadEndRoad = true;
            }
        }
        if ((route->portalCity < 0 && !IsProceduralCityTraffic(*route) && InsideCore(next)) || blockedRoad ||
            brokenOrDeadEndRoad)
        {
            if (brokenOrDeadEndRoad || (blockedRoad && IsProceduralCityTraffic(*route)))
            {
                // Turn around cleanly instead of driving through dead-end bollards, missing road gaps, or buildings.
                actor.direction = -actor.direction;
                actor.incomingRoute.clear();
                actor.bypassRoute.clear();
                actor.bypassOffset = actor.incomingOffset = actor.stalledSeconds = 0.;
            }
            actor.speedMeters = 0;
            settleGroundStop();
            return;
        }
        if (planet && story::StoryArc::Get().PointInLossZone(*planet, next, 6.0))
        {
            // Reroute ground traffic cleanly away from the post-Act-4 Void Loss Zone ("소실 구역").
            actor.direction = -actor.direction;
            actor.incomingRoute.clear();
            actor.bypassRoute.clear();
            actor.bypassOffset = actor.incomingOffset = actor.stalledSeconds = 0.;
            actor.speedMeters = (std::min)(actor.speedMeters, 2.0);
            settleGroundStop();
            return;
        }
        if (Game::Get().SurfaceCities() &&
            Game::Get().SurfaceCities()->OccupiedAt(world, session, next, route->portalCity))
        {
            actor.speedMeters = 0;
            settleGroundStop();
            return;
        }
        const auto motion = TG::ToLocal(TG::Frame(actor.position), next, radius);
        if (std::hypot(motion.x, motion.y) >= .001)
        {
            const auto frame = TG::Frame(next);
            const double hx = TG::Dot(actor.heading, frame.right), hy = TG::Dot(actor.heading, frame.forward);
            const auto front = TG::Advance(frame, hx * 1.6, hy * 1.6, radius).origin;
            const double nearby = std::cos(9. / radius);
            for (const auto &other : state.actors)
            {
                if (other.id == actor.id || other.city >= 0 || other.airborne ||
                    std::abs(other.position.altitudeMeters - next.altitudeMeters) > 2.5 ||
                    TG::Dot(other.position.normal, next.normal) < nearby)
                    continue;
                if (TransitHull(other, next, radius, .8) || TransitHull(other, front, radius, .68))
                {
                    const auto ahead = TG::ToLocal(frame, other.position, radius);
                    // The rural bypass uses verified clearance. Keep the legacy low-speed tie-break in city traffic.
                    if (ahead.x * hx + ahead.y * hy >= .30)
                    {
                        const double headingAlign = TG::Dot(actor.heading, other.heading);
                        const bool mutualStalemate =
                            IsProceduralCityTraffic(*route) && other.health > 0 && actor.speedMeters < .25 &&
                            other.speedMeters < .25 && headingAlign < .20 && actor.id < other.id;
                        if (!mutualStalemate)
                        {
                            actor.speedMeters = 0;
                            settleGroundStop();
                            return;
                        }
                    }
                }
            }
        }
        if (world.car.Contains(session, next, .8f) &&
            TG::Distance(radius, next, *world.car.position) <=
                TG::Distance(radius, actor.position, *world.car.position))
        {
            actor.speedMeters = 0;
            settleGroundStop();
            return;
        }
        bool playerContact = false;
        if (exterior && !world.aircraft.mounted &&
            std::abs(session.Pose().origin.altitudeMeters - actor.position.altitudeMeters) <= 1.8 &&
            TG::Distance(radius, actor.position, session.Pose().origin) < 45)
        {
            const unsigned steps =
                (std::max)(1u, unsigned(std::ceil(TG::Distance(radius, actor.position, next) / .4)));
            auto contact = actor;
            for (unsigned i = 0; i <= steps && !playerContact; ++i)
            {
                contact.position = TransitArc(actor.position, next, double(i) / steps);
                playerContact =
                    TransitHull(contact, session.Pose().origin, radius, world.isBikeMounted ? 1.4 : .5);
            }
        }
        bool npcContact = false;
        if (exterior && TG::Distance(radius, actor.position, session.Pose().origin) < 150)
        {
            auto hit = [&](const ::world::SurfacePoint &point) {
                if (std::abs(point.altitudeMeters - actor.position.altitudeMeters) > 1.8 ||
                    TG::Distance(radius, actor.position, point) > 45)
                {
                    return false;
                }
                const unsigned count =
                    (std::max)(1u, unsigned(std::ceil(TG::Distance(radius, actor.position, next) / .4)));
                auto swept = actor;
                for (unsigned n = 0; n <= count; ++n)
                {
                    swept.position = TransitArc(actor.position, next, double(n) / count);
                    if (TransitHull(swept, point, radius, .5))
                    {
                        return true;
                    }
                }
                return false;
            };
            if (auto *party = Game::Get().SurfaceParty())
            {
                for (size_t i = 0; i < party->State().members.size(); ++i)
                {
                    const auto &m = party->State().members[i];
                    if (m.joined && m.place != CompanionPlace::Mine && m.combat.health > 0 && hit(m.position))
                    {
                        if (actor.speedMeters > 2)
                        {
                            party->Damage(CompanionId(i), int(8 + actor.speedMeters * 2), false);
                        }
                        npcContact = true;
                    }
                }
            }
            if (auto *community = Game::Get().SurfaceCommunity())
            {
                const float hitSpdUnits = Game::Clamp(float(actor.speedMeters) * .5f, 1.5f, 9.5f);
                const auto actorOriginLocal = session.Local(actor.position);
                for (const auto &site : community->State().sites)
                {
                    for (const auto &person : site.residents)
                    {
                        if (person.health > 0 && hit(person.position))
                        {
                            if (actor.speedMeters > 2)
                            {
                                const auto pLocal = session.Local(person.position);
                                Vector2 dir = Unit({float(pLocal.x - actorOriginLocal.x),
                                                    float(pLocal.y - actorOriginLocal.y)});
                                const float massFactor = VehicleMass(actor.id, false) / (VehicleMass(actor.id, false) + 75.f);
                                community->Damage(person.id, int(12 + actor.speedMeters * 4.5), false,
                                                  Mul(dir, hitSpdUnits * 1.15f * massFactor));
                            }
                            npcContact = true;
                        }
                    }
                }
                for (const auto &drv : community->TransientDrivers())
                {
                    if (drv.health > 0 && hit(drv.position))
                    {
                        if (actor.speedMeters > 2)
                        {
                            const auto pLocal = session.Local(drv.position);
                            Vector2 dir = Unit({float(pLocal.x - actorOriginLocal.x),
                                                float(pLocal.y - actorOriginLocal.y)});
                            const float massFactor = VehicleMass(actor.id, false) / (VehicleMass(actor.id, false) + 75.f);
                            community->DamageDriver(drv.id, int(12 + actor.speedMeters * 4.5), false,
                                                    Mul(dir, hitSpdUnits * 1.15f * massFactor));
                        }
                        npcContact = true;
                    }
                }
            }
            for (const auto &record : PlanetSecurity::State().officers)
            {
                auto &officers = CivicJustice::State().officers;
                auto o = std::find_if(officers.begin(), officers.end(),
                                      [&](const auto &v) { return v.id == record.id; });
                if (o != officers.end() && o->health > 0 && hit(record.position))
                {
                    if (actor.speedMeters > 2 && o->impact.invulnerability <= 0)
                    {
                        const auto aLocal = session.Local(actor.position);
                        const auto pLocal = session.Local(record.position);
                        Vector2 dir = Unit({float(pLocal.x - aLocal.x), float(pLocal.y - aLocal.y)});
                        const float hitSpdUnits = Game::Clamp(float(actor.speedMeters) * .55f, 2.5f, 9.5f);
                        CivicCombat::DamageOfficer(size_t(o - officers.begin()),
                                                   int(12 + actor.speedMeters * 4.5), Mul(dir, hitSpdUnits), false);
                    }
                    npcContact = true;
                }
            }
        }
        if (npcContact)
        {
            actor.speedMeters = 0;
            settleGroundStop();
            return;
        }
        if (playerContact)
        {
            if (actor.speedMeters > 2)
            {
                auto local = session.Local(actor.position);
                Vector2 impulse = Unit(Sub(world.playerPosition, {float(local.x / 2), float(local.y / 2)}));
                const float massVeh = VehicleMass(actor.id, false);
                const float massPlayer = world.isBikeMounted ? 260.f : 75.f;
                const float ratio = massVeh / (massVeh + massPlayer);
                const float knockUnits = Game::Clamp(float(actor.speedMeters) * .62f * ratio, 3.0f, 9.5f);
                CivicCombat::DamagePlayer(int(8 + actor.speedMeters * 2.5), Mul(impulse, knockUnits));
            }
            actor.speedMeters = 0;
            settleGroundStop();
            return;
        }
    }
    auto ahead = onJunctionCurve ? junctionAhead : Position(*route, progress + direction * .25, direction);
    auto tangent = TransitAdd(ahead.normal, next.normal, -TG::Dot(ahead.normal, next.normal));
    if (TG::Dot(tangent, tangent) > 1.e-18)
    {
        tangent = TG::Unit(tangent);
        if (actor.airborne)
        {
            double turn = TG::Dot(TG::Cross(actor.heading, tangent), next.normal);
            actor.bank += float(std::clamp(-turn / (std::max)(.001f, seconds) * .2, -.25, .25) - actor.bank) *
                          (1 - std::exp(-4 * seconds));
        }
        const auto frame = TG::Frame(next);
        const double oldYaw =
            std::atan2(TG::Dot(actor.heading, frame.forward), TG::Dot(actor.heading, frame.right));
        const double targetYaw = std::atan2(TG::Dot(tangent, frame.forward), TG::Dot(tangent, frame.right));
        const double yaw =
            MotionMath::Turn(float(oldYaw), float(targetYaw), (actor.airborne ? 1.5f : 6.5f) * seconds);
        actor.heading = TG::Unit(TransitAdd(
            {frame.right.x * std::cos(yaw), frame.right.y * std::cos(yaw), frame.right.z * std::cos(yaw)},
            frame.forward, std::sin(yaw)));
        if (!actor.airborne && seconds > 1e-4f)
        {
            const float turnRate = float(std::remainder(yaw - oldYaw, 2 * kPi) / seconds);
            const float accel = float((actor.speedMeters - actor.previousSpeedMeters) / seconds);
            const float accelPitch = actor.speedMeters < .05 && std::fabs(accel) < .2f
                                         ? 0.f
                                         : std::clamp(-accel * .0028f, -.032f, .038f);
            const float tgtPitch = std::clamp(roadSlopePitch + accelPitch, -.24f, .24f);
            const float tgtBank =
                actor.speedMeters < .1 ? 0.f : std::clamp(turnRate * float(actor.speedMeters) * .0045f, -.055f, .055f);
            const float ab = 1.f - std::exp(-8.5f * seconds);
            actor.pitch += (tgtPitch - actor.pitch) * ab;
            actor.bank += (tgtBank - actor.bank) * ab;
            if (std::fabs(actor.pitch - tgtPitch) < 1e-4f && tgtPitch == 0.f)
                actor.pitch = 0.f;
            if (std::fabs(actor.bank) < 1e-4f && tgtBank == 0.f)
                actor.bank = 0.f;
        }
    }
    else
    {
        actor.heading = TG::Unit(TransitAdd(actor.heading, next.normal, -TG::Dot(actor.heading, next.normal)));
        settleGroundStop();
    }
    // Apply transient mass-based collision knockback & spin to ground PlanetTrafficActors.
    if (!actor.airborne && seconds > 1e-4f)
    {
        const float knockMag = std::hypot(actor.knockVelocity.x, actor.knockVelocity.y);
        if (knockMag > .05f || std::fabs(actor.knockYawSpeed) > .02f)
        {
            const auto oFrame = session.Origin();
            const auto nFrame = TG::Frame(next);
            const auto worldDir = TransitAdd(
                {oFrame.right.x * actor.knockVelocity.x, oFrame.right.y * actor.knockVelocity.x,
                 oFrame.right.z * actor.knockVelocity.x},
                oFrame.forward, actor.knockVelocity.y);
            const double dx = TG::Dot(worldDir, nFrame.right) * seconds;
            const double dy = TG::Dot(worldDir, nFrame.forward) * seconds;
            auto shifted = TG::Advance(nFrame, dx, dy, radius).origin;
            shifted.altitudeMeters = (std::max)(::world::PlanetTerrain::SeaLevelMeters,
                                                nearDetail ? session.Stream().Contact(shifted).heightMeters
                                                           : planet->terrain.Height(shifted));
            const bool blockedShift = nearDetail && session.ContentBlocked(shifted, .75);
            if (!blockedShift)
            {
                next = shifted;
                const double along = TG::Dot(worldDir, actor.heading) * seconds * actor.direction;
                progress = std::clamp(progress + along, 0., route->lengthMeters);
            }
            else
            {
                actor.knockVelocity.x *= -.35f;
                actor.knockVelocity.y *= -.35f;
            }
            if (std::fabs(actor.knockYawSpeed) > .02f)
            {
                const auto f = TG::Frame(next);
                const double curYaw =
                    std::atan2(TG::Dot(actor.heading, f.forward), TG::Dot(actor.heading, f.right));
                const double ny = curYaw + actor.knockYawSpeed * seconds;
                actor.heading = TG::Unit(TransitAdd(
                    {f.right.x * std::cos(ny), f.right.y * std::cos(ny), f.right.z * std::cos(ny)},
                    f.forward, std::sin(ny)));
            }
            const float drag = std::exp(-5.8f * seconds);
            actor.knockVelocity.x *= drag;
            actor.knockVelocity.y *= drag;
            actor.knockYawSpeed *= std::exp(-7.2f * seconds);
            if (std::hypot(actor.knockVelocity.x, actor.knockVelocity.y) < .05f)
            {
                actor.knockVelocity = {};
            }
            if (std::fabs(actor.knockYawSpeed) < .02f)
            {
                actor.knockYawSpeed = 0.f;
            }
        }
    }
    actor.previousSpeedMeters = actor.speedMeters;
    actor.distanceMeters = progress;
    actor.position = next;
    if (route != originalRoute || direction != actor.direction)
    {
        actor.incomingRoute = (route != originalRoute && upcoming && route == planned)
                                  ? originalRoute->id
                                  : std::string{};
        actor.incomingDirection = actor.direction;
        actor.incomingOffset = actor.incomingRoute.empty() ? 0. : actor.bypassOffset;
        actor.bypassRoute.clear();
        actor.bypassOffset = actor.stalledSeconds = 0.;
        actor.routeId = route->id;
    }
    else if (traveled > 30.)
    {
        actor.incomingRoute.clear();
        actor.incomingOffset = 0.;
    }
    actor.direction = direction;
}
void PlanetTraffic::Populate(const GameState &world, const world::SurfaceSession &session)
{
    profiling::Scope populateTimer(profiling::Timer::PlanetTrafficPopulate);
    struct Candidate
    {
        size_t route;
        double distance;
    };
    std::vector<Candidate> urbanNear, urbanFar, ruralCandidates, airCandidates;
    for (size_t i = 0; i < routes->size(); ++i)
    {
        if (routes->at(i).portalCity >= 0)
        {
            continue; // Portals receive real cars; they never spawn copies.
        }
        const auto &rt = (*routes)[i];
        auto nearestProgress = TransitNearest(rt, session.Pose().origin, session.Planet().radiusMeters);
        if (nearestProgress < 0)
        {
            continue;
        }
        if (rt.airborne)
        {
            airCandidates.push_back({i, nearestProgress});
        }
        else if (IsProceduralCityTraffic(rt))
        {
            const auto pt = Position(rt, nearestProgress, 1);
            const double d = TG::Distance(session.Planet().radiusMeters, pt, session.Pose().origin);
            if (d <= 280.)
            {
                urbanNear.push_back({i, nearestProgress});
            }
            else if (d <= 480.)
            {
                urbanFar.push_back({i, nearestProgress});
            }
        }
        else
        {
            ruralCandidates.push_back({i, nearestProgress});
        }
    }
    if (urbanNear.empty() && urbanFar.empty() && ruralCandidates.empty() && airCandidates.empty())
    {
        return;
    }
    size_t air = std::count_if(state.actors.begin(), state.actors.end(),
                               [](const auto &actor) { return actor.airborne; });
    size_t ground = state.actors.size() - air;
    const bool hasUrbanCandidates = !urbanNear.empty() || !urbanFar.empty();
    size_t ruralGround = std::count_if(state.actors.begin(), state.actors.end(), [&](const auto &a) {
        if (a.airborne || a.city >= 0 || a.health <= 0) return false;
        const auto *rt = Find(a.routeId);
        return rt && !IsProceduralCityTraffic(*rt);
    });
    const size_t ruralCap = RuralTrafficLimit(hasUrbanCandidates);
    for (unsigned attempt = 0; attempt < 48 && (ground < GroundLimit || air < AirLimit); ++attempt)
    {
        const Candidate *picked = nullptr;
        const bool wantAir = air < AirLimit && !airCandidates.empty() &&
                             (ground >= GroundLimit || (Random() % 6 == 0));
        if (wantAir)
        {
            picked = &airCandidates[Random() % airCandidates.size()];
        }
        else if (ground < GroundLimit)
        {
            const bool allowRural = !ruralCandidates.empty() && ruralGround < ruralCap;
            const bool pickUrban = hasUrbanCandidates && (!allowRural || Random() % 100 >= 14);
            if (pickUrban)
            {
                if (!urbanNear.empty() && (urbanFar.empty() || (Random() % 4 != 0)))
                {
                    picked = &urbanNear[Random() % urbanNear.size()];
                }
                else if (!urbanFar.empty())
                {
                    picked = &urbanFar[Random() % urbanFar.size()];
                }
            }
            else if (allowRural)
            {
                picked = &ruralCandidates[Random() % ruralCandidates.size()];
            }
        }
        if (!picked)
        {
            if (air < AirLimit && !airCandidates.empty())
            {
                picked = &airCandidates[Random() % airCandidates.size()];
            }
            else
            {
                break;
            }
        }
        const auto &candidate = *picked;
        const auto &route = routes->at(candidate.route);
        if (route.airborne ? air >= AirLimit : ground >= GroundLimit)
        {
            continue;
        }
        const bool urban = IsProceduralCityTraffic(route);
        PlanetTrafficActor actor;
        actor.id = state.nextId;
        actor.routeId = route.id;
        actor.airborne = route.airborne;
        actor.collisionReady = !actor.airborne;
        actor.direction = Random() % 2 ? 1 : -1;
        if (urban)
        {
            // Urban blocks are 82..116m long; sample uniformly inside [10, length - 10] instead of
            // adding an 85..214m offset that mathematically overshoots every city block!
            if (route.lengthMeters < 24.)
            {
                continue;
            }
            const double span = route.lengthMeters - 20.;
            actor.distanceMeters = 10. + (double(Random() % 1000) / 1000.) * span;
        }
        else
        {
            const double offset = 200. + Random() % 220;
            actor.distanceMeters = candidate.distance + (Random() % 2 ? 1 : -1) * offset;
        }
        if (actor.distanceMeters < (urban ? 10 : 20) || actor.distanceMeters > route.lengthMeters - (urban ? 10 : 20))
        {
            continue;
        }
        actor.health = actor.airborne ? 180 : 140;
        actor.altitudeMeters = actor.airborne ? 88 + actor.id % 3 * 6 : 0;
        actor.position = Position(route, actor.distanceMeters, actor.direction);
        const double spawnTerrain =
            (std::max)(::world::PlanetTerrain::SeaLevelMeters, planet->terrain.Height(actor.position));
        if (actor.airborne)
        {
            actor.position.altitudeMeters = spawnTerrain + actor.altitudeMeters;
        }
        else if (std::abs(actor.position.altitudeMeters - spawnTerrain) < 1.25)
        {
            actor.position.altitudeMeters = spawnTerrain;
        }
        const double distance =
            TG::Distance(session.Planet().radiusMeters, actor.position, session.Pose().origin);
        const bool urbanClear =
            planet && planet->terrain.Height(actor.position) >= ::world::PlanetTerrain::SeaLevelMeters &&
            !populateCollision.Blocked(*planet, actor.position, .72);
        if (distance < (urban ? 38 : 160) || distance > (urban ? 460 : 700) ||
            (planet && story::StoryArc::Get().PointInLossZone(*planet, actor.position, 16.0)) ||
            (!actor.airborne &&
             (urban ? !urbanClear
                    : (InsideCore(actor.position) || !session.LandingClearIsolated(actor.position, .72, populateCollision)))))
        {
            continue;
        }
        // Never pop-in vehicles inside or right at the lip of a grade-separated underpass slab or plaza.
        if (!actor.airborne && urban)
        {
            bool nearPlazaOrUnderpass = false;
            if (const auto snap = session.Stream().Snapshot())
            {
                for (const auto &chunk : snap->chunks)
                {
                    if (TG::Distance(session.Planet().radiusMeters, chunk->frame.origin, actor.position) >
                        chunk->radiusMeters + 24.)
                    {
                        continue;
                    }
                    for (const auto &inter : chunk->intersections)
                    {
                        if (inter.control == world::IntersectionControl::GradeSeparated &&
                            TG::Distance(session.Planet().radiusMeters, inter.center, actor.position) <
                                inter.radiusMeters + 14.)
                        {
                            nearPlazaOrUnderpass = true;
                            break;
                        }
                    }
                    for (const auto &rd : chunk->roads)
                    {
                        if (nearPlazaOrUnderpass || rd.kind != world::StreetKind::PedestrianPlaza || rd.points.empty())
                            continue;
                        if (TG::Distance(session.Planet().radiusMeters, rd.points.front(), actor.position) <
                            rd.widthMeters * .5 + 14.)
                        {
                            nearPlazaOrUnderpass = true;
                            break;
                        }
                    }
                    if (nearPlazaOrUnderpass)
                        break;
                }
            }
            if (nearPlazaOrUnderpass)
                continue;
        }
        auto ahead = Position(route, actor.distanceMeters + actor.direction * .25, actor.direction);
        actor.heading = TG::Unit(
            TransitAdd(ahead.normal, actor.position.normal, -TG::Dot(ahead.normal, actor.position.normal)));
        actor.speedMeters = actor.airborne ? 40 : 10;
        if (!Outside(actor, world, session, urban ? 72 : 280))
        {
            continue;
        }
        if (std::any_of(state.actors.begin(), state.actors.end(), [&](const auto &other) {
                return other.airborne == actor.airborne &&
                       std::fabs(other.altitudeMeters - actor.altitudeMeters) < 8 &&
                       TG::Distance(session.Planet().radiusMeters, other.position, actor.position) < (urban ? 16 : 20);
            }))
        {
            continue;
        }
        if (state.nextId == std::numeric_limits<std::uint64_t>::max())
        {
            return;
        }
        ++state.nextId;
        state.actors.push_back(std::move(actor));
        profiling::Count(profiling::Counter::PlanetTrafficSpawned);
        route.airborne ? ++air : ++ground;
        if (!route.airborne && !urban)
        {
            ++ruralGround;
        }
    }
}
void PlanetTraffic::Update(GameState &world, const world::SurfaceSession &session, float dt, bool exterior)
{
    if (!session.Ready())
    {
        return;
    }
    Bind(session.Stream().Snapshot()->planet);
    profiling::Scope timer(profiling::Timer::PlanetTraffic);
    dt = Game::Clamp(dt, 0, .05f);
    if (dt <= 0 || world.isPaused || world.mapVisible || world.weaponWheel.visible || world.journalVisible ||
        world.dialogueHistoryVisible || Dialogue::LocksWorld() || HospitalRecovery::Active())
    {
        return;
    }
    for (auto &actor : state.actors)
    {
        if (actor.city >= 0)
        {
            continue;
        }
        // Hidden traffic keeps its physical record and advances at 2Hz; anything actually visible
        // uses per-frame updates even with a distant/elevated camera.
        const bool detailed = exterior && (TG::Distance(session.Planet().radiusMeters, actor.position,
                                                        session.Pose().origin) < DetailedMeters ||
                                           !Outside(actor, world, session, 80));
        if (actor.health <= 0)
        {
            actor.occupied = false;
            actor.wreckSeconds += dt;
            const float decay = std::exp(-8.f * dt);
            actor.pitch *= decay;
            actor.bank *= decay;
        }
        actor.farSeconds += dt;
        if (detailed || actor.farSeconds >= .5f)
        {
            float seconds = actor.farSeconds;
            actor.farSeconds = 0;
            Advance(actor, seconds, world, session, exterior);
            profiling::Count(detailed ? profiling::Counter::PlanetTrafficDetailedTicks
                                      : profiling::Counter::PlanetTrafficFarTicks);
        }
        // Never create a solid fallen hull around the player.
        if (actor.airborne && actor.health <= 0 && actor.altitudeMeters == 0 && !actor.collisionReady &&
            !TransitHull(actor, session.Pose().origin, session.Planet().radiusMeters, .7))
        {
            actor.collisionReady = true;
        }
    }
    const auto previousCount = state.actors.size();
    size_t ruralGroundCount = 0;
    size_t urbanGroundCount = 0;
    for (const auto &a : state.actors)
    {
        if (a.city < 0 && !a.airborne && a.health > 0)
        {
            const auto *rt = Find(a.routeId);
            if (rt)
            {
                if (IsProceduralCityTraffic(*rt))
                {
                    ++urbanGroundCount;
                }
                else
                {
                    ++ruralGroundCount;
                }
            }
        }
    }
    const bool nearCityArea =
        exterior && routes &&
        std::any_of(routes->begin(), routes->end(), [&](const auto &rt) {
            return !rt.airborne && IsProceduralCityTraffic(rt) &&
                   TransitNearest(rt, session.Pose().origin, session.Planet().radiusMeters) >= 0;
        });
    state.actors.erase(
        std::remove_if(state.actors.begin(), state.actors.end(),
                       [&](const auto &actor) {
                           if (actor.city >= 0)
                           {
                               return false;
                           }
                           if (actor.health <= 0)
                           {
                               const bool grounded = !actor.airborne || actor.altitudeMeters == 0;
                               const bool hidden = grounded &&
                                                   actor.wreckSeconds >= VehicleWreck::WorldCleanupSeconds &&
                                                   actor.wreckSeconds < VehicleWreck::RetireSeconds &&
                                                   (!exterior || Outside(actor, world, session, 80));
                               return VehicleWreck::ShouldRetire(actor.wreckSeconds, hidden, grounded,
                                                                 VehicleWreck::WorldCleanupSeconds);
                           }
                           const auto *rt = Find(actor.routeId);
                           const bool isUrban = rt && !actor.airborne && IsProceduralCityTraffic(*rt);
                           const bool isRural = rt && !actor.airborne && !isUrban;
                           double retireDist = RetireMeters;
                           if (exterior && isRural && nearCityArea && ruralGroundCount > RuralTrafficLimit(true))
                           {
                               retireDist = 900.;
                           }
                           else if (exterior && isRural && ruralGroundCount > RuralTrafficLimit(false))
                           {
                               retireDist = 1400.;
                           }
                           else if (exterior && isUrban && urbanGroundCount > 12)
                           {
                               retireDist = 620.;
                           }
                           const bool retire = TG::Distance(session.Planet().radiusMeters, actor.position,
                                                            session.Pose().origin) > retireDist &&
                                               (!exterior || Outside(actor, world, session, isUrban ? 140 : 320));
                           if (retire && isRural && ruralGroundCount > 0)
                           {
                               --ruralGroundCount;
                           }
                           if (retire && isUrban && urbanGroundCount > 0)
                           {
                               --urbanGroundCount;
                           }
                           return retire;
                       }),
        state.actors.end());
    profiling::Count(profiling::Counter::PlanetTrafficRetired, previousCount - state.actors.size());
    state.spawnSeconds = (std::max)(0.f, state.spawnSeconds - dt);
    if (exterior && state.spawnSeconds <= 0)
    {
        state.spawnSeconds = .75f;
        Populate(world, session);
    }
}

// ============================================================================
// CommunityTaskProgress — validated local activity transitions and one-time rewards
// ============================================================================
bool CommunityTaskProgress::IsActive(const CommunitySite &site)
{
    return site.task == Accepted || site.task == Measured;
}
bool CommunityTaskProgress::Change(CommunitySite &site, unsigned expected, unsigned next)
{
    if (site.task != expected)
    {
        return false;
    }
    site.task = next;
    return true;
}
bool CommunityTaskProgress::Accept(CommunitySite &site)
{
    return Change(site, Offered, Accepted);
}
bool CommunityTaskProgress::Cancel(CommunitySite &site)
{
    return Change(site, Accepted, Offered);
}
bool CommunityTaskProgress::Measure(CommunitySite &site)
{
    return Change(site, Accepted, Measured);
}
CommunityTaskProgress::SubmitResult CommunityTaskProgress::Submit(CommunitySite &site, int &credits)
{
    if (site.task == Paid)
    {
        return SubmitResult::AlreadyPaid;
    }
    if (site.task != Measured || credits < 0)
    {
        return SubmitResult::NotReady;
    }
    if (credits > game::PlayerStats::kMaximumCredits - RewardCredits)
    {
        return SubmitResult::WalletFull;
    }
    // One main-thread transaction: no completion or payment is published before both checks pass.
    credits += RewardCredits;
    site.task = Paid;
    return SubmitResult::Granted;
}

// ============================================================================
// PlanetCommunity — lazy, deterministic hub preparation; physical actors survive streaming and visits
// ============================================================================
PlanetCommunity::PlanetCommunity(PlanetCommunityState value) : state(std::move(value))
{
}
void PlanetCommunity::Validate(const PlanetCommunityState &value, const world::PlanetDefinition &p)
{
    auto require = [](bool ok) {
        if (!ok)
        {
            throw std::invalid_argument("지역 주민/현장 의뢰 기록이 올바르지 않습니다.");
        }
    };
    world::RelayNetwork key;
    key.Bind(p);
    require((value.worldKey.empty() && value.sites.empty()) || value.worldKey == key.WorldKey());
    require(value.sites.size() <= SiteLimit);
    std::set<std::string> regions, ids;
    for (const auto &site : value.sites)
    {
        require(world::WorldIdentity::ValidId(site.regionId) && regions.insert(site.regionId).second &&
                site.task <= CommunityTaskProgress::Paid && site.residents.size() >= 2 &&
                site.residents.size() <= ResidentsPerSite);
        TG::Validate(site.contact);
        TG::Validate(site.target);
        for (const auto &person : site.residents)
        {
            require(ids.insert(person.id).second && person.id.size() <= 512 && person.health >= 0 &&
                    person.health <= 100 && (person.direction == -1 || person.direction == 1) &&
                    std::isfinite(person.distanceMeters) && person.distanceMeters >= 0 &&
                    person.distanceMeters <= 200 && std::isfinite(person.speed) && person.speed >= 0 &&
                    person.speed <= 3 && std::isfinite(person.fearSeconds) && person.fearSeconds >= 0 &&
                    person.fearSeconds <= 30 && std::isfinite(person.hitFlash) && person.hitFlash >= 0 &&
                    person.hitFlash <= 1 && std::isfinite(person.corpseSeconds) &&
                    person.corpseSeconds >= 0 && person.corpseSeconds <= 60);
            TG::Validate(person.position);
            for (const auto &point : person.path)
            {
                TG::Validate(point);
            }
            const double magnitude = TG::Dot(person.heading, person.heading);
            require(std::isfinite(magnitude) && std::abs(magnitude - 1) < 1.e-5 &&
                    std::abs(TG::Dot(person.heading, person.position.normal)) < 1.e-5);
        }
    }
}
static bool IsCommunitySurfaceRegion(const world::GeneratedRegion &region, const world::GeneratedPlanet &planet)
{
    if (region.center.space != world::SpaceKind::Surface)
    {
        return false;
    }
    if (planet.cityCores)
    {
        if (const auto *core = planet.cityCores->Find(region.definition.id))
        {
            if (!core->roads.empty())
            {
                return false;
            }
        }
    }
    if (region.definition.id == "frontier" || region.definition.id == "mq00_mine")
    {
        return false;
    }
    return true;
}
void PlanetCommunity::Bind(std::shared_ptr<const world::GeneratedPlanet> input)
{
    if (!input)
    {
        throw std::invalid_argument("지역 활동 월드가 없습니다.");
    }
    if (planet == input)
    {
        return;
    }
    const auto &p = input->terrain.Planet();
    Validate(state, p);
    world::ContentCollision placement;
    for (auto &site : state.sites)
    {
        const auto &region = input->Region(site.regionId);
        if (!IsCommunitySurfaceRegion(region, *input) ||
            TG::Distance(p.radiusMeters, region.access.position, site.contact) > 220 ||
            TG::Distance(p.radiusMeters, region.access.position, site.target) > 220 ||
            TG::Distance(p.radiusMeters, site.contact, site.target) < 12 ||
            std::abs(input->terrain.Height(site.contact) - site.contact.altitudeMeters) > .25 ||
            std::abs(input->terrain.Height(site.target) - site.target.altitudeMeters) > .25)
        {
            throw std::invalid_argument("현장 의뢰가 저장된 지역 정보와 맞지 않습니다.");
        }
        for (size_t i = 0; i < site.residents.size(); ++i)
        {
            auto &person = site.residents[i];
            person.hostile = (region.definition.kind == world::RegionKind::Outlaw && i > 0);
            const auto length = TG::Distance(p.radiusMeters, person.path[0], person.path[1]);
            auto expected =
                TransitArc(person.path[0], person.path[1], person.distanceMeters / (std::max)(.001, length));
            if (person.id != world::WorldIdentity::ContentKey(p, site.regionId,
                                                              "community1.resident." + std::to_string(i)) ||
                length < 6 || length > 200 || person.distanceMeters > length + .001 ||
                TG::Distance(p.radiusMeters, region.access.position, person.path[0]) > 220 ||
                TG::Distance(p.radiusMeters, region.access.position, person.path[1]) > 220 ||
                (!person.hostile && TG::Distance(p.radiusMeters, expected, person.position) > 1.6) ||
                (person.hostile && TG::Distance(p.radiusMeters, region.access.position, person.position) > 220) ||
                placement.Blocked(*input, person.position, .35) ||
                std::abs(input->terrain.Height(person.position) - person.position.altitudeMeters) > .95)
            {
                throw std::invalid_argument("지역 주민의 경로/실제 위치가 다릅니다.");
            }
        }
    }
    planet = std::move(input);
    saturatedRegions.clear();
    if (state.worldKey.empty())
    {
        world::RelayNetwork key;
        key.Bind(p);
        state.worldKey = key.WorldKey();
    }
}
size_t PlanetCommunity::TargetResidents(const world::GeneratedRegion &region)
{
    if (region.definition.kind != world::RegionKind::Settlement)
    {
        switch (region.definition.kind)
        {
        case world::RegionKind::Outlaw:
            return 5;
        case world::RegionKind::Outpost:
        case world::RegionKind::Mine:
            return 4;
        case world::RegionKind::AncientRuins:
        case world::RegionKind::Wilderness:
        default:
            return 3;
        }
    }
    if (region.definition.id == "halo_07")
    {
        return 42;
    }
    switch (region.definition.tier)
    {
    case world::SettlementTier::SystemCapital:
        return 54;
    case world::SettlementTier::Metropolis:
        return 42;
    case world::SettlementTier::Town:
        return 30;
    case world::SettlementTier::District:
    default:
        return 18;
    }
}
bool PlanetCommunity::Populate(const world::GeneratedRegion &region)
{
    auto *surface = Game::Get().Surface();
    const auto existing = std::find_if(state.sites.begin(), state.sites.end(), [&](const auto &site) {
        return site.regionId == region.definition.id;
    });
    if (!surface || !surface->Ready() || (existing == state.sites.end() && state.sites.size() >= SiteLimit))
    {
        return false;
    }
    const auto &p = surface->Planet();
    CommunitySite site = existing == state.sites.end() ? CommunitySite{} : *existing;
    site.regionId = region.definition.id;
    const size_t originalPopulation = site.residents.size();
    const bool city = region.definition.kind == world::RegionKind::Settlement;
    const size_t targetResidents = TargetResidents(region);
    auto cells = world::ContentLayout::Near(*planet, region.access.position, city ? 200. : 150.);
    cells.erase(std::remove_if(cells.begin(), cells.end(),
                               [&](const auto &key) {
                                   return planet->regions[key.region].definition.id != site.regionId;
                               }),
                cells.end());
    const auto access = TG::ToLocal(region.frame, region.access.position, p.radiusMeters);
    const double gridWidth = region.definition.kind == world::RegionKind::Settlement ? 72 : 154;
    const double gridDepth = region.definition.kind == world::RegionKind::Settlement ? 78 : 162;
    std::stable_sort(cells.begin(), cells.end(), [&](const auto &a, const auto &b) {
        return std::hypot((a.x + .5) * gridWidth - access.x, (a.y + .5) * gridDepth - access.y) <
               std::hypot((b.x + .5) * gridWidth - access.x, (b.y + .5) * gridDepth - access.y);
    });
    // Same cell order on every visit/PC. Pre-collect all nearby cells & intersections so neighbor-cell
    // intersections and roundabouts at b=(x+1,y)/d=(x,y+1) are never missed during sidewalk placement.
    std::vector<world::ContentCell> generatedCells;
    std::vector<world::SurfaceIntersection> allIntersections;
    const size_t maxCells = city ? 64u : 32u;
    generatedCells.reserve((std::min)(cells.size(), maxCells));
    for (const auto &key : cells)
    {
        if (generatedCells.size() >= maxCells)
        {
            break;
        }
        auto cell = world::ContentLayout::Generate(*planet, key);
        for (const auto &inter : cell.intersections)
        {
            allIntersections.push_back(inter);
        }
        generatedCells.push_back(std::move(cell));
    }
    auto intersectionMetrics = [](const world::SurfaceIntersection &inter) {
        struct M
        {
            double cwX, cwY, portX, portY;
        };
        auto halfCw = [](unsigned lanes) { return lanes >= 6u ? 9.7 : lanes >= 4u ? 6.4 : 3.0; };
        auto portOf = [](unsigned lanes) { return lanes >= 6u ? 14.0 : lanes >= 4u ? 10.8 : 7.4; };
        const unsigned lx = inter.lanesX > 0u ? inter.lanesX : (std::max)(2u, inter.maxLanes);
        const unsigned ly = inter.lanesY > 0u ? inter.lanesY : (std::max)(2u, inter.maxLanes);
        // X-axis road has carriageway half-width halfCw(lx) in Y, trimmed by Y-axis road port portOf(ly) in X.
        return M{halfCw(lx), halfCw(ly), (std::max)(portOf(ly), inter.radiusMeters),
                 (std::max)(portOf(lx), inter.radiusMeters)};
    };
    auto insideIntersectionAsphalt = [&](const world::SurfacePoint &pt, double pad) -> bool {
        for (const auto &inter : allIntersections)
        {
            if (inter.control == world::IntersectionControl::GradeSeparated)
            {
                continue;
            }
            const double d = TG::Distance(p.radiusMeters, pt, inter.center);
            if (d > inter.radiusMeters + pad + 4.)
            {
                continue;
            }
            if (inter.control == world::IntersectionControl::Roundabout)
            {
                if (d < inter.radiusMeters + pad)
                {
                    return true;
                }
                continue;
            }
            const auto loc = TG::ToLocal(inter.frame, pt, p.radiusMeters);
            const double c = std::cos(-inter.mainAxisYaw), s = std::sin(-inter.mainAxisYaw);
            const double lx = std::abs(loc.x * c - loc.y * s);
            const double ly = std::abs(loc.x * s + loc.y * c);
            const auto m = intersectionMetrics(inter);
            if ((lx < m.portX + pad && ly < m.cwX + pad) || (ly < m.portY + pad && lx < m.cwY + pad))
            {
                return true;
            }
        }
        return false;
    };
    auto cornerExtendDistance = [&](const world::SurfacePoint &roadEnd, const world::SurfacePoint &towardOther) -> double {
        double bestExtend = 0.;
        for (const auto &inter : allIntersections)
        {
            if (inter.control == world::IntersectionControl::GradeSeparated ||
                inter.control == world::IntersectionControl::Roundabout)
            {
                continue;
            }
            const double d = TG::Distance(p.radiusMeters, roadEnd, inter.center);
            if (d > inter.radiusMeters + 3.2 || d < 3.5)
            {
                continue;
            }
            // Only extend if moving outward past roadEnd heads toward inter.center.
            const double dOther = TG::Distance(p.radiusMeters, towardOther, inter.center);
            if (dOther <= d)
            {
                continue;
            }
            const auto loc = TG::ToLocal(inter.frame, roadEnd, p.radiusMeters);
            const double c = std::cos(-inter.mainAxisYaw), s = std::sin(-inter.mainAxisYaw);
            const double lx = std::abs(loc.x * c - loc.y * s);
            const double ly = std::abs(loc.x * s + loc.y * c);
            const auto m = intersectionMetrics(inter);
            // Approach runs along X if lx > ly -> stop at cross-road sidewalk centerline (cwY + 1.25).
            // Approach runs along Y if ly >= lx -> stop at cross-road sidewalk centerline (cwX + 1.25).
            const double crossSidewalkEdge = (lx > ly ? m.cwY : m.cwX) + 1.25;
            const double curAxisDist = (lx > ly ? lx : ly);
            if (curAxisDist > crossSidewalkEdge + 0.2)
            {
                bestExtend = (std::max)(bestExtend, (std::min)(curAxisDist - crossSidewalkEdge, 4.5));
            }
        }
        return bestExtend;
    };
    struct CandidateSidewalkLeg
    {
        world::SurfacePoint start, end;
        double length = 0.;
        bool plaza = false;
    };
    std::vector<CandidateSidewalkLeg> streetLegs, plazaLegs;
    size_t attempts = 0;
    const size_t maxAttempts = city ? 640u : 160u;
    for (auto &cell : generatedCells)
    {
        if (attempts >= maxAttempts)
        {
            break;
        }
        if (region.definition.kind != world::RegionKind::Settlement)
        {
            // Non-city zones (Outpost/Mine/Outlaw/AncientRuins/Wilderness) have field yards instead of urban sidewalks.
            for (const auto &structure : cell.structures)
            {
                const double x = structure.sizeMeters.x * .5 + 4, y = structure.sizeMeters.y * .5 + 4;
                std::array<world::Vector3d, 4> corners = {{{-x, -y, 0}, {x, -y, 0}, {x, y, 0}, {-x, y, 0}}};
                for (size_t i = 0; i < corners.size(); ++i)
                {
                    world::SurfaceStreet path;
                    path.widthMeters = 0;
                    path.sidewalkMeters = 2;
                    for (const auto &v : {corners[i], corners[(i + 1) % 4]})
                    {
                        auto point =
                            TG::FromLocal(structure.frame,
                                          {v.x * std::cos(structure.yaw) - v.y * std::sin(structure.yaw),
                                           v.x * std::sin(structure.yaw) + v.y * std::cos(structure.yaw), 0},
                                          p.radiusMeters);
                        point.altitudeMeters = planet->terrain.Height(point);
                        path.points.push_back(point);
                    }
                    cell.streets.push_back(std::move(path));
                }
            }
        }
        for (const auto &street : cell.streets)
        {
            const bool isPlaza = street.kind == world::StreetKind::PedestrianPlaza;
            if ((!isPlaza && street.sidewalkMeters <= 0) ||
                (street.kind != world::StreetKind::Surface && !isPlaza &&
                 street.kind != world::StreetKind::RingRoad && street.kind != world::StreetKind::Taper))
            {
                continue;
            }
            const double totalStreetSamples =
                street.points.size() > 1 ? double(street.points.size() - 1) : 1.;
            for (size_t segment = 0; segment + 1 < street.points.size();)
            {
                if (++attempts > maxAttempts)
                {
                    break;
                }
                // Join consecutive straight samples up to full block length (120m) so sidewalks reach
                // real intersection corners without artificial 45m mid-block gaps.
                const size_t first = segment;
                double reach = 0;
                const auto segFrame = TG::Frame(street.points[first]);
                auto firstDir = TG::ToLocal(segFrame, street.points[first + 1], p.radiusMeters);
                const double firstNorm = std::hypot(firstDir.x, firstDir.y);
                if (firstNorm > .001)
                {
                    firstDir.x /= firstNorm;
                    firstDir.y /= firstNorm;
                }
                do
                {
                    reach += TG::Distance(p.radiusMeters, street.points[segment], street.points[segment + 1]);
                    ++segment;
                    if (segment + 1 < street.points.size() && firstNorm > .001)
                    {
                        const auto nextDir = TG::ToLocal(segFrame, street.points[segment + 1], p.radiusMeters);
                        const auto curPt = TG::ToLocal(segFrame, street.points[segment], p.radiusMeters);
                        const double dx = nextDir.x - curPt.x, dy = nextDir.y - curPt.y;
                        const double dn = std::hypot(dx, dy);
                        // Break chord whenever street bends > 3.5 degrees so sidewalk stays locked to pavement.
                        if (dn > .001 && (dx * firstDir.x + dy * firstDir.y) / dn < 0.998)
                        {
                            break;
                        }
                    }
                } while (segment + 1 < street.points.size() && reach < 120.);
                const auto &a = street.points[first], &b = street.points[segment];
                const double length = TG::Distance(p.radiusMeters, a, b);
                const double inset = isPlaza ? 2.5 : (city ? 0.5 : 3.0);
                if (length < inset * 2.0 + 7.0)
                {
                    continue;
                }
                const auto frame = TG::Frame(a);
                auto direction = TG::ToLocal(frame, b, p.radiusMeters);
                const double norm = std::hypot(direction.x, direction.y);
                if (norm < .001)
                {
                    continue;
                }
                direction.x /= norm;
                direction.y /= norm;
                // Interpolate Taper width so residents follow the exact rendered sidewalk edge.
                const double f0 = double(first) / totalStreetSamples;
                const double f1 = double(segment) / totalStreetSamples;
                const double baseWStart =
                    (street.kind == world::StreetKind::Taper && street.startWidthMeters > 0.1)
                        ? (street.startWidthMeters + (street.widthMeters - street.startWidthMeters) * f0)
                        : street.widthMeters;
                const double baseWEnd =
                    (street.kind == world::StreetKind::Taper && street.startWidthMeters > 0.1)
                        ? (street.startWidthMeters + (street.widthMeters - street.startWidthMeters) * f1)
                        : street.widthMeters;
                const double swMid = isPlaza ? 0. : (std::min)(street.sidewalkMeters * .5, 1.5);
                // Extend non-roundabout city sidewalk ends onto the intersection corner apron so
                // perpendicular sidewalks physically meet at the corner vertex for 90-degree turning.
                const double extStart = (city && !isPlaza) ? cornerExtendDistance(a, b) : 0.;
                const double extEnd = (city && !isPlaza) ? cornerExtendDistance(b, a) : 0.;
                for (double side : {1., -1.})
                {
                    const double offStart =
                        isPlaza ? side * (std::min)(street.widthMeters * .25, 3.5)
                                : side * (baseWStart * .5 + swMid);
                    const double offEnd =
                        isPlaza ? side * (std::min)(street.widthMeters * .25, 3.5)
                                : side * (baseWEnd * .5 + swMid);
                    auto at = [&](double distance) {
                        const double frac = std::clamp(distance / (std::max)(.01, length), 0., 1.);
                        const double offset = offStart + (offEnd - offStart) * frac;
                        auto point = TG::FromLocal(frame,
                                                   {direction.x * distance - direction.y * offset,
                                                    direction.y * distance + direction.x * offset, 0},
                                                   p.radiusMeters);
                        point.altitudeMeters = surface->Stream().Detailed(point, 4.)
                                                   ? surface->Stream().Contact(point).heightMeters
                                                   : planet->terrain.Height(point);
                        return point;
                    };
                    const double dStart = extStart > 0.1 ? -extStart : inset;
                    const double dEnd = extEnd > 0.1 ? (std::min)(length + extEnd, dStart + 104.)
                                                     : (std::min)(length - inset, dStart + 96.);
                    const auto start = at(dStart), end = at(dEnd);
                    if (TG::Distance(p.radiusMeters, region.access.position, start) > 210 ||
                        TG::Distance(p.radiusMeters, region.access.position, end) > 210)
                    {
                        continue;
                    }
                    const double segDist = TG::Distance(p.radiusMeters, start, end);
                    if (segDist < 6.5 || segDist > 120.)
                    {
                        continue;
                    }
                    bool clear = true;
                    for (unsigned n = 0; n <= 8 && clear; ++n)
                    {
                        const auto sample = TransitArc(start, end, n / 8.);
                        clear = surface->LandingClear(sample, .42);
                        if (clear && city && !isPlaza && insideIntersectionAsphalt(sample, .25))
                        {
                            clear = false;
                        }
                    }
                    if (!clear)
                    {
                        continue;
                    }
                    auto &pool = isPlaza ? plazaLegs : streetLegs;
                    if (std::any_of(pool.begin(), pool.end(), [&](const auto &leg) {
                            return (TG::Distance(p.radiusMeters, leg.start, start) < 3.5 &&
                                    TG::Distance(p.radiusMeters, leg.end, end) < 3.5) ||
                                   (TG::Distance(p.radiusMeters, leg.start, end) < 3.5 &&
                                    TG::Distance(p.radiusMeters, leg.end, start) < 3.5);
                        }))
                    {
                        continue;
                    }
                    pool.push_back({start, end, segDist, isPlaza});
                }
            }
        }
    }
    // Cache every verified street sidewalk leg on the site for multi-block corner-turning AI.
    site.sidewalkLegs.clear();
    site.sidewalkLegs.reserve(streetLegs.size());
    for (const auto &leg : streetLegs)
    {
        site.sidewalkLegs.push_back({leg.start, leg.end});
    }
    auto spawnOnLeg = [&](const CandidateSidewalkLeg &leg, double frac, int dir) {
        CommunityResident person;
        const auto slot = site.residents.size();
        person.id = world::WorldIdentity::ContentKey(p, site.regionId,
                                                     "community1.resident." + std::to_string(slot));
        person.appearance = world::WorldIdentity::StreamSeed(
            p, site.regionId, "community1.appearance." + std::to_string(slot));
        person.path = {leg.start, leg.end};
        person.homePath = {leg.start, leg.end};
        person.hasHomePath = true;
        person.distanceMeters = std::clamp(leg.length * frac, 1.5, (std::max)(1.5, leg.length - 1.5));
        person.direction = dir;
        person.position = TransitArc(leg.start, leg.end, person.distanceMeters / (std::max)(.01, leg.length));
        person.position.altitudeMeters = surface->Stream().Detailed(person.position, 4.)
                                             ? surface->Stream().Contact(person.position).heightMeters
                                             : planet->terrain.Height(person.position);
        auto local = TG::ToLocal(TG::Frame(person.position),
                                 person.direction > 0 ? leg.end : leg.start, p.radiusMeters);
        auto basis = TG::Frame(person.position);
        person.heading = TG::Unit(
            TransitAdd({basis.right.x * local.x, basis.right.y * local.x, basis.right.z * local.x},
                       basis.forward, local.y));
        person.hostile = (region.definition.kind == world::RegionKind::Outlaw && slot > 0);
        site.residents.push_back(std::move(person));
    };
    // Two-pool round-robin distribution: fill real street sidewalks across the whole city FIRST
    // and strictly cap PedestrianPlaza slots so citizens NEVER clump in plazas!
    const size_t maxPlazaCitizens =
        (city && !streetLegs.empty()) ? (std::min)(size_t(4), (std::max)(size_t(1), targetResidents / 10u))
                                      : targetResidents;
    size_t plazaSpawned = 0;
    // Pass 1: 1 citizen per unique real street sidewalk leg (wide city-wide sidewalk spread).
    for (size_t idx = 0; idx < streetLegs.size() && site.residents.size() < targetResidents; ++idx)
    {
        const double frac = 0.25 + double(idx % 5u) * 0.12;
        spawnOnLeg(streetLegs[idx], frac, (idx % 2u == 0u) ? 1 : -1);
    }
    // Pass 2: small natural scattering on plazas (max 1 per plaza leg, strictly capped).
    for (size_t idx = 0; idx < plazaLegs.size() && plazaSpawned < maxPlazaCitizens &&
                         site.residents.size() < targetResidents;
         ++idx)
    {
        spawnOnLeg(plazaLegs[idx], 0.35 + double(idx % 3u) * 0.15, (idx % 2u == 0u) ? 1 : -1);
        ++plazaSpawned;
    }
    // Pass 3+: fill remaining target citizens round-robin across real street sidewalks ONLY (staggered).
    if (!streetLegs.empty())
    {
        for (size_t round = 1; site.residents.size() < targetResidents && round <= targetResidents; ++round)
        {
            for (size_t idx = 0; idx < streetLegs.size() && site.residents.size() < targetResidents; ++idx)
            {
                if (round == 1 && streetLegs[idx].length < 22.)
                {
                    continue;
                }
                const double frac = std::fmod(0.17 + double(round) * 0.29 + double(idx % 3u) * 0.13, 0.74) + 0.13;
                spawnOnLeg(streetLegs[idx], frac, ((idx + round) % 2u == 0u) ? 1 : -1);
            }
        }
    }
    else if (!plazaLegs.empty())
    {
        for (size_t extra = 0; site.residents.size() < targetResidents; ++extra)
        {
            const auto &leg = plazaLegs[extra % plazaLegs.size()];
            const double frac = std::fmod(0.21 + double(extra) * 0.27, 0.72) + 0.14;
            spawnOnLeg(leg, frac, (extra % 2u == 0u) ? 1 : -1);
        }
    }
    // Radial field patrol fallback for rugged non-city zones (Wilderness/AncientRuins/Mine/Outlaw)
    // when structure perimeters alone yield fewer than 2 walkable patrol segments.
    if (region.definition.kind != world::RegionKind::Settlement && site.residents.size() < targetResidents)
    {
        const auto accessFrame = TG::Frame(region.access.position);
        for (double radius : {16., 28., 44.})
        {
            for (int seg = 0; seg < 6 && site.residents.size() < targetResidents; ++seg)
            {
                const double a0 = seg * (TG::Pi / 3.0);
                const double a1 = a0 + (TG::Pi / 3.0);
                auto start = TG::FromLocal(accessFrame, {radius * std::cos(a0), radius * std::sin(a0), 0},
                                           p.radiusMeters);
                auto end = TG::FromLocal(accessFrame, {radius * std::cos(a1), radius * std::sin(a1), 0},
                                         p.radiusMeters);
                start.altitudeMeters = planet->terrain.Height(start);
                end.altitudeMeters = planet->terrain.Height(end);
                const double len = TG::Distance(p.radiusMeters, start, end);
                if (len < 12 || len > 180 ||
                    TG::Distance(p.radiusMeters, region.access.position, start) > 210 ||
                    TG::Distance(p.radiusMeters, region.access.position, end) > 210)
                {
                    continue;
                }
                bool clear = true;
                for (unsigned n = 0; n <= 8 && clear; ++n)
                {
                    clear = surface->LandingClear(TransitArc(start, end, n / 8.), .45);
                }
                if (!clear || std::any_of(site.residents.begin(), site.residents.end(), [&](const auto &other) {
                        return TG::Distance(p.radiusMeters, other.path[0], start) < 4;
                    }))
                {
                    continue;
                }
                CommunityResident person;
                const auto slot = site.residents.size();
                person.id = world::WorldIdentity::ContentKey(p, site.regionId,
                                                             "community1.resident." + std::to_string(slot));
                person.appearance = world::WorldIdentity::StreamSeed(
                    p, site.regionId, "community1.appearance." + std::to_string(slot));
                person.path = {start, end};
                person.distanceMeters = 3;
                person.position = TransitArc(start, end, person.distanceMeters / len);
                person.position.altitudeMeters = planet->terrain.Height(person.position);
                auto local = TG::ToLocal(TG::Frame(person.position), end, p.radiusMeters);
                auto basis = TG::Frame(person.position);
                person.heading = TG::Unit(
                    TransitAdd({basis.right.x * local.x, basis.right.y * local.x, basis.right.z * local.x},
                               basis.forward, local.y));
                person.hostile = (region.definition.kind == world::RegionKind::Outlaw && slot > 0);
                site.residents.push_back(std::move(person));
            }
        }
    }
    if (site.residents.size() < 2)
    {
        return false;
    }
    if (existing != state.sites.end())
    {
        if (site.residents.size() == originalPopulation)
            return false;
        *existing = std::move(site);
        return true;
    }
    site.contact = site.residents.front().path[0];
    auto target = std::find_if(site.residents.rbegin(), site.residents.rend(), [&](const auto &person) {
        return TG::Distance(p.radiusMeters, site.contact, person.path[1]) >= 12;
    });
    if (target == site.residents.rend())
    {
        return false;
    }
    site.target = target->path[1];
    state.sites.push_back(std::move(site));
    profiling::Count(profiling::Counter::CommunitySitesPrepared);
    return true;
}
void PlanetCommunity::Update(float dt, bool exterior)
{
    auto &g = Game::Get();
    if (!g.Surface() || !g.Surface()->Ready())
    {
        return;
    }
    Bind(g.Surface()->Stream().Snapshot()->planet);
    const auto &w = g.GetState();
    if (!std::isfinite(dt) || dt <= 0 || w.isPaused || w.mapVisible || w.weaponWheel.visible ||
        w.journalVisible || w.dialogueHistoryVisible || Dialogue::LocksWorld() || HospitalRecovery::Active())
    {
        return;
    }
    profiling::Scope timer(profiling::Timer::PlanetCommunity);
    dt = (std::min)(dt, .05f);
    const auto &p = g.Surface()->Planet();
    const auto &hero = g.Surface()->Pose().origin;
    prepareSeconds = (std::max)(0.f, prepareSeconds - dt);
    if (exterior && prepareSeconds <= 0)
    {
        prepareSeconds = .5f;
        const world::GeneratedRegion *nearest = nullptr;
        double best = WakeMeters;
        for (const auto &region : planet->regions)
        {
            if (!IsCommunitySurfaceRegion(region, *planet) ||
                saturatedRegions.count(region.definition.id) > 0 ||
                std::any_of(state.sites.begin(), state.sites.end(),
                            [&](const auto &site) {
                                return site.regionId == region.definition.id &&
                                       (region.definition.kind != world::RegionKind::Settlement ||
                                        site.residents.size() >= TargetResidents(region));
                            }))
            {
                continue;
            }
            const double distance = TG::Distance(p.radiusMeters, hero, region.access.position);
            if (distance < best)
            {
                best = distance;
                nearest = &region;
            }
        }
        if (nearest)
        {
            if (!Populate(*nearest))
            {
                saturatedRegions.insert(nearest->definition.id);
                prepareSeconds = 2.f;
            }
            else if (nearest->definition.kind == world::RegionKind::Settlement)
            {
                const auto it = std::find_if(state.sites.begin(), state.sites.end(),
                                             [&](const auto &s) { return s.regionId == nearest->definition.id; });
                if (it != state.sites.end() && it->residents.size() < TargetResidents(*nearest))
                {
                    saturatedRegions.insert(nearest->definition.id);
                }
            }
        }
    }
    size_t active = 0;
    for (auto &site : state.sites)
    {
        // Update residents closest to the player first so nearby witnesses/citizens are never starved by ActiveLimit.
        std::vector<std::pair<double, size_t>> order;
        order.reserve(site.residents.size());
        for (size_t idx = 0; idx < site.residents.size(); ++idx)
        {
            order.push_back({TG::Distance(p.radiusMeters, hero, site.residents[idx].position), idx});
        }
        std::sort(order.begin(), order.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
        for (const auto &[distance, i] : order)
        {
            auto &person = site.residents[i];
            const bool remembered = person.threat.Known();
            person.threat.Advance(dt);
            if (remembered && !person.threat.Known())
            {
                profiling::Count(profiling::Counter::NpcMemoriesExpired);
            }
            person.perceptionCooldown -= dt;
            person.attackCooldown = (std::max)(0.f, person.attackCooldown - dt);
            person.fearSeconds = (std::max)(0.f, person.fearSeconds - dt);
            person.hitFlash = (std::max)(0.f, person.hitFlash - dt);
            if (person.health <= 0)
            {
                person.threat.Forget();
                person.lastThreat.reset();
                person.speed = 0;
                person.corpseSeconds = (std::min)(60.f, person.corpseSeconds + dt);
                // Advance ballistic ragdoll flight & bounce on the planet surface for killed community NPCs.
                if (person.impact.ragdoll && person.impact.seconds > 0.f)
                {
                    auto &bi = person.impact;
                    bi.ragdollAge += dt;
                    bi.seconds = (std::max)(0.f, bi.seconds - dt);
                    const float hSpeed = std::hypot(bi.velocity.x, bi.velocity.y);
                    if (hSpeed > .02f)
                    {
                        const auto &oFrame = g.Surface()->Origin();
                        const auto pFrame = TG::Frame(person.position);
                        const auto worldVel = TransitAdd(
                            {oFrame.right.x * bi.velocity.x * 2., oFrame.right.y * bi.velocity.x * 2.,
                             oFrame.right.z * bi.velocity.x * 2.},
                            oFrame.forward, bi.velocity.y * 2.);
                        const double dx = TG::Dot(worldVel, pFrame.right) * dt;
                        const double dy = TG::Dot(worldVel, pFrame.forward) * dt;
                        auto candidate = TG::Advance(pFrame, dx, dy, p.radiusMeters).origin;
                        candidate.altitudeMeters = g.Surface()->Stream().Contact(candidate).heightMeters;
                        if (g.Surface()->LandingClear(candidate, .28))
                        {
                            person.position = candidate;
                        }
                        else
                        {
                            bi.velocity.x *= -.42f;
                            bi.velocity.y *= -.42f;
                            bi.ragdollPitchVel *= .6f;
                        }
                    }
                    bi.StepRagdollVertical(dt);
                }
                continue;
            }
            if (!exterior || distance > DetailedMeters || active >= ActiveLimit)
            {
                person.threat.Observe(false, ai::PerceptionSettings::kCivilianMemorySeconds);
                person.speed = 0;
                continue;
            }
            ++active;
            profiling::Count(profiling::Counter::CommunityDetailedTicks);
            if (person.hostile && !w.aircraft.mounted && distance < 32.0)
            {
                // Dedicated hostile combat AI: pursue player cleanly facing forward (never moonwalking on
                // civilian sidewalk rails), halt into firing stance within combat range, and fire real bolts
                // from a forward muzzle offset so they never self-collide.
                const auto shooterLocal = PlanetSecurity::Local(person.position);
                const auto heroLocal = PlanetSecurity::Local(hero);
                const bool hasLos = CivicJustice::ClearLine(shooterLocal, heroLocal);
                const auto from = person.position;
                const auto moveFrame = TG::Frame(from);
                const auto toHero = TG::ToLocal(moveFrame, hero, p.radiusMeters);
                const double toHeroNorm = std::hypot(toHero.x, toHero.y);
                const bool shouldAdvance = (distance > 11.5 || !hasLos) &&
                                           TG::Distance(p.radiusMeters, from, person.path[0]) < 42.0;
                bool movedCombat = false;
                if (shouldAdvance && toHeroNorm > .1)
                {
                    person.speed += std::clamp(2.75f - person.speed, -6.f * dt, 5.f * dt);
                    const double step = person.speed * dt;
                    const double baseAngle = std::atan2(toHero.y, toHero.x);
                    for (double turn : {0., .55, -.55, 1.15, -1.15})
                    {
                        auto candidate = TG::Advance(moveFrame, std::cos(baseAngle + turn) * step,
                                                     std::sin(baseAngle + turn) * step, p.radiusMeters)
                                             .origin;
                        candidate.altitudeMeters = g.Surface()->Stream().Contact(candidate).heightMeters;
                        if (TG::Distance(p.radiusMeters, candidate, person.path[0]) > 42.0)
                        {
                            continue;
                        }
                        const bool crowded =
                            std::any_of(site.residents.begin(), site.residents.end(), [&](const auto &other) {
                                const double gap = TG::Distance(p.radiusMeters, candidate, other.position);
                                return other.id != person.id && other.health > 0 && gap < 1.0 &&
                                       gap <= TG::Distance(p.radiusMeters, from, other.position);
                            });
                        if ((!w.Mounted() && TG::Distance(p.radiusMeters, candidate, hero) < 1.2) ||
                            !g.Surface()->LandingClear(candidate, .35) || crowded ||
                            (g.SurfaceTraffic() && g.SurfaceTraffic()->Blocked(candidate, .45)) ||
                            (g.SurfaceParty() && g.SurfaceParty()->Blocked(candidate, .45)))
                        {
                            continue;
                        }
                        person.position = candidate;
                        const auto nextFrame = TG::Frame(candidate);
                        const auto stepVec = TG::ToLocal(moveFrame, candidate, p.radiusMeters);
                        if (std::hypot(stepVec.x, stepVec.y) > .001)
                        {
                            const float oldYaw = float(std::atan2(TG::Dot(person.heading, nextFrame.forward),
                                                                  TG::Dot(person.heading, nextFrame.right)));
                            const float yaw =
                                MotionMath::Turn(oldYaw, float(std::atan2(stepVec.y, stepVec.x)), 8.f * dt);
                            person.heading = TG::Unit(TransitAdd(
                                {nextFrame.right.x * std::cos(yaw), nextFrame.right.y * std::cos(yaw),
                                 nextFrame.right.z * std::cos(yaw)},
                                nextFrame.forward, std::sin(yaw)));
                        }
                        person.motion.Update({}, {float(TG::Distance(p.radiusMeters, from, candidate) / 2), 0}, dt);
                        movedCombat = true;
                        break;
                    }
                }
                if (!movedCombat)
                {
                    person.speed = 0;
                    if (toHeroNorm > .01)
                    {
                        const float oldYaw = float(std::atan2(TG::Dot(person.heading, moveFrame.forward),
                                                              TG::Dot(person.heading, moveFrame.right)));
                        const float yaw =
                            MotionMath::Turn(oldYaw, float(std::atan2(toHero.y, toHero.x)), 10.f * dt);
                        person.heading = TG::Unit(TransitAdd(
                            {moveFrame.right.x * std::cos(yaw), moveFrame.right.y * std::cos(yaw),
                             moveFrame.right.z * std::cos(yaw)},
                            moveFrame.forward, std::sin(yaw)));
                    }
                    person.motion.Update({}, {}, dt);
                }
                if (hasLos && distance < 26.0 && person.attackCooldown <= 0)
                {
                    person.attackCooldown = 1.25f + float(i % 3) * .25f;
                    const auto curLocal = PlanetSecurity::Local(person.position);
                    const float dx = heroLocal.x - curLocal.x;
                    const float dy = heroLocal.y - curLocal.y;
                    const float dlen = std::hypot(dx, dy);
                    if (dlen > .05f)
                    {
                        const float dirX = dx / dlen, dirY = dy / dlen;
                        // Offset muzzle 0.55 legacy units (1.1m) forward so bolts never self-hit.
                        const Vector2 muzzle{curLocal.x + dirX * .55f, curLocal.y + dirY * .55f};
                        const float elev = PlanetSecurity::Elevation(person.position) +
                                           models::WorldScale::aimHeightPixels / 44.f;
                        CivicJustice::State().bullets.push_back(
                            {muzzle, {dirX, dirY}, 16.f, 18.f, 8, false, false, elev});
                    }
                }
                continue;
            }
            if (!person.hostile && person.perceptionCooldown <= 0)
            {
                person.perceptionCooldown = ai::PerceptionSettings::kScanSeconds +
                                            float(i % 4) * ai::PerceptionSettings::kScanSpreadSeconds;
                const auto frame = TG::Frame(person.position);
                const auto local = TG::ToLocal(frame, hero, p.radiusMeters);
                const float yaw = float(
                    std::atan2(TG::Dot(person.heading, frame.forward), TG::Dot(person.heading, frame.right)));
                profiling::Count(profiling::Counter::NpcPerceptionQueries);
                const bool noticed =
                    !w.aircraft.mounted &&
                    (CivicJustice::State().infamy >= 30 || CivicJustice::State().muzzleFlash > 0) &&
                    ai::Perception::InSight({}, yaw, {float(local.x), float(local.y), float(local.z)},
                                            {18, 1.1f, 2, 2}) &&
                    CivicJustice::ClearLine(PlanetSecurity::Local(person.position),
                                            PlanetSecurity::Local(hero));
                person.threat.Observe(noticed, ai::PerceptionSettings::kCivilianMemorySeconds);
                if (noticed)
                {
                    person.lastThreat = hero;
                    profiling::Count(profiling::Counter::NpcVisualDetections);
                }
            }
            const bool alarm = person.threat.Known() && person.lastThreat;
            person.fearSeconds = (std::max)(person.fearSeconds, person.threat.Remaining());
            double length = TG::Distance(p.radiusMeters, person.path[0], person.path[1]);
            bool waitForSignal = false;
            const bool isCitySite = planet->Region(site.regionId).definition.kind == world::RegionKind::Settlement;
            const auto snap = (g.Surface() && g.Surface()->Ready()) ? g.Surface()->Stream().Snapshot() : nullptr;
            struct SurfaceClass
            {
                bool hasChunk = false;
                bool onCarriageway = false;
                bool onSidewalk = false;
            };
            auto classifySurface = [&](const world::SurfacePoint &pt) -> SurfaceClass {
                SurfaceClass sc;
                if (!snap)
                {
                    return sc;
                }
                for (const auto &chunk : snap->chunks)
                {
                    if (TG::Distance(p.radiusMeters, chunk->frame.origin, pt) > chunk->radiusMeters + 10.)
                    {
                        continue;
                    }
                    sc.hasChunk = true;
                    const auto loc = TG::ToLocal(chunk->frame, pt, p.radiusMeters);
                    for (const auto &rd : chunk->contactRoads)
                    {
                        const double dx = rd.b.x - rd.a.x, dy = rd.b.y - rd.a.y;
                        const double len2 = dx * dx + dy * dy;
                        if (len2 < .01)
                        {
                            continue;
                        }
                        const double t = std::clamp(((loc.x - rd.a.x) * dx + (loc.y - rd.a.y) * dy) / len2, 0., 1.);
                        if (rd.layered)
                        {
                            const double rdZ = rd.a.z + (rd.b.z - rd.a.z) * t;
                            if (std::abs(loc.z - rdZ) > 2.2)
                            {
                                continue;
                            }
                        }
                        const double lat = std::hypot(loc.x - rd.a.x - dx * t, loc.y - rd.a.y - dy * t);
                        const double wHalf = rd.startHalfWidth + (rd.halfWidth - rd.startHalfWidth) * t;
                        if (lat < wHalf - .05)
                        {
                            sc.onCarriageway = true;
                        }
                        else if (rd.sidewalk > .5 && lat >= wHalf + .10 && lat <= wHalf + rd.sidewalk - .10)
                        {
                            sc.onSidewalk = true;
                        }
                    }
                    for (const auto &road : chunk->roads)
                    {
                        if (road.kind != world::StreetKind::PedestrianPlaza || road.points.size() < 2)
                        {
                            continue;
                        }
                        const auto p0 = TG::ToLocal(chunk->frame, road.points.front(), p.radiusMeters);
                        const auto p1 = TG::ToLocal(chunk->frame, road.points.back(), p.radiusMeters);
                        const double dx = p1.x - p0.x, dy = p1.y - p0.y;
                        const double len2 = dx * dx + dy * dy;
                        if (len2 < .01)
                        {
                            continue;
                        }
                        const double t = std::clamp(((loc.x - p0.x) * dx + (loc.y - p0.y) * dy) / len2, 0., 1.);
                        const double lat = std::hypot(loc.x - p0.x - dx * t, loc.y - p0.y - dy * t);
                        if (lat <= road.widthMeters * .5 - .3)
                        {
                            sc.onSidewalk = true;
                        }
                    }
                    const auto &jList =
                        chunk->contactIntersections.empty() ? chunk->intersections : chunk->contactIntersections;
                    for (const auto &inter : jList)
                    {
                        if (inter.control == world::IntersectionControl::GradeSeparated)
                        {
                            continue;
                        }
                        const double d = TG::Distance(p.radiusMeters, pt, inter.center);
                        if (d > inter.radiusMeters + 2.5)
                        {
                            continue;
                        }
                        if (inter.control == world::IntersectionControl::Roundabout)
                        {
                            if (d < inter.radiusMeters - .2)
                            {
                                sc.onCarriageway = true;
                            }
                            else if (d <= inter.radiusMeters + 2.2)
                            {
                                sc.onSidewalk = true;
                            }
                            continue;
                        }
                        const auto iloc = TG::ToLocal(inter.frame, pt, p.radiusMeters);
                        const double c = std::cos(-inter.mainAxisYaw), s = std::sin(-inter.mainAxisYaw);
                        const double lx = std::abs(iloc.x * c - iloc.y * s);
                        const double ly = std::abs(iloc.x * s + iloc.y * c);
                        // Exact per-axis asphalt carriageway cross vs outer 4 corner sidewalk aprons.
                        auto halfCw = [](unsigned lanes) { return lanes >= 6u ? 9.7 : lanes >= 4u ? 6.4 : 3.0; };
                        auto portOf = [](unsigned lanes) { return lanes >= 6u ? 14.0 : lanes >= 4u ? 10.8 : 7.4; };
                        const unsigned lanesX = inter.lanesX > 0u ? inter.lanesX : (std::max)(2u, inter.maxLanes);
                        const unsigned lanesY = inter.lanesY > 0u ? inter.lanesY : (std::max)(2u, inter.maxLanes);
                        const double cwX = halfCw(lanesX), cwY = halfCw(lanesY);
                        const double portX = (std::max)(portOf(lanesY), inter.radiusMeters);
                        const double portY = (std::max)(portOf(lanesX), inter.radiusMeters);
                        if ((lx < portX + .15 && ly < cwX + .05) || (ly < portY + .15 && lx < cwY + .05))
                        {
                            sc.onCarriageway = true;
                        }
                        else if (lx <= portX + 2.6 && ly <= portY + 2.6)
                        {
                            sc.onSidewalk = true;
                        }
                    }
                }
                return sc;
            };
            auto entersCarriageway = [&](const world::SurfacePoint &pt) -> bool {
                return classifySurface(pt).onCarriageway;
            };
            if (alarm)
            {
                const auto startDistance = TG::Distance(p.radiusMeters, *person.lastThreat, person.path[0]);
                const auto endDistance = TG::Distance(p.radiusMeters, *person.lastThreat, person.path[1]);
                person.direction = endDistance > startDistance ? 1 : -1;
            }
            else if ((person.direction > 0 && person.distanceMeters >= length - 1.15) ||
                     (person.direction < 0 && person.distanceMeters <= 1.15))
            {
                const bool atEnd = person.direction > 0;
                // Snapshot each resident's initial sidewalk segment as an immutable reference and
                // lazily seed the transient sidewalk graph if loaded from disk.
                for (auto &res : site.residents)
                {
                    if (!res.hasHomePath)
                    {
                        res.homePath = res.path;
                        res.hasHomePath = true;
                    }
                }
                if (site.sidewalkLegs.empty())
                {
                    for (const auto &res : site.residents)
                    {
                        if (!res.hasHomePath)
                        {
                            continue;
                        }
                        const auto &a0 = res.homePath[0];
                        const auto &b0 = res.homePath[1];
                        const bool dup = std::any_of(site.sidewalkLegs.begin(), site.sidewalkLegs.end(),
                                                     [&](const auto &leg) {
                                                         return (TG::Distance(p.radiusMeters, leg[0], a0) < 2. &&
                                                                 TG::Distance(p.radiusMeters, leg[1], b0) < 2.) ||
                                                                (TG::Distance(p.radiusMeters, leg[0], b0) < 2. &&
                                                                 TG::Distance(p.radiusMeters, leg[1], a0) < 2.);
                                                     });
                        if (!dup)
                        {
                            site.sidewalkLegs.push_back({a0, b0});
                        }
                    }
                }
                bool routed = false;
                if (site.sidewalkLegs.size() >= 2 && !person.hostile && g.Surface() && g.Surface()->Ready())
                {
                    const auto &curEnd = atEnd ? person.path[1] : person.path[0];
                    const auto &curOther = atEnd ? person.path[0] : person.path[1];
                    const auto curFrame = TG::Frame(curEnd);
                    const auto prevDir = TG::ToLocal(curFrame, curOther, p.radiusMeters);
                    const double prevNorm = std::hypot(prevDir.x, prevDir.y);
                    const world::GeneratedRegion *siteRegion = nullptr;
                    if (planet)
                    {
                        for (const auto &reg : planet->regions)
                        {
                            if (reg.definition.id == site.regionId)
                            {
                                siteRegion = &reg;
                                break;
                            }
                        }
                    }
                    struct CandidateLeg
                    {
                        world::SurfacePoint a, b;
                        bool crosswalk = false;
                        double score = 0.;
                    };
                    std::vector<CandidateLeg> candidates;
                    for (size_t j = 0; j < site.sidewalkLegs.size(); ++j)
                    {
                        const auto &leg = site.sidewalkLegs[j];
                        for (int endIdx = 0; endIdx < 2; ++endIdx)
                        {
                            const auto &targetStart = leg[size_t(endIdx)];
                            const auto &targetFar = leg[size_t(1 - endIdx)];
                            const double gap = TG::Distance(p.radiusMeters, curEnd, targetStart);
                            const double legLen = TG::Distance(p.radiusMeters, targetStart, targetFar);
                            if (gap > 32. || legLen < 6.5)
                            {
                                continue;
                            }
                            // Avoid picking the exact same segment in reverse (either direction).
                            if ((gap < 4. && TG::Distance(p.radiusMeters, targetFar, curOther) < 4.) ||
                                (TG::Distance(p.radiusMeters, targetStart, curOther) < 4. &&
                                 TG::Distance(p.radiusMeters, targetFar, curEnd) < 4.))
                            {
                                continue;
                            }
                            if (siteRegion &&
                                (TG::Distance(p.radiusMeters, siteRegion->access.position, targetStart) > 215. ||
                                 TG::Distance(p.radiusMeters, siteRegion->access.position, targetFar) > 215.))
                            {
                                continue;
                            }
                            // Direct corner turn / crosswalk exit: perpendicular sidewalks meet at the corner
                            // apron (gap <= 4.5m without touching road asphalt). Step directly onto target leg!
                            const bool directCorner =
                                gap <= 4.5 && !entersCarriageway(TransitArc(curEnd, targetStart, .5));
                            const auto legStart = directCorner ? targetStart : curEnd;
                            const auto legEnd = directCorner ? targetFar : targetStart;
                            const bool touchesRoad =
                                !directCorner && (entersCarriageway(TransitArc(legStart, legEnd, .5)) ||
                                                  entersCarriageway(TransitArc(legStart, legEnd, .33)) ||
                                                  entersCarriageway(TransitArc(legStart, legEnd, .67)));
                            const bool isCrosswalk = touchesRoad;
                            const double destLen = TG::Distance(p.radiusMeters, legStart, legEnd);
                            if (destLen < 6.0 || destLen > 115.)
                            {
                                continue;
                            }
                            // Only allow direct sidewalk corner turns or true intersection crosswalks in cities
                            // (never 45-degree diagonal lawn shortcuts across block corners).
                            if (isCitySite && !directCorner && !isCrosswalk)
                            {
                                continue;
                            }
                            const auto toDest = TG::ToLocal(curFrame, legEnd, p.radiusMeters);
                            const double destNorm = std::hypot(toDest.x, toDest.y);
                            if (destNorm < 1.)
                            {
                                continue;
                            }
                            // Encourage turning corners and advancing to new blocks (avoid U-turns).
                            double turnPreference = directCorner ? 1.95 : 1.15;
                            if (prevNorm > 1.)
                            {
                                const double dot = (toDest.x * (-prevDir.x) + toDest.y * (-prevDir.y)) /
                                                   (destNorm * prevNorm);
                                // Reward 90-degree corner turns (dot ~ 0) and straight continuations (dot ~ +1).
                                turnPreference += dot > -0.35 ? (0.45 - std::abs(dot) * 0.12) : -0.65;
                            }
                            const auto hash = std::hash<std::string>{}(person.id) ^
                                              (std::uint64_t(j + 1) * 2654435761ull) ^
                                              (std::uint64_t(w.lastUpdateMilliseconds / 3000) * 11400714819323198485ull);
                            const double jitter = double(hash % 100) / 250.;
                            candidates.push_back({legStart, legEnd, isCrosswalk, turnPreference + jitter});
                        }
                    }
                    if (!candidates.empty())
                    {
                        std::sort(candidates.begin(), candidates.end(),
                                  [](const CandidateLeg &x, const CandidateLeg &y) { return x.score > y.score; });
                        for (size_t cIdx = 0; cIdx < (std::min)(candidates.size(), size_t(10)); ++cIdx)
                        {
                            const auto &cand = candidates[cIdx];
                            const auto q1 = TransitArc(cand.a, cand.b, .25);
                            const auto mid = TransitArc(cand.a, cand.b, .5);
                            const auto q3 = TransitArc(cand.a, cand.b, .75);
                            if (!g.Surface()->LandingClear(q1, .36) || !g.Surface()->LandingClear(mid, .36) ||
                                !g.Surface()->LandingClear(q3, .36))
                            {
                                continue;
                            }
                            if (!cand.crosswalk)
                            {
                                const auto s1 = classifySurface(q1);
                                const auto sm = classifySurface(mid);
                                const auto s3 = classifySurface(q3);
                                if (s1.onCarriageway || sm.onCarriageway || s3.onCarriageway)
                                {
                                    continue;
                                }
                                if (isCitySite && sm.hasChunk && (!s1.onSidewalk || !sm.onSidewalk || !s3.onSidewalk))
                                {
                                    continue;
                                }
                            }
                            else
                            {
                                // Crosswalk legs are strictly restricted to orthogonal zebra crosswalk bands
                                // at actual non-roundabout intersections (ex - 2.42m from inter.center).
                                bool validCrosswalk = false;
                                if (snap)
                                {
                                    const auto walkFrame = TG::Frame(cand.a);
                                    const auto walkVec = TG::ToLocal(walkFrame, cand.b, p.radiusMeters);
                                    const double walkYaw = std::atan2(walkVec.y, walkVec.x);
                                    for (const auto &chunk : snap->chunks)
                                    {
                                        if (TG::Distance(p.radiusMeters, chunk->frame.origin, mid) >
                                            chunk->radiusMeters + 24.)
                                        {
                                            continue;
                                        }
                                        const auto &jList =
                                            chunk->contactIntersections.empty() ? chunk->intersections
                                                                                : chunk->contactIntersections;
                                        for (const auto &inter : jList)
                                        {
                                            if (inter.control == world::IntersectionControl::GradeSeparated ||
                                                inter.control == world::IntersectionControl::Roundabout)
                                            {
                                                continue;
                                            }
                                            const double dMid = TG::Distance(p.radiusMeters, mid, inter.center);
                                            const double crosswalkBand = (std::max)(3.5, inter.radiusMeters - 2.42);
                                            if (dMid > inter.radiusMeters + 3.2 || dMid < crosswalkBand - 2.8)
                                            {
                                                continue;
                                            }
                                            const auto axisVec = TG::TransformDirection(
                                                {std::cos(inter.mainAxisYaw), std::sin(inter.mainAxisYaw), 0},
                                                inter.frame, walkFrame);
                                            const double localMainYaw = std::atan2(axisVec.y, axisVec.x);
                                            const double orthoErr =
                                                std::abs(std::remainder(walkYaw - localMainYaw, kPi * .5));
                                            if (orthoErr > 0.28)
                                            {
                                                continue;
                                            }
                                            validCrosswalk = true;
                                            if (inter.control == world::IntersectionControl::Signalized)
                                            {
                                                const auto sig = IntersectionSignalController::Evaluate(
                                                    inter, double(w.animationTimeSeconds), true, true, true, -1);
                                                const double diff =
                                                    std::remainder(walkYaw - localMainYaw, kPi);
                                                const bool parallelMain = std::fabs(diff) < kPi * .25;
                                                const bool canCross =
                                                    parallelMain ? sig.mainWalkGreen : sig.sideWalkGreen;
                                                if (!canCross)
                                                {
                                                    waitForSignal = true;
                                                }
                                            }
                                            break;
                                        }
                                        if (validCrosswalk)
                                        {
                                            break;
                                        }
                                    }
                                }
                                if (!validCrosswalk)
                                {
                                    continue;
                                }
                            }
                            if (waitForSignal)
                            {
                                routed = true;
                                break;
                            }
                            person.path[0] = cand.a;
                            person.path[1] = cand.b;
                            length = TG::Distance(p.radiusMeters, person.path[0], person.path[1]);
                            // Snap distanceMeters to projection of current position along the new leg so
                            // position matches distanceMeters for Save/Load and direction=1 never re-triggers.
                            person.distanceMeters = 0.;
                            person.direction = 1;
                            if (TG::Distance(p.radiusMeters, person.position, cand.a) > 1.2)
                            {
                                person.position = cand.a;
                                person.position.altitudeMeters =
                                    g.Surface()->Stream().Contact(person.position).heightMeters;
                            }
                            routed = true;
                            break;
                        }
                    }
                }
                if (!routed)
                {
                    person.direction = atEnd ? -1 : 1;
                }
            }
            // Autonomous individual daily-life behavior (strolling, brisk commuting, jogging,
            // shopfront/work inspections, resting/looking around, and spontaneous peer-to-peer sidewalk chats).
            person.moodTimer = (std::max)(0.f, person.moodTimer - dt);
            person.speechTimer = (std::max)(0.f, person.speechTimer - dt);
            person.socialCooldown = (std::max)(0.f, person.socialCooldown - dt);
            const unsigned persona = unsigned((person.appearance >> 4) % 100u);
            const float personalWalkSpeed = persona < 18u   ? 2.25f + float(persona % 5u) * .08f
                                            : persona < 55u ? 1.48f + float(persona % 6u) * .06f
                                                            : 0.96f + float(persona % 5u) * .06f;
            const bool onCrosswalkNow = entersCarriageway(TransitArc(person.path[0], person.path[1], .5));
            auto facePoint = [&](const world::SurfacePoint &targetPt, float turnRate) {
                const auto f = TG::Frame(person.position);
                const auto delta = TG::ToLocal(f, targetPt, p.radiusMeters);
                const double len = std::hypot(delta.x, delta.y);
                if (len > 1e-4)
                {
                    const auto targetHeading = TG::Unit(
                        {f.right.x * (delta.x / len) + f.forward.x * (delta.y / len),
                         f.right.y * (delta.x / len) + f.forward.y * (delta.y / len),
                         f.right.z * (delta.x / len) + f.forward.z * (delta.y / len)});
                    const float blend = 1.f - std::exp(-turnRate * dt);
                    person.heading = TG::Unit(
                        {person.heading.x + (targetHeading.x - person.heading.x) * blend,
                         person.heading.y + (targetHeading.y - person.heading.y) * blend,
                         person.heading.z + (targetHeading.z - person.heading.z) * blend});
                }
            };
            if (alarm || person.fearSeconds > 0.f || onCrosswalkNow)
            {
                person.chatPartner = -1;
                person.mood = CommunityResident::Mood::Commute;
                person.moodTimer = 0.f;
            }
            else
            {
                // Validate ongoing peer conversation
                if (person.mood == CommunityResident::Mood::PeerChat)
                {
                    const bool partnerValid =
                        person.chatPartner >= 0 && size_t(person.chatPartner) < site.residents.size() &&
                        site.residents[size_t(person.chatPartner)].health > 0 &&
                        site.residents[size_t(person.chatPartner)].fearSeconds <= 0.f &&
                        TG::Distance(p.radiusMeters, person.position,
                                     site.residents[size_t(person.chatPartner)].position) < 4.0;
                    if (!partnerValid || person.moodTimer <= 0.f)
                    {
                        person.chatPartner = -1;
                        person.mood = persona < 18u ? CommunityResident::Mood::Jog : CommunityResident::Mood::Stroll;
                        person.moodTimer = 7.f + float((person.appearance >> 12) % 9u);
                        person.socialCooldown = 14.f + float(persona % 10u);
                    }
                    else
                    {
                        facePoint(site.residents[size_t(person.chatPartner)].position, 7.f);
                    }
                }
                else if (person.moodTimer <= 0.f)
                {
                    const std::uint64_t tickRoll =
                        (person.appearance ^ std::uint64_t(std::floor(w.animationTimeSeconds * .25))) % 100u;
                    if (person.mood == CommunityResident::Mood::Inspect ||
                        person.mood == CommunityResident::Mood::Rest ||
                        person.mood == CommunityResident::Mood::Observe)
                    {
                        person.mood = persona < 18u   ? CommunityResident::Mood::Jog
                                      : persona < 55u ? CommunityResident::Mood::Commute
                                                      : CommunityResident::Mood::Stroll;
                        person.moodTimer = 8.f + float(tickRoll % 12u);
                    }
                    else if (!waitForSignal && tickRoll < 22u)
                    {
                        person.mood = (tickRoll % 2u == 0u) ? CommunityResident::Mood::Inspect
                                                            : CommunityResident::Mood::Rest;
                        person.moodTimer = 3.2f + float(tickRoll % 5u);
                        if (distance < 22.0 && person.speechTimer <= 0.f)
                        {
                            static constexpr const char *kSoloLines[] = {
                                "잠깐 숨 좀 돌리고 가자.",
                                "오늘 상점 쪽에 새 부품 들어왔다던데.",
                                "단말 신호가 아까보다 깨끗해졌네.",
                                "외곽 도로가 예전보다 활기차졌어.",
                                "조금만 쉬었다가 교대하러 가야지.",
                                "지평선 너머 날씨가 꽤 맑네."};
                            person.ambientLine = kSoloLines[(person.appearance + tickRoll) % std::size(kSoloLines)];
                            person.speechTimer = 3.6f;
                        }
                    }
                    else
                    {
                        person.mood = persona < 18u   ? CommunityResident::Mood::Jog
                                      : persona < 55u ? CommunityResident::Mood::Commute
                                                      : CommunityResident::Mood::Stroll;
                        person.moodTimer = 9.f + float(tickRoll % 11u);
                    }
                }
                // Try starting a spontaneous peer-to-peer sidewalk conversation with a nearby citizen
                if (person.mood != CommunityResident::Mood::PeerChat && person.socialCooldown <= 0.f &&
                    !waitForSignal && distance < 55.0)
                {
                    for (size_t otherIdx = i + 1; otherIdx < site.residents.size(); ++otherIdx)
                    {
                        auto &other = site.residents[otherIdx];
                        if (other.health <= 0 || other.hostile || other.fearSeconds > 0.f ||
                            other.socialCooldown > 0.f || other.mood == CommunityResident::Mood::PeerChat)
                        {
                            continue;
                        }
                        const double pairDist = TG::Distance(p.radiusMeters, person.position, other.position);
                        if (pairDist >= 1.25 && pairDist <= 2.65)
                        {
                            const float chatDur = 4.5f + float((person.appearance + other.appearance) % 4u);
                            person.mood = CommunityResident::Mood::PeerChat;
                            other.mood = CommunityResident::Mood::PeerChat;
                            person.chatPartner = int(otherIdx);
                            other.chatPartner = int(i);
                            person.moodTimer = other.moodTimer = chatDur;
                            person.socialCooldown = other.socialCooldown = chatDur + 16.f;
                            static constexpr const char *kChatPairs[][2] = {
                                {"오늘 교차로 통행이 꽤 원활하네.", "그러게, 아까보다 훨씬 덜 막히더라."},
                                {"외곽 도로 쪽에 유랑 상인이 왔다던데?", "맞아, 나도 필요한 부품 좀 보러 가려고."},
                                {"방금 지나간 비행체 소리 들었어?", "요즘 항로 운행이 부쩍 잦아졌어."},
                                {"근무 끝나고 광장 쪽 들를 거야?", "응, 잠시 쉬었다가 저녁 챙기려고."},
                                {"요즘 여기 날씨랑 바람이 참 괜찮네.", "맞아, 산책하기 딱 좋은 날이야."}};
                            const size_t pairIdx = (person.appearance ^ other.appearance) % std::size(kChatPairs);
                            person.ambientLine = kChatPairs[pairIdx][0];
                            other.ambientLine = kChatPairs[pairIdx][1];
                            person.speechTimer = chatDur;
                            other.speechTimer = chatDur;
                            break;
                        }
                    }
                }
            }
            const bool restingNow = person.mood == CommunityResident::Mood::Inspect ||
                                    person.mood == CommunityResident::Mood::Rest ||
                                    person.mood == CommunityResident::Mood::PeerChat ||
                                    person.mood == CommunityResident::Mood::Observe;
            const bool talking = (Dialogue::Active() && distance < 5.5) ||
                                 (distance < 1.5 && !alarm) || waitForSignal || restingNow;
            const float desired = talking ? 0.f : person.fearSeconds > 0.f ? 2.5f : personalWalkSpeed;
            person.speed += std::clamp(desired - person.speed, -5.f * dt, 3.f * dt);
            if (talking && !alarm && !waitForSignal && !restingNow && distance > .05)
            {
                facePoint(hero, 7.f);
            }
            else if (person.mood == CommunityResident::Mood::Rest || person.mood == CommunityResident::Mood::Inspect)
            {
                // Subtle natural glancing left/right while pausing on the sidewalk
                const float sweep = std::sin(w.animationTimeSeconds * 1.15f + float(person.appearance % 7u)) * .22f * dt;
                const auto f = TG::Frame(person.position);
                const double hx = TG::Dot(person.heading, f.right);
                const double hy = TG::Dot(person.heading, f.forward);
                const double a = std::atan2(hy, hx) + double(sweep);
                person.heading = TG::Unit({f.right.x * std::cos(a) + f.forward.x * std::sin(a),
                                           f.right.y * std::cos(a) + f.forward.y * std::sin(a),
                                           f.right.z * std::cos(a) + f.forward.z * std::sin(a)});
            }
            const double step = person.speed * dt;
            if (step <= .00001)
            {
                person.stuckSeconds = 0.f;
                person.motion.Update({}, {}, dt);
                continue;
            }
            const auto from = person.position;
            const auto movementFrame = TG::Frame(from);
            const double ahead = std::clamp(person.distanceMeters + person.direction * 1.5, 0.5,
                                            (std::max)(0.5, length - 0.5));
            const auto rawGoal = TransitArc(person.path[0], person.path[1], ahead / (std::max)(.01, length));
            const auto center =
                TransitArc(person.path[0], person.path[1], person.distanceMeters / (std::max)(.01, length));
            const auto routeFrame = TG::Frame(center);
            const auto routeEnd = TG::ToLocal(routeFrame, person.path[1], p.radiusMeters);
            const double routeLength = std::hypot(routeEnd.x, routeEnd.y);
            // Keep gentle right-hand sidewalk lane bias (+0.22m) inside the 2.4m sidewalk so opposing
            // pedestrians pass shoulder-to-shoulder cleanly without ever stepping onto grass or asphalt.
            auto goal = rawGoal;
            if (routeLength > .01)
            {
                const double rx = (routeEnd.x / routeLength) * person.direction;
                const double ry = (routeEnd.y / routeLength) * person.direction;
                const double rightX = ry * 0.22, rightY = -rx * 0.22;
                const auto gLocal = TG::ToLocal(routeFrame, rawGoal, p.radiusMeters);
                goal = TG::FromLocal(routeFrame, {gLocal.x + rightX, gLocal.y + rightY, 0.}, p.radiusMeters);
            }
            const auto toward = TG::ToLocal(movementFrame, goal, p.radiusMeters);
            const double angle = std::atan2(toward.y, toward.x);
            auto next = from;
            bool moved = false;
            const double crowdGap = person.stuckSeconds > 0.9f ? .42 : .80;
            const bool onCrosswalkLeg = entersCarriageway(TransitArc(person.path[0], person.path[1], .5));
            for (double turn : {0., .55, -.55, 1.05, -1.05, TG::Pi / 2, -TG::Pi / 2})
            {
                auto candidate = TG::Advance(movementFrame, std::cos(angle + turn) * step,
                                             std::sin(angle + turn) * step, p.radiusMeters)
                                     .origin;
                candidate.altitudeMeters = g.Surface()->Stream().Contact(candidate).heightMeters;
                const auto offset = TG::ToLocal(routeFrame, candidate, p.radiusMeters);
                if (routeLength < .001 ||
                    std::abs(offset.x * routeEnd.y - offset.y * routeEnd.x) / routeLength > 0.68)
                {
                    continue;
                }
                if (!onCrosswalkLeg)
                {
                    const auto sc = classifySurface(candidate);
                    if (sc.onCarriageway || (isCitySite && sc.hasChunk && !sc.onSidewalk))
                    {
                        continue;
                    }
                }
                const bool crowded =
                    std::any_of(site.residents.begin(), site.residents.end(), [&](const auto &other) {
                        const double gap = TG::Distance(p.radiusMeters, candidate, other.position);
                        return other.id != person.id && other.health > 0 && gap < crowdGap &&
                               gap <= TG::Distance(p.radiusMeters, from, other.position);
                    });
                if ((!w.Mounted() && TG::Distance(p.radiusMeters, candidate, hero) < .8 &&
                     TG::Distance(p.radiusMeters, candidate, hero) <=
                         TG::Distance(p.radiusMeters, from, hero)) ||
                    !g.Surface()->LandingClear(candidate, .35) || crowded ||
                    (g.SurfaceTraffic() && g.SurfaceTraffic()->Blocked(candidate, .45)) ||
                    (g.SurfaceParty() && g.SurfaceParty()->Blocked(candidate, .45)) ||
                    PlanetSecurity::OfficerBlocked(candidate, .45))
                {
                    continue;
                }
                next = candidate;
                moved = true;
                break;
            }
            if (!moved)
            {
                person.speed = 0;
                person.stuckSeconds += dt;
                person.motion.Update({}, {}, dt);
                if (person.stuckSeconds > 2.2f)
                {
                    person.direction = -person.direction;
                    person.stuckSeconds = 0.f;
                }
                continue;
            }
            person.stuckSeconds = (std::max)(0.f, person.stuckSeconds - dt * 2.f);
            const auto frame = TG::Frame(next);
            const auto movement = TG::ToLocal(movementFrame, next, p.radiusMeters);
            if (std::hypot(movement.x, movement.y) > .001)
            {
                const float old = float(
                    std::atan2(TG::Dot(person.heading, frame.forward), TG::Dot(person.heading, frame.right)));
                const float yaw = MotionMath::Turn(old, float(std::atan2(movement.y, movement.x)), 11.f * dt);
                person.heading =
                    TG::Unit(TransitAdd({frame.right.x * std::cos(yaw), frame.right.y * std::cos(yaw),
                                         frame.right.z * std::cos(yaw)},
                                        frame.forward, std::sin(yaw)));
            }
            const auto delta = TG::ToLocal(routeFrame, next, p.radiusMeters);
            const auto previous = TG::ToLocal(routeFrame, from, p.radiusMeters);
            const double progress =
                routeLength > .001
                    ? ((delta.x - previous.x) * routeEnd.x + (delta.y - previous.y) * routeEnd.y) /
                          routeLength
                    : 0;
            person.position = next;
            person.distanceMeters = std::clamp(person.distanceMeters + progress, 0., length);
            person.motion.Update({}, {float(TG::Distance(p.radiusMeters, from, next) / 2), 0}, dt);
        }
    }
    // Simulate transient drivers ejected from commandeered vehicles (flee, melee brawl, or armed retaliation).
    for (auto &drv : transientDrivers)
    {
        drv.lifetimeSeconds += dt;
        drv.hitFlash = (std::max)(0.f, drv.hitFlash - dt);
        drv.attackCooldown = (std::max)(0.f, drv.attackCooldown - dt);
        drv.meleeSeconds = (std::max)(0.f, drv.meleeSeconds - dt);
        drv.muzzleFlash = (std::max)(0.f, drv.muzzleFlash - dt);
        if (drv.health <= 0)
        {
            drv.speed = 0;
            drv.corpseSeconds = (std::min)(60.f, drv.corpseSeconds + dt);
            drv.motion.Update({}, {}, dt);
            if (drv.impact.ragdoll && drv.impact.seconds > 0.f)
            {
                auto &bi = drv.impact;
                bi.ragdollAge += dt;
                bi.seconds = (std::max)(0.f, bi.seconds - dt);
                const float hSpeed = std::hypot(bi.velocity.x, bi.velocity.y);
                if (hSpeed > .02f)
                {
                    const auto &oFrame = g.Surface()->Origin();
                    const auto pFrame = TG::Frame(drv.position);
                    const auto worldVel = TransitAdd(
                        {oFrame.right.x * bi.velocity.x * 2., oFrame.right.y * bi.velocity.x * 2.,
                         oFrame.right.z * bi.velocity.x * 2.},
                        oFrame.forward, bi.velocity.y * 2.);
                    auto candidate = TG::Advance(pFrame, TG::Dot(worldVel, pFrame.right) * dt,
                                                 TG::Dot(worldVel, pFrame.forward) * dt, p.radiusMeters)
                                         .origin;
                    candidate.altitudeMeters = g.Surface()->Stream().Contact(candidate).heightMeters;
                    if (g.Surface()->LandingClear(candidate, .28))
                    {
                        drv.position = candidate;
                    }
                    else
                    {
                        bi.velocity.x *= -.42f;
                        bi.velocity.y *= -.42f;
                    }
                }
                bi.StepRagdollVertical(dt);
            }
            continue;
        }
        const double dHero = TG::Distance(p.radiusMeters, drv.position, hero);
        if (!exterior || dHero > 95. || drv.lifetimeSeconds > 90.f)
        {
            drv.speed = 0;
            drv.motion.Update({}, {}, dt);
            continue;
        }
        const auto from = drv.position;
        const auto moveFrame = TG::Frame(from);
        const auto toHero = TG::ToLocal(moveFrame, hero, p.radiusMeters);
        const double toHeroNorm = std::hypot(toHero.x, toHero.y);
        if (drv.reaction == EjectedDriver::Reaction::MeleeRetaliate && dHero > 38.)
        {
            drv.reaction = EjectedDriver::Reaction::Flee;
        }
        else if (drv.reaction == EjectedDriver::Reaction::ArmedRetaliate && dHero > 48.)
        {
            drv.reaction = EjectedDriver::Reaction::Flee;
        }
        bool wantMove = false;
        double desiredYaw = 0.;
        float moveSpeed = 0.f;
        if (drv.reaction == EjectedDriver::Reaction::Flee)
        {
            wantMove = true;
            desiredYaw = toHeroNorm > .05 ? std::atan2(-toHero.y, -toHero.x) : 0.;
            moveSpeed = 3.1f;
        }
        else if (drv.reaction == EjectedDriver::Reaction::MeleeRetaliate)
        {
            const double stopDist = w.car.mounted ? 3.2 : 1.75;
            if (!w.aircraft.mounted && dHero > stopDist)
            {
                wantMove = true;
                desiredYaw = std::atan2(toHero.y, toHero.x);
                moveSpeed = 3.0f;
            }
        }
        else if (drv.reaction == EjectedDriver::Reaction::ArmedRetaliate)
        {
            if (!w.aircraft.mounted)
            {
                if (dHero > 18.)
                {
                    wantMove = true;
                    desiredYaw = std::atan2(toHero.y, toHero.x);
                    moveSpeed = 2.6f;
                }
                else if (dHero < 7.)
                {
                    wantMove = true;
                    desiredYaw = std::atan2(-toHero.y, -toHero.x);
                    moveSpeed = 2.2f;
                }
            }
        }
        bool moved = false;
        if (wantMove && moveSpeed > 0.f)
        {
            const double stepDist = double(moveSpeed) * dt;
            for (double angleOff : {0., .55, -.55, 1.05, -1.05, kPi * .5, -kPi * .5})
            {
                const double yaw = desiredYaw + angleOff;
                auto cand = TG::FromLocal(moveFrame, {std::cos(yaw) * stepDist, std::sin(yaw) * stepDist, 0},
                                          p.radiusMeters);
                const auto contact = g.Surface()->Stream().Contact(cand);
                if (!contact.land || contact.slope > .42)
                {
                    continue;
                }
                cand.altitudeMeters = contact.heightMeters;
                if (g.Surface()->ContentBlocked(cand, .34))
                {
                    continue;
                }
                if (!w.Mounted() && TG::Distance(p.radiusMeters, cand, hero) < 1.05)
                {
                    continue;
                }
                if (w.car.mounted && w.car.Contains(*g.Surface(), cand, .35))
                {
                    continue;
                }
                drv.position = cand;
                drv.speed = moveSpeed;
                const auto nextFrame = TG::Frame(cand);
                const auto stepVec = TG::ToLocal(moveFrame, cand, p.radiusMeters);
                if (std::hypot(stepVec.x, stepVec.y) > .001)
                {
                    const float oldYaw = float(std::atan2(TG::Dot(drv.heading, nextFrame.forward),
                                                          TG::Dot(drv.heading, nextFrame.right)));
                    const float newYaw = MotionMath::Turn(oldYaw, float(std::atan2(stepVec.y, stepVec.x)), 10.f * dt);
                    drv.heading = TG::Unit(TransitAdd(
                        {nextFrame.right.x * std::cos(newYaw), nextFrame.right.y * std::cos(newYaw),
                         nextFrame.right.z * std::cos(newYaw)},
                        nextFrame.forward, std::sin(newYaw)));
                }
                drv.motion.Update({}, {float(TG::Distance(p.radiusMeters, from, cand) / 2), 0}, dt);
                moved = true;
                break;
            }
        }
        if (!moved)
        {
            drv.speed = 0;
            if (drv.reaction != EjectedDriver::Reaction::Flee && toHeroNorm > .05)
            {
                const float oldYaw = float(std::atan2(TG::Dot(drv.heading, moveFrame.forward),
                                                      TG::Dot(drv.heading, moveFrame.right)));
                const float newYaw = MotionMath::Turn(oldYaw, float(std::atan2(toHero.y, toHero.x)), 10.f * dt);
                drv.heading = TG::Unit(TransitAdd(
                    {moveFrame.right.x * std::cos(newYaw), moveFrame.right.y * std::cos(newYaw),
                     moveFrame.right.z * std::cos(newYaw)},
                    moveFrame.forward, std::sin(newYaw)));
            }
            drv.motion.Update({}, {}, dt);
        }
        if (drv.reaction == EjectedDriver::Reaction::MeleeRetaliate && !w.aircraft.mounted &&
            drv.attackCooldown <= 0.f)
        {
            const double reach = w.car.mounted ? 3.7 : 2.2;
            if (dHero <= reach)
            {
                drv.meleeSeconds = .65f;
                drv.attackCooldown = 1.15f;
                if (w.car.mounted && w.car.health > 0)
                {
                    if (std::abs(w.car.speed) < 3.5f)
                    {
                        auto &car = g.GetState().car;
                        car.health = (std::max)(1, car.health - 6);
                    }
                }
                else if (!w.car.mounted && !w.playerMotion.mobility.Invulnerable())
                {
                    const Vector2 impulse = toHeroNorm > .05
                                                ? Vector2{float(toHero.x / toHeroNorm) * 1.4f,
                                                          float(toHero.y / toHeroNorm) * 1.4f}
                                                : Vector2{};
                    CivicCombat::DamagePlayer(10, impulse);
                }
            }
        }
        else if (drv.reaction == EjectedDriver::Reaction::ArmedRetaliate && !w.aircraft.mounted &&
                 dHero <= 28. && drv.attackCooldown <= 0.f)
        {
            const auto shooterLocal = PlanetSecurity::Local(drv.position);
            const auto heroLocal = PlanetSecurity::Local(hero);
            if (CivicJustice::ClearLine(shooterLocal, heroLocal))
            {
                const float dx = heroLocal.x - shooterLocal.x;
                const float dy = heroLocal.y - shooterLocal.y;
                const float dlen = std::hypot(dx, dy);
                if (dlen > .05f)
                {
                    drv.attackCooldown = 1.1f;
                    drv.muzzleFlash = .055f;
                    const float dirX = dx / dlen, dirY = dy / dlen;
                    const Vector2 muzzle{shooterLocal.x + dirX * .55f, shooterLocal.y + dirY * .55f};
                    const float elev = PlanetSecurity::Elevation(drv.position) +
                                       models::WorldScale::aimHeightPixels / 44.f;
                    CivicJustice::State().bullets.push_back(
                        {muzzle, {dirX, dirY}, 16.f, 18.f, 9, false, false, elev});
                }
            }
        }
    }
    transientDrivers.erase(std::remove_if(transientDrivers.begin(), transientDrivers.end(),
                                          [&](const EjectedDriver &drv) {
                                              if (drv.health <= 0 && drv.corpseSeconds >= 25.f)
                                              {
                                                  return true;
                                              }
                                              if (drv.lifetimeSeconds > 90.f)
                                              {
                                                  return true;
                                              }
                                              return TG::Distance(p.radiusMeters, drv.position, hero) > 105.;
                                          }),
                           transientDrivers.end());
}
void PlanetCommunity::SpawnEjectedDriver(const world::SurfacePoint &position, const world::Vector3d &heading,
                                         std::uint64_t seed, EjectedDriver::Reaction reaction)
{
    if (!planet)
    {
        return;
    }
    if (transientDrivers.size() >= 12)
    {
        auto deadIt = std::find_if(transientDrivers.begin(), transientDrivers.end(),
                                   [](const EjectedDriver &d) { return d.health <= 0; });
        if (deadIt != transientDrivers.end())
        {
            transientDrivers.erase(deadIt);
        }
        else
        {
            transientDrivers.erase(transientDrivers.begin());
        }
    }
    EjectedDriver drv;
    drv.id = nextDriverId++;
    drv.appearance = seed ^ 0x9e3779b97f4a7c15ULL;
    drv.reaction = reaction;
    drv.armedOutfit = reaction == EjectedDriver::Reaction::ArmedRetaliate;
    drv.position = position;
    if (const auto *session = Game::Get().Surface(); session && session->Ready())
    {
        drv.position.altitudeMeters = session->Stream().Contact(position).heightMeters;
    }
    else
    {
        drv.position.altitudeMeters = planet->terrain.Height(position);
    }
    drv.heading = TG::Dot(heading, heading) > 1e-8 ? TG::Unit(heading) : TG::Frame(drv.position).forward;
    drv.health = reaction == EjectedDriver::Reaction::ArmedRetaliate   ? 90
                 : reaction == EjectedDriver::Reaction::MeleeRetaliate ? 85
                                                                       : 65;
    drv.attackCooldown = .65f;
    transientDrivers.push_back(std::move(drv));
}
bool PlanetCommunity::DamageDriver(std::uint64_t id, int damage, bool playerOwned, Vector2 impulse)
{
    auto it = std::find_if(transientDrivers.begin(), transientDrivers.end(),
                           [&](const EjectedDriver &d) { return d.id == id; });
    if (it == transientDrivers.end() || it->health <= 0 || damage <= 0)
    {
        return false;
    }
    it->health = (std::max)(0, it->health - damage);
    it->hitFlash = .15f;
    it->speed = 0;
    if (it->health == 0)
    {
        float yaw = 0.f;
        if (const auto *surf = Game::Get().Surface(); surf && surf->Ready())
        {
            yaw = float(std::atan2(TG::Dot(it->heading, surf->Origin().forward),
                                   TG::Dot(it->heading, surf->Origin().right)));
        }
        it->impact.StartRagdoll(impulse, yaw, float(it->id & 63u));
    }
    if (playerOwned && it->reaction == EjectedDriver::Reaction::Flee)
    {
        PlanetSecurity::Report(it->health > 0 ? Offense::Assault : Offense::Homicide, it->position);
    }
    return true;
}
CommunityResident *PlanetCommunity::Find(const std::string &id)
{
    for (auto &site : state.sites)
    {
        for (auto &person : site.residents)
        {
            if (person.id == id)
            {
                return &person;
            }
        }
    }
    return nullptr;
}
bool PlanetCommunity::Blocked(const world::SurfacePoint &point, double clearance, bool includePeople) const
{
    if (!planet)
    {
        return false;
    }
    const double radius = planet->terrain.Planet().radiusMeters;
    for (const auto &site : state.sites)
    {
        for (const auto &terminal : {site.contact, site.target})
        {
            if (std::abs(terminal.altitudeMeters - point.altitudeMeters) < 2 &&
                TG::Distance(radius, point, terminal) < .45 + clearance)
            {
                return true;
            }
        }
        for (const auto &person : site.residents)
        {
            if (includePeople && person.health > 0 &&
                std::abs(person.position.altitudeMeters - point.altitudeMeters) < 1.8 &&
                TG::Distance(radius, point, person.position) < .4 + clearance)
            {
                return true;
            }
        }
    }
    if (includePeople)
    {
        for (const auto &drv : transientDrivers)
        {
            if (drv.health > 0 &&
                std::abs(drv.position.altitudeMeters - point.altitudeMeters) < 1.8 &&
                TG::Distance(radius, point, drv.position) < .4 + clearance)
            {
                return true;
            }
        }
    }
    return false;
}
bool PlanetCommunity::Damage(const std::string &id, int damage, bool playerOwned, Vector2 impulse)
{
    auto *person = Find(id);
    if (!person || person->health <= 0 || damage <= 0)
    {
        return false;
    }
    person->health = (std::max)(0, person->health - damage);
    if (!person->hostile)
    {
        person->fearSeconds = 15;
        person->lastThreat = person->position;
        person->threat.Remember(ai::Stimulus::Report, person->fearSeconds);
    }
    person->hitFlash = .15f;
    person->speed = 0;
    if (person->health == 0)
    {
        float yaw = 0.f;
        if (const auto *surf = Game::Get().Surface(); surf && surf->Ready())
        {
            yaw = float(std::atan2(TG::Dot(person->heading, surf->Origin().forward),
                                   TG::Dot(person->heading, surf->Origin().right)));
        }
        person->impact.StartRagdoll(impulse, yaw, float(person->appearance & 63u));
    }
    if (playerOwned)
    {
        if (person->hostile)
        {
            if (person->health == 0)
            {
                auto &player = game::GameLevels::Mine().GetState().player;
                if (player.salvage < 9999)
                {
                    ++player.salvage;
                }
                // CQ-10 Outlaw combat bounty: defeating all hostile raiders in an Outlaw camp
                // completes the camp's bounty objective directly without needing to click a sensor.
                bool campCleared = false;
                for (auto &site : state.sites)
                {
                    const bool ownsRaider = std::any_of(site.residents.begin(), site.residents.end(),
                                                        [&](const auto &r) { return r.id == id; });
                    if (!ownsRaider)
                    {
                        continue;
                    }
                    const bool anyAlive = std::any_of(site.residents.begin(), site.residents.end(),
                                                      [](const auto &r) { return r.hostile && r.health > 0; });
                    if (!anyAlive && (site.task == CommunityTaskProgress::Offered ||
                                      site.task == CommunityTaskProgress::Accepted))
                    {
                        site.task = CommunityTaskProgress::Measured;
                        ActivityJournal::Refresh();
                        campCleared = true;
                    }
                    break;
                }
                if (campCleared)
                {
                    Game::Get().ShowNotice(
                        "무법자 전원 소탕 완료 (+고철 1) / 현장 접수 단말에서 현상금을 정산하세요!");
                }
                else
                {
                    Game::Get().ShowNotice("무법자 제압 / 고철 +1 획득");
                }
            }
        }
        else
        {
            PlanetSecurity::Report(person->health > 0 ? Offense::Assault : Offense::Homicide, person->position);
        }
    }
    return true;
}
bool PlanetCommunity::Hit(const world::SurfacePoint &point, int damage, bool playerOwned, bool companionOwned,
                          Vector2 impulse)
{
    if (!planet)
    {
        return false;
    }
    for (const auto &site : state.sites)
    {
        for (const auto &person : site.residents)
        {
            if (person.hostile && !playerOwned && !companionOwned)
            {
                continue;
            }
            if (person.health > 0 && point.altitudeMeters >= person.position.altitudeMeters &&
                point.altitudeMeters <= person.position.altitudeMeters + 1.9 &&
                TG::Distance(planet->terrain.Planet().radiusMeters, point, person.position) < .7)
            {
                return Damage(person.id, damage, playerOwned, impulse);
            }
        }
    }
    for (const auto &drv : transientDrivers)
    {
        if (!playerOwned && !companionOwned && drv.reaction != EjectedDriver::Reaction::Flee)
        {
            continue;
        }
        if (drv.health > 0 && point.altitudeMeters >= drv.position.altitudeMeters &&
            point.altitudeMeters <= drv.position.altitudeMeters + 1.9 &&
            TG::Distance(planet->terrain.Planet().radiusMeters, point, drv.position) < .7)
        {
            return DamageDriver(drv.id, damage, playerOwned, impulse);
        }
    }
    return false;
}
std::optional<PlanetCommunity::Contact> PlanetCommunity::Nearest() const
{
    auto &g = Game::Get();
    if (!planet || !g.Surface() || !CivicJustice::IsExterior() || g.GetState().Mounted() ||
        HospitalRecovery::Active())
    {
        return std::nullopt;
    }
    const auto &hero = g.Surface()->Pose().origin;
    std::optional<Contact> result;
    double best = 2.8;
    auto offer = [&](size_t site, size_t resident, int kind, const world::SurfacePoint &point) {
        const double distance = TG::Distance(planet->terrain.Planet().radiusMeters, hero, point);
        if (distance < best && std::abs(hero.altitudeMeters - point.altitudeMeters) < 2)
        {
            best = distance;
            result = Contact{site, resident, kind, distance};
        }
    };
    for (size_t i = 0; i < state.sites.size(); ++i)
    {
        const auto &site = state.sites[i];
        offer(i, 0, 0, site.contact);
        if (site.task == CommunityTaskProgress::Accepted)
        {
            offer(i, 0, 1, site.target);
        }
        for (size_t n = 0; n < site.residents.size(); ++n)
        {
            if (!site.residents[n].hostile && site.residents[n].health > 0 && site.residents[n].fearSeconds <= 0)
            {
                offer(i, n, 2, site.residents[n].position);
            }
        }
    }
    return result;
}
InteractionTarget PlanetCommunity::Nearby(float *legacyDistance) const
{
    auto contact = Nearest();
    if (legacyDistance)
    {
        *legacyDistance = contact ? float(contact->distance / 2) : 1.e6f;
    }
    return contact ? InteractionTarget::Community : InteractionTarget::None;
}
const char *PlanetCommunity::Label() const
{
    const auto contact = Nearest();
    if (!contact)
    {
        return "현장 / 상호작용";
    }
    if (contact->kind == 1 && planet && contact->site < state.sites.size())
    {
        const auto kind = planet->Region(state.sites[contact->site].regionId).definition.kind;
        switch (kind)
        {
        case world::RegionKind::Mine:
            return "노천 시추 지점 / 시추·채굴";
        case world::RegionKind::Outlaw:
            return "약탈자 교란기 / 무력화";
        case world::RegionKind::AncientRuins:
            return "고대 석비 / 공명 해독";
        case world::RegionKind::Outpost:
            return "전초 보급 비컨 / 교정";
        case world::RegionKind::Wilderness:
            return "야생 관측봉 / 표본 회수";
        default:
            return "현장 센서 / 측정 기록";
        }
    }
    return contact->kind == 2 ? "현장 인원 / 대화" : "현장 접수 단말 / 지역 의뢰";
}
const char *PlanetCommunity::TaskName(const CommunitySite &site)
{
    unsigned hash = 0;
    for (unsigned char c : site.regionId)
    {
        hash = hash * 33 + c;
    }
    static const char *names[] = {"중계 잡음 측정", "전력 분기 진단", "환경 센서 점검"};
    return names[hash % 3];
}
const char *PlanetCommunity::ZoneTaskName(const CommunitySite &site, const world::GeneratedPlanet *planet)
{
    unsigned hash = 0;
    for (unsigned char c : site.regionId)
    {
        hash = hash * 33 + c;
    }
    if (!planet)
    {
        return TaskName(site);
    }
    for (const auto &reg : planet->regions)
    {
        if (reg.definition.id != site.regionId)
        {
            continue;
        }
        switch (reg.definition.kind)
        {
        case world::RegionKind::Outpost:
        {
            static const char *names[] = {"전초 기상 계측", "보급 비컨 점검", "외곽 통신 교정"};
            return names[hash % 3];
        }
        case world::RegionKind::Mine:
        {
            static const char *names[] = {"노천 광맥 시추 점검", "채굴 안전 센서 교정", "광석 운송로 측량"};
            return names[hash % 3];
        }
        case world::RegionKind::Outlaw:
        {
            static const char *names[] = {"무법 지대 교란기 추적", "약탈자 보급 신호 탐지", "불법 중계기 위치 기록"};
            return names[hash % 3];
        }
        case world::RegionKind::AncientRuins:
        {
            static const char *names[] = {"고대 석비 공명 측정", "유적 에너지 잔향 채집", "고대 구조물 좌표 기록"};
            return names[hash % 3];
        }
        case world::RegionKind::Wilderness:
        {
            static const char *names[] = {"야생 지질 표본 측량", "기후 관측봉 데이터 회수", "생태계 신호 탐사"};
            return names[hash % 3];
        }
        case world::RegionKind::Settlement:
        default:
            return TaskName(site);
        }
    }
    return TaskName(site);
}
void PlanetCommunity::Interact()
{
    const auto contact = Nearest();
    if (!contact)
    {
        return;
    }
    auto &site = state.sites[contact->site];
    auto &g = Game::Get();
    const auto &region = planet->Region(site.regionId);
    const char *taskTitle = ZoneTaskName(site, planet.get());
    if (contact->kind == 2)
    {
        const char *line = nullptr;
        switch (region.definition.kind)
        {
        case world::RegionKind::Mine:
        {
            static const char *lines[] = {
                "노천 광구는 지반 진동이 잦아 시추 센서를 수시로 교정해야 합니다.",
                "채굴 구역 주변에 잔여 고철이 많습니다. 현장 의뢰를 마치면 보급품도 챙겨 드릴게요.",
                "광석 운송 차량이 다니는 진입로는 비워 두는 편이 안전합니다.",
                "단말에 등록된 측량 좌표만 확인해 주셔도 작업반에 큰 도움이 됩니다."};
            line = lines[contact->resident % 4];
            break;
        }
        case world::RegionKind::Outlaw:
        {
            static const char *lines[] = {
                "조심하세요. 캠프 안쪽 약탈자들은 낯선 사람을 보면 바로 사격합니다.",
                "무법자 교란기를 기록해 두면 치안대 없이도 정당방위로 정리할 수 있어요.",
                "약탈자 무장 인원을 제압하면 고철 부품을 회수할 수 있습니다.",
                "이 구역은 치안망 밖이라 워프 스테이션을 미리 등록해 두는 게 안전합니다."};
            line = lines[contact->resident % 4];
            break;
        }
        case world::RegionKind::AncientRuins:
        {
            static const char *lines[] = {
                "이 유적의 석비는 행성 자기장과 미세하게 공명하고 있어요.",
                "탐사 단말에 올려둔 좌표에서 잔향 데이터를 측정해 주실 수 있나요?",
                "도시 건설 이전 시대 구조물이라 지형 변형에도 형태가 남아 있습니다.",
                "기록을 제출하시면 탐사대 비축 고철을 추가로 나눠 드릴게요."};
            line = lines[contact->resident % 4];
            break;
        }
        case world::RegionKind::Wilderness:
        {
            static const char *lines[] = {
                "야생 관측 지점은 보급이 귀해서 현장 측정 기록이 곧 생명줄입니다.",
                "멀리 떠나기 전에 회복 키트를 챙겨 두세요. 의뢰 보상으로도 드립니다.",
                "이 일대 지형은 기복이 크니 차량이나 비행체 고도를 잘 살피세요.",
                "관측봉 신호를 회수해 단말에 제출해 주시면 바로 정산해 드립니다."};
            line = lines[contact->resident % 4];
            break;
        }
        default:
        {
            static const char *lines[] = {
                "이 구역 일은 현장 단말에 올라옵니다. 급한 일정이 없다면 확인해 보세요.",
                "큰 관문이 멎어도 동네 전력과 통신은 계속 돌봐야죠. 작은 고장부터 잡고 있어요.",
                "다친 사람이 있으면 의료소부터 찾으세요. 외곽에서는 구조대가 오는 데 시간이 걸려요.",
                "도시 밖에 나갈 땐 워프 스테이션부터 등록해 두세요. 돌아오는 길이 훨씬 편해집니다."};
            line = lines[contact->resident % 4];
            break;
        }
        }
        Dialogue::Say("community." + site.regionId + ".resident." + std::to_string(contact->resident),
                      region.DisplayName() + " 현장 인원 / " + line, false);
        return;
    }
    if (contact->kind == 1)
    {
        if (CommunityTaskProgress::Measure(site))
        {
            auto &player = game::GameLevels::Mine().GetState().player;
            if (region.definition.kind == world::RegionKind::Mine)
            {
                if (player.salvage < 9999)
                {
                    ++player.salvage;
                }
                g.ShowNotice(std::string(taskTitle) +
                             " / 노천 광맥 시추 완료 (원광 고철 +1 확보). 현장 단말에서 정산하세요.");
            }
            else if (region.definition.kind == world::RegionKind::AncientRuins)
            {
                player.experience += 40;
                g.ShowNotice(std::string(taskTitle) +
                             " / 고대 석비 공명 해독 (+40 XP). 탐사 단말에 제출하면 고대 고철을 받습니다.");
            }
            else if (region.definition.kind == world::RegionKind::Outpost)
            {
                player.health = (std::min)(player.maxHealth, player.health + 25);
                g.GetState().playerMotion.mobility.RestoreStamina(PlayerMobility::MaxStamina, 0.f);
                g.ShowNotice(std::string(taskTitle) +
                             " / 전초 비컨 교정 완료 (체력 +25 · 스태미너 회복). 단말에 보고하세요.");
            }
            else if (region.definition.kind == world::RegionKind::Wilderness)
            {
                player.experience += 25;
                g.ShowNotice(std::string(taskTitle) +
                             " / 야생 지질 표본 회수 (+25 XP). 현장 단말에서 보급품을 수령하세요.");
            }
            else if (region.definition.kind == world::RegionKind::Outlaw)
            {
                g.ShowNotice(std::string(taskTitle) +
                             " / 무법자 교란기 무력화 완료. 접수 단말에서 현상금을 정산하세요.");
            }
            else
            {
                g.ShowNotice(std::string(taskTitle) + " / 기록 확보. 현장 접수 단말에 제출하세요.");
            }
        }
        return;
    }
    if (site.task == CommunityTaskProgress::Measured)
    {
        auto &player = game::GameLevels::Mine().GetState().player;
        const auto result = CommunityTaskProgress::Submit(site, player.credits);
        if (result == CommunityTaskProgress::SubmitResult::Granted)
        {
            std::string bonusText;
            if (region.definition.kind == world::RegionKind::Mine ||
                region.definition.kind == world::RegionKind::Outlaw)
            {
                const int gain = (std::min)(2, (std::max)(0, 9999 - player.salvage));
                player.salvage += gain;
                if (gain > 0)
                {
                    bonusText = " + 고철 +" + std::to_string(gain);
                }
            }
            else if (region.definition.kind == world::RegionKind::AncientRuins)
            {
                const int gain = (std::min)(3, (std::max)(0, 9999 - player.salvage));
                player.salvage += gain;
                if (gain > 0)
                {
                    bonusText = " + 유적 고철 +" + std::to_string(gain);
                }
            }
            else if (region.definition.kind == world::RegionKind::Outpost ||
                     region.definition.kind == world::RegionKind::Wilderness)
            {
                if (player.recoveryKits < 999)
                {
                    ++player.recoveryKits;
                    bonusText = " + 회복 키트 +1";
                }
                else if (player.salvage < 9999)
                {
                    ++player.salvage;
                    bonusText = " + 고철 +1";
                }
            }
            ActivityJournal::Refresh();
            g.ShowNotice(std::string(taskTitle) + " 완료 / " +
                         std::to_string(CommunityTaskProgress::RewardCredits) + " 크레딧" + bonusText +
                         ". 현장 기록을 보관했습니다.");
        }
        else if (result == CommunityTaskProgress::SubmitResult::WalletFull)
        {
            g.ShowNotice("의뢰 정산 보류 / 크레딧 소지 한도로 보상을 받을 수 없습니다. 측정 기록은 유지되며, "
                         "여유가 생기면 이 단말에서 다시 제출할 수 있습니다.");
        }
        return;
    }
    if (site.task == CommunityTaskProgress::Paid)
    {
        Dialogue::Say("community." + site.regionId + ".complete",
                      "제출한 측정 기록은 현장 담당자가 확인했습니다. 이 의뢰의 보상은 이미 지급되었습니다.");
        return;
    }
    const auto key = state.worldKey, id = site.regionId;
    const bool active = site.task == CommunityTaskProgress::Accepted;
    const char *zoneObjectiveDesc =
        region.definition.kind == world::RegionKind::Outlaw
            ? "캠프 내 적대 약탈자를 전원 소탕하거나 교란기를 무력화하세요. 보상 100 Cr + 고철 +2."
        : region.definition.kind == world::RegionKind::Mine
            ? "표식된 노천 시추 지점을 점검하고 원광 고철을 확보하세요. 보상 100 Cr + 고철 +3."
        : region.definition.kind == world::RegionKind::AncientRuins
            ? "고대 석비 공명 지점을 해독해 탐사 데이터를 회수하세요. 보상 100 Cr + 유적 고철 +3 + 40 XP."
        : region.definition.kind == world::RegionKind::Outpost
            ? "전초 보급 비컨을 교정하고 현장 상태를 보고하세요. 보상 100 Cr + 회복 키트 +1."
        : region.definition.kind == world::RegionKind::Wilderness
            ? "야생 관측 지점의 지질·생태 표본을 회수하세요. 보상 100 Cr + 회복 키트 +1 + 25 XP."
            : "표식이 있는 센서에서 기록을 확보해 돌아오세요. 보상 100 크레딧.";
    const std::string question =
        active ? "현재 의뢰를 계속 진행하거나 중단할 수 있습니다. 메인 임무에는 영향을 주지 않습니다."
               : std::string(taskTitle) + " / " + zoneObjectiveDesc + " 수락은 선택입니다.";
    Dialogue::Start(
        "community." + id + (active ? ".manage" : ".offer"),
        {{"choice", "현장 접수 단말", "지역 의뢰", question,
          active ? std::vector<DialogueChoice>{{"keep", "계속 진행"}, {"cancel", "의뢰 중단"}}
                 : std::vector<DialogueChoice>{{"accept", "의뢰 수락"}, {"later", "나중에"}}}},
        [key, id](const std::string &choice) {
            auto *community = Game::Get().SurfaceCommunity();
            if (!community || community->state.worldKey != key)
            {
                return;
            }
            auto site = std::find_if(community->state.sites.begin(), community->state.sites.end(),
                                     [&](const auto &v) { return v.regionId == id; });
            if (site == community->state.sites.end())
            {
                return;
            }
            if (choice == "accept" && CommunityTaskProgress::Accept(*site))
            {
                Game::Get().ShowNotice("현장 의뢰 수락 / 지도와 탐험 기록에 측정 지점을 표시했습니다.");
            }
            if (choice == "cancel" && CommunityTaskProgress::Cancel(*site))
            {
                ActivityJournal::Refresh();
                Game::Get().ShowNotice("현장 의뢰를 중단했습니다. 접수 단말에서 다시 수락할 수 있습니다.");
            }
        },
        true);
}
std::vector<std::string> PlanetCommunity::Journal() const
{
    std::vector<std::string> lines;
    if (!planet)
    {
        return lines;
    }
    const auto *trackedSite = ActivityJournal::TrackedCommunity();
    for (const auto &site : state.sites)
    {
        if (CommunityTaskProgress::IsActive(site))
        {
            const auto &reg = planet->Region(site.regionId);
            const char *acceptedHint =
                reg.definition.kind == world::RegionKind::Outlaw       ? " — 약탈자 전원 소탕 또는 교란기 무력화"
                : reg.definition.kind == world::RegionKind::Mine       ? " — 노천 시추 지점 채굴·점검"
                : reg.definition.kind == world::RegionKind::AncientRuins ? " — 고대 석비 공명 해독"
                : reg.definition.kind == world::RegionKind::Outpost    ? " — 전초 보급 비컨 교정"
                : reg.definition.kind == world::RegionKind::Wilderness ? " — 야생 관측 표본 회수"
                                                                       : " — 지도에 표시된 센서 측정";
            lines.push_back(reg.DisplayName() + " / " + ZoneTaskName(site, planet.get()) +
                            (site.task == CommunityTaskProgress::Accepted ? acceptedHint
                                                                          : " — 현장 접수 단말에 정산·제출") +
                            (trackedSite == &site ? " · 추적 중" : ""));
        }
    }
    if (lines.empty())
    {
        lines.push_back(
            "진행 중인 지역 의뢰가 없습니다. 도시·전초·광구·유적·야생·무법 지대의 현장 접수 단말에서 선택해 수락하세요.");
    }
    else
    {
        lines.push_back("J의 지역 의뢰 목록에서 목표 추적과 지도 보기를 선택할 수 있습니다. 중단·제출은 현장 "
                        "단말에서 합니다.");
    }
    return lines;
}

// ============================================================================
// WorldScenery — placement, collision and rendering share the imported bounds
// ============================================================================
WorldScenery &Overworld::Scenery()
{
    static WorldScenery scenery;
    return scenery;
}
bool WorldScenery::IsBlocked(Vector2 p, float clearance) const
{
    const float padding = (std::max)(0.f, clearance);
    for (int x = int(std::floor((p.x - padding) / 8)); x <= int(std::floor((p.x + padding) / 8)); ++x)
    {
        for (int y = int(std::floor((p.y - padding) / 8)); y <= int(std::floor((p.y + padding) / 8)); ++y)
        {
            auto cell = solidCells.find({x, y});
            if (cell == solidCells.end())
            {
                continue;
            }
            for (auto index : cell->second)
            {
                const auto &prop = props[index];
                if (p.x > prop.minimum.x - clearance && p.x < prop.maximum.x + clearance &&
                    p.y > prop.minimum.y - clearance && p.y < prop.maximum.y + clearance)
                {
                    return true;
                }
            }
        }
    }
    return false;
}
bool WorldScenery::Place(const GameState &world, const models::Model &model, models::SceneryType type,
                         Vector2 position, float yaw, bool solid)
{
    const auto &mesh = models::ResourceAssets::Get(model.resourceId);
    SceneryProp prop;
    prop.model = &model;
    prop.type = type;
    prop.position = position;
    prop.yaw = yaw;
    prop.solid = solid;
    prop.minimum = {1.e9f, 1.e9f};
    prop.maximum = {-1.e9f, -1.e9f};
    for (float x : {mesh.minimum.x, mesh.maximum.x})
    {
        for (float y : {mesh.minimum.y, mesh.maximum.y})
        {
            Vector2 p = {position.x + x * std::cos(yaw) - y * std::sin(yaw),
                         position.y + x * std::sin(yaw) + y * std::cos(yaw)};
            prop.minimum.x = (std::min)(prop.minimum.x, p.x);
            prop.minimum.y = (std::min)(prop.minimum.y, p.y);
            prop.maximum.x = (std::max)(prop.maximum.x, p.x);
            prop.maximum.y = (std::max)(prop.maximum.y, p.y);
        }
    }
    if (prop.minimum.x < kWorldMinX + 1 || prop.maximum.x > kWorldMaxX - 1 ||
        prop.minimum.y < kWorldMinY + 1 || prop.maximum.y > kWorldMaxY - 1)
    {
        return false;
    }
    Building footprint{prop.minimum.x, prop.minimum.y, prop.maximum.x - prop.minimum.x,
                       prop.maximum.y - prop.minimum.y, 0};
    if (CityLayout::OverlapsQuestSpace(footprint, .7f) ||
        CityPlan::OverlapsAccess(prop.minimum, prop.maximum))
    {
        return false;
    }
    auto overlap = [&](Vector2 minimum, Vector2 maximum, float padding) {
        return prop.minimum.x < maximum.x + padding && prop.maximum.x > minimum.x - padding &&
               prop.minimum.y < maximum.y + padding && prop.maximum.y > minimum.y - padding;
    };
    for (const auto &b : world.buildings)
    {
        if (overlap({b.x, b.y}, {b.x + b.width, b.y + b.depth}, .55f))
        {
            return false;
        }
    }
    for (const auto &other : props)
    {
        if (other.solid && overlap(other.minimum, other.maximum, .6f))
        {
            return false;
        }
    }
    if (solid && TransitLayout::OverlapsPavement(prop.minimum, prop.maximum, .35f))
    {
        return false;
    }
    for (const auto &person : world.residents)
    {
        if (overlap(person.position, person.position, 1.1f))
        {
            return false;
        }
    }
    for (float x = prop.minimum.x - .4f; x <= prop.maximum.x + .4f; x += .4f)
    {
        for (float y = prop.minimum.y - .4f; y <= prop.maximum.y + .4f; y += .4f)
        {
            if (RoadNetwork::Get().Contains({x, y}, .6f))
            {
                return false;
            }
        }
    }
    if (type == models::SceneryType::LandingPad || type == models::SceneryType::Sidewalk)
    {
        prop.elevation = .03f - mesh.maximum.z;
    }
    props.push_back(prop);
    if (prop.solid)
    {
        for (int x = int(std::floor(prop.minimum.x / 8)); x <= int(std::floor(prop.maximum.x / 8)); ++x)
        {
            for (int y = int(std::floor(prop.minimum.y / 8)); y <= int(std::floor(prop.maximum.y / 8)); ++y)
            {
                solidCells[{x, y}].push_back(props.size() - 1);
            }
        }
    }
    return true;
}
std::uint64_t WorldScenery::Revision() const
{
    return revision;
}
void WorldScenery::Generate(const GameState &world)
{
    ++revision;
    profiling::Scope startupTimer(profiling::Timer::ResourceInitialize);
    using S = models::SceneryType;
    props.clear();
    solidCells.clear();
    auto place = [&](S type, Vector2 p, float yaw = 0) {
        return Place(world, models::ModelLibrary::Scenery(type), type, p, yaw,
                     type != S::LandingPad && type != S::Sidewalk);
    };
    constexpr S streets[] = {S::Bench,      S::Planter,    S::Bollard,     S::TransitShelter,
                             S::Wayfinding, S::ChargePost, S::Streetlight, S::CrashBarrier};
    constexpr S industry[] = {S::Transformer, S::CargoContainer, S::HVAC,     S::PipeRack,
                              S::CommRelay,   S::SolarArray,     S::WaterTank};
    for (int city = 0; city < Overworld::kCityCount; ++city)
    {
        auto center = Overworld::Cities()[city].center;
        // Deterministic candidates try open setbacks first, then the outer service apron.
        for (int index = 0; index < 26; ++index)
        {
            S type = index < 18 ? streets[index % std::size(streets)]
                                : industry[(index - 18) % std::size(industry)];
            for (int attempt = 0; attempt < 48; ++attempt)
            {
                float x = -27.f + float((index * 7 + attempt * 11) % 66);
                float y = -10.f + float((index * 11 + attempt * 7) % 34);
                if (attempt >= 24)
                {
                    x = 42.f + float(attempt % 6) * 2;
                    y = -25.f + float((index * 7 + attempt) % 48);
                }
                if (place(type, Add(center, {x, y}), index % 2 ? kPi * .5f : 0))
                {
                    break;
                }
            }
        }
        for (int attempt = 0; attempt < 6; ++attempt)
        {
            Vector2 pad = Add(center, {54.f + float(attempt / 3) * 13, 11.f + float(attempt % 3) * 12});
            if (!place(S::LandingPad, pad))
            {
                continue;
            }
            auto type = static_cast<models::AircraftType>(city % int(models::AircraftType::Count));
            Place(world, models::ModelLibrary::Aircraft(type, city % 2 != 0), S::Count, pad, -.35f, true);
            place(S::AirfieldBeacon, Add(pad, {4.6f, 4.6f}));
            place(S::AirfieldBeacon, Add(pad, {-4.6f, 4.6f}));
            place(S::TransitShelter, Add(pad, {6.5f, 0}));
            break;
        }
        for (int i = 0; i < 8; ++i)
        {
            for (int attempt = 0; attempt < 12; ++attempt)
            {
                if (place(i % 2 ? S::PrismBloom : S::SailTree,
                          Add(center,
                              {-35.f + float((i * 13 + attempt * 7) % 78), 35.f + float(attempt % 4) * 3})))
                {
                    break;
                }
            }
        }
    }
    for (auto type : {S::FieldShelter, S::SurveyTripod, S::MiningConveyor, S::CargoContainer, S::Transformer})
    {
        for (int attempt = 0; attempt < 12; ++attempt)
        {
            if (place(type, {137.f + float(attempt % 4) * 3, 12.f + float(attempt / 4) * 4}))
            {
                break;
            }
        }
    }
}

const std::array<CityInfo, Overworld::kCityCount> &Overworld::Cities()
{
    static const std::array<CityInfo, kCityCount> cities = [] {
        std::array<CityInfo, kCityCount> result = {
            {{"halo_07",
              "헤일로",
              {0, 0},
              "익숙한 일상 속 불안",
              "요즘 관문 쪽 수신기에 잡음이 많대요. 정비가 밀렸나 봐요."},
             {"cinder",
              "신더",
              {0, 0},
              "분주한 공업 도시",
              "광산 교대조가 아직 안 돌아왔대요. 길이 막힌 건 아닌지 모르겠네요."},
             {"veil",
              "베일",
              {0, 0},
              "고요한 관측 도시",
              "관측소에서 별자리 기록을 다시 맞춘다더군요. 어제 것과 안 맞는대요."},
             {"lumen",
              "루멘",
              {0, 0},
              "빛으로 버티는 피난 도시",
              "밤길엔 불 켜진 길로 다니세요. 저도 요즘은 돌아가요."},
             {"echo",
              "에코",
              {0, 0},
              "끊어진 통신을 기다리는 도시",
              "수신기가 지난 교신을 자꾸 되풀이해요. 새 연락인 줄 알고 매번 들여다보게 되네요."}}};
        unsigned int seed = 0x458a91u;
        for (int i = 1; i < kCityCount; ++i)
        {
            seed = seed * 1664525u + 1013904223u;
            float angle = .25f + (i - 1) * 1.57f + float(seed % 350) / 1000.f;
            float radius = 260.f + float((seed >> 12) % 85);
            result[i].center = {std::round(std::cos(angle) * radius), std::round(std::sin(angle) * radius)};
        }
        return result;
    }();
    return cities;
}

const std::vector<world::StoryAnchor> &Overworld::StoryAnchors()
{
    static const std::vector<world::StoryAnchor> anchors = [] {
        const auto &adapter = world::LegacyWorldAdapter::ErmaExterior();
        auto anchor = [&](const char *id, const char *region, Vector2 p) {
            return adapter.Anchor(id, region, {double(p.x), double(p.y), 0});
        };
        return std::vector<world::StoryAnchor>{anchor("home_entrance", "halo_07", kHomeDoor),
                                               anchor("ria_home", "halo_07", kLiaPosition),
                                               anchor("observatory", "halo_07", kObservatoryBuildingPosition),
                                               anchor("mine_entrance", "mq00_mine", kMineEntrance)};
    }();
    return anchors;
}
const world::GeneratedPlanet &Overworld::PlanetPlan()
{
    static const auto plan = world::PlanetGenerator::Erma(StoryAnchors()).Generate();
    return plan;
}

int Overworld::CityAt(Vector2 position)
{
    for (int i = 0; i < kCityCount; ++i)
    {
        if (Game::Distance(position, Cities()[i].center) <= 45)
        {
            return i;
        }
    }
    return -1;
}

bool Overworld::IsRoad(int x, int y)
{
    return RoadNetwork::Get().Contains({float(x) + .5f, float(y) + .5f});
}

models::Palette Overworld::BikePalette()
{
    models::Palette palette;
    palette.body = {.21f, .32f, .39f, 1};
    palette.accent = {.91f, .63f, .27f, 1};
    palette.emission = {.28f, .86f, 1, 1};
    return palette;
}

void Overworld::Populate(GameState &state)
{
    Traffic().Reset();
    Flights().Reset();
    // Fix the street hierarchy before allocating any ordinary lots. Only the two story landmarks
    // have authored footprints; every other building is a setback from a real local street frontage.
    const auto &library = models::ModelLibrary::Get();
    Building home = state.buildings.front();
    Building observatory =
        *std::find_if(state.buildings.begin(), state.buildings.end(),
                      [](const Building &b) { return b.type == models::BuildingType::Observatory; });
    auto physical = [&](Building &building) {
        const auto &resource =
            models::ResourceAssets::Get(library.buildings[size_t(building.type)].resourceId);
        building.width = resource.physicalSize.x;
        building.depth = resource.physicalSize.y;
        building.height = resource.physicalSize.z / resource.maximum.z * 44.f;
    };
    physical(home);
    physical(observatory);
    state.buildings = {home, observatory};
    const auto &network = RoadNetwork::Get();
    unsigned lot = 0;
    for (int city = 0; city < kCityCount; ++city)
    {
        auto center = Cities()[city].center;
        for (const auto &road : network.roads)
        {
            const auto &a = network.junctions[road.from], &b = network.junctions[road.to];
            if (a.altitude > .1f || b.altitude > .1f)
            {
                continue;
            }
            auto d = Unit(Sub(b.position, a.position)), normal = RoadNetwork::RightOf(d);
            float length = Game::Distance(a.position, b.position);
            for (float along = a.radius + 8; along < length - b.radius - 6; along += 12)
            {
                auto anchor = Add(a.position, Mul(d, along));
                if (std::fabs(anchor.x - center.x) > 50 || std::fabs(anchor.y - center.y) > 43)
                {
                    continue;
                }
                for (float side : {-1.f, 1.f})
                {
                    Building building = {};
                    ++lot;
                    unsigned count = unsigned(models::BuildingType::Count);
                    unsigned type = (lot + city) % 4;
                    if (count > 5 && lot % 5 == 0 && Game::Distance(anchor, center) > 24)
                    {
                        type = 5 + (lot / 5 + city) % (count - 5);
                    }
                    building.type = models::BuildingType(type);
                    physical(building);
                    float extent = std::fabs(normal.x) * building.width * .5f +
                                   std::fabs(normal.y) * building.depth * .5f;
                    auto position = Add(anchor, Mul(normal, side * (road.lanes * .75f + 2.2f + extent)));
                    building.x = position.x - building.width * .5f;
                    building.y = position.y - building.depth * .5f;
                    building.palette.body = {.32f + .055f * (lot % 4), .38f + .04f * (city % 3),
                                             .43f + .035f * (lot % 5), 1};
                    building.palette.accent = {.32f, .7f, .78f, 1};
                    building.palette.emission = {.25f, .75f, .85f, 1};
                    state.buildings.push_back(building);
                }
            }
        }
    }
    CityLayout::ValidateBuildings(state.buildings);
    CityPlan::Rebuild(state);
    // Lia + Mara + eighteen residents = twenty Halo citizens. Kain replaces a reserved citizen.
    constexpr Vector2 positions[] = {{-5, 3}, {-1, 3},   {5, 3},    {8, -3},  {-11, 3}, {10, 6},  {-8, 8},
                                     {2, 8},  {-10, -7}, {11, -3},  {11, -5}, {-12, 7}, {-6, -7}, {-2, -7},
                                     {4, 8},  {8, 8},    {-13, -3}, {12, 8},  {-3, 3},  {0, 3}};
    constexpr const char *roles[] = {"배송 기사", "교대 근무자", "정비공", "경비원",    "학생",
                                     "상인",      "주민",        "관측원", "통신 기사", "탐사원"};
    constexpr const char *smallTalk[] = {
        "다음 도시까지 배송이 남았어요. 오늘은 길이 덜 막혔으면 좋겠네요.",
        "이제 교대하러 가요. 돌아올 때도 저 가게가 열려 있으면 좋겠는데.",
        "부품은 남아 있는데 손이 모자라네요. 다들 고장 나기 전엔 안 가져오거든요.",
        "횡단보도 신호가 바뀌면 건너세요. 조용해도 화물차가 금방 와요.",
        "관측소 견학을 신청했어요. 관문이 멈추기 전에는 어땠는지 궁금해서요.",
        "물건은 운송편이 오는 대로 채워요. 필요한 게 있으면 미리 말해 주세요.",
        "해 질 때 도시 밖 풀밭을 보셨어요? 바람 부는 쪽부터 빛이 나요.",
        "기록 하나가 다르면 오차일 수 있죠. 그래서 어제 것부터 다시 보고 있어요.",
        "응답이 왔다고 연결된 건 아니에요. 발신 기록까지 확인해야죠.",
        "돌아올 길에 표식을 남겨 두세요. 여기선 익숙한 풍경도 꽤 비슷해 보여요."};
    constexpr models::CharacterType appearances[] = {
        models::CharacterType::Pilot,    models::CharacterType::Civilian,   models::CharacterType::Engineer,
        models::CharacterType::Guard,    models::CharacterType::Civilian,   models::CharacterType::Civilian,
        models::CharacterType::Civilian, models::CharacterType::Researcher, models::CharacterType::Engineer,
        models::CharacterType::Explorer};
    state.residents.clear();
    for (int cityIndex = 0; cityIndex < kCityCount; ++cityIndex)
    {
        const auto &city = Cities()[cityIndex];
        int count = ResidentPopulation(cityIndex);
        for (int i = 0; i < count; ++i)
        {
            Vector2 position = {city.center.x + positions[i].x, city.center.y + positions[i].y};
            // Place every resident on a genuinely reachable outdoor footprint.
            auto blocked = [&state](Vector2 p) {
                bool building =
                    std::any_of(state.buildings.begin(), state.buildings.end(), [p](const Building &b) {
                        return p.x > b.x - .3f && p.x < b.x + b.width + .3f && p.y > b.y - .3f &&
                               p.y < b.y + b.depth + .3f;
                    });
                return building || RoadNetwork::Get().Contains(p, .7f) || CityLayout::IsQuestSpace(p, .5f) ||
                       std::any_of(state.residents.begin(), state.residents.end(),
                                   [p](const Resident &r) { return Game::Distance(p, r.position) < .8f; });
            };
            for (int attempt = 0; attempt < 200 && blocked(position); ++attempt)
            {
                position = {city.center.x - 24 + float((attempt + i * 7) % 49),
                            city.center.y + 3.5f + float(attempt / 49) * 1.2f};
            }
            Resident resident;
            resident.position = position;
            resident.name = std::string(city.name) + " " + roles[i % 10] + " " + std::to_string(i + 1);
            resident.dialogue = resident.name + " / " + (i % 3 == 0 ? city.rumor : smallTalk[i % 10]);
            resident.type = appearances[i % 10];
            resident.coat = {.3f + .08f * (i % 4), .36f + .06f * (cityIndex % 4), .46f + .04f * (i % 5), 1};
            resident.gender = i % 2 ? models::Gender::Female : models::Gender::Male;
            resident.hair = models::HairStyle(i % int(models::HairStyle::Count));
            resident.cityIndex = cityIndex;
            resident.profession = static_cast<ResidentProfession>(i % 10);
            state.residents.push_back(resident);
        }
    }
    Scenery().Generate(state);
    CityResidents::Get().Reset(state);
}

void Overworld::UpdateBike(GameState &state, float deltaSeconds)
{
    if (!state.surfaceExploration)
    {
        BodyCollision::RecoverBike();
    }
    Vector2 previous = state.playerPosition;
    float oldYaw = state.bikeYaw;
    constexpr float response = MotionMath::kResponse;
    if (std::hypot(state.bikeVelocity.x, state.bikeVelocity.y) < .001f && std::fabs(state.bikeSpeed) > .01f)
    {
        state.bikeVelocity = {std::cos(oldYaw) * state.bikeSpeed, std::sin(oldYaw) * state.bikeSpeed};
    }
    float steering = float(state.pressedKeys['d']) - float(state.pressedKeys['a']);
    float targetYawSpeed = steering * (state.bikeSpeed < -.05f ? -1 : 1) * 1.8f;
    state.bikeYawSpeed += Game::Clamp(targetYawSpeed - state.bikeYawSpeed, -9.f * response * deltaSeconds,
                                      9.f * response * deltaSeconds);
    state.bikeYaw = std::remainder(state.bikeYaw + state.bikeYawSpeed * deltaSeconds, 2 * kPi);
    bool forward = state.pressedKeys['w'] && !state.pressedKeys['s'];
    bool reverse = state.pressedKeys['s'] && !state.pressedKeys['w'];
    float targetSpeed = forward   ? (state.pressedKeys[' '] ? kBikeBoostSpeed : kBikeCruiseSpeed)
                        : reverse ? -kBikeReverseSpeed
                                  : 0;
    bool braking =
        state.bikeSpeed * targetSpeed < 0 || (targetSpeed == 0 && std::fabs(state.bikeSpeed) > .01f);
    float acceleration = braking ? 24.f : reverse ? 4.f : 18.f;
    auto blocked = [&](Vector2 p) {
        if (state.surfaceExploration)
        {
            auto session = Game::Get().Surface();
            if (!session)
            {
                return true;
            }
            float c = std::cos(state.bikeYaw), s = std::sin(state.bikeYaw);
            for (float front : {-.65f, .65f})
            {
                for (float side : {-.22f, .22f})
                {
                    if (Game::Get().IsPositionBlocked(
                            {p.x + c * front - s * side, p.y + s * front + c * side}))
                    {
                        return true;
                    }
                }
            }
            return false;
        }
        float h = RoadNetwork::Get().DriveElevation(p, state.bikeElevation);
        if (state.bikeElevation > .5f && h < state.bikeElevation - .6f)
        {
            return true;
        }
        return BodyCollision::BikeBlocked(p, state.bikeYaw, h, false);
    };
    if (blocked(previous))
    {
        float proposedYaw = state.bikeYaw;
        state.bikeYaw = oldYaw;
        if (blocked(previous))
        {
            state.bikeYaw = proposedYaw;
        }
        state.bikeYawSpeed = 0;
    }
    Vector2 forwardAxis = {std::cos(state.bikeYaw), std::sin(state.bikeYaw)};
    Vector2 sideAxis = {-forwardAxis.y, forwardAxis.x};
    float longitudinal = state.bikeVelocity.x * forwardAxis.x + state.bikeVelocity.y * forwardAxis.y;
    float lateral = state.bikeVelocity.x * sideAxis.x + state.bikeVelocity.y * sideAxis.y;
    const float prevLong = longitudinal;
    longitudinal += Game::Clamp(targetSpeed - longitudinal, -acceleration * response * deltaSeconds,
                                acceleration * response * deltaSeconds);
    // Retain a short lateral drift after steering, then regain traction automatically.
    lateral *= std::exp(-(braking ? 10.f : 5.5f) * response * deltaSeconds);
    state.bikeVelocity = {forwardAxis.x * longitudinal + sideAxis.x * lateral,
                          forwardAxis.y * longitudinal + sideAxis.y * lateral};
    float speed = std::hypot(state.bikeVelocity.x, state.bikeVelocity.y);
    float limit = (std::max)(std::fabs(state.bikeSpeed), std::fabs(targetSpeed));
    if (speed > limit && speed > .001f)
    {
        state.bikeVelocity.x *= limit / speed;
        state.bikeVelocity.y *= limit / speed;
    }
    Vector2 requestedDelta = {state.bikeVelocity.x * deltaSeconds, state.bikeVelocity.y * deltaSeconds};
    const float reqLen = std::hypot(requestedDelta.x, requestedDelta.y);
    Vector2 desired = {previous.x + requestedDelta.x, previous.y + requestedDelta.y};
    state.playerPosition = BodyCollision::Slide(previous, desired, blocked);
    float actual = Game::Distance(previous, state.playerPosition);
    const Vector2 preImpactVel = state.bikeVelocity;
    if (state.surfaceExploration)
    {
        if (auto *traffic = Game::Get().SurfaceTraffic(); traffic && Game::Get().Surface() && Game::Get().Surface()->Ready())
        {
            // Mass-based impulse exchange when the 260 kg hover-bike collides with surface traffic cars (1450-2400 kg).
            traffic->PushByPlayerVehicle(*Game::Get().Surface(), desired, state.bikeVelocity, 260.f, .62f,
                                         deltaSeconds);
        }
    }
    state.bikeVelocity = MotionMath::ContactVelocity(
        state.bikeVelocity, requestedDelta,
        {state.playerPosition.x - previous.x, state.playerPosition.y - previous.y});
    speed = std::hypot(state.bikeVelocity.x, state.bikeVelocity.y);
    state.bikeSpeed = (longitudinal < -.001f ? -1.f : 1.f) * speed;
    if (!state.surfaceExploration)
    {
        state.bikeElevation = RoadNetwork::Get().DriveElevation(state.playerPosition, state.bikeElevation);
    }
    // Physical hover-bike attitude: turn banking, boost/brake pitch, terrain slope & spring-damper suspension.
    const float safeDt = (std::min)(deltaSeconds, .05f);
    float groundZ = state.bikeElevation;
    float slopePitch = 0.f, slopeRoll = 0.f;
    if (state.surfaceExploration)
    {
        if (auto *surf = Game::Get().Surface(); surf && surf->Ready())
        {
            const auto contact = surf->Stream().Contact(surf->Pose().origin);
            groundZ = float(contact.heightMeters * .5);
            // contact.normal is in planet 3D space: project onto local pose tangent plane first so flat ground is exact 0.
            const auto pFrame = world::SurfaceGeometry::Frame(surf->Pose().origin);
            const double nRx = world::SurfaceGeometry::Dot(contact.normal, pFrame.right);
            const double nFy = world::SurfaceGeometry::Dot(contact.normal, pFrame.forward);
            const auto nInOrigin = world::SurfaceGeometry::TransformDirection({nRx, nFy, 0.}, pFrame, surf->Origin());
            const float nFwd = float(nInOrigin.x) * forwardAxis.x + float(nInOrigin.y) * forwardAxis.y;
            const float nSide = float(nInOrigin.x) * sideAxis.x + float(nInOrigin.y) * sideAxis.y;
            // Uphill tilts contact.normal backward (nFwd < 0) -> negative pitch lifts nose (+X) upward.
            slopePitch = std::fabs(nFwd) < .02f ? 0.f : std::clamp(nFwd * .75f, -.24f, .24f);
            slopeRoll = std::fabs(nSide) < .02f ? 0.f : std::clamp(-nSide * .55f, -.18f, .18f);
        }
    }
    if (state.bikeHasLastGroundZ && safeDt > 1e-4f)
    {
        const float dz = groundZ - state.bikeLastGroundZ;
        if (std::fabs(dz) < 1.5f)
        {
            state.bikeSuspensionVel -= dz * 12.f;
        }
    }
    state.bikeLastGroundZ = groundZ;
    state.bikeHasLastGroundZ = true;
    // Collision jolt excites hover spring, pitch (+pitch = nose-dive on frontal impact), and camera trauma.
    if (reqLen > .005f && actual < reqLen * .65f)
    {
        const float lostSpeed = (std::max)(0.f, std::hypot(preImpactVel.x, preImpactVel.y) - speed);
        if (lostSpeed > 2.2f)
        {
            state.bikeSuspensionVel -= Game::Clamp(lostSpeed * .20f, .22f, 1.6f);
            state.bikePitchVel += Game::Clamp(lostSpeed * .14f, .12f, .95f);
            const Vector2 kick{-preImpactVel.x * .022f, -preImpactVel.y * .022f};
            state.AddCameraImpulse(kick, Game::Clamp(lostSpeed / 12.f, .14f, .76f));
        }
    }
    const float accelLong = safeDt > 1e-4f ? (longitudinal - prevLong) / safeDt : 0.f;
    // Acceleration/boost squats rear (-pitch = nose up); braking dives front (+pitch = nose down).
    const float dynPitch = std::fabs(speed) < .05f && std::fabs(accelLong) < .2f
                               ? 0.f
                               : std::clamp(-accelLong * .0045f, -.075f, .080f) -
                                     (forward && state.pressedKeys[' '] && speed > 4.f ? .032f : 0.f);
    const float targetPitch = std::clamp(slopePitch + dynPitch, -.26f, .26f);
    const float lateralG = state.bikeYawSpeed * longitudinal;
    // Hover-bike leans INWARD into turns (right turn yawSpeed > 0 -> negative roll tilts top toward +Y inside).
    const float dynRoll = std::fabs(speed) < .08f
                              ? 0.f
                              : std::clamp(-lateralG * .024f - lateral * .025f, -.28f, .28f);
    const float targetRoll = std::clamp(slopeRoll + dynRoll, -.32f, .32f);
    // Critically-damped spring integration for smooth, comfortable hover chassis motion.
    const float pitchAcc = 76.f * (targetPitch - state.bikePitch) - 15.5f * state.bikePitchVel;
    state.bikePitchVel += pitchAcc * safeDt;
    state.bikePitch = std::clamp(state.bikePitch + state.bikePitchVel * safeDt, -.30f, .30f);
    const float rollAcc = 80.f * (targetRoll - state.bikeRoll) - 16.f * state.bikeRollVel;
    state.bikeRollVel += rollAcc * safeDt;
    state.bikeRoll = std::clamp(state.bikeRoll + state.bikeRollVel * safeDt, -.34f, .34f);
    const float hoverTarget = std::sin(state.animationTimeSeconds * 3.6f) * (speed < 1.f ? .032f : .018f);
    const float suspAcc = 70.f * (hoverTarget - state.bikeSuspensionOffset) - 13.f * state.bikeSuspensionVel;
    state.bikeSuspensionVel += suspAcc * safeDt;
    state.bikeSuspensionOffset =
        std::clamp(state.bikeSuspensionOffset + state.bikeSuspensionVel * safeDt, -.08f, .20f);
    state.bikePosition = state.playerPosition;
    state.facingYaw = state.bikeYaw;
    state.movementSpeed = deltaSeconds > 0 ? actual / deltaSeconds : 0;
    state.movementAmount = Game::Clamp(state.movementSpeed / kBikeBoostSpeed, 0, 1);
}

void Overworld::ToggleBike(GameState &state)
{
    if (Dialogue::Active() || state.journalVisible || state.dialogueHistoryVisible ||
        HospitalRecovery::Active())
    {
        return;
    }
    if (state.isBikeMounted)
    {
        if (!state.surfaceExploration && state.bikeElevation > .3f)
        {
            Game::Get().ShowNotice("바이크 / 고가도로에서는 하차할 수 없습니다. 진출 경사로로 이동하세요.");
            return;
        }
        if (std::fabs(state.bikeSpeed) > 1)
        {
            Game::Get().ShowNotice("바이크 / 방향키를 놓고 정차한 뒤 E로 내리세요.");
            return;
        }
        for (Vector2 offset : {Vector2{1.2f, 0}, {-1.2f, 0}, {0, 1.2f}, {0, -1.2f}})
        {
            Vector2 position = {state.bikePosition.x + offset.x, state.bikePosition.y + offset.y};
            bool safe = false;
            if (state.surfaceExploration && Game::Get().Surface())
            {
                const auto &s = *Game::Get().Surface();
                const auto pt = s.PointAt(position.x * 2, position.y * 2);
                const auto *traffic = Game::Get().SurfaceTraffic();
                const auto *community = Game::Get().SurfaceCommunity();
                const auto *cities = Game::Get().SurfaceCities();
                safe = !s.Blocked(position.x * 2, position.y * 2, false) &&
                       !PlanetSecurity::OfficerBlocked(pt, .32) &&
                       (!traffic || !traffic->Blocked(pt, .35)) &&
                       (!community || !community->Blocked(pt, .35, true)) &&
                       (!cities || !cities->OccupiedAt(state, s, pt, -1, true)) &&
                       (!state.car.position || !state.car.Contains(s, pt, .35f)) &&
                       (!state.aircraft.position || !state.aircraft.Contains(s, pt, .35));
            }
            else
            {
                safe = !Game::Get().IsPositionBlocked(position);
            }
            if (safe)
            {
                state.playerPosition = position;
                state.isBikeMounted = false;
                state.mouseFiring = state.mouseAiming = false;
                state.StopMotion();
                Game::Get().ShowNotice("바이크 / 하차했습니다. 주차 위치는 유지됩니다.");
                return;
            }
        }
        Game::Get().ShowNotice("바이크 / 내릴 공간이 부족합니다. 넓은 곳으로 이동하세요.");
        return;
    }
    state.isBikeMounted = true;
    state.mouseFiring = state.mouseAiming = false;
    state.playerPosition = state.bikePosition;
    state.StopMotion();
    Game::Get().ShowNotice(
        state.surfaceExploration
            ? "바이크 / W 가속 · S 제동/후진 · A/D 조향 · Space 부스트 · 정차 후 E 하차"
            : "바이크 / W 가속 · S 제동 · A/D 조향 · 정차 후 E 하차. 교차로의 홀로그램 신호를 확인하세요.");
}
// ============================================================================
// PlanetCities — city-local simulation is never rebased or recreated on a revisit
// ============================================================================
PlanetCities::PlanetCities()
{
    for (int city = 0; city < Overworld::kCityCount; ++city)
    {
        traffic[size_t(city)].SetCityFilter(city);
    }
}
TrafficSystem *PlanetCities::ActiveTraffic()
{
    const int city = observedCity >= 0 ? observedCity : activeCity;
    return city >= 0 ? &traffic[size_t(city)] : nullptr;
}
world::CityCorePlan PlanetCities::Describe(const GameState &state)
{
    world::CityCorePlan plan;
    const auto &net = RoadNetwork::Get();
    const auto &library = models::ModelLibrary::Get();
    for (int city = 0; city < Overworld::kCityCount; ++city)
    {
        auto center = Overworld::Cities()[size_t(city)].center;
        world::CityCore core;
        core.regionId = Overworld::Cities()[size_t(city)].id;
        // All 5 historic cities (including halo_07) now generate with the modern Rev 5 procedural city generator.
        // Non-story cities keep only their physical anchor; halo_07 preserves ONLY its essential story landmarks
        // (Home, Observatory, power relay, observatory lift) with empty core.roads so Rev 5 roads, intersections,
        // curved blocks, urban facilities, and traffic generate naturally right around the story plaza.
        if (city > 0)
        {
            core.radiusMeters = 40.;
            plan.cities.push_back(std::move(core));
            continue;
        }
        auto palette = [](const models::Palette &p) {
            return world::SurfaceStructure::Palette{p.body, p.accent, p.emission};
        };
        const size_t landmarkBuildingCount = (std::min)(state.buildings.size(), size_t(2));
        for (size_t i = 0; i < landmarkBuildingCount; ++i)
        {
            const auto &b = state.buildings[i];
            const auto &mesh = models::ResourceAssets::Get(library.buildings[size_t(b.type)].resourceId);
            Vector2 position{b.x + (mesh.minimum.x + mesh.maximum.x) * b.width * .5f,
                             b.y + (mesh.minimum.y + mesh.maximum.y) * b.depth * .5f};
            world::CoreLot lot;
            lot.id = "building_" + std::to_string(i);
            lot.variant = std::uint16_t(b.type);
            lot.use = b.type == models::BuildingType::Observatory ? world::ContentUse::Administration
                                                                  : world::ContentUse::Housing;
            lot.positionMeters = {(position.x - center.x) * 2, (position.y - center.y) * 2,
                                  mesh.minimum.z * b.height / 22};
            lot.sizeMeters = {(mesh.maximum.x - mesh.minimum.x) * b.width * 2,
                              (mesh.maximum.y - mesh.minimum.y) * b.depth * 2,
                              (mesh.maximum.z - mesh.minimum.z) * b.height / 22};
            lot.palette = palette(b.palette);
            core.lots.push_back(std::move(lot));
        }
        auto model = [&](std::string id, world::ContentForm form, std::uint16_t variant,
                         const models::Model &asset, Vector2 position, float yaw, bool solid,
                         float elevation = 0) {
            if (!asset.resourceId || Game::Distance(position, center) > 100)
            {
                return;
            }
            const auto &mesh = models::ResourceAssets::Get(asset.resourceId);
            float x = (mesh.minimum.x + mesh.maximum.x) * .5f, y = (mesh.minimum.y + mesh.maximum.y) * .5f;
            world::CoreLot lot;
            lot.id = std::move(id);
            lot.form = form;
            lot.variant = variant;
            lot.use = world::ContentUse::Expedition;
            lot.positionMeters = {(position.x - center.x + x * std::cos(yaw) - y * std::sin(yaw)) * 2,
                                  (position.y - center.y + x * std::sin(yaw) + y * std::cos(yaw)) * 2,
                                  (mesh.minimum.z + elevation) * 2};
            lot.sizeMeters = {(mesh.maximum.x - mesh.minimum.x) * 2, (mesh.maximum.y - mesh.minimum.y) * 2,
                              (mesh.maximum.z - mesh.minimum.z) * 2};
            lot.yaw = yaw;
            lot.solid = solid;
            lot.palette = palette({});
            if (lot.sizeMeters.x > .001 && lot.sizeMeters.y > .001 && lot.sizeMeters.z > .001)
            {
                core.lots.push_back(std::move(lot));
            }
        };
        model("power", world::ContentForm::Breaker, 0, library.breaker, kRelayPosition, 0, true);
        model("observatory_lift", world::ContentForm::Beacon, 0, library.beacon, kBeaconPosition, 0, true);
        {
            world::CoreLot pad;
            pad.id = "public_helipad";
            pad.form = world::ContentForm::Scenery;
            pad.variant = std::uint16_t(models::SceneryType::LandingPad);
            pad.use = world::ContentUse::Services;
            pad.positionMeters = {-18.0, 20.0, 0.0};
            pad.sizeMeters = {16.0, 16.0, 0.45};
            pad.yaw = 0.0;
            pad.solid = false;
            pad.palette = palette({});
            core.lots.push_back(std::move(pad));
        }
        auto access = [&](Vector2 point, const char *lot = "") {
            const world::Vector3d local{(point.x - center.x) * 2, (point.y - center.y) * 2, 0};
            core.access.push_back({local, local, lot});
        };
        access(kHomeDoor, "building_0");
        access(kBeaconPosition, "observatory_lift");
        access(kRelayPosition, "power");
        access(kLiaPosition);
        access(kMaraPosition);
        access(kCityKainPosition);
        access({25.f, 7.f});
        access({kMaraPosition.x + 1.6f, kMaraPosition.y});
        access({11.f, -2.f});
        access({19.f, 2.f});
        double maxReach = 40.;
        for (const auto &lot : core.lots)
        {
            const double p3 = std::hypot(lot.positionMeters.x, lot.positionMeters.y, lot.positionMeters.z);
            const double s3 = std::hypot(lot.sizeMeters.x, lot.sizeMeters.y, lot.sizeMeters.z) * .5;
            maxReach = (std::max)(maxReach, p3 + s3 + 3.);
        }
        core.radiusMeters = std::clamp(std::ceil(maxReach), 40., 65.);
        plan.cities.push_back(std::move(core));
    }
    plan.cities.push_back(game::GameLevels::Chapter().Surface().Describe());
    plan.Validate();
    return plan;
}
std::optional<world::SurfacePoint> PlanetCities::Point(const world::SurfaceSession &session, int city,
                                                       Vector2 legacy) const
{
    if (!session.Ready() || city < 0 || city >= Overworld::kCityCount)
    {
        return std::nullopt;
    }
    const auto plan = session.Stream().Snapshot()->planet;
    if (!plan->cityCores || !plan->cityCores->Find(Overworld::Cities()[size_t(city)].id))
    {
        return std::nullopt;
    }
    const auto &region = plan->Region(Overworld::Cities()[size_t(city)].id);
    auto center = Overworld::Cities()[size_t(city)].center;
    auto core = plan->cityCores->Find(Overworld::Cities()[size_t(city)].id);
    world::Vector3d local{(legacy.x - center.x) * 2, (legacy.y - center.y) * 2, 0};
    const auto access = std::find_if(core->access.begin(), core->access.end(), [&](const auto &site) {
        return std::hypot(local.x - site.authored.x, local.y - site.authored.y) < .015;
    });
    if (access != core->access.end())
        local = access->resolved;
    auto point = world::SurfaceGeometry::FromLocal(region.frame, local, session.Planet().radiusMeters);
    point.altitudeMeters = access != core->access.end() || Game::Distance(legacy, center) * 2 > core->radiusMeters
                               ? plan->terrain.Height(point) : core->elevationMeters;
    return point;
}
std::optional<Vector2> PlanetCities::Local(const world::SurfaceSession &session, int city,
                                           Vector2 legacy) const
{
    auto point = Point(session, city, legacy);
    if (!point ||
        world::SurfaceGeometry::Distance(session.Planet().radiusMeters, *point, session.Pose().origin) > 1000)
    {
        return std::nullopt;
    }
    auto local = session.Local(*point);
    return Vector2{float(local.x / 2), float(local.y / 2)};
}
float PlanetCities::Yaw(const world::SurfaceSession &session, int city, float yaw) const
{
    auto plan = session.Stream().Snapshot()->planet;
    const auto &region = plan->Region(Overworld::Cities()[size_t(city)].id);
    auto direction = world::SurfaceGeometry::TransformDirection({std::cos(yaw), std::sin(yaw), 0},
                                                                region.frame, session.Origin());
    return float(std::atan2(direction.y, direction.x));
}
// ============================================================================
// CitySimulation — passive time is charged once per play frame, without expensive remote decisions
// ============================================================================
CitySimulationBand CitySimulation::Select(double distance, CitySimulationBand previous, bool exterior)
{
    if (!exterior || !std::isfinite(distance) || distance < 0)
    {
        return CitySimulationBand::Dormant;
    }
    if (distance <= EnterMeters || (previous == CitySimulationBand::Detailed && distance <= LeaveMeters))
    {
        return CitySimulationBand::Detailed;
    }
    return distance <= RetainMeters ? CitySimulationBand::Retained : CitySimulationBand::Dormant;
}
const char *CitySimulation::Name(CitySimulationBand band)
{
    switch (band)
    {
    case CitySimulationBand::Detailed:
        return "detailed";
    case CitySimulationBand::Retained:
        return "retained";
    default:
        return "dormant";
    }
}
void CitySimulation::AdvanceDormant(Resident &resident, float dt)
{
    dt = Game::Clamp(dt, 0, .05f);
    if (dt <= 0)
    {
        return;
    }
    resident.facing.walking = false;
    resident.waitSeconds = (std::max)(0.f, resident.waitSeconds - dt);
    resident.conversationSeconds = (std::max)(0.f, resident.conversationSeconds - dt);
    resident.fearSeconds = (std::max)(0.f, resident.fearSeconds - dt);
    const bool remembered = resident.threat.Known();
    resident.threat.Advance(dt);
    if (remembered && !resident.threat.Known())
    {
        profiling::Count(profiling::Counter::NpcMemoriesExpired);
    }
    if (!resident.threat.Known())
    {
        resident.decision = ai::Decision::Routine;
    }
    BodyCollision::AgeResident(resident, dt);
    if (resident.health <= 0)
    {
        resident.activity = ResidentActivity::Dead;
        resident.crossingJunction = -1;
        resident.route.clear();
        resident.routeCursor = 0;
    }
    else if ((resident.activity == ResidentActivity::Talking && resident.conversationSeconds <= 0) ||
             (resident.activity == ResidentActivity::Fleeing && resident.fearSeconds <= 0) ||
             (resident.activity == ResidentActivity::Injured && resident.impact.seconds <= 0))
    {
        resident.activity = ResidentActivity::Resting;
    }
    // Preserve living route/crossing occupancy: no teleport to a routine's final waypoint.
}
void PlanetCities::Update(GameState &state, const world::SurfaceSession &session, float dt)
{
    profiling::Scope timer(profiling::Timer::PlanetSimulation);
    activeCity = -1;
    if (!session.Ready())
    {
        return;
    }
    const auto plan = session.Stream().Snapshot()->planet;
    if (!plan->cityCores)
    {
        return;
    }
    const bool exterior = !state.IsInsideAny() && !Game::Get().IsSurfaceMine();
    double best = CitySimulation::LeaveMeters + 1;
    for (int city = 0; city < Overworld::kCityCount; ++city)
    {
        auto &status = simulation[size_t(city)];
        status.distanceMeters = world::SurfaceGeometry::Distance(
            session.Planet().radiusMeters, session.Pose().origin,
            plan->Region(Overworld::Cities()[size_t(city)].id).center.position);
        status.band = CitySimulation::Select(status.distanceMeters, status.band, exterior);
        if (status.band == CitySimulationBand::Detailed && status.distanceMeters < best)
        {
            best = status.distanceMeters;
            activeCity = city;
        }
    }
    if (dt <= 0 || state.isPaused || state.mapVisible || state.weaponWheel.visible || state.journalVisible ||
        state.dialogueHistoryVisible || Dialogue::LocksWorld() || HospitalRecovery::Active())
    {
        return;
    }
    dt = Game::Clamp(dt, 0, .05f);
    remainingPathBudget = CitySimulation::PathBudget;
    const auto planSnap = session.Stream().Snapshot();
    const auto *planetPtr = planSnap ? planSnap->planet.get() : nullptr;
    for (int city = 0; city < Overworld::kCityCount; ++city)
    {
        bool hasLegacyRoads = true;
        if (planetPtr && planetPtr->cityCores)
        {
            if (const auto *core = planetPtr->cityCores->Find(Overworld::Cities()[size_t(city)].id);
                core && core->roads.empty())
            {
                hasLegacyRoads = false;
            }
        }
        auto &status = simulation[size_t(city)];
        if (status.band == CitySimulationBand::Detailed)
        {
            Observe(state, session, city, [&] {
                BodyCollision::UpdateCity(dt, city, city == activeCity, hasLegacyRoads);
                if (hasLegacyRoads)
                {
                    traffic[size_t(city)].Update(state, dt);
                    CityResidents::Get().Update(state, dt, city, &remainingPathBudget);
                }
            });
            ++status.detailedTicks;
            profiling::Count(profiling::Counter::CityDetailedTicks);
        }
        else
        {
            status.passiveSeconds += dt;
            if (hasLegacyRoads)
            {
                auto retired = traffic[size_t(city)].AdvanceDormant(dt);
                profiling::Count(profiling::Counter::CityRetiredWrecks, retired);
            }
            for (auto &resident : state.residents)
            {
                if (resident.cityIndex == city)
                {
                    CitySimulation::AdvanceDormant(resident, dt);
                    profiling::Count(profiling::Counter::CityPassiveResidents);
                }
            }
        }
        if (hasLegacyRoads)
        {
            if (auto *transit = Game::Get().SurfaceTraffic())
            {
                transit->SyncCity(city, traffic[size_t(city)], session);
            }
        }
    }
}
void PlanetCities::Observe(GameState &state, const world::SurfaceSession &session, int city,
                           const std::function<void()> &operation)
{
    if (observedCity >= 0 || city < 0 || city >= Overworld::kCityCount || !session.Ready())
    {
        throw std::logic_error("Invalid or nested city observation");
    }
    const auto &frame =
        session.Stream().Snapshot()->planet->Region(Overworld::Cities()[size_t(city)].id).frame;
    const auto center = Overworld::Cities()[size_t(city)].center;
    auto point = [&](world::SurfacePoint p) {
        auto local = world::SurfaceGeometry::ToLocal(frame, p, session.Planet().radiusMeters);
        return Vector2{center.x + float(local.x / 2), center.y + float(local.y / 2)};
    };
    auto vector = [&](Vector2 v, const world::TangentFrame &from, const world::TangentFrame &to) {
        auto r = world::SurfaceGeometry::TransformDirection({v.x, v.y, 0}, from, to);
        return Vector2{float(r.x), float(r.y)};
    };
    auto yaw = [&](float angle, const world::TangentFrame &from, const world::TangentFrame &to) {
        auto v = vector({std::cos(angle), std::sin(angle)}, from, to);
        return std::atan2(v.y, v.x);
    };
    auto &impact = CivicJustice::State().playerImpact;
    struct Restore
    {
        GameState &state;
        BodyImpact &impact;
        int &observer;
        Vector2 player, camera, bike, bikeVelocity, velocity, impulse;
        float facing, bikeYaw, bikeElevation;
        ~Restore()
        {
            state.playerPosition = player;
            state.cameraPosition = camera;
            state.bikePosition = bike;
            state.bikeVelocity = bikeVelocity;
            state.playerMotion.velocity = velocity;
            impact.velocity = impulse;
            state.facingYaw = facing;
            state.bikeYaw = bikeYaw;
            state.bikeElevation = bikeElevation;
            observer = -1;
        }
    } restore{state,
              impact,
              observedCity,
              state.playerPosition,
              state.cameraPosition,
              state.bikePosition,
              state.bikeVelocity,
              state.playerMotion.velocity,
              impact.velocity,
              state.facingYaw,
              state.bikeYaw,
              state.bikeElevation};
    const bool playerPresent = city == activeCity && !state.aircraft.mounted;
    observedCity = city;
    state.playerPosition = point(session.Pose().origin);
    const auto entry = state.playerPosition;
    state.cameraPosition = point(session.PointAt(restore.camera.x * 2, restore.camera.y * 2));
    const auto bike = Game::Get().SurfaceBike();
    state.bikePosition =
        bike && world::SurfaceGeometry::Distance(session.Planet().radiusMeters, *bike, frame.origin) < 1000
            ? point(*bike)
            : Vector2{1000000, 1000000};
    state.facingYaw = yaw(restore.facing, session.Origin(), frame);
    state.bikeYaw = yaw(restore.bikeYaw, session.Origin(), frame);
    state.bikeVelocity = vector(restore.bikeVelocity, session.Origin(), frame);
    state.playerMotion.velocity = vector(restore.velocity, session.Origin(), frame);
    impact.velocity = vector(restore.impulse, session.Origin(), frame);
    // City roads are at the core elevation, not at the current floating origin's elevation.
    const auto core =
        session.Stream().Snapshot()->planet->cityCores->Find(Overworld::Cities()[size_t(city)].id);
    state.bikeElevation =
        core ? restore.bikeElevation +
                   float((session.Origin().origin.altitudeMeters - core->elevationMeters) / 2)
             : 0;
    operation();
    if (playerPresent)
    {
        auto delta = vector(Sub(state.playerPosition, entry), frame, session.Origin());
        restore.player = Add(restore.player, delta);
        if (state.isBikeMounted)
        {
            restore.bike = restore.player;
        }
        restore.bikeVelocity = vector(state.bikeVelocity, frame, session.Origin());
        restore.velocity = vector(state.playerMotion.velocity, frame, session.Origin());
        restore.impulse = vector(impact.velocity, frame, session.Origin());
        restore.facing = yaw(state.facingYaw, frame, session.Origin());
        restore.bikeYaw = yaw(state.bikeYaw, frame, session.Origin());
    }
}
InteractionTarget PlanetCities::Nearby(const GameState &state, const world::SurfaceSession &session,
                                       float *nearestDistance) const
{
    InteractionTarget result = InteractionTarget::None;
    float best = 1.35f;
    auto consider = [&](Vector2 point, InteractionTarget target) {
        if (auto local = Local(session, 0, point))
        {
            if (auto distance = Game::Distance(*local, state.playerPosition); distance < best)
            {
                best = distance;
                result = target;
            }
        }
    };
    for (const auto &facility : CityFacilities::All())
    {
        consider(facility.exterior, facility.target);
    }
    if (!story::StoryArc::Get().IsRiaMissing() &&
        (!Game::Get().SurfaceParty() || !Game::Get().SurfaceParty()->Joined(CompanionId::Ria)) &&
        !CivicCombat::LandmarkDown(kLiaPosition))
    {
        consider(kLiaPosition, InteractionTarget::Lia);
    }
    if (!CivicCombat::LandmarkDown(kMaraPosition))
    {
        consider(kMaraPosition, InteractionTarget::Mara);
    }
    if (game::GameLevels::Chapter().GetState().kainJoined && !CivicCombat::LandmarkDown(kCityKainPosition) &&
        (!Game::Get().SurfaceParty() || !Game::Get().SurfaceParty()->Joined(CompanionId::Kain)))
    {
        consider(kCityKainPosition, InteractionTarget::Kain);
    }
    if (Game::Get().CanCompleteMission(MissionId::Frontier))
    {
        consider(kLiaPosition, InteractionTarget::CityReceiver);
    }
    const auto &arc = story::StoryArc::Get().State();
    if (arc.sectorLossTriggered && !arc.chapter4Complete)
    {
        consider({24.f, 7.f}, InteractionTarget::StorySafetyLine);
    }
    if (arc.chapter4Complete)
    {
        if (game::GameLevels::Chapter().GetState().portableLightRepaired)
        {
            consider({kMaraPosition.x + 1.6f, kMaraPosition.y}, InteractionTarget::StoryShelterLamp);
        }
        consider({11.f, -2.f}, InteractionTarget::StoryEpilogueClinic);
        consider({19.f, 2.f}, InteractionTarget::StoryEpilogueWorkshop);
    }
    const auto planSnap = session.Stream().Snapshot();
    const auto *planetPtr = planSnap ? planSnap->planet.get() : nullptr;
    for (size_t i = 0; i < state.residents.size(); ++i)
    {
        const auto &r = state.residents[i];
        if (planetPtr && planetPtr->cityCores)
        {
            if (const auto *core = planetPtr->cityCores->Find(Overworld::Cities()[size_t(r.cityIndex)].id);
                core && core->roads.empty())
            {
                continue;
            }
        }
        if (r.health <= 0 || r.fearSeconds > 0 ||
            (i == Overworld::kKainResidentSlot && game::GameLevels::Chapter().GetState().kainJoined))
        {
            continue;
        }
        if (auto local = Local(session, r.cityIndex, r.position))
        {
            if (auto distance = Game::Distance(*local, state.playerPosition); distance < best)
            {
                best = distance;
                result = InteractionTarget::Resident;
            }
        }
    }
    if (nearestDistance)
    {
        *nearestDistance = result == InteractionTarget::None ? 1000000.f : best;
    }
    return result;
}
bool PlanetCities::Occupied(const GameState &state, const world::SurfaceSession &session, Vector2 local,
                            int cityOverride, bool includePeople) const
{
    int city = cityOverride >= 0                             ? cityOverride
               : state.isInsideHome || state.isInObservatory ? 0
                                                             : activeCity;
    return OccupiedAt(state, session, session.PointAt(local.x * 2, local.y * 2), city, includePeople);
}
bool PlanetCities::OccupiedAt(const GameState &state, const world::SurfaceSession &session,
                              const world::SurfacePoint &point, int cityOverride, bool includePeople,
                              const world::SurfacePoint *escapeFrom) const
{
    auto snapshot = session.Stream().Snapshot();
    if (!snapshot || !snapshot->planet ||
        !snapshot->planet->terrain.Planet().SameWorld(session.Planet()))
    {
        return false;
    }
    const auto &plan = *snapshot->planet;
    const double planetRadius = session.Planet().radiusMeters;
    const double limitAngle = 300. / planetRadius;
    const double limitChordSq = limitAngle * limitAngle;
    auto within300 = [&](const world::SurfacePoint &center) {
        const double dx = center.normal.x - point.normal.x;
        const double dy = center.normal.y - point.normal.y;
        const double dz = center.normal.z - point.normal.z;
        if (dx * dx + dy * dy + dz * dz > limitChordSq)
        {
            return false;
        }
        return world::SurfaceGeometry::Distance(planetRadius, point, center) <= 300.;
    };
    int city = cityOverride;
    const world::GeneratedRegion *foundRegion = nullptr;
    if (city < 0)
    {
        for (int i = 0; i < Overworld::kCityCount; ++i)
        {
            const auto &reg = plan.Region(Overworld::Cities()[size_t(i)].id);
            if (within300(reg.center.position))
            {
                city = i;
                foundRegion = &reg;
                break;
            }
        }
    }
    if (city < 0 || city >= Overworld::kCityCount)
    {
        return false;
    }
    bool hasLegacyRoads = true;
    if (plan.cityCores)
    {
        if (const auto *core = plan.cityCores->Find(Overworld::Cities()[size_t(city)].id);
            core && core->roads.empty())
        {
            hasLegacyRoads = false;
            if (city > 0 && core->lots.empty())
            {
                return false;
            }
        }
    }
    const auto &region = foundRegion ? *foundRegion : plan.Region(Overworld::Cities()[size_t(city)].id);
    if (!foundRegion && !within300(region.center.position))
    {
        return false;
    }
    auto relative = world::SurfaceGeometry::ToLocal(region.frame, point, planetRadius);
    auto center = Overworld::Cities()[size_t(city)].center;
    Vector2 query{center.x + float(relative.x / 2), center.y + float(relative.y / 2)};
    const auto start =
        escapeFrom ? world::SurfaceGeometry::ToLocal(region.frame, *escapeFrom, session.Planet().radiusMeters)
                   : relative;
    const Vector2 previous{center.x + float(start.x / 2), center.y + float(start.y / 2)};
    if (hasLegacyRoads)
    {
        for (size_t i = 0; i < state.residents.size(); ++i)
        {
            const auto &r = state.residents[i];
            if (!includePeople || r.cityIndex != city || r.health <= 0 ||
                (i == Overworld::kKainResidentSlot && game::GameLevels::Chapter().GetState().kainJoined))
            {
                continue;
            }
            if (Game::Distance(query, r.position) < .36f &&
                (!escapeFrom || Game::Distance(query, r.position) <= Game::Distance(previous, r.position)))
            {
                return true;
            }
        }
    }
    if (includePeople && city == 0)
    {
        for (auto legacy : {kLiaPosition, kMaraPosition, kCityKainPosition})
        {
            if (legacy.x == kLiaPosition.x && legacy.y == kLiaPosition.y && story::StoryArc::Get().IsRiaMissing())
            {
                continue;
            }
            if (Game::Get().SurfaceParty() &&
                ((legacy.x == kLiaPosition.x && legacy.y == kLiaPosition.y &&
                  Game::Get().SurfaceParty()->Joined(CompanionId::Ria)) ||
                 (legacy.x == kCityKainPosition.x && legacy.y == kCityKainPosition.y &&
                  Game::Get().SurfaceParty()->Joined(CompanionId::Kain))))
            {
                continue;
            }
            if (legacy.x == kCityKainPosition.x && legacy.y == kCityKainPosition.y &&
                !game::GameLevels::Chapter().GetState().kainJoined)
            {
                continue;
            }
            const auto placed = Point(session, city, legacy);
            const double gap = placed ? TG::Distance(planetRadius, point, *placed) : 100.;
            if (!CivicCombat::LandmarkDown(legacy) && gap < .72 &&
                (!escapeFrom || gap <= TG::Distance(planetRadius, *escapeFrom, *placed)))
            {
                return true;
            }
        }
    }
    if (!hasLegacyRoads)
    {
        return false;
    }
    for (const auto &car : traffic[size_t(city)].Vehicles())
    {
        if (Game::Distance(query, car.position) > 5)
            continue;
        const double elevation = traffic[size_t(city)].RenderElevation(size_t(&car - traffic[size_t(city)].Vehicles().data())) * 2;
        const auto *core = plan.cityCores ? plan.cityCores->Find(region.definition.id) : nullptr;
        const double surface = core ? core->elevationMeters : region.center.position.altitudeMeters;
        if (std::abs(point.altitudeMeters - surface - elevation) > 1.8)
            continue;
        const auto &mesh = models::ResourceAssets::Get(
            models::ModelLibrary::Get().vehicles[size_t(car.id % 4)].body.resourceId);
        auto delta = Sub(query, car.position);
        float c = std::cos(car.yaw), s = std::sin(car.yaw);
        if (std::fabs(delta.x * c + delta.y * s) < mesh.physicalSize.x * .5f + .16f &&
            std::fabs(-delta.x * s + delta.y * c) < mesh.physicalSize.y * .5f + .16f)
        {
            return true;
        }
    }
    return false;
}
} // namespace tutorial
