#include "stdafx.h"
#include "PlayerAircraft.h"
#include "Game.h"
#include "Overworld.h"
#include "Civic.h"
#include "Level.h"
#include "StoryArc.h"
#include "ResourceAssets.h"
#include "Profiler.h"
#include "Window.h"
#include <algorithm>
#include <cmath>

namespace tutorial
{
namespace
{
using G = world::SurfaceGeometry;
const models::ResourceMesh &Hull()
{
    return models::ResourceAssets::Get(
        models::ModelLibrary::Aircraft(models::AircraftType::Courier).resourceId);
}
double Approach(double current, double target, double change)
{
    return current + std::clamp(target - current, -change, change);
}
world::SurfacePoint HullSample(const world::SurfaceSession &s, const world::SurfacePoint &p, unsigned i)
{
    const double angle = i * G::Pi / 4;
    const double r = i == 8 ? 0 : PlayerAircraft::RadiusMeters();
    return G::FromLocal(G::Frame(p), {r * std::cos(angle), r * std::sin(angle), 0}, s.Planet().radiusMeters);
}
} // namespace
double PlayerAircraft::RadiusMeters()
{
    const auto &h = Hull();
    return 2 * std::hypot((std::max)(std::abs(h.minimum.x), std::abs(h.maximum.x)),
                          (std::max)(std::abs(h.minimum.y), std::abs(h.maximum.y)));
}
double PlayerAircraft::HeightMeters()
{
    return Hull().maximum.z * 2;
}
void PlayerAircraft::Stop()
{
    velocity = {};
    bank = 0;
    pitch = 0;
    yawSpeed = 0;
    landingRequested = false;
    landingAvailable = false;
    landingCheckSeconds = 0;
}
void PlayerAircraft::SetYaw(float yaw, const world::TangentFrame &origin)
{
    if (position)
    {
        const auto direction =
            G::TransformDirection({std::cos(yaw), std::sin(yaw), 0}, origin, G::Frame(*position));
        const auto frame = G::Frame(*position);
        heading = G::Unit({frame.right.x * direction.x + frame.forward.x * direction.y,
                           frame.right.y * direction.x + frame.forward.y * direction.y,
                           frame.right.z * direction.x + frame.forward.z * direction.y});
    }
}
float PlayerAircraft::Yaw(const world::TangentFrame &frame) const
{
    return float(std::atan2(G::Dot(heading, frame.forward), G::Dot(heading, frame.right)));
}
bool PlayerAircraft::Contains(const world::SurfaceSession &session, const world::SurfacePoint &point,
                              double padding) const
{
    if (!position ||
        G::Distance(session.Planet().radiusMeters, *position, point) > RadiusMeters() + padding + 1)
    {
        return false;
    }
    auto frame = G::Frame(*position);
    const auto local = G::ToLocal(frame, point, session.Planet().radiusMeters);
    const float yaw = Yaw(frame);
    const double x = local.x * std::cos(yaw) + local.y * std::sin(yaw);
    const double y = -local.x * std::sin(yaw) + local.y * std::cos(yaw);
    const auto &h = Hull();
    const double z = point.altitudeMeters - position->altitudeMeters;
    return x >= h.minimum.x * 2 - padding && x <= h.maximum.x * 2 + padding &&
           y >= h.minimum.y * 2 - padding && y <= h.maximum.y * 2 + padding &&
           z >= h.minimum.z * 2 - padding && z <= h.maximum.z * 2 + padding;
}
bool PlayerAircraftController::Occupied(const Game &g, const world::SurfacePoint &point, bool liftoff)
{
    profiling::Count(profiling::Counter::AircraftHullQueries);
    const auto &s = *g.surface;
    const double ground = s.Stream().Contact(point).heightMeters;
    // During vertical liftoff below 3 m AGL, do not let transient ground-level actors or curbs trap the craft
    // (solid structures/buildings/roofs are still enforced by SurfaceSession::Fly -> AirClear).
    const bool relaxGround = liftoff && point.altitudeMeters < ground + 3.;
    // Air traffic and ground vehicles use their real height; no infinite vertical collision columns.
    if (g.surfaceTraffic)
    {
        for (const auto &actor : g.surfaceTraffic->State().actors)
        {
            if ((!actor.collisionReady && !actor.airborne) || (relaxGround && !actor.airborne))
            {
                continue;
            }
            const auto &model =
                actor.airborne
                    ? models::ModelLibrary::Aircraft(
                          models::AircraftType((actor.id / 2) % size_t(models::AircraftType::Count)),
                          actor.id % 2 != 0)
                    : models::ModelLibrary::Get().vehicles[size_t(actor.id % 4)].body;
            const auto &mesh = models::ResourceAssets::Get(model.resourceId);
            const double base = actor.position.altitudeMeters + mesh.minimum.z * 2;
            const double height = (mesh.maximum.z - mesh.minimum.z) * 2;
            const double radius =
                2 * std::hypot((std::max)(std::abs(mesh.minimum.x), std::abs(mesh.maximum.x)),
                               (std::max)(std::abs(mesh.minimum.y), std::abs(mesh.maximum.y)));
            if (point.altitudeMeters < base + height &&
                point.altitudeMeters + PlayerAircraft::HeightMeters() > base &&
                G::Distance(s.Planet().radiusMeters, actor.position, point) <
                    PlayerAircraft::RadiusMeters() + radius)
            {
                return true;
            }
        }
    }
    if (!relaxGround && point.altitudeMeters < ground + 3)
    {
        const double clearance = PlayerAircraft::RadiusMeters() + .4;
        if ((g.surfaceParty && g.surfaceParty->Blocked(point, clearance)) ||
            (g.surfaceCommunity && g.surfaceCommunity->Blocked(point, clearance)) ||
            PlanetSecurity::OfficerBlocked(point, clearance))
        {
            return true;
        }
        if (g.surfaceCities)
        {
            for (const auto &resident : g.state.residents)
            {
                const auto p = g.surfaceCities->Point(s, resident.cityIndex, resident.position);
                if (resident.health > 0 && p && G::Distance(s.Planet().radiusMeters, *p, point) < clearance)
                {
                    return true;
                }
            }
        }
    }
    if (!relaxGround)
    {
        for (unsigned i = 0; i <= 8; ++i)
        {
            auto p = HullSample(s, point, i);
            const double sampleGround = s.Stream().Contact(p).heightMeters;
            if (point.altitudeMeters > sampleGround + 3)
            {
                continue;
            }
            p.altitudeMeters = sampleGround;
            if (!g.SurfaceLandingClear(p, -1, false, true) || PlanetSecurity::OfficerBlocked(p, .4))
            {
                return true;
            }
        }
    }
    return false;
}
std::optional<double> PlayerAircraftController::LandingHeight(const Game &g, const world::SurfacePoint &point)
{
    double low = 1e30, high = -1e30;
    for (unsigned i = 0; i <= 8; ++i)
    {
        auto p = HullSample(*g.surface, point, i);
        const auto contact = g.surface->Stream().Contact(p);
        p.altitudeMeters = contact.heightMeters;
        if (!contact.land || contact.slope > .24 || !g.SurfaceLandingClear(p, -1, false, true))
        {
            return std::nullopt;
        }
        low = (std::min)(low, contact.heightMeters);
        high = (std::max)(high, contact.heightMeters);
    }
    auto p = point;
    p.altitudeMeters = high + .08;
    if (high - low > .65 ||
        !g.surface->AirClear(p, PlayerAircraft::RadiusMeters(), PlayerAircraft::HeightMeters()) ||
        Occupied(g, p))
    {
        return std::nullopt;
    }
    return high + .08;
}
bool PlayerAircraftController::Nearby(const Game &g)
{
    const auto &a = g.state.aircraft;
    return g.surface && g.surface->Ready() && a.position && a.health > 0 && a.grounded &&
           std::abs(a.position->altitudeMeters - g.surface->Pose().origin.altitudeMeters) < 1.3 &&
           G::Distance(g.surface->Planet().radiusMeters, *a.position, g.surface->Pose().origin) <
               PlayerAircraft::RadiusMeters() + 1.5;
}
bool PlayerAircraftController::CanLand(const Game &g)
{
    const auto &a = g.state.aircraft;
    if (!g.surface || !g.surface->Ready() || !a.position || !a.mounted || a.grounded || a.health <= 0 ||
        std::hypot(a.velocity.x, a.velocity.y) > 2)
    {
        return false;
    }
    const auto landing = LandingHeight(g, *a.position);
    if (!landing)
    {
        return false;
    }
    // Cover the entire descent with overlapping vertical hulls so bridges and overhangs
    // cannot offer a landing prompt for ground that the craft cannot reach.
    const double height = PlayerAircraft::HeightMeters();
    const double step = (std::max)(.1, 16 - height);
    for (double altitude = *landing; altitude <= a.position->altitudeMeters; altitude += step)
    {
        auto base = *a.position;
        base.altitudeMeters = altitude;
        if (!g.surface->AirClear(base, PlayerAircraft::RadiusMeters(),
                                 (std::min)(16., a.position->altitudeMeters - altitude + height)))
        {
            return false;
        }
    }
    return true;
}
bool PlayerAircraftController::Exit(Game &g)
{
    auto &a = g.state.aircraft;
    if (!a.position || !a.grounded)
    {
        return false;
    }
    const auto center = g.surface->Local(*a.position);
    // Two passes: strict clearance first, then relax transient NPC/officer/traffic checks so a landed
    // player can never get soft-locked inside the aircraft.
    for (int pass = 0; pass < 2; ++pass)
    {
        const bool strict = (pass == 0);
        const double maxElevDiff = strict ? .75 : 1.35;
        for (double ring : {PlayerAircraft::RadiusMeters() + .85, PlayerAircraft::RadiusMeters() + 1.85})
        {
            for (unsigned i = 0; i < 16; ++i)
            {
                const double ang = i * (G::Pi / 8.);
                auto p = G::FromLocal(G::Frame(*a.position), {ring * std::cos(ang), ring * std::sin(ang), 0},
                                      g.surface->Planet().radiusMeters);
                const auto contact = g.surface->Stream().Contact(p);
                p.altitudeMeters = contact.heightMeters;
                if (!contact.land || std::abs(p.altitudeMeters - a.position->altitudeMeters) > maxElevDiff)
                {
                    continue;
                }
                if (strict)
                {
                    if (!g.SurfaceLandingClear(p, -1) || PlanetSecurity::OfficerBlocked(p, .32))
                    {
                        continue;
                    }
                }
                else if (!g.surface->LandingClear(p, .32))
                {
                    continue;
                }
                const auto local = g.surface->Local(p);
                bool clear = true;
                for (unsigned step = 1; step <= 16; ++step)
                {
                    const double t = double(step) / 16;
                    auto probe = g.surface->PointAt(center.x + (local.x - center.x) * t,
                                                    center.y + (local.y - center.y) * t);
                    if (strict)
                    {
                        clear = clear && g.SurfaceLandingClear(probe, -1, false, true) &&
                                !PlanetSecurity::OfficerBlocked(probe, .32);
                    }
                    else
                    {
                        clear = clear && g.surface->LandingClear(probe, .32);
                    }
                }
                if (!clear || !g.surface->RestorePose(G::Frame(p), g.surface->Origin(), false))
                {
                    continue;
                }
                a.mounted = false;
                g.state.StopMotion();
                g.state.playerPosition = {float(local.x / 2), float(local.y / 2)};
                profiling::Count(profiling::Counter::AircraftExits);
                return true;
            }
        }
    }
    return false;
}
void PlayerAircraftController::Interact(Game &g)
{
    auto &a = g.state.aircraft;
    if (a.mounted)
    {
        if (!a.grounded)
        {
            const double groundH = (std::max)(world::PlanetTerrain::SeaLevelMeters,
                                              g.surface->Stream().Contact(*a.position).heightMeters);
            const double agl = (std::max)(0., a.position->altitudeMeters - groundH);
            if (!a.landingRequested && agl < .35 && std::hypot(a.velocity.x, a.velocity.y) < 1.0 && CanLand(g))
            {
                a.grounded = true;
                a.Stop();
                if (!Exit(g))
                {
                    g.ShowNotice("기체 주변의 하차 공간이 막혀 있습니다.");
                }
                return;
            }
            if (a.landingRequested)
            {
                a.landingRequested = false;
                g.ShowNotice("착륙을 취소했습니다.");
            }
            else if (CanLand(g))
            {
                a.landingRequested = true;
                g.ShowNotice("착륙합니다. E로 취소할 수 있습니다.");
            }
            a.landingAvailable = false;
            a.landingCheckSeconds = 0;
        }
        else if (!Exit(g))
        {
            g.ShowNotice("기체 주변의 하차 공간이 막혀 있습니다.");
        }
        return;
    }
    if (g.state.Mounted() || !Nearby(g))
    {
        return;
    }
    // Validate every part of the approach; native hull entry itself is intentional.
    const auto start = g.surface->Pose().origin;
    const auto offset = g.surface->Local(*a.position);
    const auto from = g.surface->Local(start);
    for (unsigned i = 1; i <= 16; ++i)
    {
        const double t = double(i) / 16;
        auto p = g.surface->PointAt(from.x + (offset.x - from.x) * t, from.y + (offset.y - from.y) * t);
        if (!g.SurfaceLandingClear(p, -1, false, true))
        {
            g.ShowNotice("기체로 접근하는 통로가 막혀 있습니다.");
            return;
        }
    }
    if (!g.surface->RestorePose(G::Frame(*a.position), g.surface->Origin(), false))
    {
        return;
    }
    g.state.StopMotion();
    a.mounted = true;
    g.state.facingYaw = a.Yaw(g.surface->Origin());
    g.state.playerPosition = {float(offset.x / 2), float(offset.y / 2)};
    g.state.mouseAiming = g.state.mouseFiring = false;
    profiling::Count(profiling::Counter::AircraftBoardings);
    g.ShowNotice("공용 비행체 탑승 · Space 상승 · C 하강 · W/S 이동 · A/D 조향 · X 제동 · 착륙 가능 시 E");
}
void PlayerAircraftController::Drive(Game &g, float dt)
{
    profiling::Scope timer(profiling::Timer::PlayerAircraft);
    auto &a = g.state.aircraft;
    if (!a.mounted || a.health <= 0 || !a.position)
    {
        return;
    }
    const auto &keys = g.state.pressedKeys;
    const bool wasGrounded = a.grounded;
    if (a.grounded)
    {
        // Settle landing gear spring-damper smoothly while parked on the pad.
        const float safeDt = (std::min)(dt, .05f);
        const float acc = -58.f * a.landingCompression - 10.5f * a.landingCompressionVel;
        a.landingCompressionVel += acc * safeDt;
        a.landingCompression = std::clamp(a.landingCompression + a.landingCompressionVel * safeDt, -.32f, .12f);
        a.pitch *= std::exp(-8.f * safeDt);
        a.bank *= std::exp(-8.f * safeDt);
        a.yawSpeed = 0.f;
        if (!keys[' '])
        {
            return;
        }
        a.grounded = false;
        a.landingCompressionVel = .8f;
    }
    else
    {
        const float safeDt = (std::min)(dt, .05f);
        a.landingCompression *= std::exp(-10.f * safeDt);
        a.landingCompressionVel *= std::exp(-10.f * safeDt);
    }
    const double steering = double(keys['d']) - double(keys['a']);
    const float targetYawRate = float(steering * 1.32);
    a.yawSpeed += (targetYawRate - a.yawSpeed) * (1.f - std::exp(-9.5f * dt));
    const float yaw = a.Yaw(g.surface->Origin()) + a.yawSpeed * dt;
    auto landing = (a.landingRequested || keys['c']) ? LandingHeight(g, *a.position) : std::nullopt;
    if (a.landingRequested && !landing)
    {
        a.landingRequested = false;
        a.landingAvailable = false;
        a.velocity.z = 0;
    }
    const double groundHeight = (std::max)(world::PlanetTerrain::SeaLevelMeters,
                                           g.surface->Stream().Contact(*a.position).heightMeters);
    const double agl = (std::max)(0., a.position->altitudeMeters - groundHeight);
    const bool cruiseHeld = keys[platform::SprintKey] != 0;
    // Scale cruise ceiling smoothly with altitude so low-altitude city flight remains precise (42 m/s)
    // while high-altitude regional/continental flight reaches 140 m/s (~504 km/h).
    const double cruiseFactor = std::clamp((agl - 18.) / 62., 0., 1.);
    const double forwardSpeed = cruiseHeld ? (42. + 98. * cruiseFactor) : 42.;
    const double target =
        a.landingRequested || keys['x'] || keys['w'] == keys['s'] ? 0 : keys['w'] ? forwardSpeed : -10;
    const double accelRate = (keys['x'] || a.landingRequested) ? 38. : (cruiseHeld && agl > 18. ? 42. : 18.);
    const double cy = std::cos(yaw), sy = std::sin(yaw);
    const double prevAlong = a.velocity.x * cy + a.velocity.y * sy;
    const double prevLateral = -a.velocity.x * sy + a.velocity.y * cy;
    const double along = Approach(prevAlong, target, accelRate * dt);
    // Aerodynamic side-drag preserves sweeping turn drift inertia instead of snapping onto rails.
    const double lateralDrag = (keys['x'] || a.landingRequested) ? 7.5 : 3.4;
    const double lateral = prevLateral * std::exp(-lateralDrag * dt);
    if (std::abs(along) > 2)
    {
        a.landingAvailable = false;
    }
    a.velocity.x = along * cy - lateral * sy;
    a.velocity.y = along * sy + lateral * cy;
    double vertical = (double(keys[' ']) - double(keys['c'])) * 16;
    if (a.landingRequested)
    {
        if (landing && std::abs(along) < 1.5)
        {
            // Match manual C descent speed (-16 m/s) and taper gently in the final 6 m for smooth touchdown.
            const double distToPad = (std::max)(0., a.position->altitudeMeters - *landing);
            vertical = std::clamp(-(4.5 + distToPad * 1.9), -16., -4.5);
        }
        else
        {
            vertical = 0;
        }
    }
    if (agl >= PlayerAircraft::MaxHeightMeters && vertical > 0)
    {
        vertical = 0;
    }
    a.velocity.z = Approach(a.velocity.z, vertical, 28 * dt);
    if (landing && a.velocity.z < 0)
    {
        a.velocity.z =
            (std::max)(a.velocity.z, (*landing - a.position->altitudeMeters) / (std::max)(.001f, dt));
    }
    const bool liftingOff = wasGrounded || (a.velocity.z > 0. && agl < 3.);
    const auto beforeOrigin = g.surface->Pose().origin;
    const world::Vector3d reqMove{a.velocity.x * dt, a.velocity.y * dt, a.velocity.z * dt};
    if (!g.surface->Fly(reqMove,
                        PlayerAircraft::RadiusMeters(), PlayerAircraft::HeightMeters(),
                        [&](const auto &p) { return Occupied(g, p, liftingOff); }))
    {
        const auto &reached = g.surface->Pose().origin;
        const bool leftPad = G::Distance(g.surface->Planet().radiusMeters, *a.position, reached) > .01 ||
                             std::abs(a.position->altitudeMeters - reached.altitudeMeters) > .01;
        if (wasGrounded && !leftPad)
        {
            a.grounded = true;
            a.Stop();
            g.ShowNotice("상공 장애물로 이륙할 수 없습니다. E로 하차할 수 있습니다.");
            return;
        }
        if (a.landingRequested)
        {
            a.landingRequested = false;
            a.landingAvailable = false;
            g.ShowNotice("착륙 경로가 막혀 착륙을 중단했습니다.");
        }
        const double speed = std::sqrt(G::Dot(a.velocity, a.velocity));
        if (speed > 8)
        {
            a.health = (std::max)(0, a.health - int((speed - 8) * 1.5));
            g.state.AddCameraImpulse({float(-a.velocity.x * .018), float(-a.velocity.y * .018)},
                                     Game::Clamp(float(speed / 32.), .26f, .96f));
        }
        else if (speed > 3.5)
        {
            g.state.AddCameraImpulse({float(-a.velocity.x * .012), float(-a.velocity.y * .012)},
                                     Game::Clamp(float(speed / 28.), .08f, .24f));
        }
        // Preserve tangential velocity along the sliding axes while gently rebounding the blocked axis.
        const auto actualDelta = G::ToLocal(g.surface->Origin(), reached, g.surface->Planet().radiusMeters);
        const auto beforeDelta = G::ToLocal(g.surface->Origin(), beforeOrigin, g.surface->Planet().radiusMeters);
        const double movedX = actualDelta.x - beforeDelta.x;
        const double movedY = actualDelta.y - beforeDelta.y;
        const double movedZ = reached.altitudeMeters - beforeOrigin.altitudeMeters;
        const double reqH = std::hypot(reqMove.x, reqMove.y);
        const double actH = std::hypot(movedX, movedY);
        if (reqH > .01 && actH < reqH * .75)
        {
            const double bx = reqMove.x - movedX, by = reqMove.y - movedY;
            const double bLen = std::hypot(bx, by);
            if (bLen > 1e-4)
            {
                const double nx = bx / bLen, ny = by / bLen;
                const double vn = a.velocity.x * nx + a.velocity.y * ny;
                if (vn > 0.)
                {
                    a.velocity.x -= nx * vn * 1.25;
                    a.velocity.y -= ny * vn * 1.25;
                }
            }
            else
            {
                a.velocity.x *= -.25;
                a.velocity.y *= -.25;
            }
        }
        if (std::abs(reqMove.z) > .01 && std::abs(movedZ) < std::abs(reqMove.z) * .75)
        {
            a.velocity.z = reqMove.z < 0 ? (std::max)(0., -a.velocity.z * .22) : (std::min)(0., -a.velocity.z * .22);
        }
        profiling::Count(profiling::Counter::AircraftContacts);
    }
    a.position = g.surface->Pose().origin;
    a.SetYaw(yaw, g.surface->Origin());
    const float accelLong = dt > 1e-4f ? float((along - prevAlong) / dt) : 0.f;
    // Negative pitch lifts nose up (climbing / airbrake flare); positive pitch tips nose down (forward thrust).
    const float targetPitch =
        std::clamp(float(-a.velocity.z * .014) + std::clamp(accelLong * .0045f, -.12f, .12f) -
                       (keys['x'] && along > 3. ? .10f : 0.f),
                   -.24f, .24f);
    a.pitch += (targetPitch - a.pitch) * (1.f - std::exp(-6.5f * dt));
    const float turnRatio = float(std::clamp(std::abs(along) / 18., 0., 1.));
    const float targetBank = float(-a.yawSpeed * .28f * turnRatio) - float(std::clamp(lateral * .012, -.14, .14));
    a.bank += (std::clamp(targetBank, -.42f, .42f) - a.bank) * (1.f - std::exp(-6.5f * dt));
    if (std::abs(a.bank) > .001f || std::abs(a.pitch) > .001f)
    {
        // The flight sweep uses an upright hull. Keep the rolled/pitched model within its lower clearance.
        const double radius = PlayerAircraft::RadiusMeters();
        double clearance = radius;
        for (unsigned i = 0; i <= 8; ++i)
        {
            const auto sample = HullSample(*g.surface, *a.position, i);
            const double floor = (std::max)(world::PlanetTerrain::SeaLevelMeters,
                                            g.surface->Stream().Contact(sample).heightMeters);
            clearance = (std::min)(clearance, a.position->altitudeMeters - floor);
        }
        const float limit = float(std::asin(std::clamp(clearance / radius, 0., 1.)));
        a.bank = std::clamp(a.bank, -limit, limit);
        a.pitch = std::clamp(a.pitch, -limit * .8f, limit * .8f);
    }
    g.state.facingYaw = yaw;
    g.state.playerMotion.mobility.Update(dt, {}, yaw, false, false, false, false);
    if (landing && std::abs(along) < .5 && (landing = LandingHeight(g, *a.position)) &&
        std::abs(a.position->altitudeMeters - *landing) < .15)
    {
        const float impactVz = float(std::abs(a.velocity.z));
        a.grounded = true;
        a.Stop();
        a.landingCompressionVel = -std::clamp(impactVz * .18f, .35f, 1.85f);
        g.state.AddCameraImpulse({0.f, .04f}, std::clamp(impactVz * .03f, .08f, .32f));
        if (g.surfaceParty)
        {
            const auto &m = g.surfaceParty->State().members;
            g.surfaceParty->Arrive(
                {m[0].joined && m[0].combat.health > 0 && !story::StoryArc::Get().IsRiaMissing(),
                 m[1].joined && m[1].combat.health > 0});
        }
        profiling::Count(profiling::Counter::AircraftLandings);
        g.ShowNotice("착륙했습니다. E로 하차하거나 Space로 이륙하세요.");
    }
}
void PlayerAircraftController::Update(Game &g, float dt)
{
    profiling::Scope timer(profiling::Timer::PlayerAircraft);
    auto &a = g.state.aircraft;
    if (a.position)
    {
        if (a.health > 0)
        {
            a.landingCheckSeconds -= dt;
            if (!a.mounted || a.grounded || std::hypot(a.velocity.x, a.velocity.y) > 2)
            {
                a.landingAvailable = false;
                a.landingCheckSeconds = 0;
            }
            else if (a.landingCheckSeconds <= 0)
            {
                a.landingAvailable = CanLand(g);
                a.landingCheckSeconds = .2f;
            }
            return;
        }
        a.Stop();
        if (!a.grounded)
        {
            const double floorHeight = g.surface->Stream().Contact(*a.position).heightMeters;
            const double previousAlt = a.position->altitudeMeters;
            const float preImpactSpeed = a.fallSpeed + 12.f * dt;
            const double nextAlt = VehicleWreck::Fall(previousAlt, a.fallSpeed, floorHeight, 12., dt);
            const double drop = (std::max)(0., previousAlt - nextAlt);
            if (a.mounted)
            {
                a.grounded = !g.surface->Fly({0, 0, -drop}, PlayerAircraft::RadiusMeters(),
                                             PlayerAircraft::HeightMeters()) ||
                             nextAlt <= floorHeight + .05;
                a.position = g.surface->Pose().origin;
            }
            else
            {
                const unsigned steps = (std::max)(1u, unsigned(std::ceil(drop / .4)));
                for (unsigned i = 0; i < steps; ++i)
                {
                    auto next = *a.position;
                    next.altitudeMeters -= drop / steps;
                    if (next.altitudeMeters <= floorHeight + .05 ||
                        !g.surface->AirClear(next, PlayerAircraft::RadiusMeters(),
                                             PlayerAircraft::HeightMeters()))
                    {
                        a.grounded = true;
                        break;
                    }
                    a.position = next;
                }
            }
            if (!a.grounded)
            {
                return;
            }
            profiling::Count(profiling::Counter::AircraftCrashes);
            // Crash blast radius damages nearby units on hard impact (use preImpactSpeed since Fall zeroes fallSpeed).
            if (preImpactSpeed > 6.f && a.position)
            {
                const double dist = G::Distance(g.surface->Planet().radiusMeters, *a.position, g.surface->Pose().origin);
                if (dist < 75.0)
                {
                    const float prox = float(1.0 - dist / 75.0);
                    g.state.AddCameraImpulse({0.f, .14f * prox},
                                             Game::Clamp(preImpactSpeed * .06f * prox + .25f * prox, .18f, 1.0f));
                }
                const auto impactLocal = PlanetSecurity::Local(*a.position);
                const float impactZ = PlanetSecurity::Elevation(*a.position) + .5f;
                for (int ring = 0; ring < 8; ++ring)
                {
                    const float angle = ring * float(G::Pi / 4.);
                    PlanetSecurity::Hit({impactLocal.x + std::cos(angle) * 2.5f,
                                         impactLocal.y + std::sin(angle) * 2.5f, impactZ},
                                        45, true);
                }
                g.ShowNotice("비행체 추락 폭발 / 주변 충격 피해가 발생했습니다!");
            }
        }
        if (a.mounted)
        {
            if (!Exit(g))
            {
                a.mounted = false;
                game::GameLevels::Mine().GetState().player.health = 0;
                HospitalRecovery::Begin();
            }
            return;
        }
        a.wreckSeconds += dt;
        const bool hidden =
            G::Distance(g.surface->Planet().radiusMeters, *a.position, g.surface->Pose().origin) > 300;
        if (VehicleWreck::ShouldRetire(a.wreckSeconds, hidden, a.grounded, VehicleWreck::WorldCleanupSeconds))
        {
            a = {};
            a.spawnRetry = 3;
        }
        return;
    }
    if (!g.IsAircraftUnlocked() || g.state.IsInsideAny() || g.IsSurfaceMine() || (a.spawnRetry -= dt) > 0)
    {
        return;
    }
    a.spawnRetry = 1;
    const auto plan = g.surface->Stream().Snapshot()->planet;
    const auto hero = g.surface->Pose().origin;
    const double planetR = g.surface->Planet().radiusMeters;
    // 1. Prefer dedicated public aircraft boarding pads (Halo, Frontier, N-0 Outskirts) within 160m.
    auto findRegion = [&](std::string_view id) -> const world::GeneratedRegion * {
        for (const auto &reg : plan->regions)
        {
            if (reg.definition.id == id)
            {
                return &reg;
            }
        }
        return nullptr;
    };
    std::vector<world::SurfacePoint> dedicatedPads;
    if (plan->cityCores)
    {
        for (const auto &city : plan->cityCores->cities)
        {
            const auto *reg = findRegion(city.regionId);
            if (!reg || reg->center.space != world::SpaceKind::Surface)
            {
                continue;
            }
            for (const auto &lot : city.lots)
            {
                if (lot.id != "public_helipad")
                {
                    continue;
                }
                const auto resolved = city.resolvedLots.find(lot.id);
                const auto local = resolved != city.resolvedLots.end() ? resolved->second : lot.positionMeters;
                dedicatedPads.push_back(G::FromLocal(reg->frame, local, planetR));
            }
        }
    }
    if (const auto *n0 = findRegion("n0_outskirts"); n0 && n0->center.space == world::SpaceKind::Surface)
    {
        dedicatedPads.push_back(G::FromLocal(G::Frame(n0->access.position), {-15.0, 6.0, 0.0}, planetR));
    }
    for (const auto &pad : dedicatedPads)
    {
        if (G::Distance(planetR, pad, hero) > 160.)
        {
            continue;
        }
        // Try pad dead-center first, then slight offsets if the player is standing directly on center.
        constexpr std::array<std::pair<double, double>, 5> padOffsets = {
            {{0., 0.}, {3.2, 0.}, {-3.2, 0.}, {0., 3.2}, {0., -3.2}}};
        for (const auto &[ox, oy] : padOffsets)
        {
            auto candidate = G::FromLocal(G::Frame(pad), {ox, oy, 0.}, planetR);
            if (G::Distance(planetR, candidate, hero) < PlayerAircraft::RadiusMeters() + .8)
            {
                continue;
            }
            if (auto height = LandingHeight(g, candidate))
            {
                candidate.altitudeMeters = *height;
                a.position = candidate;
                a.SetYaw(0, g.surface->Origin());
                return;
            }
        }
    }
    std::optional<world::SurfacePoint> anchor;
    if (g.IsStoryWorld() && g.surfaceCities)
    {
        const auto homeAnchor = g.surfaceCities->Point(*g.surface, 0, kHomeDoor);
        if (homeAnchor && G::Distance(planetR, *homeAnchor, hero) <= 100)
        {
            anchor = homeAnchor;
        }
    }
    if (!anchor)
    {
        for (const auto &reg : plan->regions)
        {
            if (reg.center.space != world::SpaceKind::Surface ||
                (reg.definition.kind != world::RegionKind::Settlement &&
                 reg.definition.id != "landing_zone" && reg.definition.id != "frontier" &&
                 reg.definition.id != "n0_outskirts"))
            {
                continue;
            }
            if (G::Distance(planetR, reg.access.position, hero) <= 135)
            {
                anchor = reg.access.position;
                break;
            }
        }
    }
    if (!anchor)
    {
        return;
    }
    // 2. Fallback off-road search: reject roads and intersections on pass 0 so aircraft never parks in traffic.
    std::vector<world::SurfaceIntersection> nearbyJuncs;
    const auto nearbyStreets = world::ContentLayout::NearbyStreets(*plan, *anchor, 95., nearbyJuncs);
    const double hullPad = PlayerAircraft::RadiusMeters() + 1.2;
    auto onRoad = [&](const world::SurfacePoint &cand) -> bool {
        const auto cf = G::Frame(cand);
        for (const auto &inter : nearbyJuncs)
        {
            if (G::Distance(planetR, cand, inter.center) < inter.radiusMeters + hullPad)
            {
                return true;
            }
        }
        for (const auto &street : nearbyStreets)
        {
            if (street.points.size() < 2)
            {
                continue;
            }
            const double halfW = (std::max)(street.widthMeters, street.startWidthMeters) * .5 +
                                 street.sidewalkMeters + hullPad;
            for (size_t k = 1; k < street.points.size(); ++k)
            {
                const auto aPt = G::ToLocal(cf, street.points[k - 1], planetR);
                const auto bPt = G::ToLocal(cf, street.points[k], planetR);
                const double dx = bPt.x - aPt.x, dy = bPt.y - aPt.y;
                const double len2 = dx * dx + dy * dy;
                const double t = len2 > 1e-6 ? std::clamp(-(aPt.x * dx + aPt.y * dy) / len2, 0., 1.) : 0.;
                if (std::hypot(aPt.x + dx * t, aPt.y + dy * t) < halfW)
                {
                    return true;
                }
            }
        }
        return false;
    };
    for (int pass = 0; pass < 2; ++pass)
    {
        for (double distance : {16., 24., 32., 40., 48., 56., 64.})
        {
            // Try diagonal off-road corners first so the aircraft parks beside intersections rather than on roads.
            for (unsigned i : {1u, 3u, 5u, 7u, 0u, 2u, 4u, 6u})
            {
                auto candidate =
                    G::FromLocal(G::Frame(*anchor),
                                 {distance * std::cos(i * G::Pi / 4), distance * std::sin(i * G::Pi / 4), 0},
                                 planetR);
                if (G::Distance(planetR, candidate, hero) < PlayerAircraft::RadiusMeters() + 1)
                {
                    continue;
                }
                if (pass == 0 && onRoad(candidate))
                {
                    continue;
                }
                if (auto height = LandingHeight(g, candidate))
                {
                    candidate.altitudeMeters = *height;
                    a.position = candidate;
                    a.SetYaw(0, g.surface->Origin());
                    return;
                }
            }
        }
    }
}
} // namespace tutorial
