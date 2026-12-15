#include "stdafx.h"
#include "StoryArc.h"
#include "Civic.h"
#include "Level.h"
#include "ModelLibrary.h"
#include "Overworld.h"
#include "PlayerCombat.h"
#include "Weapon.h"
#include <algorithm>
#include <cmath>

namespace story
{
namespace
{
using namespace tutorial;

constexpr float kPi = 3.14159265f;

float WrapAngle(float a)
{
    while (a > kPi)
    {
        a -= 2.f * kPi;
    }
    while (a < -kPi)
    {
        a += 2.f * kPi;
    }
    return a;
}

bool CircleIntersectsRect(Vector2 c, float r, Vector2 mn, Vector2 mx)
{
    const float cx = Game::Clamp(c.x, mn.x, mx.x);
    const float cy = Game::Clamp(c.y, mn.y, mx.y);
    const float dx = c.x - cx;
    const float dy = c.y - cy;
    return dx * dx + dy * dy < r * r;
}

bool SegmentIntersectsRect(Vector2 a, Vector2 b, Vector2 mn, Vector2 mx)
{
    float tmin = 0.f;
    float tmax = 1.f;
    const float dx = b.x - a.x;
    const float dy = b.y - a.y;
    auto clip = [&](float p, float q) {
        if (std::fabs(p) < 1e-6f)
        {
            return q >= 0.f;
        }
        const float r = q / p;
        if (p < 0.f)
        {
            if (r > tmax)
            {
                return false;
            }
            if (r > tmin)
            {
                tmin = r;
            }
        }
        else
        {
            if (r < tmin)
            {
                return false;
            }
            if (r < tmax)
            {
                tmax = r;
            }
        }
        return true;
    };
    return clip(-dx, a.x - mn.x) && clip(dx, mx.x - a.x) && clip(-dy, a.y - mn.y) && clip(dy, mx.y - a.y);
}

const char *kSurvivorNames[3] = {"윤서진 · 탐사 통신관", "강도현 · 선임 측량사", "박민재 · 현장 정비원"};
} // namespace

bool StoryArcState::IsDefaultClean() const
{
    return !saga.floats && !saga.bearings && !saga.pumps && !saga.manifests && !saga.detected &&
           !saga.glyphs && !saga.legs && saga.defeated == std::array<unsigned, 6>{} &&
           cityPhase == CityPhase::Normal && riaStatus == RiaStatus::Available && kainChoice == KainChoice::None &&
           evacPriority == EvacuationPriority::None && !returnBeaconPlaced && stabilizedPylons == 0 &&
           !surveyStationInvestigated && !oldCampInvestigated && !kainRetreatRevealed && relaySwitchesRestored == 0 &&
           !veilHypothesisFound && !observatoryDocsFound && !chapter2Reported && !chapter3Committed &&
           cutoffRelaysDisabled == 0 && !cutoffEchoTriggered && !evacRouteSecured && !evacSideRescueDone &&
           !evacCommsConnected && !haloEvacuationComplete && !outerControlChecked && !gateEntryReached &&
           !proofMarkerRead && !proofLiveQuestion && !proofInstrumentGap && !missingExpeditionConfirmedAlive &&
           !boundaryTestDone && !chapter3Complete &&
           survivors[0] == SurvivorStatus::Inside && survivors[1] == SurvivorStatus::Inside &&
           survivors[2] == SurvivorStatus::Inside && !allSurvivorsReceived && !controlPointsDisabled[0] &&
           !controlPointsDisabled[1] && couplingsDestroyed == 0 && !coreStopped && !returnConfirmed &&
           !sectorLossTriggered && !safetyLineChecked && !supportLogsRecovered && !missingFiled && !chapter4Complete &&
           !epilogueShelterVisited && !epilogueClinicVisited && !epilogueWorkshopVisited && !epilogueRecoveryTaskDone &&
           !epilogueDaySkipped && !nereusSignalReceived && !surveySensorsInspected && !sideEmergencyGridReady &&
           !sideMissingBelongingsDelivered && !ch2BrinaArrived && !ch2BuoyRepaired && !ch2CableScanned &&
           !ch2SeraJoined && !ch2HaloReefFound && !ch2LampSerialChecked && !ch2OrinJoined && !ch2N4VoiceVerified &&
           !ch2HardlinersDefeated && ch2ChannelChoice == NereusChannelChoice::None && !ch2OrinDefected &&
           !chapter2NereusComplete && !ch3SolisArrived && !ch3PortInfiltrated && !ch3VeraJoined &&
           !ch3UnnamedDescended && !ch3ArchiveDecoded && !ch3AnchorVoiceTriggered && !ch3OrinConfronted &&
           !ch3SkyClimaxSeen && sagaEnding == SagaEnding::None && !chapter3ArkaComplete &&
           !personalKainRollCallDone && !personalSeraLighthouseDone && !personalOrinFootnotesDone &&
           !personalVera47ShipsDone && activeZone == OperationZone::None && resumeZone == OperationZone::None;
}

StoryArc &StoryArc::Get()
{
    static StoryArc instance;
    return instance;
}

void StoryArc::Reset()
{
    state = {};
}

bool StoryArc::IsActTwoUnlocked() const
{
    const auto &ch = game::GameLevels::Chapter().GetState();
    return (ch.recordsCompared && ch.waterwayUnlocked) || IsChapterTwoUnlocked() ||
           IsChapterThreeUnlocked() || state.chapter2Reported || state.chapter3Committed ||
           state.chapter3Complete || state.chapter4Complete;
}

bool StoryArc::IsPostActOneArcActive() const
{
    return IsActTwoUnlocked() && !state.chapter3ArkaComplete;
}

bool StoryArc::IsStandaloneInteriorActive() const
{
    if (!IsActive())
    {
        return false;
    }
    return !IsOutdoorZone(state.activeZone) || !Game::Get().GetState().surfaceExploration;
}

bool StoryArc::IsOutdoorSurfaceActive() const
{
    return IsActive() && IsOutdoorZone(state.activeZone) && Game::Get().GetState().surfaceExploration;
}

OperationZone StoryArc::ExpectedOutdoorZone() const
{
    const auto &g = Game::Get();
    if (g.Surface() && g.Surface()->Ready())
    {
        const auto &pid = g.Surface()->Planet().id;
        if (pid == "nereus" || pid == "arka")
        {
            const bool sea = pid == "nereus";
            if (sea ? !state.nereusSignalReceived : !state.chapter2NereusComplete) return OperationZone::None;
            const auto first = sea ? OperationZone::BrinaHarbor : OperationZone::SolisPort;
            const auto next = sea ? OperationZone::N4HaloReef : OperationZone::UnnamedN00;
            if (!(sea ? state.ch2SeraJoined : state.ch3UnnamedDescended)) return first;
            const auto snap = g.Surface()->Stream().Snapshot();
            if (snap && snap->planet)
            {
                const auto &terrain = snap->planet->terrain;
                if (const auto *district = terrain.District(sea ? "brina" : "solis"))
                    if (world::SurfaceGeometry::Distance(terrain.Planet().radiusMeters,
                            g.Surface()->Pose().origin, district->frame.origin) < 235.) return first;
            }
            return next;
        }
        if (!g.IsStoryWorld())
        {
            return OperationZone::None;
        }
    }
    if (!IsActTwoUnlocked() || state.sectorLossTriggered || state.chapter4Complete)
    {
        return OperationZone::None;
    }
    // The "prepare" choice leaves the waterway open for unfinished companion work.
    if (!state.chapter3Committed && (!state.chapter2Reported || !state.sideEmergencyGridReady ||
                                     !state.sideMissingBelongingsDelivered))
    {
        return OperationZone::Waterway;
    }
    if (state.chapter3Committed && !state.cutoffEchoTriggered)
    {
        return OperationZone::CutoffFacility;
    }
    if (state.cutoffEchoTriggered && !state.haloEvacuationComplete)
    {
        return OperationZone::HaloEvacuation;
    }
    if (state.haloEvacuationComplete)
    {
        // Keep OuterControl active through Act 4 until sectorLossTriggered so GateCore medevac never vanishes.
        return OperationZone::OuterControl;
    }
    return OperationZone::None;
}

namespace
{
struct OutdoorAnchor
{
    world::TangentFrame frame;
    Vector2 zoneOrigin = {6.5f, 22.f};
    double offsetEastMeters = 14.0;
    double offsetNorthMeters = 0.0;
    double radiusMeters = 0.0;
};

std::optional<OutdoorAnchor> ResolveOutdoorAnchor(OperationZone zone, const world::GeneratedPlanet &planet)
{
    const double R = planet.terrain.Planet().radiusMeters;
    auto findReg = [&](const char *id) -> const world::GeneratedRegion * {
        for (const auto &reg : planet.regions)
        {
            if (reg.definition.id == id && reg.center.space == world::SpaceKind::Surface)
            {
                return &reg;
            }
        }
        return nullptr;
    };
    if (zone >= OperationZone::BrinaHarbor)
    {
        const char *id = zone == OperationZone::BrinaHarbor ? "brina" :
                         zone == OperationZone::N4HaloReef ? "n4_submerged" :
                         zone == OperationZone::SolisPort ? "solis" :
                         zone == OperationZone::UnnamedN00 ? "unnamed_n00" : nullptr;
        const auto *site = id ? planet.terrain.District(id) : nullptr;
        if (!site) return std::nullopt;
        return OutdoorAnchor{site->frame, {24.f, 20.f}, 0., 0., R};
    }
    if (zone == OperationZone::HaloEvacuation)
    {
        const auto *halo = findReg("halo_07");
        if (!halo)
        {
            return std::nullopt;
        }
        return OutdoorAnchor{halo->frame, {9.f, 22.f}, 10.0, 12.0, R};
    }
    const auto *n0 = findReg("n0_outskirts");
    if (!n0)
    {
        return std::nullopt;
    }
    // Non-overlapping permanent spatial sub-sectors at N-0 Outskirts so Waterway, Cutoff Substation,
    // and Outer Control / Gate Threshold coexist permanently in the open world from minute 0.
    Vector2 origin{6.5f, 22.f};
    double eastM = 14.0;
    double northM = 0.0;
    if (zone == OperationZone::CutoffFacility)
    {
        origin = {6.f, 21.f};
        eastM = 14.0;
        northM = 104.0;
    }
    else if (zone == OperationZone::OuterControl)
    {
        origin = {8.f, 16.f};
        eastM = 128.0;
        northM = 0.0;
    }
    return OutdoorAnchor{world::SurfaceGeometry::Frame(n0->access.position), origin, eastM, northM, R};
}

std::optional<OutdoorAnchor> ResolveOutdoorAnchor(OperationZone zone)
{
    auto &g = Game::Get();
    if (!g.GetState().surfaceExploration || !g.Surface() || !g.Surface()->Ready())
    {
        return std::nullopt;
    }
    const auto snapshot = g.Surface()->Stream().Snapshot();
    return snapshot && snapshot->planet ? ResolveOutdoorAnchor(zone, *snapshot->planet) : std::nullopt;
}

bool gObservingStorySurface = false;

void ObserveStorySurface(const std::function<void()> &op)
{
    if (gObservingStorySurface)
    {
        op();
        return;
    }
    auto &g = Game::Get();
    auto &w = g.GetState();
    auto &arc = StoryArc::Get();
    if (!arc.IsOutdoorSurfaceActive() || !g.Surface() || !g.Surface()->Ready())
    {
        return;
    }
    const auto anchor = ResolveOutdoorAnchor(arc.State().activeZone);
    if (!anchor)
    {
        return;
    }
    const auto &session = *g.Surface();
    const auto prevPose = session.Pose().origin;
    struct Restore
    {
        GameState &w;
        bool &flag;
        Vector2 player, camera, cursor;
        float yaw, camHeight;
        world::SurfacePoint prevPose;
        ~Restore()
        {
            flag = false;
            // Never clobber playerPosition/camera if op() transitioned into instanced GateInterior/GateCore
            // or relocated the surface session!
            if (StoryArc::Get().IsStandaloneInteriorActive())
            {
                return;
            }
            if (auto *s = Game::Get().Surface(); s && s->Ready() &&
                world::SurfaceGeometry::Distance(s->Planet().radiusMeters, prevPose, s->Pose().origin) > 1.5)
            {
                return;
            }
            w.playerPosition = player;
            w.cameraPosition = camera;
            w.cursorPosition = cursor;
            w.facingYaw = yaw;
            w.surfaceCameraHeight = camHeight;
        }
    } restore{w, gObservingStorySurface, w.playerPosition, w.cameraPosition, w.cursorPosition,
              w.facingYaw, w.surfaceCameraHeight, prevPose};
    const auto localZone = arc.SurfaceLocalFrom(session.Pose().origin, arc.State().activeZone);
    if (!localZone)
    {
        return;
    }
    const auto facingDir = world::SurfaceGeometry::TransformDirection(
        {std::cos(w.facingYaw), std::sin(w.facingYaw), 0.}, session.Origin(), anchor->frame);
    w.playerPosition = *localZone;
    w.cameraPosition = *localZone;
    w.surfaceCameraHeight = 0.f;
    w.facingYaw = float(std::atan2(facingDir.y, facingDir.x));
    gObservingStorySurface = true;
    op();
}
} // namespace

std::optional<world::SurfacePoint> StoryArc::SurfacePointFor(Vector2 zonePos, OperationZone zone) const
{
    const OperationZone targetZone = zone == OperationZone::None ? state.activeZone : zone;
    if (!IsOutdoorZone(targetZone))
    {
        return std::nullopt;
    }
    const auto anchor = ResolveOutdoorAnchor(targetZone);
    if (!anchor)
    {
        return std::nullopt;
    }
    const double eastM = anchor->offsetEastMeters + double(zonePos.x - anchor->zoneOrigin.x) * 2.0;
    const double northM = anchor->offsetNorthMeters + double(zonePos.y - anchor->zoneOrigin.y) * 2.0;
    auto pt = world::SurfaceGeometry::FromLocal(anchor->frame, {eastM, northM, 0.}, anchor->radiusMeters);
    if (auto *surf = Game::Get().Surface(); surf && surf->Ready())
    {
        pt.altitudeMeters = (std::max)(world::PlanetTerrain::SeaLevelMeters, surf->Stream().Contact(pt).heightMeters);
    }
    return pt;
}

std::optional<Vector2> StoryArc::SurfaceLocalFrom(const world::SurfacePoint &pt, OperationZone zone) const
{
    const OperationZone targetZone = zone == OperationZone::None ? state.activeZone : zone;
    if (!IsOutdoorZone(targetZone))
    {
        return std::nullopt;
    }
    const auto anchor = ResolveOutdoorAnchor(targetZone);
    if (!anchor)
    {
        return std::nullopt;
    }
    const auto loc = world::SurfaceGeometry::ToLocal(anchor->frame, pt, anchor->radiusMeters);
    return Vector2{anchor->zoneOrigin.x + float((loc.x - anchor->offsetEastMeters) * 0.5),
                   anchor->zoneOrigin.y + float((loc.y - anchor->offsetNorthMeters) * 0.5)};
}

// Explicit prerequisites keep optional interactions and early exits out of main guidance.
const OpNode *StoryArc::MainNode(Vector2 from) const
{
    using N = OpNodeKind;
    using Z = OperationZone;
    auto nearest = [&](N a, N b = N::Count, N c = N::Count) {
        const OpNode *best = nullptr;
        for (const auto &n : state.nodes)
        {
            if (!n.visible || n.completed || (n.kind != a && n.kind != b && n.kind != c)) continue;
            if (!best || Game::Distance(from, n.position) < Game::Distance(from, best->position))
                best = &n;
        }
        return best;
    };
    switch (state.activeZone)
    {
    case Z::Waterway:
        if (state.veilHypothesisFound && state.observatoryDocsFound) return nearest(N::ReturnGate);
        if (!state.returnBeaconPlaced) return nearest(N::WaterwayBeacon);
        if (!state.surveyStationInvestigated || !state.kainRetreatRevealed)
            return nearest(N::SurveyTerminal, N::OldCampRollCall);
        return nearest(state.relaySwitchesRestored < 2 ? N::RelaySwitch : N::VeilVaultTerminal);
    case Z::CutoffFacility:
        return nearest(state.cutoffRelaysDisabled < 3 ? N::CutoffActuator : N::MainPowerBreaker);
    case Z::HaloEvacuation:
        if (state.haloEvacuationComplete) return nearest(N::ReturnGate);
        return nearest(N::EvacDebrisBarricade, N::ClosedHouseSideAlley,
                       state.evacCommsConnected ? N::Count :
                       state.backupWarehouseRevealed ? N::BackupPowerConsole : N::BackupWarehouseClue);
    case Z::OuterControl:
        return nearest(state.outerControlChecked ? N::GateThresholdPortal : N::OuterControlPrep);
    case Z::GateInterior:
        if (!state.missingExpeditionConfirmedAlive) return nearest(N::ProofMarker, N::ProofRadio, N::ProofScanner);
        if (!state.boundaryTestDone) return nearest(N::BoundaryTestConsole);
        return nearest(state.allSurvivorsReceived ? N::AdvanceToCore : N::SurvivorExtract);
    case Z::GateCore:
        return nearest(state.coreStopped ? N::CoreReturnLine : N::CoreControlPoint);
    case Z::BrinaHarbor:
        if (!state.ch2BrinaArrived) return nearest(N::BrinaArrival);
        return nearest(state.ch2BuoyRepaired ? N::SubseaCableScan : N::TidalBuoyRepair);
    case Z::N4HaloReef:
        if (!state.ch2HaloReefFound) return nearest(N::HaloReefInspect);
        if (!state.ch2LampSerialChecked) return nearest(N::DuplicateLampCheck);
        return state.chapter2NereusComplete ? nullptr : nearest(state.ch2OrinJoined ? N::N4BulkheadPortal : N::OrinMeet);
    case Z::N4SubmergedCore:
        if (state.chapter2NereusComplete) return nearest(N::ReturnGate);
        if (!state.ch2N4VoiceVerified) return nearest(N::N4VoiceTerminal);
        return nearest(state.ch2ChannelChoice == NereusChannelChoice::None ? N::N4SyncOverride : N::N4OrinLockdown);
    case Z::SolisPort:
        if (!state.ch3PortInfiltrated) return nearest(N::SolisPortInspect);
        return nearest(state.ch3VeraJoined ? N::ArkaDescentShuttle : N::VeraControlMeet);
    case Z::UnnamedN00:
        if (!state.ch3ArchiveDecoded || !state.ch3AnchorVoiceTriggered)
            return nearest(N::UnnamedArchive, N::N00AnchorTerminal);
        return state.chapter3ArkaComplete ? nullptr : nearest(N::N00DomePortal);
    case Z::N00OriginDome:
        if (state.chapter3ArkaComplete) return nearest(N::ReturnGate);
        return nearest(state.ch3SkyClimaxSeen ? N::N00EndingConsole : N::N00OrinConfront);
    default: return nullptr;
    }
}

std::optional<Vector2> StoryArc::InteriorTarget(Vector2 from) const
{
    if (!IsStandaloneInteriorActive()) return std::nullopt;
    if (auto site = FieldTarget(from)) return site;
    if (state.activeZone == OperationZone::N4SubmergedCore && state.saga.pumps == 3 &&
        state.ch2ChannelChoice == NereusChannelChoice::None)
    {
        std::optional<Vector2> hostile;
        for (const auto &e : state.enemies)
            if (e.active && e.health > 0 && (!hostile || Game::Distance(from, e.position) < Game::Distance(from, *hostile)))
                hostile = e.position;
        if (hostile) return hostile;
    }
    if (const auto *node = MainNode(from)) return node->position;
    std::optional<Vector2> best;
    if (state.activeZone == OperationZone::GateCore && !state.coreStopped)
        for (const auto &e : state.enemies)
            if (e.active && e.health > 0 && e.kind == OpEnemyKind::CoreCoupling &&
                (!best || Game::Distance(from, e.position) < Game::Distance(from, *best)))
                best = e.position;
    return best;
}

std::vector<Vector2> StoryArc::InteriorRoute(Vector2 from, Vector2 target) const
{
    if (!IsStandaloneInteriorActive()) return {};
    return WalkRoute(from, target, 1.35f);
}

std::vector<Vector2> StoryArc::WalkRoute(Vector2 from, Vector2 target, float arrival) const
{
    // Flood half-unit cells once per guidance request or escort. Stop at a walkable interaction
    // position, since consoles may be set into a wall or on a raised platform.
    const int width = int(state.worldSize.x * 2), height = int(state.worldSize.y * 2);
    if (width <= 0 || height <= 0 || from.x < 0 || from.y < 0 ||
        from.x * 2 >= width || from.y * 2 >= height) return {};
    const int start = int(from.y * 2) * width + int(from.x * 2);
    auto center = [width](int id) { return Vector2{(id % width + .5f) * .5f, (id / width + .5f) * .5f}; };
    std::vector<int> parent(width * height, -1);
    std::vector<int> queue{start};
    parent[start] = start;
    for (size_t head = 0; head < queue.size(); ++head)
    {
        const int here = queue[head];
        const auto pos = center(here);
        if (Game::Distance(pos, target) <= arrival && HasLineOfSight(pos, target))
        {
            std::vector<Vector2> route;
            for (int step = here; step != start; step = parent[step])
                route.push_back(center(step));
            route.push_back(from);
            std::reverse(route.begin(), route.end());
            return route;
        }
        for (int next : {here - 1, here + 1, here - width, here + width})
        {
            if (next < 0 || next >= int(parent.size()) || parent[next] != -1 ||
                std::abs(next % width - here % width) > 1) continue;
            const auto p = center(next);
            if (IsPositionBlocked(p, .36f)) continue;
            parent[next] = here;
            queue.push_back(next);
        }
    }
    return {};
}

std::optional<world::SurfacePoint> StoryArc::NextOutdoorObjectivePoint() const
{
    auto zone = IsOutdoorSurfaceActive() ? state.activeZone : ExpectedOutdoorZone();
    if (!IsOutdoorZone(zone)) return std::nullopt;
    // Keep the current map populated for optional visits, but point across the
    // region boundary as soon as the next main site is unlocked.
    if (zone == OperationZone::HaloEvacuation && state.haloEvacuationComplete) zone = OperationZone::OuterControl;
    if (zone == OperationZone::BrinaHarbor && state.ch2SeraJoined) zone = OperationZone::N4HaloReef;
    if (zone == OperationZone::SolisPort && state.ch3UnnamedDescended) zone = OperationZone::UnnamedN00;
    if ((zone == OperationZone::N4HaloReef && state.chapter2NereusComplete) ||
        (zone == OperationZone::UnnamedN00 && state.chapter3ArkaComplete)) return std::nullopt;
    if (zone == OperationZone::Waterway && state.veilHypothesisFound && state.observatoryDocsFound)
    {
        const auto *surf = Game::Get().Surface();
        if (surf && surf->Ready() && surf->Stream().Snapshot() && surf->Stream().Snapshot()->planet)
            return surf->Stream().Snapshot()->planet->Region("halo_07").access.position;
    }
    if (IsOutdoorSurfaceActive() && state.activeZone == zone)
    {
        const auto *surf = Game::Get().Surface();
        if (surf && surf->Ready())
        {
            const auto pos = SurfaceLocalFrom(surf->Pose().origin, zone);
            if (auto site = FieldTarget(pos.value_or(state.playerStart))) return SurfacePointFor(*site, zone);
            if (const auto *node = MainNode(pos.value_or(state.playerStart)))
                return SurfacePointFor(node->position, zone);
        }
    }
    // Guide the player onto the dry approach, never to a town intersection or across the bay.
    if (zone >= OperationZone::BrinaHarbor)
    {
        const auto *surf = Game::Get().Surface();
        if (!surf || !surf->Ready()) return std::nullopt;
        const auto snapshot = surf->Stream().Snapshot();
        if (!snapshot || !snapshot->planet) return std::nullopt;
        for (const auto &site : snapshot->planet->terrain.Districts())
            if (DistrictZone(site.regionId) == zone && !site.approach.empty()) return site.approach.back();
        return std::nullopt;
    }
    const auto anchor = ResolveOutdoorAnchor(zone);
    return anchor ? SurfacePointFor(anchor->zoneOrigin, zone) : std::nullopt;
}

void StoryArc::RefreshSurfaceOperation()
{
    auto &g = Game::Get();
    const auto &w = g.GetState();
    if (!w.surfaceExploration || !g.Surface() || !g.Surface()->Ready() ||
        IsStandaloneInteriorActive() || g.IsSurfaceMine() || w.IsInsideAny())
    {
        return;
    }
    const auto &pid = g.Surface()->Planet().id;
    const bool sagaPlanet = g.IsStoryWorld() || pid == "nereus" || pid == "arka";
    if (!sagaPlanet)
    {
        if (IsOutdoorSurfaceActive())
        {
            state.activeZone = OperationZone::None;
            state.bullets.clear();
            state.tracers.clear();
        }
        return;
    }
    // Let residents finish crossing the plaza even if the alley was the final task.
    // Guidance already points to Outer Control and leaving Halo never requires waiting.
    if (state.activeZone == OperationZone::HaloEvacuation && state.haloEvacuationComplete &&
        g.IsStoryWorld() && !state.sectorLossTriggered)
    {
        const auto plaza = SurfacePointFor({26.f, 22.f}, OperationZone::HaloEvacuation);
        if (plaza && world::SurfaceGeometry::Distance(g.Surface()->Planet().radiusMeters,
                                                      g.Surface()->Pose().origin, *plaza) < 110.0) return;
    }
    const OperationZone expected = ExpectedOutdoorZone();
    if (expected == OperationZone::None)
    {
        if (IsOutdoorSurfaceActive())
        {
            state.activeZone = OperationZone::None;
            state.bullets.clear();
            state.tracers.clear();
        }
        return;
    }
    const auto anchorPt = SurfacePointFor(
        expected == OperationZone::CutoffFacility   ? Vector2{24.f, 21.f}
        : expected == OperationZone::HaloEvacuation ? Vector2{26.f, 22.f}
        : expected == OperationZone::OuterControl   ? Vector2{20.f, 16.f}
        : expected == OperationZone::BrinaHarbor || expected == OperationZone::N4HaloReef ||
          expected == OperationZone::SolisPort || expected == OperationZone::UnnamedN00
                                                    ? Vector2{24.f, 20.f}
                                                    : Vector2{24.f, 22.f},
        expected);
    if (!anchorPt)
    {
        return;
    }
    const double dist = world::SurfaceGeometry::Distance(
        g.Surface()->Planet().radiusMeters, g.Surface()->Pose().origin, *anchorPt);
    if (dist <= 185.0)
    {
        if (state.activeZone != expected)
        {
            state.activeZone = expected;
            state.resumeZone = expected;
            RebuildActiveZone();
        }
    }
    else if (dist >= 245.0 && IsOutdoorSurfaceActive())
    {
        state.activeZone = OperationZone::None;
        state.bullets.clear();
        state.tracers.clear();
    }
}

void StoryArc::UpdateSurface(float dt)
{
    if (!IsOutdoorSurfaceActive() || Game::Get().GetState().aircraft.mounted)
    {
        return;
    }
    ObserveStorySurface([&] { Update(dt); });
}

bool StoryArc::InteractSurface()
{
    if (!IsOutdoorSurfaceActive())
    {
        return false;
    }
    bool handled = false;
    ObserveStorySurface([&] { handled = Interact(); });
    return handled;
}

bool StoryArc::TriggerSurfaceScanner()
{
    if (!IsOutdoorSurfaceActive())
    {
        return false;
    }
    bool handled = false;
    ObserveStorySurface([&] { handled = TriggerScanner(); });
    return handled;
}

bool StoryArc::SurfaceBlocked(Vector2 surfaceLocalPos, bool hovering) const
{
    auto *surf = Game::Get().Surface();
    if (!surf || !surf->Ready())
    {
        return false;
    }
    const auto snapshot = surf->Stream().Snapshot();
    return snapshot && snapshot->planet &&
           SurfaceBlocked(*snapshot->planet, surf->PointAt(surfaceLocalPos.x * 2., surfaceLocalPos.y * 2.),
                          hovering ? .65 : .32);
}

bool StoryArc::SurfaceBlocked(const world::GeneratedPlanet &planet, const world::SurfacePoint &worldPt,
                             double radiusMeters) const
{
    const float radius = float(radiusMeters * .5);
    const auto localIn = [&](OperationZone zone) -> std::optional<Vector2> {
        const auto anchor = ResolveOutdoorAnchor(zone, planet);
        if (!anchor)
        {
            return std::nullopt;
        }
        const auto loc = world::SurfaceGeometry::ToLocal(anchor->frame, worldPt, anchor->radiusMeters);
        return Vector2{anchor->zoneOrigin.x + float((loc.x - anchor->offsetEastMeters) * .5),
                       anchor->zoneOrigin.y + float((loc.y - anchor->offsetNorthMeters) * .5)};
    };
    // District buildings remain solid before a quest starts and after the party has left.
    for (const auto &site : planet.terrain.Districts())
    {
        if (world::SurfaceGeometry::Distance(planet.terrain.Planet().radiusMeters,
                                             worldPt, site.frame.origin) > 80. + radiusMeters) continue;
        const auto zone = DistrictZone(site.regionId);
        if (auto pos = localIn(zone))
            for (const auto &obs : DistrictStructures(zone))
                if (CircleIntersectsRect(*pos, radius, obs.min, obs.max)) return true;
    }
    // Permanent N-0 Outskirts Waterway canal troughs ALWAYS collide in the open world (from minute 0
    // until Act 4 Loss Zone shears N-0 away), matching the permanent concrete Waterway_CanalWall_v4 geometry!
    if (!HasActiveLossZone())
    {
        if (auto wwPos = localIn(OperationZone::Waterway))
        {
            if (wwPos->x >= 14.f && wwPos->x <= 42.f && wwPos->y >= 2.f && wwPos->y <= 42.f)
            {
                static constexpr std::array<std::array<float, 4>, 4> kCanalTroughs = {{
                    {16.55f, 3.8f, 22.95f, 17.55f},
                    {16.55f, 26.45f, 22.95f, 40.2f},
                    {33.55f, 3.8f, 39.95f, 17.55f},
                    {33.55f, 26.45f, 39.95f, 40.2f},
                }};
                for (const auto &trough : kCanalTroughs)
                {
                    if (CircleIntersectsRect(*wwPos, radius, {trough[0], trough[1]}, {trough[2], trough[3]}))
                    {
                        return true;
                    }
                }
            }
            if (std::any_of(WaterwayStructures().begin(), WaterwayStructures().end(),
                            [&](const auto &obstacle) {
                                return CircleIntersectsRect(*wwPos, radius, obstacle.min, obstacle.max);
                            }))
            {
                return true;
            }
        }
        if (planet.terrain.Planet().storyPlanet)
        {
            if (auto cutoff = localIn(OperationZone::CutoffFacility);
                cutoff && std::any_of(CutoffStructures().begin(), CutoffStructures().end(), [&](const auto &obstacle) {
                    return CircleIntersectsRect(*cutoff, radius, obstacle.min, obstacle.max);
                }))
            {
                return true;
            }
        }
    }
    if (!IsOutdoorZone(state.activeZone))
    {
        return false;
    }
    const auto zonePos = localIn(state.activeZone);
    if (!zonePos)
    {
        return false;
    }
    if (state.activeZone < OperationZone::BrinaHarbor &&
        state.activeZone != OperationZone::Waterway && state.activeZone != OperationZone::CutoffFacility)
    {
        for (const auto &obs : state.obstacles)
        {
            if (CircleIntersectsRect(*zonePos, radius, obs.min, obs.max))
            {
                return true;
            }
        }
    }
    // Solid small pedestal footprint on structural story nodes so actors walk around pillars/consoles cleanly.
    for (const auto &n : state.nodes)
    {
        if (!n.visible)
        {
            continue;
        }
        if (n.kind == OpNodeKind::DistortionPylon || n.kind == OpNodeKind::SurveyTerminal ||
            n.kind == OpNodeKind::VeilVaultTerminal || n.kind == OpNodeKind::RelaySwitch ||
            n.kind == OpNodeKind::CutoffActuator || n.kind == OpNodeKind::MainPowerBreaker ||
            n.kind == OpNodeKind::EvacDebrisBarricade)
        {
            if (!n.completed && Game::Distance(*zonePos, n.position) < radius + .48f)
            {
                return true;
            }
        }
    }
    return false;
}

bool StoryArc::TrySurfaceHit(models::Point surfaceLocalPos, int damage, bool playerOwned)
{
    if (!IsOutdoorSurfaceActive() || !playerOwned)
    {
        return false;
    }
    auto *surf = Game::Get().Surface();
    if (!surf || !surf->Ready())
    {
        return false;
    }
    const auto worldPt = surf->PointAt(surfaceLocalPos.x * 2., surfaceLocalPos.y * 2.);
    const auto zonePos = SurfaceLocalFrom(worldPt, state.activeZone);
    if (!zonePos)
    {
        return false;
    }
    const double shotAlt = surf->Origin().origin.altitudeMeters + double(surfaceLocalPos.z) * 2.0;
    for (auto &e : state.enemies)
    {
        if (!e.active || e.health <= 0)
        {
            continue;
        }
        if (Game::Distance(*zonePos, e.position) <= e.radius + .42f)
        {
            if (auto ep = SurfacePointFor(e.position, state.activeZone))
            {
                if (std::abs(shotAlt - (ep->altitudeMeters + 1.0)) > 2.4)
                {
                    continue;
                }
            }
            DamageEnemy(e, damage, *zonePos);
            return true;
        }
    }
    return false;
}

const OpNode *StoryArc::SurfaceNearbyNode(float maxDistance) const
{
    if (!IsOutdoorSurfaceActive())
    {
        return nullptr;
    }
    auto *surf = Game::Get().Surface();
    if (!surf || !surf->Ready())
    {
        return nullptr;
    }
    const auto zonePos = SurfaceLocalFrom(surf->Pose().origin, state.activeZone);
    if (!zonePos)
    {
        return nullptr;
    }
    return NearbyNode(*zonePos, maxDistance);
}

std::string StoryArc::SurfaceNearbyLabel() const
{
    const auto *n = SurfaceNearbyNode(2.8f);
    return n ? n->label : std::string();
}

bool StoryArc::PointInLossZone(const world::GeneratedPlanet &plan, const world::SurfacePoint &pt,
                               double paddingMeters) const
{
    if (!state.sectorLossTriggered)
    {
        return false;
    }
    const double R = plan.terrain.Planet().radiusMeters;
    for (const auto &reg : plan.regions)
    {
        if (reg.center.space != world::SpaceKind::Surface)
        {
            continue;
        }
        if (reg.definition.id == "halo_07")
        {
            if (world::SurfaceGeometry::Distance(R, pt, reg.center.position) <= 220.0 + paddingMeters)
            {
                const auto loc = world::SurfaceGeometry::ToLocal(reg.frame, pt, R);
                // Enlarged Halo East Void Zone ("소실 구역"): 108m x 112m sheared eastern district
                // cleanly east of x = 50m (legacy x = 25) so central plaza/Home/Clinic/Workshop remain safe.
                if (loc.x >= 50.0 - paddingMeters && loc.x <= 158.0 + paddingMeters &&
                    loc.y >= -44.0 - paddingMeters && loc.y <= 68.0 + paddingMeters)
                {
                    return true;
                }
            }
        }
        else if (reg.definition.id == "n0_outskirts")
        {
            if (world::SurfaceGeometry::Distance(R, pt, reg.access.position) <= 180.0 + paddingMeters)
            {
                const auto f = world::SurfaceGeometry::Frame(reg.access.position);
                const auto loc = world::SurfaceGeometry::ToLocal(f, pt, R);
                // Enlarged N-0 Outskirts Void Chasm centered directly over Acts 2-4 Outdoor Ops (+66m E, r=62m),
                // leaving the western landing pad (-15m, +6m) intact on the perimeter observation rim.
                if (std::hypot(loc.x - 66.0, loc.y) <= 62.0 + paddingMeters)
                {
                    return true;
                }
            }
        }
    }
    return false;
}

bool StoryArc::LegacyHaloPointInLossZone(Vector2 legacyPos, float paddingUnits) const
{
    if (!state.sectorLossTriggered)
    {
        return false;
    }
    return legacyPos.x >= 25.f - paddingUnits && legacyPos.x <= 79.f + paddingUnits &&
           legacyPos.y >= -22.f - paddingUnits && legacyPos.y <= 34.f + paddingUnits;
}

std::optional<world::SurfacePoint> StoryArc::SafePerimeterPoint(const world::GeneratedPlanet &plan,
                                                                const world::SurfacePoint &pt) const
{
    if (!state.sectorLossTriggered)
    {
        return std::nullopt;
    }
    const double R = plan.terrain.Planet().radiusMeters;
    for (const auto &reg : plan.regions)
    {
        if (reg.center.space != world::SpaceKind::Surface)
        {
            continue;
        }
        if (reg.definition.id == "halo_07" && world::SurfaceGeometry::Distance(R, pt, reg.center.position) <= 240.0)
        {
            return world::SurfaceGeometry::FromLocal(reg.frame, {44.0, 14.0, 0.}, R);
        }
        if (reg.definition.id == "n0_outskirts" && world::SurfaceGeometry::Distance(R, pt, reg.access.position) <= 200.0)
        {
            const auto f = world::SurfaceGeometry::Frame(reg.access.position);
            return world::SurfaceGeometry::FromLocal(f, {-12.0, 4.0, 0.}, R);
        }
    }
    return std::nullopt;
}

const char *StoryArc::CityPhaseKey(CityPhase phase)
{
    switch (phase)
    {
    case CityPhase::Normal:
        return "normal";
    case CityPhase::Uneasy:
        return "uneasy";
    case CityPhase::Evacuation:
        return "evacuation";
    case CityPhase::Recovery:
        return "recovery";
    default:
        return "normal";
    }
}

const char *StoryArc::RiaStatusKey(RiaStatus status)
{
    switch (status)
    {
    case RiaStatus::Available:
        return "available";
    case RiaStatus::Injured:
        return "injured";
    case RiaStatus::Missing:
        return "missing";
    default:
        return "available";
    }
}

const char *StoryArc::KainChoiceKey(KainChoice choice)
{
    switch (choice)
    {
    case KainChoice::Understand:
        return "understand";
    case KainChoice::Criticize:
        return "criticize";
    case KainChoice::FocusPresent:
        return "focus_present";
    default:
        return "none";
    }
}

const char *StoryArc::EvacPriorityKey(EvacuationPriority priority)
{
    switch (priority)
    {
    case EvacuationPriority::ShelterPower:
        return "shelter_power";
    case EvacuationPriority::SignalRecords:
        return "signal_records";
    default:
        return "none";
    }
}

const char *StoryArc::ZoneKey(OperationZone zone)
{
    switch (zone)
    {
    case OperationZone::Waterway:
        return "waterway";
    case OperationZone::CutoffFacility:
        return "cutoff_facility";
    case OperationZone::HaloEvacuation:
        return "halo_evacuation";
    case OperationZone::OuterControl:
        return "outer_control";
    case OperationZone::GateInterior:
        return "gate_interior";
    case OperationZone::GateCore:
        return "gate_core";
    case OperationZone::BrinaHarbor:
        return "brina_harbor";
    case OperationZone::N4HaloReef:
        return "n4_halo_reef";
    case OperationZone::N4SubmergedCore:
        return "n4_submerged_core";
    case OperationZone::SolisPort:
        return "solis_port";
    case OperationZone::UnnamedN00:
        return "unnamed_n00";
    case OperationZone::N00OriginDome:
        return "n00_origin_dome";
    default:
        return "none";
    }
}

const char *StoryArc::SurvivorStatusKey(SurvivorStatus status)
{
    switch (status)
    {
    case SurvivorStatus::Inside:
        return "inside";
    case SurvivorStatus::Crossing:
        return "crossing";
    case SurvivorStatus::Received:
        return "received";
    default:
        return "inside";
    }
}

int StoryArc::ReceivedSurvivorCount() const
{
    int count = 0;
    for (auto s : state.survivors)
    {
        if (s == SurvivorStatus::Received)
        {
            ++count;
        }
    }
    return count;
}

int StoryArc::RemainingHostiles(OpEnemyKind filter) const
{
    int count = 0;
    for (const auto &e : state.enemies)
    {
        if (!e.active || e.health <= 0)
        {
            continue;
        }
        if (filter != OpEnemyKind::Count && e.kind != filter)
        {
            continue;
        }
        ++count;
    }
    return count;
}

bool StoryArc::HasNearbyHostiles(Vector2 position, float range) const
{
    for (const auto &e : state.enemies)
    {
        if (!e.active || e.health <= 0 || e.kind == OpEnemyKind::CoreCoupling)
        {
            continue;
        }
        if (Game::Distance(position, e.position) <= range)
        {
            return true;
        }
    }
    return false;
}

bool StoryArc::IsPositionBlocked(Vector2 position, float radius) const
{
    // Open-world outdoor operations do not lock the player inside an invisible rectangular wall.
    if (!IsOutdoorSurfaceActive() &&
        (position.x < 1.2f + radius || position.x > state.worldSize.x - 1.2f - radius ||
         position.y < 1.2f + radius || position.y > state.worldSize.y - 1.2f - radius))
    {
        return true;
    }
    if (state.activeZone == OperationZone::BrinaHarbor || state.activeZone == OperationZone::N4HaloReef)
    {
        // Surface enemies use the same dry ground as the player instead of walking into the bay.
        if (auto *surf = Game::Get().Surface(); surf && surf->Ready())
            if (auto point = SurfacePointFor(position, state.activeZone); point && !surf->Stream().Contact(*point).land)
                return true;
    }
    for (const auto &obs : state.obstacles)
    {
        if (CircleIntersectsRect(position, radius, obs.min, obs.max))
        {
            return true;
        }
    }
    if (state.activeZone == OperationZone::Waterway)
    {
        static constexpr std::array<std::array<float, 4>, 4> kCanalTroughs = {{
            {16.55f, 3.8f, 22.95f, 17.55f},
            {16.55f, 26.45f, 22.95f, 40.2f},
            {33.55f, 3.8f, 39.95f, 17.55f},
            {33.55f, 26.45f, 39.95f, 40.2f},
        }};
        for (const auto &trough : kCanalTroughs)
        {
            if (CircleIntersectsRect(position, radius, {trough[0], trough[1]}, {trough[2], trough[3]}))
            {
                return true;
            }
        }
    }
    return false;
}

Vector2 StoryArc::ResolveMovement(Vector2 from, Vector2 to, float radius) const
{
    if (!IsPositionBlocked(to, radius))
    {
        return to;
    }
    const Vector2 tryX{to.x, from.y};
    if (!IsPositionBlocked(tryX, radius))
    {
        return tryX;
    }
    const Vector2 tryY{from.x, to.y};
    if (!IsPositionBlocked(tryY, radius))
    {
        return tryY;
    }
    return from;
}

bool StoryArc::HasLineOfSight(Vector2 a, Vector2 b) const
{
    for (const auto &obs : state.obstacles)
    {
        if (obs.blocksSight && SegmentIntersectsRect(a, b, obs.min, obs.max))
        {
            return false;
        }
    }
    return true;
}

void StoryArc::RebuildActiveZone()
{
    state.obstacles.clear();
    state.nodes.clear();
    state.enemies.clear();
    state.npcs.clear();
    state.anomalies.clear();
    state.bullets.clear();
    state.tracers.clear();
    state.scannerPulseRadius = 0.f;
    state.pulseWaveTimer = 0.f;
    state.pulseWaveRadius = 0.f;
    switch (state.activeZone)
    {
    case OperationZone::Waterway:
        BuildWaterwayZone();
        break;
    case OperationZone::CutoffFacility:
        BuildCutoffFacilityZone();
        break;
    case OperationZone::HaloEvacuation:
        BuildHaloEvacuationZone();
        break;
    case OperationZone::OuterControl:
        BuildOuterControlZone();
        break;
    case OperationZone::GateInterior:
        BuildGateInteriorZone();
        break;
    case OperationZone::GateCore:
        BuildGateCoreZone();
        break;
    case OperationZone::BrinaHarbor:
        BuildBrinaHarborZone();
        break;
    case OperationZone::N4HaloReef:
        BuildN4HaloReefZone();
        break;
    case OperationZone::N4SubmergedCore:
        BuildN4SubmergedCoreZone();
        break;
    case OperationZone::SolisPort:
        BuildSolisPortZone();
        break;
    case OperationZone::UnnamedN00:
        BuildUnnamedN00Zone();
        break;
    case OperationZone::N00OriginDome:
        BuildN00OriginDomeZone();
        break;
    default:
        break;
    }
    ResetFieldVisit();
    RefreshNodeStates();
}

bool StoryArc::EnterZone(OperationZone zone, bool allowOutdoorTeleport)
{
    if (zone == OperationZone::None || zone == OperationZone::Count)
    {
        return false;
    }
    auto &g = Game::Get();
    auto &w = g.GetState();
    game::GameLevels::Mine().GetState().active = false;
    game::GameLevels::Chapter().GetState().active = false;
    w.isInsideHome = false;
    w.isInObservatory = false;
    w.facilityInterior.Clear();
    w.guidanceOverrideTarget.reset();
    w.guidanceLabel.clear();

    w.localGuidance.clear();
    // Outdoor Acts 2-3 mount directly onto the open-world SurfaceSession (no portal dungeon box and no forced teleport!).
    if (w.surfaceExploration && IsOutdoorZone(zone) && g.Surface() && g.Surface()->Ready())
    {
        const bool leavingDome = state.activeZone == OperationZone::N00OriginDome ||
                                 state.activeZone == OperationZone::N4SubmergedCore;
        state.activeZone = zone;
        state.resumeZone = zone;
        state.muzzleFlash = 0.f;
        state.meleeSeconds = 0.f;
        RebuildActiveZone();
        if (auto spawn = SurfacePointFor(state.playerStart, zone))
        {
            const double dist = world::SurfaceGeometry::Distance(
                g.Surface()->Planet().radiusMeters, g.Surface()->Pose().origin, *spawn);
            if ((allowOutdoorTeleport && (dist > 36.0 || zone >= OperationZone::BrinaHarbor)) ||
                (leavingDome && dist > 185.))
            {
                w.isBikeMounted = false;
                w.car.mounted = false;
                w.aircraft.mounted = false;
                w.StopMotion();
                g.RelocateSurfaceSurvey(*spawn);
            }
            else if (dist > 36.0 && !leavingDome)
            {
                w.planetDestination = *spawn;
                ActivityJournal::TriggerGuidance();
            }
        }
        g.RefreshSurfaceCollision();
        const auto surfLocal = g.Surface()->Local(g.Surface()->Pose().origin);
        w.playerPosition = {float(surfLocal.x * .5), float(surfLocal.y * .5)};
        w.cameraPosition = w.playerPosition;
        w.surfaceCameraHeight = float(surfLocal.z * .5);
        return true;
    }

    w.isBikeMounted = false;
    w.car.mounted = false;
    w.aircraft.mounted = false;
    w.StopMotion();

    state.activeZone = zone;
    state.resumeZone = zone;
    state.muzzleFlash = 0.f;
    state.meleeSeconds = 0.f;
    RebuildActiveZone();
    w.playerPosition = state.playerStart;
    w.cameraPosition = state.playerStart;
    w.surfaceCameraHeight = 0.f;
    w.facingYaw = 0.f;
    return true;
}

void StoryArc::LeaveZoneToHalo(bool preserveResume)
{
    if (!preserveResume)
    {
        state.resumeZone = OperationZone::None;
    }
    state.activeZone = OperationZone::None;
    state.bullets.clear();
    state.tracers.clear();
    auto &g = Game::Get();
    auto &w = g.GetState();
    w.localGuidance.clear();
    w.StopMotion();
    if (w.surfaceExploration && g.Surface())
    {
        g.RefreshSurfaceCollision();
        if (g.Surface()->Ready())
        {
            if (!g.ReturnToSurface({16.f, 7.f}, 0) && !g.ReturnToSurface(kHomeDoor, 0))
            {
                const auto haloPt = g.SurfaceCities() ? g.SurfaceCities()->Point(*g.Surface(), 0, kHomeDoor)
                                                      : std::nullopt;
                if (haloPt)
                {
                    g.RelocateSurfaceSurvey(*haloPt);
                }
                else if (const auto snap = g.Surface()->Stream().Snapshot(); snap && snap->planet)
                {
                    g.RelocateSurfaceSurvey(snap->planet->Region("halo_07").access.position);
                }
                g.WaitForSurfaceLoaded();
            }
            g.Update(0);
        }
        else
        {
            g.RelocateSurfaceSurvey(g.Surface()->Pose().origin);
        }
        return;
    }
    w.playerPosition = {16.f, 7.f};
    w.cameraPosition = w.playerPosition;
}

const std::array<OpObstacle, 13> &StoryArc::WaterwayStructures()
{
    static const std::array<OpObstacle, 13> structures = {{
        {{12.f, 16.5f}, {14.5f, 19.5f}, 2.8f, {.30f, .34f, .37f}, {.32f, .72f, .76f}, true},
        {{12.f, 24.5f}, {14.5f, 27.5f}, 2.8f, {.30f, .34f, .37f}, {.32f, .72f, .76f}, true},
        // Keep cover blocks on solid causeway aprons strictly outside footbridge spans (16.2..23.3 & 33.2..40.3).
        {{24.2f, 18.6f}, {26.2f, 20.4f}, 1.5f, {.28f, .33f, .36f}, {.38f, .78f, .86f}, false},
        {{24.2f, 23.6f}, {26.2f, 25.4f}, 1.5f, {.28f, .33f, .36f}, {.38f, .78f, .86f}, false},
        {{22.f, 4.f}, {33.f, 6.2f}, 3.6f, {.26f, .30f, .35f}, {.92f, .64f, .30f}, true},
        {{22.f, 13.5f}, {26.5f, 15.2f}, 3.2f, {.26f, .30f, .35f}, {.92f, .64f, .30f}, true},
        {{22.f, 36.f}, {33.f, 38.2f}, 2.4f, {.25f, .29f, .32f}, {.76f, .64f, .44f}, true},
        {{30.6f, 17.8f}, {32.4f, 19.8f}, 1.8f, {.24f, .30f, .34f}, {.42f, .84f, .92f}, false},
        {{30.6f, 24.2f}, {32.4f, 26.2f}, 1.8f, {.24f, .30f, .34f}, {.42f, .84f, .92f}, false},
        {{38.f, 14.5f}, {48.f, 16.5f}, 4.2f, {.18f, .24f, .30f}, {.34f, .90f, .96f}, true},
        {{38.f, 27.5f}, {48.f, 29.5f}, 4.2f, {.18f, .24f, .30f}, {.34f, .90f, .96f}, true},
        {{46.5f, 16.5f}, {48.5f, 27.5f}, 4.2f, {.18f, .24f, .30f}, {.34f, .90f, .96f}, true},
        {{27.6f, 20.6f}, {29.6f, 23.4f}, 1.6f, {.28f, .33f, .35f}, {.42f, .54f, .62f}, false},
    }};
    return structures;
}

void StoryArc::BuildWaterwayZone()
{
    state.worldSize = {52.f, 44.f};
    state.playerStart = {6.5f, 22.f};
    const auto &structures = WaterwayStructures();
    state.obstacles.assign(structures.begin(), structures.end());

    state.anomalies = {
        {{18.5f, 14.5f}, 3.6f, 0.f, false, (state.stabilizedPylonMask & 1u) != 0},
        {{18.5f, 29.5f}, 3.6f, 0.f, false, (state.stabilizedPylonMask & 2u) != 0},
        {{35.5f, 22.0f}, 3.4f, 0.f, false, state.stabilizedPylons >= 2},
    };

    state.npcs.push_back({"ria", "리아", models::CharacterType::Researcher, models::Gender::Female,
                          models::HairStyle::Ponytail, {.36f, .70f, .86f, 1.f}, {5.2f, 20.6f}, {5.2f, 20.6f}, 0.f, 0.f,
                          -1, true, false, state.riaStatus == RiaStatus::Available});
    state.npcs.push_back({"kain", "카인", models::CharacterType::Guard, models::Gender::Male,
                          models::HairStyle::SidePart, {.38f, .44f, .50f, 1.f}, {5.2f, 23.4f}, {5.2f, 23.4f}, 0.f, 0.f,
                          -1, true, false, true});

    state.nodes.push_back({OpNodeKind::ReturnGate, 0, {3.8f, 22.f}, 2.2f, "헤일로 복귀", {.44f, .92f, .78f, 1.f}, false, true});
    state.nodes.push_back({OpNodeKind::WaterwayBeacon, 0, {10.5f, 22.f}, 2.2f, "수로 입구에 귀환 표식 설치",
                           {1.f, .86f, .38f, 1.f}, state.returnBeaconPlaced, true});
    // Place distortion pylons on solid canal bank aprons beside the western footbridge entrance.
    state.nodes.push_back({OpNodeKind::DistortionPylon, 0, {15.4f, 18.4f}, 2.3f, "북쪽 왜곡 보정 표식 정렬",
                           {.34f, .92f, .98f, 1.f}, state.stabilizedPylons >= 1, true});
    state.nodes.push_back({OpNodeKind::DistortionPylon, 1, {15.4f, 25.6f}, 2.3f, "남쪽 왜곡 보정 표식 정렬",
                           {.34f, .92f, .98f, 1.f}, state.stabilizedPylons >= 2, true});
    state.nodes.push_back({OpNodeKind::SurveySensorArray, 0, {25.5f, 9.2f}, 2.3f, "폐측량소 외벽 파손 센서 점검",
                           {.88f, .78f, .42f, 1.f}, state.surveySensorsInspected, true});
    state.nodes.push_back({OpNodeKind::SurveyTerminal, 0, {28.5f, 9.5f}, 2.4f, "폐측량소 점검 단말 · 배전 대조",
                           {1.f, .74f, .36f, 1.f}, state.surveyStationInvestigated, true});
    state.nodes.push_back({OpNodeKind::OldCampRollCall, 0, {28.5f, 33.f}, 2.4f, "옛 야영지 점호 기록 확인 · 카인과 대화",
                           {.96f, .72f, .48f, 1.f}, state.oldCampInvestigated && state.kainRetreatRevealed, true});
    state.nodes.push_back({OpNodeKind::SideEmergencyGrid, 0, {12.5f, 13.5f}, 2.3f,
                           "리아 · 대피소 비상 전력망 연결 [선택]", {.38f, .96f, .78f, 1.f}});
    state.nodes.push_back({OpNodeKind::SideMissingBelongings, 0, {12.5f, 30.5f}, 2.3f,
                           "카인 · 실종자 유류품 회수 [선택]", {.92f, .80f, .54f, 1.f}});
    // Place relay switches on the solid concrete embankment west of the eastern canal (not submerged in water!).
    state.nodes.push_back({OpNodeKind::RelaySwitch, 0, {32.2f, 13.f}, 2.2f, "중계실 북쪽 보조 전원 복구",
                           {.42f, .96f, .64f, 1.f}, state.relaySwitchesRestored >= 1, true});
    state.nodes.push_back({OpNodeKind::RelaySwitch, 1, {32.2f, 31.f}, 2.2f, "중계실 남쪽 보조 전원 복구",
                           {.42f, .96f, .64f, 1.f}, state.relaySwitchesRestored >= 2, true});
    state.nodes.push_back({OpNodeKind::VeilVaultTerminal, 0, {43.5f, 22.f}, 2.5f, "봉쇄 중계실 도식 · 관측국 문서 대조",
                           {.32f, .92f, 1.f, 1.f}, state.veilHypothesisFound && state.observatoryDocsFound, true});

    int eid = 1;
    if (!state.surveyStationInvestigated && !state.oldCampInvestigated)
    {
        // Central culvert patrol guarding the ford crossing
        state.enemies.push_back({eid++, OpEnemyKind::ObservatoryDrone, {25.5f, 20.0f}, {25.5f, 20.0f}, 3.14f, .45f, 64, 64});
        state.enemies.push_back({eid++, OpEnemyKind::RuinStalker, {26.5f, 24.5f}, {26.5f, 24.5f}, 3.14f, .48f, 72, 72});
    }
    if (!state.surveyStationInvestigated)
    {
        state.enemies.push_back({eid++, OpEnemyKind::ObservatoryDrone, {25.5f, 10.5f}, {25.5f, 10.5f}, 3.1f, .45f, 66, 66});
        state.enemies.push_back({eid++, OpEnemyKind::ObservatoryDrone, {31.5f, 11.5f}, {31.5f, 11.5f}, 3.1f, .45f, 66, 66});
        state.enemies.push_back({eid++, OpEnemyKind::ObservatoryGuard, {28.5f, 12.2f}, {28.5f, 12.2f}, 2.9f, .48f, 84, 84});
    }
    if (!state.oldCampInvestigated)
    {
        state.enemies.push_back({eid++, OpEnemyKind::RuinStalker, {25.0f, 31.5f}, {25.0f, 31.5f}, 2.8f, .48f, 76, 76});
        state.enemies.push_back({eid++, OpEnemyKind::RuinStalker, {31.0f, 34.0f}, {31.0f, 34.0f}, 2.8f, .48f, 76, 76});
        state.enemies.push_back({eid++, OpEnemyKind::VoidSentinel, {29.0f, 29.8f}, {29.0f, 29.8f}, 2.6f, .50f, 84, 84});
    }
    if (!state.veilHypothesisFound)
    {
        state.enemies.push_back({eid++, OpEnemyKind::ObservatoryDrone, {40.0f, 19.5f}, {40.0f, 19.5f}, 3.14f, .46f, 72, 72});
        state.enemies.push_back({eid++, OpEnemyKind::ObservatoryGuard, {41.5f, 24.5f}, {41.5f, 24.5f}, 3.14f, .48f, 92, 92});
        state.enemies.push_back({eid++, OpEnemyKind::ObservatoryGuard, {39.5f, 22.0f}, {39.5f, 22.0f}, 3.14f, .48f, 90, 90});
    }
}

const std::array<OpObstacle, 9> &StoryArc::CutoffStructures()
{
    static const std::array<OpObstacle, 9> structures = {{
        {{15.f, 10.f}, {17.5f, 17.5f}, 3.4f, {.22f, .26f, .32f}, {.96f, .48f, .26f}, true},
        {{15.f, 24.5f}, {17.5f, 32.f}, 3.4f, {.22f, .26f, .32f}, {.96f, .48f, .26f}, true},
        {{22.f, 16.5f}, {24.2f, 18.5f}, 1.7f, {.24f, .28f, .34f}, {.96f, .64f, .28f}, false},
        {{22.f, 23.5f}, {24.2f, 25.5f}, 1.7f, {.24f, .28f, .34f}, {.96f, .64f, .28f}, false},
        {{26.f, 17.5f}, {29.5f, 24.5f}, 3.0f, {.20f, .25f, .32f}, {.34f, .86f, .96f}, true},
        {{32.5f, 12.f}, {35.0f, 14.5f}, 1.9f, {.22f, .26f, .32f}, {.96f, .48f, .26f}, false},
        {{32.5f, 27.5f}, {35.0f, 30.f}, 1.9f, {.22f, .26f, .32f}, {.96f, .48f, .26f}, false},
        {{36.f, 7.f}, {45.f, 9.2f}, 4.0f, {.18f, .22f, .29f}, {.96f, .38f, .30f}, true},
        {{36.f, 32.8f}, {45.f, 35.f}, 4.0f, {.18f, .22f, .29f}, {.96f, .38f, .30f}, true},
    }};
    return structures;
}

void StoryArc::BuildCutoffFacilityZone()
{
    state.worldSize = {50.f, 42.f};
    state.playerStart = {6.f, 21.f};
    const auto &structures = CutoffStructures();
    state.obstacles.assign(structures.begin(), structures.end());
    state.anomalies = {
        {{31.5f, 21.f}, 3.2f, 0.f, false, state.cutoffRelaysDisabled >= 2},
    };

    state.npcs.push_back({"ria", "리아", models::CharacterType::Researcher, models::Gender::Female,
                          models::HairStyle::Ponytail, {.36f, .70f, .86f, 1.f}, {4.8f, 19.6f}, {4.8f, 19.6f}, 0.f, 0.f,
                          -1, true, false, state.riaStatus == RiaStatus::Available});
    state.npcs.push_back({"kain", "카인", models::CharacterType::Guard, models::Gender::Male,
                          models::HairStyle::SidePart, {.38f, .44f, .50f, 1.f}, {4.8f, 22.4f}, {4.8f, 22.4f}, 0.f, 0.f,
                          -1, true, false, true});
    state.npcs.push_back({"obs_director", "관측국 현장 책임자", models::CharacterType::Researcher, models::Gender::Male,
                          models::HairStyle::SidePart, {.22f, .30f, .46f, 1.f}, {42.5f, 21.f}, {42.5f, 21.f}, 3.14f,
                          0.f, -1, false, false, true});
    state.npcs.push_back({"obs_field_tech", "관측국 현장 기술자", models::CharacterType::Engineer, models::Gender::Female,
                          models::HairStyle::Bob, {.32f, .42f, .54f, 1.f}, {39.5f, 23.5f}, {39.5f, 23.5f}, 2.8f,
                          0.f, -1, false, false, true});

    state.nodes.push_back({OpNodeKind::CutoffActuator, 0, {21.5f, 11.5f}, 2.2f, "북부 기동기 선로 차단",
                           {1.f, .64f, .28f, 1.f}, state.cutoffRelaysDisabled >= 1, true});
    state.nodes.push_back({OpNodeKind::CutoffActuator, 1, {21.5f, 30.5f}, 2.2f, "남부 기동기 선로 차단",
                           {1.f, .64f, .28f, 1.f}, state.cutoffRelaysDisabled >= 2, true});
    state.nodes.push_back({OpNodeKind::CutoffActuator, 2, {33.5f, 21.0f}, 2.2f, "중앙 송전 중계기 차단",
                           {1.f, .64f, .28f, 1.f}, state.cutoffRelaysDisabled >= 3, true});
    state.nodes.push_back({OpNodeKind::MainPowerBreaker, 0, {41.0f, 21.0f}, 2.6f, "도시 전력 주 차단기 실행 · 독립 전원 확인",
                           {.98f, .36f, .32f, 1.f}, state.cutoffEchoTriggered, true});

    int eid = 1;
    if (!state.cutoffEchoTriggered)
    {
        state.enemies.push_back({eid++, OpEnemyKind::ObservatoryDrone, {20.f, 14.5f}, {20.f, 14.5f}, 3.14f, .45f, 72, 72});
        state.enemies.push_back({eid++, OpEnemyKind::ObservatoryGuard, {23.f, 28.f}, {23.f, 28.f}, 3.14f, .48f, 94, 94});
        state.enemies.push_back({eid++, OpEnemyKind::ObservatoryGuard, {24.f, 12.f}, {24.f, 12.f}, 3.14f, .48f, 92, 92});
        state.enemies.push_back({eid++, OpEnemyKind::ObservatoryDrone, {31.f, 16.5f}, {31.f, 16.5f}, 3.14f, .45f, 74, 74});
        state.enemies.push_back({eid++, OpEnemyKind::ObservatoryGuard, {34.f, 24.5f}, {34.f, 24.5f}, 3.14f, .48f, 98, 98});
        state.enemies.push_back({eid++, OpEnemyKind::ObservatoryDrone, {38.f, 18.f}, {38.f, 18.f}, 3.14f, .45f, 74, 74});
    }
}

void StoryArc::BuildHaloEvacuationZone()
{
    state.worldSize = {54.f, 44.f};
    state.playerStart = {9.f, 22.f};
    const auto &ch = game::GameLevels::Chapter().GetState();
    state.backupWarehouseRevealed = state.backupWarehouseRevealed || ch.detailLedgerFound ||
                                    state.warehouseCluesFound >= 2 || state.evacCommsConnected;

    state.obstacles = {
        {{16.f, 6.f}, {24.f, 11.5f}, 4.2f, {.28f, .32f, .36f}, {.30f, .74f, .86f}, true},
        {{28.f, 26.f}, {38.f, 34.f}, 4.0f, {.26f, .30f, .34f}, {.92f, .48f, .32f}, true},
        {{36.f, 8.f}, {46.f, 14.5f}, 3.8f, {.24f, .29f, .35f}, {.42f, .92f, .64f}, true},
        {{19.f, 19.5f}, {22.f, 24.5f}, 1.8f, {.34f, .28f, .25f}, {.98f, .52f, .28f}, false},
    };

    state.anomalies = {
        {{26.f, 21.f}, 2.6f, 0.f, false, state.evacRouteSecured},
        {{33.f, 24.5f}, 2.2f, 0.f, false, state.evacSideRescueDone},
        {{35.5f, 16.f}, 2.4f, 0.f, false, state.evacCommsConnected},
    };

    state.npcs.push_back({"ria", "리아", models::CharacterType::Researcher, models::Gender::Female,
                          models::HairStyle::Ponytail, {.36f, .70f, .86f, 1.f}, {7.5f, 20.5f}, {7.5f, 20.5f}, 0.f, 0.f,
                          -1, true, false, state.riaStatus == RiaStatus::Available});
    state.npcs.push_back({"kain", "카인", models::CharacterType::Guard, models::Gender::Male,
                          models::HairStyle::SidePart, {.38f, .44f, .50f, 1.f}, {7.5f, 23.5f}, {7.5f, 23.5f}, 0.f, 0.f,
                          -1, true, false, true});
    state.npcs.push_back({"mara", "마라", models::CharacterType::Civilian, models::Gender::Female,
                          models::HairStyle::Bob, {.74f, .54f, .38f, 1.f}, {11.f, 18.f}, {11.f, 18.f}, .3f, 0.f, -1,
                          false, false, !Game::Get().GetState().surfaceExploration});
    state.npcs.push_back({"trapped_0", "거주자 · 07구역", models::CharacterType::Civilian, models::Gender::Female,
                          models::HairStyle::Bob, {.52f, .60f, .66f, 1.f}, {40.f, 30.f}, {12.f, 21.f}, 3.1f, 0.f, -1,
                          false, state.evacSideRescueDone, true});
    state.npcs.push_back({"trapped_1", "부상 주민", models::CharacterType::Civilian, models::Gender::Male,
                          models::HairStyle::Buzz, {.58f, .54f, .48f, 1.f}, {40.5f, 31.4f}, {12.5f, 22.5f}, 3.1f, 0.f,
                          -1, false, state.evacSideRescueDone, true});

    if (state.evacSideRescueDone)
        for (auto &npc : state.npcs)
            if (npc.id == "trapped_0" || npc.id == "trapped_1")
            {
                npc.position = npc.target;
                npc.escorting = false;
            }
    state.nodes.push_back({OpNodeKind::EvacDebrisBarricade, 0, {22.5f, 22.f}, 2.5f,
                           ch.vehicleRepaired ? "광장 집결로 잔해 정리 · 대피 차량 통과 확보"
                                              : "광장 집결로 확보 · 도보 우회로 정리",
                           {1.f, .76f, .32f, 1.f}, state.evacRouteSecured, true});
    state.nodes.push_back({OpNodeKind::ClosedHouseSideAlley, 0, {39.5f, 30.5f}, 2.5f,
                           "닫힌 집 측면 통로 개방 · 실제 거주자 구조",
                           {.96f, .54f, .36f, 1.f}, state.evacSideRescueDone, true});
    if (!state.backupWarehouseRevealed)
    {
        state.nodes.push_back({OpNodeKind::BackupWarehouseClue, 0, {26.f, 13.f}, 2.2f,
                               "현장 표지판 · 예비 전력 배선 추적 (1/2)", {.42f, .86f, .96f, 1.f},
                               state.warehouseCluesFound >= 1, true});
        state.nodes.push_back({OpNodeKind::BackupWarehouseClue, 1, {32.f, 16.f}, 2.2f,
                               "수리 기록 단말 · 예비 창고 위치 특정 (2/2)", {.42f, .86f, .96f, 1.f},
                               state.warehouseCluesFound >= 2, true});
    }
    state.nodes.push_back({OpNodeKind::BackupPowerConsole, 0, {41.5f, 16.5f}, 2.6f,
                           "예비 전원 창고 · 대피소 전력 / 수신 기록 우선순위 결정",
                           {.34f, .96f, .68f, 1.f}, state.evacCommsConnected, true});
    state.nodes.push_back({OpNodeKind::ReturnGate, 0, {48.f, 22.f}, 2.6f, "외부 제어소로 이동 (대피 완료 후)",
                           {.36f, .92f, 1.f, 1.f}, false, state.haloEvacuationComplete});

    int eid = 1;
    if (!state.evacRouteSecured)
    {
        state.enemies.push_back({eid++, OpEnemyKind::ObservatoryDrone, {24.f, 19.5f}, {24.f, 19.5f}, 3.14f, .45f, 70, 70});
        state.enemies.push_back({eid++, OpEnemyKind::RuinStalker, {25.f, 24.5f}, {25.f, 24.5f}, 3.14f, .48f, 82, 82});
        state.enemies.push_back({eid++, OpEnemyKind::VoidSentinel, {27.5f, 22.f}, {27.5f, 22.f}, 3.14f, .50f, 88, 88});
    }
    if (!state.evacSideRescueDone)
    {
        state.enemies.push_back({eid++, OpEnemyKind::RuinStalker, {39.5f, 27.5f}, {39.5f, 27.5f}, 2.5f, .48f, 82, 82});
        state.enemies.push_back({eid++, OpEnemyKind::ObservatoryDrone, {37.5f, 29.5f}, {37.5f, 29.5f}, 2.8f, .45f, 70, 70});
    }
    if (!state.evacCommsConnected)
    {
        state.enemies.push_back({eid++, OpEnemyKind::ObservatoryDrone, {38.f, 17.5f}, {38.f, 17.5f}, 3.14f, .45f, 72, 72});
        state.enemies.push_back({eid++, OpEnemyKind::ObservatoryGuard, {43.f, 19.5f}, {43.f, 19.5f}, 3.14f, .48f, 92, 92});
    }
}

void StoryArc::BuildOuterControlZone()
{
    state.worldSize = {40.f, 32.f};
    state.playerStart = {8.f, 16.f};

    state.obstacles = {
        {{12.f, 6.f}, {28.f, 8.2f}, 3.2f, {.22f, .28f, .34f}, {.34f, .90f, .96f}, true},
        {{12.f, 23.8f}, {28.f, 26.f}, 3.2f, {.22f, .28f, .34f}, {.34f, .90f, .96f}, true},
    };

    state.npcs.push_back({"ria", "리아", models::CharacterType::Researcher, models::Gender::Female,
                          models::HairStyle::Ponytail, {.36f, .70f, .86f, 1.f}, {19.5f, 13.5f}, {19.5f, 13.5f}, 1.4f,
                          0.f, -1, true, false, state.riaStatus == RiaStatus::Available});
    state.npcs.push_back({"kain", "카인", models::CharacterType::Guard, models::Gender::Male,
                          models::HairStyle::SidePart, {.38f, .44f, .50f, 1.f}, {10.5f, 17.5f}, {10.5f, 17.5f}, 0.f,
                          0.f, -1, true, false, true});
    state.npcs.push_back({"tech", "현장 지원 기술자", models::CharacterType::Engineer, models::Gender::Male,
                          models::HairStyle::Buzz, {.72f, .58f, .30f, 1.f}, {22.f, 12.f}, {22.f, 12.f}, 1.8f, 0.f, -1,
                          false, false, true});

    state.nodes.push_back({OpNodeKind::OuterControlPrep, 0, {20.f, 15.f}, 2.6f,
                           "예비 전원 · 통신 · 철수 표식 점검 (안전 거점 확보)",
                           {.34f, .96f, .72f, 1.f}, state.outerControlChecked, true});
    state.nodes.push_back({OpNodeKind::GateThresholdPortal, 0, {32.f, 16.f}, 2.8f,
                           "관문 N-0 내부 진입 (리아 외부 제어 유지)",
                           {.38f, .84f, 1.f, 1.f}, false, state.outerControlChecked});
}

void StoryArc::BuildGateInteriorZone()
{
    state.worldSize = {54.f, 44.f};
    state.playerStart = {7.f, 22.f};

    state.obstacles = {
        {{14.f, 10.f}, {16.5f, 17.5f}, 4.5f, {.16f, .20f, .28f}, {.44f, .74f, 1.f}, true},
        {{14.f, 26.5f}, {16.5f, 34.f}, 4.5f, {.16f, .20f, .28f}, {.44f, .74f, 1.f}, true},
        {{21.5f, 18.8f}, {23.6f, 20.5f}, 1.9f, {.18f, .22f, .32f}, {.58f, .72f, 1.f}, false},
        {{21.5f, 23.5f}, {23.6f, 25.2f}, 1.9f, {.18f, .22f, .32f}, {.58f, .72f, 1.f}, false},
        {{28.f, 13.f}, {31.f, 18.5f}, 4.5f, {.16f, .20f, .28f}, {.52f, .64f, 1.f}, true},
        {{28.f, 25.5f}, {31.f, 31.f}, 4.5f, {.16f, .20f, .28f}, {.52f, .64f, 1.f}, true},
    };

    state.anomalies = {
        {{21.f, 11.f}, 2.4f, 1.5f, true, false},
        {{21.f, 33.f}, 2.4f, -1.5f, true, false},
        {{36.f, 12.f}, 2.4f, 2.2f, true, false},
        {{36.f, 32.f}, 2.4f, -2.2f, true, false},
    };

    state.npcs.push_back({"kain", "카인", models::CharacterType::Guard, models::Gender::Male,
                          models::HairStyle::SidePart, {.38f, .44f, .50f, 1.f}, {5.8f, 23.2f}, {5.8f, 23.2f}, 0.f, 0.f,
                          -1, true, false, true});

    const Vector2 survPos[3] = {{37.f, 20.5f}, {39.f, 22.2f}, {37.5f, 23.8f}};
    const models::Gender survGender[3] = {models::Gender::Female, models::Gender::Male, models::Gender::Male};
    const models::HairStyle survHair[3] = {models::HairStyle::Ponytail, models::HairStyle::SidePart,
                                           models::HairStyle::Buzz};
    for (int i = 0; i < 3; ++i)
    {
        const bool alreadyOut = state.survivors[size_t(i)] == SurvivorStatus::Received;
        state.npcs.push_back({"expedition_" + std::to_string(i), kSurvivorNames[i], models::CharacterType::Explorer,
                              survGender[i], survHair[i], {.58f, .68f, .76f, 1.f}, survPos[i], {10.5f, 22.f}, 3.14f,
                              0.f, i, false, state.survivors[size_t(i)] == SurvivorStatus::Crossing, !alreadyOut});
    }

    // Voluntary exit back to Outer Control safe base so player is never trapped inside GateInterior.
    state.nodes.push_back({OpNodeKind::ReturnGate, 0, {4.5f, 22.f}, 2.4f, "외부 제어소로 잠시 철수 (안전 거점)",
                           {.44f, .92f, .78f, 1.f}, false, true});
    state.nodes.push_back({OpNodeKind::ProofMarker, 0, {34.5f, 19.5f}, 2.4f,
                           "증거 1/3 · 새 표식 번호 직접 확인", {.38f, .92f, .98f, 1.f}, state.proofMarkerRead, true});
    state.nodes.push_back({OpNodeKind::ProofRadio, 0, {35.5f, 22.0f}, 2.4f,
                           "증거 2/3 · 리아 즉석 질문('바람') 무전 응답 확인", {.42f, .96f, .72f, 1.f},
                           state.proofLiveQuestion, true});
    state.nodes.push_back({OpNodeKind::ProofScanner, 0, {34.5f, 24.5f}, 2.4f,
                           "증거 3/3 · 내부 접촉 대 외부 계측 공백 대조", {.86f, .66f, 1.f, 1.f},
                           state.proofInstrumentGap, true});

    state.nodes.push_back({OpNodeKind::BoundaryTestConsole, 0, {11.5f, 22.f}, 2.6f,
                           "경계 횡단 시험 및 카인 점호 진행", {1.f, .78f, .38f, 1.f}, state.boundaryTestDone,
                           state.missingExpeditionConfirmedAlive});

    state.nodes.push_back({OpNodeKind::SurvivorExtract, 0, {10.5f, 22.f}, 2.8f,
                           "탐사대원 현재 응답 대조 · 순차 귀환 인수", {.38f, .98f, .74f, 1.f},
                           state.allSurvivorsReceived, state.chapter3Complete && !state.allSurvivorsReceived});

    state.nodes.push_back({OpNodeKind::AdvanceToCore, 0, {46.f, 22.f}, 2.8f,
                           "관문 N-0 내부 제어 구역 진입 (카인 동행)", {.98f, .44f, .38f, 1.f}, false,
                           state.allSurvivorsReceived});

    int eid = 1;
    if (!state.missingExpeditionConfirmedAlive)
    {
        state.enemies.push_back({eid++, OpEnemyKind::VoidSentinel, {22.f, 17.5f}, {22.f, 17.5f}, 3.14f, .50f, 92, 92});
        state.enemies.push_back({eid++, OpEnemyKind::VoidSentinel, {24.f, 26.5f}, {24.f, 26.5f}, 3.14f, .50f, 92, 92});
        state.enemies.push_back({eid++, OpEnemyKind::RuinStalker, {26.5f, 22.f}, {26.5f, 22.f}, 3.14f, .48f, 82, 82});
    }
    if (state.chapter3Complete && !state.allSurvivorsReceived)
    {
        state.enemies.push_back({eid++, OpEnemyKind::VoidSentinel, {25.f, 22.f}, {25.f, 22.f}, 3.14f, .50f, 96, 96});
        state.enemies.push_back({eid++, OpEnemyKind::ObservatoryDrone, {28.f, 19.5f}, {28.f, 19.5f}, 3.14f, .46f, 75, 75});
    }
}

void StoryArc::BuildGateCoreZone()
{
    state.worldSize = {52.f, 44.f};
    state.playerStart = {7.f, 22.f};

    state.obstacles = {
        {{16.f, 13.f}, {18.5f, 16.f}, 3.6f, {.18f, .23f, .30f}, {.34f, .86f, .96f}, true},
        {{16.f, 28.f}, {18.5f, 31.f}, 3.6f, {.18f, .23f, .30f}, {.34f, .86f, .96f}, true},
        {{22.f, 19.5f}, {24.2f, 24.5f}, 1.8f, {.20f, .24f, .34f}, {.44f, .78f, 1.f}, false},
        {{27.5f, 13.5f}, {29.5f, 15.5f}, 1.9f, {.20f, .24f, .34f}, {.96f, .56f, .32f}, false},
        {{27.5f, 28.5f}, {29.5f, 30.5f}, 1.9f, {.20f, .24f, .34f}, {.96f, .56f, .32f}, false},
        {{32.f, 19.5f}, {36.f, 24.5f}, 4.8f, {.16f, .20f, .26f}, {.96f, .42f, .32f}, true},
    };

    state.anomalies = {
        {{42.f, 10.f}, 2.6f, 2.4f, true, false},
        {{42.f, 34.f}, 2.6f, -2.4f, true, false},
    };

    state.npcs.push_back({"kain", "카인", models::CharacterType::Guard, models::Gender::Male,
                          models::HairStyle::SidePart, {.38f, .44f, .50f, 1.f}, {5.8f, 23.2f}, {5.8f, 23.2f}, 0.f, 0.f,
                          -1, true, false, true});

    state.nodes.push_back({OpNodeKind::CoreControlPoint, 0, {25.f, 10.5f}, 2.4f,
                           "내부 제어점 A 해제 (북쪽 동조 단말)", {.38f, .92f, 1.f, 1.f},
                           state.controlPointsDisabled[0], true});
    state.nodes.push_back({OpNodeKind::CoreControlPoint, 1, {25.f, 33.5f}, 2.4f,
                           "내부 제어점 B 해제 (남쪽 동조 단말)", {.38f, .92f, 1.f, 1.f},
                           state.controlPointsDisabled[1], true});
    state.nodes.push_back({OpNodeKind::CoreReturnLine, 0, {7.5f, 22.f}, 2.8f,
                           "귀환선 탈출 (핵 정지 후 외부 제어소로 복귀)", {.32f, 1.f, .62f, 1.f},
                           state.returnConfirmed, true});

    int eid = 1;
    const Vector2 couplingPos[4] = {{31.0f, 19.2f}, {31.0f, 24.8f}, {37.0f, 19.2f}, {37.0f, 24.8f}};
    if (!state.coreStopped)
    {
        for (int i = 0; i < 4; ++i)
        {
            if (i < state.couplingsDestroyed)
            {
                continue;
            }
            OpEnemy c;
            c.id = eid++;
            c.kind = OpEnemyKind::CoreCoupling;
            c.position = couplingPos[i];
            c.home = couplingPos[i];
            c.radius = .72f;
            c.health = 85;
            c.maxHealth = 85;
            c.couplingIndex = i;
            c.active = true;
            state.enemies.push_back(c);
        }
        state.enemies.push_back({eid++, OpEnemyKind::VoidSentinel, {24.f, 16.f}, {24.f, 16.f}, 3.14f, .50f, 102, 102});
        state.enemies.push_back({eid++, OpEnemyKind::VoidSentinel, {24.f, 28.f}, {24.f, 28.f}, 3.14f, .50f, 102, 102});
        state.enemies.push_back({eid++, OpEnemyKind::ObservatoryDrone, {38.f, 14.f}, {38.f, 14.f}, 3.14f, .46f, 76, 76});
        state.enemies.push_back({eid++, OpEnemyKind::ObservatoryDrone, {38.f, 30.f}, {38.f, 30.f}, 3.14f, .46f, 76, 76});
    }
}

void StoryArc::BuildBrinaHarborZone()
{
    state.worldSize = {48.f, 40.f};
    state.playerStart = {24.f, 4.f};

    // Sea-pylon harbor piers, buoy rigging, and cable depot structures
    state.obstacles = DistrictStructures(OperationZone::BrinaHarbor);

    state.npcs.push_back({"kain", "카인", models::CharacterType::Guard, models::Gender::Male, models::HairStyle::Buzz,
                          {.36f, .52f, .64f, 1.f}, {9.f, 21.f}, {9.f, 21.f}, 0.f, 0.f, -1, true, false, true, false});
    state.npcs.push_back({"sera", "세라", models::CharacterType::Engineer, models::Gender::Female, models::HairStyle::Ponytail,
                          {.22f, .66f, .76f, 1.f}, {15.f, 12.5f}, {15.f, 12.5f}, 3.14f, 0.f, -1, state.ch2SeraJoined,
                          false, true, false});

    state.nodes.push_back({OpNodeKind::BrinaArrival, 0, {15.f, 13.f}, 2.6f,
                           "정비소 앞 · 세라", {.36f, .92f, 1.f, 1.f},
                           state.ch2BrinaArrived, true});
    state.nodes.push_back({OpNodeKind::TidalBuoyRepair, 0, {12.f, 30.f}, 2.5f,
                           "1번 잔교 · 간조 중계 부표 수리", {.98f, .82f, .34f, 1.f},
                           state.ch2BuoyRepaired, true});
    state.nodes.push_back({OpNodeKind::SubseaCableScan, 0, {37.f, 28.f}, 2.5f,
                           "2번 잔교 · 해저 전선 추적", {.34f, .96f, .88f, 1.f},
                           state.ch2CableScanned, true});
    state.nodes.push_back({OpNodeKind::PersonalSeraLighthouse, 0, {28.f, 20.f}, 2.4f,
                           "[동료 의뢰] 세라 · 가라앉은 신호등", {.56f, .92f, 1.f, 1.f},
                           state.personalSeraLighthouseDone, state.ch2SeraJoined});
    state.nodes.push_back({OpNodeKind::PersonalKainRollCall, 0, {8.f, 21.f}, 2.4f,
                           "[동료 의뢰] 카인 · 지워진 점호부", {.96f, .78f, .42f, 1.f},
                           state.personalKainRollCallDone, state.chapter4Complete});

    int eid = 1;
    if (!state.ch2CableScanned)
    {
        state.enemies.push_back({eid++, OpEnemyKind::ObservatoryDrone, {26.f, 13.f}, {26.f, 13.f}, 3.14f, .46f, 70, 70});
        state.enemies.push_back({eid++, OpEnemyKind::ObservatoryDrone, {32.f, 22.f}, {32.f, 22.f}, 3.14f, .46f, 70, 70});
        state.enemies.push_back({eid++, OpEnemyKind::ObservatoryGuard, {35.f, 27.f}, {35.f, 27.f}, 3.14f, .48f, 82, 82});
    }
}

void StoryArc::BuildN4HaloReefZone()
{
    state.worldSize = {48.f, 40.f};
    state.playerStart = {24.f, 4.f};

    // Submerged Halo-07 eastern facade fragments protruding above the reef tide
    state.obstacles = DistrictStructures(OperationZone::N4HaloReef);

    state.anomalies.push_back({{19.f, 20.f}, 3.2f, .4f, true, state.ch2HaloReefFound});
    state.anomalies.push_back({{31.f, 21.f}, 3.6f, 1.9f, true, state.ch2OrinJoined});

    state.npcs.push_back({"kain", "카인", models::CharacterType::Guard, models::Gender::Male, models::HairStyle::Buzz,
                          {.36f, .52f, .64f, 1.f}, {8.5f, 21.f}, {8.5f, 21.f}, 0.f, 0.f, -1, true, false, true, false});
    state.npcs.push_back({"sera", "세라", models::CharacterType::Engineer, models::Gender::Female, models::HairStyle::Ponytail,
                          {.22f, .66f, .76f, 1.f}, {8.5f, 19.f}, {8.5f, 19.f}, 0.f, 0.f, -1, true, false, true, false});
    if (!state.ch2OrinDefected)
    {
        state.npcs.push_back({"orin", "오린", models::CharacterType::Researcher, models::Gender::Male, models::HairStyle::SidePart,
                              {.54f, .58f, .72f, 1.f}, {9.f, 14.5f}, {9.f, 14.5f}, 3.14f, 0.f, -1, state.ch2OrinJoined,
                              false, true, false});
    }

    state.nodes.push_back({OpNodeKind::HaloReefInspect, 0, {13.f, 21.f}, 2.6f,
                           "수몰 정류장 · 헤일로 단면 조사", {.36f, .92f, 1.f, 1.f},
                           state.ch2HaloReefFound, true});
    state.nodes.push_back({OpNodeKind::DuplicateLampCheck, 0, {22.f, 15.f}, 2.5f,
                           "가로등 아래 · 휴대 조명 대조", {.98f, .86f, .38f, 1.f},
                           state.ch2LampSerialChecked, true});
    state.nodes.push_back({OpNodeKind::OrinMeet, 0, {9.f, 15.f}, 2.6f,
                           "기록관의 천막 · 오린", {.72f, .84f, 1.f, 1.f},
                           state.ch2OrinJoined, !state.ch2OrinDefected});
    state.nodes.push_back({OpNodeKind::PersonalOrinFootnotes, 0, {28.f, 13.f}, 2.4f,
                           state.ch2OrinDefected ? "[보관 기록] 오린의 각주 사본" : "[동료 의뢰] 오린 · 삭제된 각주", {.76f, .74f, 1.f, 1.f},
                           state.personalOrinFootnotesDone, state.ch2OrinJoined});
    state.nodes.push_back({OpNodeKind::N4BulkheadPortal, 0, {38.f, 27.f}, 2.8f,
                           "수몰 아치 · N-4 심부 진입", {.32f, 1.f, .86f, 1.f},
                           false, true});

    int eid = 1;
    if (!state.ch2HardlinersDefeated)
    {
        state.enemies.push_back({eid++, OpEnemyKind::ObservatoryGuard, {21.f, 24.f}, {21.f, 24.f}, 3.14f, .48f, 88, 88});
        state.enemies.push_back({eid++, OpEnemyKind::ObservatoryGuard, {34.f, 23.f}, {34.f, 23.f}, 3.14f, .48f, 88, 88});
        state.enemies.push_back({eid++, OpEnemyKind::RuinStalker, {35.f, 16.f}, {35.f, 16.f}, 3.14f, .50f, 94, 94});
    }
}

void StoryArc::BuildN4SubmergedCoreZone()
{
    state.worldSize = {48.f, 36.f};
    state.playerStart = {6.f, 18.f};

    // Pressurized underwater dome ribs and central acoustic echo chamber
    state.obstacles.push_back({{0.f, 0.f}, {48.f, 2.f}, 3.6f, {.12f, .18f, .26f, 1.f}, {.26f, .76f, .92f, 1.f}, true});
    state.obstacles.push_back({{0.f, 34.f}, {48.f, 36.f}, 3.6f, {.12f, .18f, .26f, 1.f}, {.26f, .76f, .92f, 1.f}, true});
    state.obstacles.push_back({{0.f, 0.f}, {2.f, 36.f}, 3.6f, {.12f, .18f, .26f, 1.f}, {.26f, .76f, .92f, 1.f}, true});
    state.obstacles.push_back({{46.f, 0.f}, {48.f, 36.f}, 3.6f, {.12f, .18f, .26f, 1.f}, {.26f, .76f, .92f, 1.f}, true});
    state.obstacles.push_back({{14.f, 10.f}, {17.f, 14.f}, 2.4f, {.18f, .28f, .38f, 1.f}, {.34f, .88f, 1.f, 1.f}, true});
    state.obstacles.push_back({{14.f, 22.f}, {17.f, 26.f}, 2.4f, {.18f, .28f, .38f, 1.f}, {.34f, .88f, 1.f, 1.f}, true});
    state.obstacles.push_back({{28.f, 11.f}, {31.f, 14.5f}, 2.4f, {.18f, .28f, .38f, 1.f}, {.34f, .88f, 1.f, 1.f}, true});
    state.obstacles.push_back({{28.f, 21.5f}, {31.f, 25.f}, 2.4f, {.18f, .28f, .38f, 1.f}, {.34f, .88f, 1.f, 1.f}, true});

    state.anomalies.push_back({{24.f, 18.f}, 4.2f, .8f, true, state.ch2ChannelChoice == NereusChannelChoice::CloseChannel});

    state.npcs.push_back({"kain", "카인", models::CharacterType::Guard, models::Gender::Male, models::HairStyle::Buzz,
                          {.36f, .52f, .64f, 1.f}, {8.5f, 19.5f}, {8.5f, 19.5f}, 0.f, 0.f, -1, true, false, true, false});
    state.npcs.push_back({"sera", "세라", models::CharacterType::Engineer, models::Gender::Female, models::HairStyle::Ponytail,
                          {.22f, .66f, .76f, 1.f}, {8.5f, 16.5f}, {8.5f, 16.5f}, 0.f, 0.f, -1, true, false, true, false});
    if (!state.ch2OrinDefected)
    {
        state.npcs.push_back({"orin", "오린", models::CharacterType::Researcher, models::Gender::Male, models::HairStyle::SidePart,
                              {.54f, .58f, .72f, 1.f}, {38.f, 18.f}, {38.f, 18.f}, 3.14f, 0.f, -1, true, false, true, false});
    }

    state.nodes.push_back({OpNodeKind::ReturnGate, 0, {5.f, 18.f}, 2.6f,
                           "해수면 부상 · N-4 암초 복귀", {.44f, .92f, .72f, 1.f}, false, true});
    state.nodes.push_back({OpNodeKind::N4VoiceTerminal, 0, {20.f, 18.f}, 2.6f,
                           "N-4 잔향 음성 검증 단말", {.36f, .94f, 1.f, 1.f},
                           state.ch2N4VoiceVerified, true});
    state.nodes.push_back({OpNodeKind::N4SyncOverride, 0, {33.f, 18.f}, 2.6f,
                           "수몰 관문 N-4 동조 채널 제어", {.98f, .80f, .34f, 1.f},
                           state.ch2ChannelChoice != NereusChannelChoice::None, true});
    state.nodes.push_back({OpNodeKind::N4OrinLockdown, 0, {40.f, 18.f}, 2.6f,
                           "격벽 비상 해제 · 오린 추적", {1.f, .52f, .44f, 1.f},
                           state.chapter2NereusComplete, state.ch2ChannelChoice != NereusChannelChoice::None});

    int eid = 1;
    if (!state.ch2HardlinersDefeated)
    {
        state.enemies.push_back({eid++, OpEnemyKind::ObservatoryGuard, {23.f, 13.f}, {23.f, 13.f}, 3.14f, .48f, 92, 92});
        state.enemies.push_back({eid++, OpEnemyKind::ObservatoryGuard, {23.f, 23.f}, {23.f, 23.f}, 3.14f, .48f, 92, 92});
        state.enemies.push_back({eid++, OpEnemyKind::ObservatoryDrone, {34.f, 13.f}, {34.f, 13.f}, 3.14f, .46f, 78, 78});
        state.enemies.push_back({eid++, OpEnemyKind::VoidSentinel, {34.f, 23.f}, {34.f, 23.f}, 3.14f, .50f, 104, 104});
    }
}

void StoryArc::BuildSolisPortZone()
{
    state.worldSize = {50.f, 40.f};
    state.playerStart = {24.f, 4.f};

    // Frozen freighter berths, customs gantries, and orbital traffic tower
    state.obstacles = DistrictStructures(OperationZone::SolisPort);

    state.npcs.push_back({"kain", "카인", models::CharacterType::Guard, models::Gender::Male, models::HairStyle::Buzz,
                          {.36f, .52f, .64f, 1.f}, {8.5f, 21.f}, {8.5f, 21.f}, 0.f, 0.f, -1, true, false, true, false});
    state.npcs.push_back({"sera", "세라", models::CharacterType::Engineer, models::Gender::Female, models::HairStyle::Ponytail,
                          {.22f, .66f, .76f, 1.f}, {8.5f, 19.f}, {8.5f, 19.f}, 0.f, 0.f, -1, true, false, true, false});
    state.npcs.push_back({"vera", "베라", models::CharacterType::Pilot, models::Gender::Female, models::HairStyle::Bob,
                          {.72f, .58f, .32f, 1.f}, {32.f, 29.5f}, {32.f, 29.5f}, 3.14f, 0.f, -1, state.ch3VeraJoined,
                          false, true, false});

    state.nodes.push_back({OpNodeKind::SolisPortInspect, 0, {10.f, 8.f}, 2.6f,
                           "세관 출입구 · 정지 화물선 조사", {.98f, .82f, .44f, 1.f},
                           state.ch3PortInfiltrated, true});
    state.nodes.push_back({OpNodeKind::VeraControlMeet, 0, {32.f, 29.f}, 2.6f,
                           "관제탑 앞 · 베라", {.42f, .92f, 1.f, 1.f},
                           state.ch3VeraJoined, true});
    state.nodes.push_back({OpNodeKind::PersonalVera47Ships, 0, {10.f, 27.f}, 2.4f,
                           "[동료 의뢰] 베라 · 도착하지 않은 47척", {1.f, .86f, .48f, 1.f},
                           state.personalVera47ShipsDone, state.ch3VeraJoined});
    state.nodes.push_back({OpNodeKind::ArkaDescentShuttle, 0, {40.f, 21.f}, 2.8f,
                           "강하장 · 무명지 봉쇄 우회", {.56f, .96f, .78f, 1.f},
                           state.ch3UnnamedDescended, state.ch3VeraJoined});

    int eid = 1;
    if (!state.ch3VeraJoined)
    {
        state.enemies.push_back({eid++, OpEnemyKind::ObservatoryGuard, {21.f, 18.f}, {21.f, 18.f}, 3.14f, .48f, 94, 94});
        state.enemies.push_back({eid++, OpEnemyKind::ObservatoryGuard, {32.f, 22.f}, {32.f, 22.f}, 3.14f, .48f, 94, 94});
        state.enemies.push_back({eid++, OpEnemyKind::ObservatoryDrone, {35.f, 17.f}, {35.f, 17.f}, 3.14f, .46f, 80, 80});
    }
}

void StoryArc::BuildUnnamedN00Zone()
{
    state.worldSize = {52.f, 40.f};
    state.playerStart = {24.f, 4.f};

    // Nameless obsidian monolith avenues flanking the sealed Origin Gate N-00
    state.obstacles = DistrictStructures(OperationZone::UnnamedN00);

    state.anomalies.push_back({{23.f, 14.f}, 3.4f, .5f, true, state.ch3ArchiveDecoded});
    state.anomalies.push_back({{23.f, 26.f}, 3.4f, 2.2f, true, state.ch3AnchorVoiceTriggered});
    state.anomalies.push_back({{36.f, 20.f}, 4.0f, 1.1f, true, state.chapter3ArkaComplete});

    state.npcs.push_back({"kain", "카인", models::CharacterType::Guard, models::Gender::Male, models::HairStyle::Buzz,
                          {.36f, .52f, .64f, 1.f}, {8.5f, 21.f}, {8.5f, 21.f}, 0.f, 0.f, -1, true, false, true, false});
    state.npcs.push_back({"sera", "세라", models::CharacterType::Engineer, models::Gender::Female, models::HairStyle::Ponytail,
                          {.22f, .66f, .76f, 1.f}, {8.5f, 19.f}, {8.5f, 19.f}, 0.f, 0.f, -1, true, false, true, false});
    state.npcs.push_back({"vera", "베라", models::CharacterType::Pilot, models::Gender::Female, models::HairStyle::Bob,
                          {.72f, .58f, .32f, 1.f}, {10.5f, 20.f}, {10.5f, 20.f}, 0.f, 0.f, -1, true, false, true, false});

    state.nodes.push_back({OpNodeKind::UnnamedArchive, 0, {10.f, 12.f}, 2.6f,
                           "기록 석주 · 원점 기록고 해독", {.72f, .86f, 1.f, 1.f},
                           state.ch3ArchiveDecoded, true});
    state.nodes.push_back({OpNodeKind::N00AnchorTerminal, 0, {24.f, 18.f}, 2.6f,
                           "중앙 석주 · 기준점 기록 대조", {.98f, .84f, .38f, 1.f},
                           state.ch3AnchorVoiceTriggered, true});
    state.nodes.push_back({OpNodeKind::N00DomePortal, 0, {40.f, 29.f}, 2.8f,
                           "성도 아치 · N-00 돔 진입", {.46f, 1.f, .92f, 1.f},
                           false, true});

    int eid = 1;
    if (!state.chapter3ArkaComplete)
    {
        state.enemies.push_back({eid++, OpEnemyKind::VoidSentinel, {20.f, 16.f}, {20.f, 16.f}, 3.14f, .50f, 108, 108});
        state.enemies.push_back({eid++, OpEnemyKind::VoidSentinel, {26.f, 24.f}, {26.f, 24.f}, 3.14f, .50f, 108, 108});
        state.enemies.push_back({eid++, OpEnemyKind::ObservatoryGuard, {35.f, 15.f}, {35.f, 15.f}, 3.14f, .48f, 96, 96});
        state.enemies.push_back({eid++, OpEnemyKind::ObservatoryGuard, {35.f, 25.f}, {35.f, 25.f}, 3.14f, .48f, 96, 96});
    }
}

void StoryArc::BuildN00OriginDomeZone()
{
    state.worldSize = {54.f, 42.f};
    state.playerStart = {6.f, 21.f};

    // Grand circular star-map dome walls & luminous astronomical pillars
    state.obstacles.push_back({{0.f, 0.f}, {54.f, 2.f}, 4.5f, {.10f, .12f, .20f, 1.f}, {.92f, .82f, .48f, 1.f}, true});
    state.obstacles.push_back({{0.f, 40.f}, {54.f, 42.f}, 4.5f, {.10f, .12f, .20f, 1.f}, {.92f, .82f, .48f, 1.f}, true});
    state.obstacles.push_back({{0.f, 0.f}, {2.f, 42.f}, 4.5f, {.10f, .12f, .20f, 1.f}, {.92f, .82f, .48f, 1.f}, true});
    state.obstacles.push_back({{52.f, 0.f}, {54.f, 42.f}, 4.5f, {.10f, .12f, .20f, 1.f}, {.92f, .82f, .48f, 1.f}, true});
    state.obstacles.push_back({{15.f, 12.f}, {18.f, 15.f}, 3.4f, {.14f, .18f, .28f, 1.f}, {.56f, .86f, 1.f, 1.f}, true});
    state.obstacles.push_back({{15.f, 27.f}, {18.f, 30.f}, 3.4f, {.14f, .18f, .28f, 1.f}, {.56f, .86f, 1.f, 1.f}, true});
    state.obstacles.push_back({{32.f, 12.f}, {35.f, 15.f}, 3.4f, {.14f, .18f, .28f, 1.f}, {.98f, .84f, .44f, 1.f}, true});
    state.obstacles.push_back({{32.f, 27.f}, {35.f, 30.f}, 3.4f, {.14f, .18f, .28f, 1.f}, {.98f, .84f, .44f, 1.f}, true});

    state.anomalies.push_back({{27.f, 21.f}, 6.0f, 0.f, true, state.ch3SkyClimaxSeen});
    state.anomalies.push_back({{40.f, 21.f}, 4.5f, 1.57f, true, state.chapter3ArkaComplete});

    state.npcs.push_back({"kain", "카인", models::CharacterType::Guard, models::Gender::Male, models::HairStyle::Buzz,
                          {.36f, .52f, .64f, 1.f}, {9.f, 22.5f}, {9.f, 22.5f}, 0.f, 0.f, -1, true, false, true, false});
    state.npcs.push_back({"sera", "세라", models::CharacterType::Engineer, models::Gender::Female, models::HairStyle::Ponytail,
                          {.22f, .66f, .76f, 1.f}, {9.f, 19.5f}, {9.f, 19.5f}, 0.f, 0.f, -1, true, false, true, false});
    state.npcs.push_back({"vera", "베라", models::CharacterType::Pilot, models::Gender::Female, models::HairStyle::Bob,
                          {.72f, .58f, .32f, 1.f}, {11.f, 21.f}, {11.f, 21.f}, 0.f, 0.f, -1, true, false, true, false});
    state.npcs.push_back({"orin", "오린", models::CharacterType::Researcher, models::Gender::Male, models::HairStyle::SidePart,
                          {.54f, .58f, .72f, 1.f}, {25.5f, 21.f}, {25.5f, 21.f}, 3.14f, 0.f, -1, false, false, true, false});

    state.nodes.push_back({OpNodeKind::ReturnGate, 0, {5.f, 21.f}, 2.6f,
                           "무명지 지표로 복귀", {.44f, .92f, .72f, 1.f}, false, true});
    state.nodes.push_back({OpNodeKind::N00OrinConfront, 0, {25.5f, 21.f}, 2.8f,
                           "오린과 대면 · 밤하늘 성도 개방", {.98f, .86f, .44f, 1.f},
                           state.ch3SkyClimaxSeen, true});
    state.nodes.push_back({OpNodeKind::N00EndingConsole, 0, {40.f, 21.f}, 2.8f,
                           "원점 관문 N-00 최종 결정 콘솔", {.42f, 1.f, .96f, 1.f},
                           state.chapter3ArkaComplete, state.ch3SkyClimaxSeen});

    int eid = 1;
    if (!state.ch3OrinConfronted && !state.chapter3ArkaComplete)
    {
        state.enemies.push_back({eid++, OpEnemyKind::VoidSentinel, {19.f, 16.f}, {19.f, 16.f}, 3.14f, .50f, 112, 112});
        state.enemies.push_back({eid++, OpEnemyKind::VoidSentinel, {19.f, 26.f}, {19.f, 26.f}, 3.14f, .50f, 112, 112});
        state.enemies.push_back({eid++, OpEnemyKind::ObservatoryDrone, {34.f, 17.f}, {34.f, 17.f}, 3.14f, .46f, 84, 84});
        state.enemies.push_back({eid++, OpEnemyKind::ObservatoryDrone, {34.f, 25.f}, {34.f, 25.f}, 3.14f, .46f, 84, 84});
        state.enemies.push_back({eid++, OpEnemyKind::VoidSentinel, {41.f, 16.f}, {41.f, 16.f}, 3.14f, .50f, 112, 112});
        state.enemies.push_back({eid++, OpEnemyKind::ObservatoryDrone, {39.f, 26.f}, {39.f, 26.f}, 3.14f, .46f, 84, 84});
    }
}

void StoryArc::RefreshNodeStates()
{
    for (auto &n : state.nodes)
    {
        switch (n.kind)
        {
        case OpNodeKind::WaterwayBeacon:
            n.completed = state.returnBeaconPlaced;
            break;
        case OpNodeKind::DistortionPylon:
            n.completed = (state.stabilizedPylonMask & (1u << n.index)) != 0;
            break;
        case OpNodeKind::SurveySensorArray:
            n.completed = state.surveySensorsInspected;
            break;
        case OpNodeKind::SideEmergencyGrid:
            n.visible = state.returnBeaconPlaced;
            n.completed = state.sideEmergencyGridReady;
            break;
        case OpNodeKind::SideMissingBelongings:
            n.visible = state.kainRetreatRevealed;
            n.completed = state.sideMissingBelongingsDelivered;
            break;
        case OpNodeKind::SurveyTerminal:
            n.completed = state.surveyStationInvestigated;
            break;
        case OpNodeKind::OldCampRollCall:
            n.completed = state.oldCampInvestigated && state.kainRetreatRevealed;
            break;
        case OpNodeKind::RelaySwitch:
            n.completed = (state.restoredRelayMask & (1u << n.index)) != 0;
            break;
        case OpNodeKind::VeilVaultTerminal:
            n.completed = state.veilHypothesisFound && state.observatoryDocsFound;
            break;
        case OpNodeKind::CutoffActuator:
            n.completed = (state.disabledCutoffMask & (1u << n.index)) != 0;
            break;
        case OpNodeKind::MainPowerBreaker:
            n.completed = state.cutoffEchoTriggered;
            break;
        case OpNodeKind::EvacDebrisBarricade:
            n.completed = state.evacRouteSecured;
            break;
        case OpNodeKind::ClosedHouseSideAlley:
            n.completed = state.evacSideRescueDone;
            break;
        case OpNodeKind::BackupWarehouseClue:
            n.visible = !state.backupWarehouseRevealed;
            n.completed = n.completed || state.warehouseCluesFound >= 2 ||
                          (state.warehouseCluesFound > n.index &&
                           std::none_of(state.nodes.begin(), state.nodes.end(), [](const OpNode &o) {
                               return o.kind == OpNodeKind::BackupWarehouseClue && o.completed;
                           }));
            break;
        case OpNodeKind::BackupPowerConsole:
            n.completed = state.evacCommsConnected;
            n.visible = state.backupWarehouseRevealed || state.evacCommsConnected;
            break;
        case OpNodeKind::OuterControlPrep:
            n.completed = state.outerControlChecked;
            break;
        case OpNodeKind::GateThresholdPortal:
            n.visible = state.outerControlChecked;
            break;
        case OpNodeKind::ProofMarker:
            n.completed = state.proofMarkerRead;
            break;
        case OpNodeKind::ProofRadio:
            n.completed = state.proofLiveQuestion;
            break;
        case OpNodeKind::ProofScanner:
            n.completed = state.proofInstrumentGap;
            break;
        case OpNodeKind::BoundaryTestConsole:
            n.completed = state.boundaryTestDone;
            n.visible = state.missingExpeditionConfirmedAlive;
            break;
        case OpNodeKind::SurvivorExtract:
            n.completed = state.allSurvivorsReceived;
            n.visible = state.chapter3Complete && !state.allSurvivorsReceived;
            break;
        case OpNodeKind::AdvanceToCore:
            n.visible = state.allSurvivorsReceived;
            break;
        case OpNodeKind::CoreControlPoint:
            n.completed = n.index >= 0 && n.index < 2 && state.controlPointsDisabled[size_t(n.index)];
            break;
        case OpNodeKind::CoreReturnLine:
            n.completed = state.returnConfirmed;
            break;
        case OpNodeKind::ReturnGate:
            if (state.activeZone == OperationZone::HaloEvacuation)
            {
                n.visible = state.haloEvacuationComplete;
            }
            break;
        case OpNodeKind::BrinaArrival:
            n.completed = state.ch2BrinaArrived;
            break;
        case OpNodeKind::TidalBuoyRepair:
            n.completed = state.ch2BuoyRepaired;
            n.visible = n.completed || (state.ch2BrinaArrived && state.saga.floats == 3);
            break;
        case OpNodeKind::SubseaCableScan:
            n.completed = state.ch2CableScanned && state.ch2SeraJoined;
            n.visible = state.ch2BuoyRepaired;
            break;
        case OpNodeKind::HaloReefInspect:
            n.completed = state.ch2HaloReefFound;
            break;
        case OpNodeKind::DuplicateLampCheck:
            n.completed = state.ch2LampSerialChecked;
            n.visible = n.completed || (state.ch2HaloReefFound && state.saga.bearings == 2);
            break;
        case OpNodeKind::OrinMeet:
            n.completed = state.ch2OrinJoined;
            n.visible = state.ch2LampSerialChecked && !state.ch2OrinDefected;
            break;
        case OpNodeKind::N4BulkheadPortal:
            n.visible = state.ch2OrinJoined && state.ch2LampSerialChecked && state.ch2HaloReefFound;
            break;
        case OpNodeKind::N4VoiceTerminal:
            n.completed = state.ch2N4VoiceVerified;
            break;
        case OpNodeKind::N4SyncOverride:
            n.completed = state.ch2ChannelChoice != NereusChannelChoice::None;
            n.visible = n.completed || (state.ch2N4VoiceVerified && state.saga.pumps == 3);
            break;
        case OpNodeKind::N4OrinLockdown:
            n.completed = state.chapter2NereusComplete;
            n.visible = state.ch2ChannelChoice != NereusChannelChoice::None;
            break;
        case OpNodeKind::SolisPortInspect:
            n.completed = state.ch3PortInfiltrated;
            break;
        case OpNodeKind::VeraControlMeet:
            n.completed = state.ch3VeraJoined;
            n.visible = n.completed || (state.ch3PortInfiltrated && ActiveTask() != SagaTask::Manifests);
            break;
        case OpNodeKind::ArkaDescentShuttle:
            n.completed = state.ch3UnnamedDescended;
            n.visible = state.ch3VeraJoined;
            break;
        case OpNodeKind::UnnamedArchive:
            n.completed = state.ch3ArchiveDecoded;
            break;
        case OpNodeKind::N00AnchorTerminal:
            n.completed = state.ch3AnchorVoiceTriggered;
            n.visible = n.completed || (state.ch3ArchiveDecoded && state.saga.glyphs == 4);
            break;
        case OpNodeKind::N00DomePortal:
            n.visible = state.ch3AnchorVoiceTriggered && state.ch3ArchiveDecoded;
            break;
        case OpNodeKind::N00OrinConfront:
            n.completed = state.ch3SkyClimaxSeen;
            n.visible = n.completed || state.saga.legs == 3;
            break;
        case OpNodeKind::N00EndingConsole:
            n.completed = state.chapter3ArkaComplete;
            n.visible = state.ch3SkyClimaxSeen;
            break;
        case OpNodeKind::PersonalKainRollCall:
            n.completed = state.personalKainRollCallDone;
            n.visible = state.chapter4Complete;
            break;
        case OpNodeKind::PersonalSeraLighthouse:
            n.completed = state.personalSeraLighthouseDone;
            n.visible = state.ch2SeraJoined;
            break;
        case OpNodeKind::PersonalOrinFootnotes:
            n.completed = state.personalOrinFootnotesDone;
            n.visible = state.ch2OrinJoined;
            break;
        case OpNodeKind::PersonalVera47Ships:
            n.completed = state.personalVera47ShipsDone;
            n.visible = state.ch3VeraJoined;
            break;
        default:
            break;
        }
        // The installation stays in the world, but an empty work spot cannot replay a departed NPC.
        if (n.completed && state.activeZone >= OperationZone::BrinaHarbor && IsOutdoorZone(state.activeZone))
            n.visible = false;
    }
}

bool StoryArcState::PulseActive() const
{
    if (activeZone == OperationZone::GateCore) return !coreStopped;
    return activeZone == OperationZone::N00OriginDome && !ch3SkyClimaxSeen &&
           ch2ChannelChoice == NereusChannelChoice::KeepEcho &&
           std::any_of(enemies.begin(), enemies.end(), [](const OpEnemy &e) { return e.active && e.health > 0; });
}

void StoryArc::Update(float dt)
{
    if (state.epilogueTransitionSeconds > 0.f)
    {
        state.epilogueTransitionSeconds = (std::max)(0.f, state.epilogueTransitionSeconds - dt);
    }
    if (!IsActive())
    {
        return;
    }
    state.invulnerability = (std::max)(0.f, state.invulnerability - dt);
    state.muzzleFlash = (std::max)(0.f, state.muzzleFlash - dt);
    state.meleeSeconds = (std::max)(0.f, state.meleeSeconds - dt);
    state.scannerCooldown = (std::max)(0.f, state.scannerCooldown - dt);
    if (state.scannerPulseRadius > 0.f)
    {
        state.scannerPulseRadius += dt * 18.f;
        if (state.scannerPulseRadius > 34.f)
        {
            state.scannerPulseRadius = 0.f;
        }
    }

    if (state.PulseActive())
    {
        state.pulseWaveTimer += dt;
        if (state.pulseWaveTimer >= StoryArcState::kPulsePeriod)
        {
            state.pulseWaveTimer = 0.f;
            state.pulseWaveRadius = 1.f;
        }
        if (state.pulseWaveRadius > 0.f)
        {
            const float prevR = state.pulseWaveRadius;
            state.pulseWaveRadius += dt * 9.5f;
            const auto &w = Game::Get().GetState();
            const float dist = Game::Distance(w.playerPosition, state.PulseCenter());
            if (dist >= prevR - .45f && dist <= state.pulseWaveRadius + .45f && !w.playerMotion.mobility.Invulnerable())
            {
                DamagePlayer(10);
            }
            if (state.pulseWaveRadius > 22.f)
            {
                state.pulseWaveRadius = 0.f;
            }
        }
    }
    else
    {
        state.pulseWaveTimer = state.pulseWaveRadius = 0.f;
    }

    UpdateField(dt);
    UpdateAnomalies(dt);
    UpdateEnemies(dt);
    UpdateNpcs(dt);
    UpdateBullets(dt);
    RefreshNodeStates();

    for (auto &tr : state.tracers)
    {
        tr.life -= dt;
    }
    state.tracers.erase(std::remove_if(state.tracers.begin(), state.tracers.end(),
                                       [](const OpTracer &t) { return t.life <= 0.f; }),
                        state.tracers.end());
}

void StoryArc::UpdateAnomalies(float dt)
{
    auto &w = Game::Get().GetState();
    for (auto &a : state.anomalies)
    {
        if (a.monolith)
        {
            const float toMono = std::atan2(a.position.y - w.playerPosition.y, a.position.x - w.playerPosition.x);
            const float diff = std::fabs(WrapAngle(toMono - w.facingYaw));
            if (diff > 1.25f)
            {
                a.yaw = std::atan2(w.playerPosition.y - a.position.y, w.playerPosition.x - a.position.x);
            }
        }
        else if (!a.stabilized && Game::Distance(w.playerPosition, a.position) < a.radius)
        {
            w.playerMotion.velocity.x *= (std::max)(0.f, 1.f - dt * 2.4f);
            w.playerMotion.velocity.y *= (std::max)(0.f, 1.f - dt * 2.4f);
        }
    }
}

void StoryArc::UpdateEnemies(float dt)
{
    const auto &w = Game::Get().GetState();
    for (auto &e : state.enemies)
    {
        if (e.health <= 0 && e.impact.ragdoll && e.impact.seconds > 0.f)
        {
            const float hSpd = std::hypot(e.impact.velocity.x, e.impact.velocity.y);
            if (hSpd > .02f)
            {
                const Vector2 next{e.position.x + e.impact.velocity.x * dt, e.position.y + e.impact.velocity.y * dt};
                if (!IsPositionBlocked(next, .25f))
                {
                    e.position = next;
                }
                else
                {
                    e.impact.velocity.x *= -.42f;
                    e.impact.velocity.y *= -.42f;
                }
            }
            e.impact.StepRagdollVertical(dt);
            continue;
        }
        if (!e.active || e.health <= 0)
        {
            continue;
        }
        e.hitFlash = (std::max)(0.f, e.hitFlash - dt * 4.f);
        if (e.kind == OpEnemyKind::CoreCoupling)
        {
            continue;
        }
        if (e.disruptedSeconds > 0.f)
        {
            e.disruptedSeconds = (std::max)(0.f, e.disruptedSeconds - dt);
            e.walking = false;
            continue;
        }
        const float dist = Game::Distance(e.position, w.playerPosition);
        const bool sees = dist < 13.5f && HasLineOfSight(e.position, w.playerPosition);
        if (sees)
        {
            e.alertSeconds = 6.f;
        }
        else
        {
            e.alertSeconds = (std::max)(0.f, e.alertSeconds - dt);
        }
        e.walking = false;
        if (e.alertSeconds <= 0.f)
        {
            continue;
        }
        const float aim = std::atan2(w.playerPosition.y - e.position.y, w.playerPosition.x - e.position.x);
        e.yaw = aim;
        const bool meleeOnly = e.kind == OpEnemyKind::RuinStalker;
        const float desiredDist = meleeOnly ? 0.9f : (e.kind == OpEnemyKind::VoidSentinel ? 6.8f : 5.8f);
        const float moveSpeed = meleeOnly ? 3.25f : (e.kind == OpEnemyKind::VoidSentinel ? 2.45f : 2.55f);
        if (dist > desiredDist)
        {
            const Vector2 before = e.position;
            const Vector2 step{e.position.x + std::cos(aim) * moveSpeed * dt,
                               e.position.y + std::sin(aim) * moveSpeed * dt};
            e.position = ResolveMovement(e.position, step, e.radius);
            e.walking = Game::Distance(before, e.position) > 1e-4f;
        }
        else if (!meleeOnly && sees)
        {
            // Tactical lateral strafing so ranged guards/sentinels pressure cover instead of standing static.
            const float strafeSign = ((e.id % 2 == 0) ? 1.f : -1.f) *
                                     (std::sin(w.animationTimeSeconds * 1.15f + float(e.id) * 1.7f) >= 0.f ? 1.f : -1.f);
            const float strafeAng = aim + strafeSign * (kPi * .5f);
            const Vector2 before = e.position;
            const Vector2 step{e.position.x + std::cos(strafeAng) * (moveSpeed * .62f) * dt,
                               e.position.y + std::sin(strafeAng) * (moveSpeed * .62f) * dt};
            e.position = ResolveMovement(e.position, step, e.radius);
            e.walking = Game::Distance(before, e.position) > 1e-4f;
        }
        e.fireCooldown -= dt;
        if (meleeOnly)
        {
            if (dist < 1.32f && e.fireCooldown <= 0.f)
            {
                e.fireCooldown = 1.05f;
                e.attackedAt = w.animationTimeSeconds;
                DamagePlayer(14);
            }
        }
        else if (sees && dist < 13.f && e.fireCooldown <= 0.f)
        {
            e.fireCooldown = e.kind == OpEnemyKind::VoidSentinel ? 1.05f : 1.22f;
            e.attackedAt = w.animationTimeSeconds;
            const float speed = e.kind == OpEnemyKind::VoidSentinel ? 16.f : 14.5f;
            const int dmg = e.kind == OpEnemyKind::VoidSentinel ? 11 : 10;
            if (e.kind == OpEnemyKind::VoidSentinel)
            {
                // Twin-shot angled void volley
                for (float spread : {-.09f, .09f})
                {
                    const float a = aim + spread;
                    state.bullets.push_back(
                        {e.position, {std::cos(a) * speed, std::sin(a) * speed}, 1.35f, dmg, false});
                }
            }
            else
            {
                state.bullets.push_back(
                    {e.position, {std::cos(aim) * speed, std::sin(aim) * speed}, 1.35f, dmg, false});
            }
        }
    }
}

void StoryArc::UpdateNpcs(float dt)
{
    const auto &w = Game::Get().GetState();
    for (auto &npc : state.npcs)
    {
        if (!npc.visible)
        {
            continue;
        }
        npc.walking = false;
        if (npc.isCompanion)
        {
            // In outdoor open-world zones, PlanetParty owns and renders live companions; skip invisible
            // StoryArc companion duplicates so they never fire phantom bullets/tracers from empty air.
            if (IsOutdoorSurfaceActive())
            {
                continue;
            }
            const float side = npc.id == "ria" ? -1.4f : 1.4f;
            const Vector2 follow{w.playerPosition.x - std::cos(w.facingYaw) * 1.6f - std::sin(w.facingYaw) * side,
                                 w.playerPosition.y - std::sin(w.facingYaw) * 1.6f + std::cos(w.facingYaw) * side};
            const float d = Game::Distance(npc.position, follow);
            if (d > 1.2f)
            {
                const Vector2 before = npc.position;
                const float ang = std::atan2(follow.y - npc.position.y, follow.x - npc.position.x);
                const float spd = (std::min)(4.2f, 1.8f + d * 0.9f);
                npc.position = ResolveMovement(
                    npc.position, {npc.position.x + std::cos(ang) * spd * dt, npc.position.y + std::sin(ang) * spd * dt},
                    .34f);
                if (Game::Distance(before, npc.position) > 1e-4f)
                {
                    npc.walking = true;
                    npc.yaw = ang;
                }
            }
            // Continuously track nearest visible enemy so body facing matches shooting direction even during cooldown.
            OpEnemy *best = nullptr;
            float bestD = 12.f;
            for (auto &e : state.enemies)
            {
                if (!e.active || e.health <= 0 || e.kind == OpEnemyKind::CoreCoupling)
                {
                    continue;
                }
                const float ed = Game::Distance(npc.position, e.position);
                if (ed < bestD && HasLineOfSight(npc.position, e.position))
                {
                    best = &e;
                    bestD = ed;
                }
            }
            npc.fireCooldown = (std::max)(0.f, npc.fireCooldown - dt);
            if (best)
            {
                npc.yaw = std::atan2(best->position.y - npc.position.y, best->position.x - npc.position.x);
                if (npc.fireCooldown <= 0.f)
                {
                    npc.fireCooldown = npc.id == "kain" ? .95f : 1.25f;
                    DamageEnemy(*best, npc.id == "kain" ? 14 : 10, npc.position);
                    state.tracers.push_back({npc.position, best->position, {.45f, .92f, 1.f, .9f}, .14f});
                }
            }
        }
        else if (npc.escorting)
        {
            const float d = Game::Distance(npc.position, npc.target);
            if (d > .6f)
            {
                // The closed house and plaza barricade lie directly between the residents
                // and the rally point. Recreate the route from live positions on re-entry.
                if (!npc.routePlanned)
                {
                    npc.exitRoute = WalkRoute(npc.position, npc.target, .48f);
                    npc.routePlanned = true;
                    npc.nextWaypoint = 0;
                }
                while (npc.nextWaypoint < npc.exitRoute.size() &&
                       Game::Distance(npc.position, npc.exitRoute[npc.nextWaypoint]) < .10f)
                    ++npc.nextWaypoint;
                const Vector2 waypoint = npc.nextWaypoint < npc.exitRoute.size()
                    ? npc.exitRoute[npc.nextWaypoint] : npc.target;
                const Vector2 before = npc.position;
                const float ang = std::atan2(waypoint.y - npc.position.y, waypoint.x - npc.position.x);
                npc.yaw = ang;
                const bool guided = npc.survivorIndex >= 0 ? state.sideMissingBelongingsDelivered
                                                          : game::GameLevels::Chapter().GetState().vehicleRepaired;
                const float step = (std::min)(Game::Distance(npc.position, waypoint), (guided ? 3.3f : 2.5f) * dt);
                npc.position = ResolveMovement(npc.position,
                    {npc.position.x + std::cos(ang) * step, npc.position.y + std::sin(ang) * step}, .32f);
                npc.walking = Game::Distance(before, npc.position) > 1e-4f;
            }
            else if (npc.id == "trapped_0" || npc.id == "trapped_1")
            {
                npc.escorting = false;
                npc.walking = false;
                Game::Get().ShowNotice("측면 통로 거주자가 안전하게 광장 집결지에 도착했습니다.");
            }
            else if (npc.survivorIndex >= 0 && npc.survivorIndex < 3 &&
                     state.survivors[size_t(npc.survivorIndex)] == SurvivorStatus::Crossing)
            {
                state.survivors[size_t(npc.survivorIndex)] = SurvivorStatus::Received;
                npc.escorting = false;
                npc.visible = false;
                const int received = ReceivedSurvivorCount();
                if (received >= 3)
                {
                    state.allSurvivorsReceived = true;
                    Dialogue::Start(
                        "MQ04A/all-received",
                        {{"s41_1", "윤서진 · 탐사 통신관", "외부 무전",
                          "먼지 냄새가 나요. 바람도 불고요. 여기 바깥 맞아요."},
                         {"s41_2", "카인", "현장",
                          "세 분 모두 외부 지원팀에 인수됐습니다. 확인되지 않은 나머지 대원은 계속 수색 기록으로 남기겠습니다."},
                         {"s41_3", "카인", "현장",
                          "이번에는 혼자 결정하고 돌아서지 않겠습니다. 두 제어점을 함께 봐야 합니다. 계획대로 같이 가겠습니다."}});
                }
                else
                {
                    Game::Get().ShowNotice(std::string(kSurvivorNames[npc.survivorIndex]) +
                                           " 외부 인수 완료 (" + std::to_string(received) + "/3)");
                }
            }
        }
    }
}

void StoryArc::UpdateBullets(float dt)
{
    const auto &w = Game::Get().GetState();
    auto pushTracer = [&](Vector2 from, Vector2 to, ColorRGBA color, float life) {
        if (state.tracers.size() >= 160)
        {
            state.tracers.erase(state.tracers.begin());
        }
        state.tracers.push_back({from, to, color, life});
    };
    for (auto &b : state.bullets)
    {
        if (b.life <= 0.f)
        {
            continue;
        }
        b.life -= dt;
        const Vector2 start = b.position;
        const Vector2 stepVec{b.velocity.x * dt, b.velocity.y * dt};
        const float dist = std::hypot(stepVec.x, stepVec.y);
        const int substeps = (std::max)(1, int(std::ceil(dist / .22f)));
        const ColorRGBA col = b.playerOwned ? ColorRGBA{1.f, .86f, .52f, 1.f} : ColorRGBA{1.f, .42f, .34f, 1.f};
        bool hit = false;
        for (int s = 1; s <= substeps && !hit; ++s)
        {
            const float t = float(s) / float(substeps);
            const Vector2 next{start.x + stepVec.x * t, start.y + stepVec.y * t};
            if (IsPositionBlocked(next, .08f))
            {
                b.position = next;
                b.life = 0.f;
                hit = true;
                break;
            }
            b.position = next;
            if (b.playerOwned)
            {
                for (auto &e : state.enemies)
                {
                    if (!e.active || e.health <= 0)
                    {
                        continue;
                    }
                    if (Game::Distance(b.position, e.position) <= e.radius + .28f)
                    {
                        DamageEnemy(e, b.damage, b.position);
                        b.life = 0.f;
                        hit = true;
                        break;
                    }
                }
            }
            else if (Game::Distance(b.position, w.playerPosition) <= .46f && !w.playerMotion.mobility.Invulnerable())
            {
                DamagePlayer(b.damage);
                b.life = 0.f;
                hit = true;
                break;
            }
        }
        pushTracer(start, b.position, col, .08f);
    }
    state.bullets.erase(std::remove_if(state.bullets.begin(), state.bullets.end(),
                                       [](const OpBullet &b) { return b.life <= 0.f; }),
                        state.bullets.end());
}

void StoryArc::DamagePlayer(int amount)
{
    auto &w = Game::Get().GetState();
    if (state.invulnerability > 0.f || HospitalRecovery::Active() || w.playerMotion.mobility.Invulnerable())
    {
        return;
    }
    if (w.car.mounted && w.car.health > 0)
    {
        w.car.health = (std::max)(0, w.car.health - (std::max)(1, amount / 2));
        w.AddCameraImpulse({0.f, .06f}, w.car.health == 0 ? .85f : .26f);
        if (w.car.health == 0)
        {
            w.car.mounted = false;
            w.car.velocity = {};
            w.car.speed = 0;
            w.car.wreckSeconds = (std::max)(w.car.wreckSeconds, .01f);
        }
        state.invulnerability = .35f;
        return;
    }
    auto &player = Game::Get().Player();
    const int reduced = (std::max)(1, amount - player.defense / 3);
    player.health = (std::max)(0, player.health - reduced);
    w.InterruptDodge();
    w.AddCameraImpulse({0.f, .07f}, Game::Clamp(.24f + float(reduced) * .014f, .26f, .64f));
    state.invulnerability = .45f;
    if (player.health <= 0)
    {
        CivicJustice::State().playerImpact.StartRagdoll({}, w.facingYaw);
        Game::Get().ShowNotice("작전 중 부상으로 안전 거점 의료소로 긴급 이송됩니다.");
        HospitalRecovery::Begin();
    }
}

void StoryArc::DamageEnemy(OpEnemy &enemy, int damage, Vector2 from)
{
    if (!enemy.active || enemy.health <= 0)
    {
        return;
    }
    if (enemy.kind == OpEnemyKind::CoreCoupling &&
        (!state.controlPointsDisabled[0] || !state.controlPointsDisabled[1]))
    {
        Game::Get().ShowNotice("내부 제어점 A·B를 모두 해제해야 핵심 결합부를 파괴할 수 있습니다.");
        return;
    }
    enemy.health = (std::max)(0, enemy.health - damage);
    enemy.hitFlash = 1.f;
    enemy.damagedAt = Game::Get().GetState().animationTimeSeconds;
    enemy.alertSeconds = 8.f;
    (void)from;
    if (enemy.health <= 0)
    {
        enemy.active = false;
        if (enemy.kind != OpEnemyKind::CoreCoupling && enemy.kind != OpEnemyKind::ObservatoryDrone &&
            enemy.kind != OpEnemyKind::RuinStalker && enemy.kind != OpEnemyKind::VoidSentinel)
        {
            const float dx = enemy.position.x - from.x, dy = enemy.position.y - from.y;
            const float len = std::hypot(dx, dy);
            const Vector2 imp = len > 1e-4f ? Vector2{dx / len * 2.8f, dy / len * 2.8f} : Vector2{};
            enemy.impact.StartRagdoll(imp, enemy.yaw, float(enemy.id));
        }
        RecordFieldDefeat(enemy.id);
        if (enemy.kind == OpEnemyKind::CoreCoupling)
        {
            ++state.couplingsDestroyed;
            Game::Get().GetState().AddCameraImpulse({0.f, .12f}, .72f);
            Game::Get().ShowNotice("관문 핵심 결합부 파괴 (" + std::to_string(state.couplingsDestroyed) + "/4)");
            if (state.couplingsDestroyed == 2)
            {
                int nextId = int(state.enemies.size()) + 40;
                state.enemies.push_back(
                    {nextId++, OpEnemyKind::VoidSentinel, {28.f, 16.f}, {28.f, 16.f}, 3.14f, .50f, 96, 96});
                state.enemies.push_back(
                    {nextId++, OpEnemyKind::ObservatoryDrone, {28.f, 28.f}, {28.f, 28.f}, 3.14f, .46f, 74, 74});
                Game::Get().ShowNotice("핵심 방어선 경보 — 관문 내부 수호 개체가 추가 출현했습니다!");
            }
            CheckCouplingShutdown();
        }
        else
        {
            game::GameLevels::Mine().AddExperience(18);
            auto &player = Game::Get().Player();
            player.credits = (std::min)(game::PlayerStats::kMaximumCredits, player.credits + 12);
        }
    }
}

void StoryArc::CheckCouplingShutdown()
{
    if (state.coreStopped || state.couplingsDestroyed < 4)
    {
        return;
    }
    state.coreStopped = true;
    state.pulseWaveRadius = 0.f;
    Game::Get().GetState().AddCameraImpulse({0.f, .16f}, .88f);
    const float now = Game::Get().GetState().animationTimeSeconds;
    for (auto &e : state.enemies)
    {
        e.active = false;
        e.health = 0;
        e.damagedAt = now;
    }
    Dialogue::Start(
        "MQ04B/core-stopped",
        {{"s42_1", "리아", "외부 무전", "해냈어! 결합부 출력이 뚝 떨어졌어! 헤일로 쪽으로 번지던 왜곡이 멈췄어!"},
         {"s42_2", "카인", "현장", "녹색 귀환선이 살아 있습니다. 안쪽이 무너지기 전에 지금 빠져나갑시다!"}});
}

bool StoryArc::TryAttack(Vector2 origin, Vector2 target)
{
    if (!IsActive())
    {
        return false;
    }
    auto &game = Game::Get();
    auto &loadout = game.Loadout();
    if (!loadout.IsFirearmEquipped())
    {
        return TryMelee(origin, game.GetState().facingYaw);
    }
    if (!combat::PlayerCombat::Allow(combat::CombatAction::Fire, combat::CombatArea::StoryOperation))
    {
        return false;
    }
    auto &gun = game.ActiveFirearm();
    const float fireAngle = game::GameLevels::FireAngle();
    combat::Shot shot;
    if (!gun.TryFire(fireAngle, shot))
    {
        return false;
    }
    const bool focused = game.GetState().playerMotion.mobility.ConsumeFocus();
    if (focused)
    {
        shot.angle = fireAngle + (shot.angle - fireAngle) * .45f;
    }
    const auto &player = game.Player();
    const int attackBonus = (std::max)(0, player.attack - 18);
    const int dmg = int((shot.damage + attackBonus) * (focused ? 1.3f : 1.f));
    const Vector2 dir = game::MineLevel::GetAimDirection(shot.angle);
    const float speed = (std::max)(22.f, shot.speed);
    const float life = (std::max)(.45f, shot.range / speed);
    game.GetState().playerAnimation.Fire();
    game.GetState().AddCameraImpulse({-dir.x * .038f, -dir.y * .038f}, .12f);
    const auto muzzle = models::ModelRig::Muzzle(game.PlayerPose(1));
    const float muzzleDist = std::hypot(muzzle.x, muzzle.y) * models::WorldScale::characterScale;
    Vector2 spawn = origin;
    const Vector2 probe{origin.x + dir.x * muzzleDist, origin.y + dir.y * muzzleDist};
    if (!IsPositionBlocked(probe, .08f))
    {
        spawn = probe;
    }
    (void)target;
    state.bullets.push_back({spawn, {dir.x * speed, dir.y * speed}, life, dmg, true});
    state.muzzleFlash = .055f;
    return true;
}

bool StoryArc::TryMelee(Vector2 origin, float yaw)
{
    if (!IsActive() || !combat::PlayerCombat::Allow(combat::CombatAction::Melee, combat::CombatArea::StoryOperation))
    {
        return false;
    }
    state.meleeSeconds = .65f;
    auto &game = Game::Get();
    const bool focused = game.GetState().playerMotion.mobility.ConsumeFocus();
    const auto &player = game.Player();
    const int attackBonus = (std::max)(0, player.attack - 18);
    const int meleeDmg = int((30 + attackBonus) * (focused ? 1.3f : 1.f));
    bool hit = false;
    for (auto &e : state.enemies)
    {
        if (!e.active || e.health <= 0)
        {
            continue;
        }
        const float d = Game::Distance(origin, e.position);
        if (d <= 1.85f + e.radius)
        {
            const float ang = std::atan2(e.position.y - origin.y, e.position.x - origin.x);
            if (std::fabs(WrapAngle(ang - yaw)) <= 1.35f)
            {
                DamageEnemy(e, meleeDmg, origin);
                hit = true;
            }
        }
    }
    return hit;
}

bool StoryArc::TriggerScanner()
{
    if (ActiveTask() != SagaTask::None && state.scannerCooldown > 0.f)
    {
        Game::Get().ShowNotice("스캐너 재충전 · " + std::to_string(int(std::ceil(state.scannerCooldown))) + "초");
        return true;
    }
    if (!IsActive() || state.scannerCooldown > 0.f)
    {
        return false;
    }
    const auto &w = Game::Get().GetState();
    const bool counter = state.CanCounterPulse();
    if (state.activeZone >= OperationZone::BrinaHarbor && w.Mounted())
    {
        Game::Get().ShowNotice("하차 후 스캐너를 사용하세요.");
        return true;
    }
    state.scannerCooldown = state.personalSeraLighthouseDone ? 2.25f :
                            state.evacPriority == EvacuationPriority::SignalRecords ? 3.f : 4.5f;
    state.scannerOrigin = w.playerPosition;
    state.scannerPulseRadius = 0.5f;
    if (counter)
    {
        state.pulseWaveTimer = 0.f;
        state.pulseWaveRadius = 0.f;
        int interrupted = 0;
        for (auto &enemy : state.enemies)
        {
            if (!enemy.active || enemy.health <= 0 || enemy.kind == OpEnemyKind::CoreCoupling ||
                Game::Distance(enemy.position, w.playerPosition) > 14.f) continue;
            enemy.disruptedSeconds = state.personalVera47ShipsDone ? 3.f : 2.f;
            ++interrupted;
        }
        Game::Get().ShowNotice(interrupted ? "파동 상쇄 · 주변 방어체 정지 " + std::to_string(interrupted) + "기"
                                          : "파동 상쇄 · 다음 충전까지 안전합니다");
        return true;
    }
    if (ScanField(w.playerPosition)) return true;
    if (state.activeZone == OperationZone::BrinaHarbor && state.ch2BuoyRepaired && !state.ch2CableScanned)
    {
        const auto *node = NearbyNode(w.playerPosition, 2.7f);
        if (node && node->kind == OpNodeKind::SubseaCableScan)
        {
            return Interact(true);
        }
        Game::Get().ShowNotice("스캔 범위에 전선 분기점이 없습니다. 부표에서 이어지는 분기점으로 접근하세요.");
        return true;
    }
    if (state.activeZone == OperationZone::Waterway)
    {
        Game::Get().ShowNotice("스캐너 파동: 수로 왜곡 경계와 보정 표식·측량소/야영지 좌표를 표시했습니다.");
    }
    else if (state.activeZone == OperationZone::HaloEvacuation && !state.backupWarehouseRevealed)
    {
        state.backupWarehouseRevealed = true;
        RefreshNodeStates();
        Game::Get().ShowNotice("스캐너 파동: 북동쪽 예비 전원 창고의 전력 배선을 포착했습니다.");
    }
    else if (state.activeZone == OperationZone::GateInterior)
    {
        Game::Get().ShowNotice("스캐너 파동: 내부 야영지 생존자 3명의 생체 신호와 안전 경로를 표시했습니다.");
    }
    else if (state.activeZone == OperationZone::GateCore)
    {
        Game::Get().ShowNotice("스캐너 파동: 내부 제어점 2곳과 핵심 결합부 4곳, 녹색 귀환선 위치를 갱신했습니다.");
    }
    else if (const auto *goal = MainNode(w.playerPosition))
    {
        const auto distance = int(std::ceil(Game::Distance(w.playerPosition, goal->position) *
                                            (IsOutdoorSurfaceActive() ? 2.f : 1.f)));
        Game::Get().ShowNotice("신호 포착 / " + goal->label + " · " + std::to_string(distance) + " m");
    }
    else Game::Get().ShowNotice(CurrentObjectiveAction());
    return true;
}

const OpNode *StoryArc::NearbyNode(Vector2 position, float maxDistance) const
{
    const OpNode *bestActive = nullptr;
    float bestActiveDist = maxDistance;
    const OpNode *bestCompleted = nullptr;
    float bestCompletedDist = maxDistance;
    for (const auto &n : state.nodes)
    {
        if (!n.visible)
        {
            continue;
        }
        const float d = Game::Distance(position, n.position);
        if (state.activeZone >= OperationZone::BrinaHarbor && IsOutdoorZone(state.activeZone) &&
            d <= (std::max)(maxDistance, n.radius) && !HasLineOfSight(position, n.position)) continue;
        if (d > (std::max)(maxDistance, n.radius))
        {
            continue;
        }
        // Always prioritize uncompleted actionable nodes over completed nodes (e.g. SurvivorExtract over BoundaryTestConsole).
        if (!n.completed)
        {
            if (d < bestActiveDist)
            {
                bestActive = &n;
                bestActiveDist = d;
            }
        }
        else if (d < bestCompletedDist)
        {
            bestCompleted = &n;
            bestCompletedDist = d;
        }
    }
    return bestActive ? bestActive : bestCompleted;
}

std::string StoryArc::NearbyInteractionLabel(Vector2 position) const
{
    const auto *node = NearbyNode(position, 2.7f);
    return node ? node->label : std::string();
}

void StoryArc::OpenS22KainConfession()
{
    Dialogue::Start(
        "MQ02B/kain-confession",
        {{"s22_1", "카인", "현장",
          "잠깐—그 컵엔 손대지 마십시오. 포장재는 삭아 내렸는데 물에는 아직 김이 올라오고 있습니다. "
          "…통신원이 늘 앉아 있던 자리입니다."},
         {"s22_2", "카인", "현장",
          "사실 저는 실종된 탐사대의 경비원이었습니다. 이상 현상이 터졌을 때 철수 명령을 받았고… "
          "뒤에서 동료 발소리가 벽 안쪽으로 사라지는 걸 들으면서도 돌아섰습니다."},
         {"s22_3", "카인", "현장",
          "목소리는 분명 들렸습니다. 사람이 아직 거기 있었는지, 이미 사라진 뒤의 메아리였는지 지금도 "
          "확신하지 못합니다. 공식 보고서에는 그 이야기를 적지 않았습니다.",
          {{"understand", "그때 확인할 수 있는 사람부터 데리고 나온 거겠지."},
           {"criticize", "함께 들어올 거였다면 미리 말했어야 해."},
           {"focus_present", "지금 확인할 수 있는 것부터 찾자."}}}},
        [this](const std::string &choice) {
            state.oldCampInvestigated = true;
            state.kainRetreatRevealed = true;
            state.kainChoice = choice == "understand"  ? KainChoice::Understand
                               : choice == "criticize" ? KainChoice::Criticize
                                                       : KainChoice::FocusPresent;
            std::string reply =
                choice == "understand"
                    ? "저도 몇 년 동안 그렇게 믿으려 했습니다. 그렇다고 남겨 둔 이름까지 지워도 된다는 뜻은 아닌데 말입니다."
                : choice == "criticize"
                    ? "맞습니다. 판단하실 기회를 제가 숨겼습니다. 지금부터는 제 기억과 눈으로 확인한 사실을 반드시 나눠 말씀드리겠습니다."
                    : "알겠습니다. 변명은 여기까지 하죠. 점호 원본부터 챙기고 돌아갈 길부터 다시 짚겠습니다.";
            Dialogue::Start(
                "MQ02B/kain-closing",
                {{"s22_r1", "카인", "현장", reply},
                 {"s22_r2", "카인", "현장",
                  "다시 돌아오면 찾을 수 있을 줄 알았습니다. 그때는 길 자체가 지도에서 사라질 수도 있다는 걸 몰랐습니다."},
                 {"s22_r3", "리아", "현장",
                  "알았어요, 카인 씨. 이번엔 모르는 건 모른다고 말해 줘요. 그래야 우리가 같이 결정하죠."}});
            RefreshNodeStates();
        });
}

void StoryArc::OpenS23VeilComparison()
{
    Dialogue::Start(
        "MQ02C/veil-comparison",
        {{"s23_1", "리아", "현장",
          "잠깐만, 이 고대 도식 좀 봐… 목적지를 가리키는 화살표가 아니야. 텅 빈 구역의 테두리를 따라 "
          "선이 빙 둘러쳐져 있어. 출력을 올릴 때마다 주변 좌표가 틀어졌고."},
         {"s23_2", "리아", "현장",
          "그럼 이건 문이 아니라… 바깥과 이곳 사이를 가려 두는 장막일 수도 있겠어. 아직 가설이지만, "
          "문을 억지로 열수록 그 경계가 얇아지는 거라면—"},
         {"s23_2b", "단말 기록", "탐사대 로그",
          "[실종 탐사대 마지막 전송 로그] '구획 바깥 계측기가 전부 0을 찍는다. 돌아갈 좌표가 접혀 있다. 출력 상승을 멈춰라.'"},
         {"s23_3", "단말 기록", "관측국 문서",
          "[심연 관측국 / 실종 구역 재고정 시험] 실종자를 되찾겠다며 도시 전력망을 시험에 끌어다 쓴 기록이다. "
          "원본에 있던 '확대 가동 즉시 중단 권고'는 최종 승인본에서 말끔히 삭제되어 있다."},
         {"s23_4", "카인", "현장",
          "경고를 못 본 게 아닙니다. 보고도 밀어붙인 겁니다. 제 기억과 지금 지형이 다른 이유도 이것과 무관하지 않습니다. "
          "지금 당장 헤일로로 돌아가 원본을 공유하고 마라 씨에게도 알려야 합니다."}},
        [this](const std::string &) {
            state.veilHypothesisFound = true;
            state.observatoryDocsFound = true;
            if (state.cityPhase == CityPhase::Normal)
            {
                state.cityPhase = CityPhase::Uneasy;
            }
            RefreshNodeStates();
        });
}

void StoryArc::OpenS25CommitChoice()
{
    Dialogue::Start(
        "MQ02D/commit-chapter3",
        {{"s25_1", "리아", "현장",
          "관측국 놈들, 또 출력을 올릴 모양이야. 외곽 차단 설비로 가서 도시 쪽 전력 선로부터 끊어 놓자. "
          "그것만 막아도 다음 시험은 늦출 수 있어."},
         {"s25_2", "카인", "현장",
          !state.sideEmergencyGridReady || !state.sideMissingBelongingsDelivered
              ? "출발하면 수로로 돌아갈 수 없습니다. 아직 남은 동료 의뢰를 확인하시겠습니까? 대피가 시작되면 당분간 정비가 어려워집니다."
              : "수로의 준비는 끝났습니다. 회복 키트와 장비까지 확인하셨다면 지금 출발할까요?",
          {{"depart", "외곽 차단 설비로 출발한다"}, {"prepare", "조금 더 준비한다"}}}},
        [this](const std::string &choice) {
            auto &g = Game::Get();
            auto &w = g.GetState();
            if (choice == "depart")
            {
                state.chapter3Committed = true;
                if (w.surfaceExploration && g.Surface() && g.Surface()->Ready())
                {
                    // Never teleport in open-world mode: activate Cutoff Substation & guide the player there.
                    EnterZone(OperationZone::CutoffFacility, false);
                    g.ShowNotice("3장 시작 — N-0 외곽 북부 차단 변전소 좌표를 표시했습니다. 비행체·차량·중계환으로 이동하세요! (V 경로 안내)");
                }
                else
                {
                    EnterZone(OperationZone::CutoffFacility);
                }
            }
            else
            {
                if (w.surfaceExploration && g.Surface() && g.Surface()->Ready())
                {
                    const auto &plan = *g.Surface()->Stream().Snapshot()->planet;
                    ActivityJournal::PreviewRoute(plan.Region("n0_outskirts").access.position, "N-0 외곽 입구");
                }
                g.ShowNotice(!state.sideEmergencyGridReady || !state.sideMissingBelongingsDelivered
                    ? "출발 보류 · 수로에 동료 의뢰가 남아 있습니다. 준비가 끝나면 리아·카인 또는 N-0 입구에서 출발하세요."
                    : "정비를 마친 뒤 리아·카인 또는 N-0 외곽 입구에서 출발하세요.");
            }
        },
        true);
}

void StoryArc::FinishEvacuationTask(OpNodeKind kind)
{
    if (kind == OpNodeKind::EvacDebrisBarricade) state.evacRouteSecured = true;
    if (kind == OpNodeKind::BackupPowerConsole) state.evacCommsConnected = true;
    if (kind == OpNodeKind::ClosedHouseSideAlley)
    {
        state.evacSideRescueDone = true;
        if (state.activeZone == OperationZone::HaloEvacuation)
            for (auto &npc : state.npcs)
                if (npc.id == "trapped_0" || npc.id == "trapped_1") npc.escorting = true;
    }
    if (state.activeZone == OperationZone::HaloEvacuation && state.anomalies.size() == 3)
    {
        state.anomalies[0].stabilized = state.evacRouteSecured;
        state.anomalies[1].stabilized = state.evacSideRescueDone;
        state.anomalies[2].stabilized = state.evacCommsConnected;
    }
    state.haloEvacuationComplete = state.evacRouteSecured && state.evacSideRescueDone && state.evacCommsConnected;
    if (state.haloEvacuationComplete)
    {
        state.resumeZone = OperationZone::OuterControl;
        Game::Get().ShowNotice("헤일로 07구역 대피 완료 · 동쪽 외부 제어소로 이동하세요. [V]");
    }
    RefreshNodeStates();
}

void StoryArc::OpenS33BackupPowerChoice()
{
    Dialogue::Start(
        "MQ03B/backup-priority",
        {{"s33_1", "리아", "현장",
          "예비 전원이 딱 하나뿐이야! 대피소 난방과 조명을 먼저 살릴지, 아니면 지금 들어오는 관문 수신 "
          "기록부터 복사할지 정해야 해. 남은 쪽은 내가 수동으로라도 이어 볼게."},
         {"s33_2", "마라", "무전",
          "아이들은 제가 챙길게요. 어떤 쪽을 먼저 묶으시든 우리가 버텨 볼 테니, 지금 더 급한 쪽부터 "
          "결정해 주세요!",
          {{"shelter_power", "대피소 전력 우선 · 회복 키트 2개"},
           {"signal_records", state.sideEmergencyGridReady ? "기록 보존 · 파동 조기 경보 + 비상망 키트 2개"
                                                          : "기록 보존 · 파동 조기 경보 + 스캔 단축"}}}},
        [this](const std::string &choice) {
            if (state.evacCommsConnected || (choice != "shelter_power" && choice != "signal_records")) return;
            if (choice == "shelter_power" || state.sideEmergencyGridReady)
            {
                auto &kits = Game::Get().Player().recoveryKits;
                kits = (std::min)(999, kits + 2);
            }
            state.evacPriority = choice == "shelter_power" ? EvacuationPriority::ShelterPower
                                                           : EvacuationPriority::SignalRecords;
            FinishEvacuationTask(OpNodeKind::BackupPowerConsole);
            Dialogue::Start(
                "MQ03B/backup-after",
                choice == "shelter_power"
                    ? std::vector<DialogueLine>{
                          {"s33_a1", "마라", "무전",
                           "대피소 난방이랑 조명이 한꺼번에 들어왔어요! 아이들이 울음을 그쳤어요. 구급함에서 키트 두 개를 보냈습니다."},
                          {"s33_a2", "카인", "현장",
                           state.haloEvacuationComplete
                               ? "핵심 좌표는 확보했습니다. 이제 동쪽 외부 제어소로 이동합시다."
                               : "핵심 좌표는 확보했습니다. 남은 주민들이 광장으로 모일 수 있게 대피를 마칩시다."}}
                    : std::vector<DialogueLine>{
                          {"s33_b1", "카인", "현장",
                           "관문 원시 수신 로그 사본을 전부 내려받았습니다. 스캔 주기를 줄이고 핵심부의 파동을 미리 경고할 수 있습니다."},
                          {"s33_b2", "마라", "무전",
                           state.sideEmergencyGridReady
                               ? "리아 씨가 미리 묶어 둔 비상 전력망 덕분에 대피소 불빛도 켜졌어요. 회복 키트 두 개를 보냈습니다!"
                               : "대피소는 비상등으로 버티고 있어요. 꼭 무사히 돌아오셔야 해요!"}});
        });
}

void StoryArc::TriggerSectorLossSequence()
{
    if (state.sectorLossTriggered)
    {
        return;
    }
    state.returnConfirmed = true;
    state.sectorLossTriggered = true;
    state.riaStatus = RiaStatus::Missing;
    state.cityPhase = CityPhase::Recovery;
    Game::Get().RefreshSurfaceCollision();
    LeaveZoneToHalo(false);
    Dialogue::Start(
        "MQ04C/sector-loss",
        {{"s43_1", "카인", "현장", "경계를 넘었습니다! 두 명 다 무사합니다. 리아 씨, 이제 철수하십시오!"},
         {"s43_2", "리아", "외부 무전", "인계 끝났어, 나도 지금 나가— …잠깐, 바깥 지도가 왜 이래? 도로가—"},
         {"s43_3", "지원팀 경보", "무전",
          "외부 제어소와 헤일로 동부 구역이 계측에서 통째로 빠졌습니다! 반복합니다, 구역 좌표 소실!"},
         {"s43_4", "리아 · 마지막 수신", "수신 기록", "…여긴, 아직 빛이 있어."}},
        [](const std::string &) {
            Game::Get().ShowNotice("외부 안전선을 확인하고 지원팀 기록 회수 및 실종 접수를 진행하세요.");
        });
}

bool StoryArc::Interact(bool fromScanner)
{
    if (!IsActive())
    {
        return false;
    }
    const auto &w = Game::Get().GetState();
    auto *node = const_cast<OpNode *>(NearbyNode(w.playerPosition, 2.7f));
    if (!node)
    {
        return false;
    }
    const auto kind = node->kind;
    if (state.activeZone >= OperationZone::BrinaHarbor && kind != OpNodeKind::ReturnGate)
    {
        const bool arka = state.activeZone >= OperationZone::SolisPort;
        if ((arka && !state.chapter2NereusComplete) || (!arka && !state.nereusSignalReceived) ||
            (state.activeZone == OperationZone::N4HaloReef && !state.ch2SeraJoined) ||
            (state.activeZone == OperationZone::UnnamedN00 && !state.ch3UnnamedDescended))
        {
            Game::Get().ShowNotice("이전 거점의 조사를 마쳐야 합니다. [J]");
            return true;
        }
    }
    const int idx = node->index;
    const auto &ch = game::GameLevels::Chapter().GetState();

    switch (kind)
    {
    case OpNodeKind::ReturnGate:
        if (state.activeZone == OperationZone::GateInterior)
        {
            EnterZone(OperationZone::OuterControl, false);
            Game::Get().ShowNotice("외부 제어소 지표로 복귀했습니다. 준비가 끝나면 언제든 관문 내부로 재진입할 수 있습니다.");
            return true;
        }
        if (state.activeZone == OperationZone::N4SubmergedCore)
        {
            EnterZone(OperationZone::N4HaloReef, false);
            Game::Get().ShowNotice("수몰 관문 N-4 해수면 암초(브리나 수역)로 부상했습니다.");
            return true;
        }
        if (state.activeZone == OperationZone::N00OriginDome)
        {
            EnterZone(OperationZone::UnnamedN00, false);
            Game::Get().ShowNotice("무명지 봉쇄 구역 지표로 복귀했습니다.");
            return true;
        }
        if (state.activeZone == OperationZone::HaloEvacuation)
        {
            if (!state.haloEvacuationComplete)
            {
                Game::Get().ShowNotice("집결로 확보, 측면 구조, 예비 전원 연결을 먼저 완료하세요.");
                return true;
            }
            EnterZone(OperationZone::OuterControl, false);
            if (w.surfaceExploration)
            {
                Game::Get().ShowNotice("헤일로 대피 완료 — N-0 동부 외부 제어소 좌표를 표시했습니다. 비행체나 차량으로 이동하세요! (V 경로 안내)");
            }
            return true;
        }
        if (w.surfaceExploration)
        {
            if (auto *surf = Game::Get().Surface(); surf && surf->Ready())
            {
                Game::Get().GetState().planetDestination =
                    surf->Stream().Snapshot()->planet->Region("halo_07").access.position;
                ActivityJournal::TriggerGuidance();
            }
            Game::Get().ShowNotice("헤일로 07 귀환 좌표를 표시했습니다. 비행체·차량·국지 중계환으로 자유롭게 복귀하세요!");
            return true;
        }
        LeaveZoneToHalo(true);
        Game::Get().ShowNotice("헤일로로 귀환했습니다.");
        return true;

    case OpNodeKind::WaterwayBeacon:
        if (state.returnBeaconPlaced)
        {
            Game::Get().ShowNotice("수로 입구 교각에 이미 귀환 표식이 설치되어 있습니다.");
            return true;
        }
        Dialogue::Start(
            "MQ02A/beacon",
            {{"s20_1", "리아", "현장",
              ch.portableLightRepaired
                  ? "아까 같이 고쳐 둔 휴대 조명을 여기 교각에 묶어 둘게. 지도가 거짓말을 해도 이 불빛만 "
                    "보고 따라오면 헤일로로 돌아갈 수 있어."
                  : "다리가 통째로 없어졌네… 작업등을 여기 교각에 고정해 둘게. 강바닥 노면은 아직 남아 있어."},
             {"s20_2", "카인", "현장",
              "제 기억과 지형이 벌써 어긋납니다. 왜곡 구간은 보정 표식을 정렬하거나 스캐너(F)로 짚어 "
              "가며 움직이십시오. 북쪽 폐측량소와 남쪽 옛 야영지, 어느 쪽부터 보셔도 됩니다."}},
            [this](const std::string &) {
                state.returnBeaconPlaced = true;
                RefreshNodeStates();
            });
        return true;

    case OpNodeKind::DistortionPylon:
        if (!node->completed && state.stabilizedPylons < 2)
        {
            node->completed = true;
            state.stabilizedPylonMask |= 1u << node->index;
            ++state.stabilizedPylons;
            for (size_t i = 0; i < state.anomalies.size(); ++i)
            {
                state.anomalies[i].stabilized =
                    i < 2 ? (state.stabilizedPylonMask & (1u << i)) != 0 : state.stabilizedPylons == 2;
            }
            Game::Get().ShowNotice("왜곡 보정 표식 정렬 완료 (" + std::to_string(state.stabilizedPylons) + "/2)");
            RefreshNodeStates();
        }
        return true;

    case OpNodeKind::SurveySensorArray:
        if (state.surveySensorsInspected)
        {
            Game::Get().ShowNotice("외벽 파손 센서 점검을 이미 마쳤습니다. 내부 단말과 대조하세요.");
            return true;
        }
        Dialogue::Start(
            "MQ02A/survey-sensors",
            {{"s21_s1", "나", "현장 관찰",
              "외벽 계측 센서는 케이스가 찌그러져 있고 배선도 삭아 끊어져 있다. 최소 몇 년은 신호를 보낼 수 없는 상태다."},
             {"s21_s2", "리아", "현장",
              "센서가 저 지경인데 안쪽 단말에 전원이 들어와 있네? 들어가서 로그 시각부터 대조해 보자."}},
            [this](const std::string &) {
                state.surveySensorsInspected = true;
                RefreshNodeStates();
            });
        return true;

    case OpNodeKind::SideEmergencyGrid:
        if (state.sideEmergencyGridReady)
        {
            return true;
        }
        Dialogue::Start(
            "MQ02/side-emergency-grid",
            {{"sq2_1", "리아", "동료 의뢰",
              "좋아, 수로 외곽 보조 모선을 헤일로 07구역 대피소 비상선으로 직결해 뒀어. "
              "혹시 본선이 통째로 떨어져도 아이들 방 불빛은 안 꺼질 거야."}},
            [this](const std::string &) {
                if (state.sideEmergencyGridReady) return;
                state.sideEmergencyGridReady = true;
                auto &credits = Game::Get().Player().credits;
                const int reward = (std::min)(120, game::PlayerStats::kMaximumCredits - credits);
                credits += reward;
                Game::Get().ShowNotice("리아 · 대피소 비상망 연결 / 전력 배분과 무관하게 구호품 확보 (+" + std::to_string(reward) + " Cr)");
                RefreshNodeStates();
            });
        return true;

    case OpNodeKind::SideMissingBelongings:
        if (state.sideMissingBelongingsDelivered)
        {
            return true;
        }
        Dialogue::Start(
            "MQ02/side-belongings",
            {{"sq2_2", "카인", "동료 의뢰",
              "옛 탐사대원 인식표와 수첩 두 권을 회수했습니다. 헤일로에 남은 가족분들께 직접 전해 드리겠습니다. "
              "사고사가 아니라 끝까지 기다리는 실종 기록으로 남겨야 합니다."}},
            [this](const std::string &) {
                if (state.sideMissingBelongingsDelivered) return;
                state.sideMissingBelongingsDelivered = true;
                auto &credits = Game::Get().Player().credits;
                const int reward = (std::min)(120, game::PlayerStats::kMaximumCredits - credits);
                credits += reward;
                Game::Get().ShowNotice("카인 · 실종자 명부 복원 / 관문 생존자 귀환 속도 증가 (+" + std::to_string(reward) + " Cr)");
                RefreshNodeStates();
            });
        return true;

    case OpNodeKind::SurveyTerminal:
        if (state.surveyStationInvestigated)
        {
            Game::Get().ShowNotice("폐측량소 점검 단말 조사를 이미 마쳤습니다.");
            return true;
        }
        if (HasNearbyHostiles(node->position, 8.f))
        {
            Game::Get().ShowNotice("주변 관측국 경비 드론을 먼저 제압해야 단말을 조사할 수 있습니다.");
            return true;
        }
        Dialogue::Start(
            "MQ02A/survey-station",
            {{"s21_1", "리아", "현장",
              "기가 막히네… 문은 녹슬어 붙었고 센서도 뜯겨 있는데, 단말에는 '오늘 아침 점검 완료'라고 "
              "찍혀 있어. N-0/17로 전력을 넘긴 시각까지 고스란히 남아 있네."},
             {"s21_2", "카인", "현장",
              "발자국 하나 없는 방에 오늘 자 서명이 찍혔습니다. 서명만으로 누구 소행인지 단정할 수는 "
              "없으니, 남쪽 옛 야영지와 중계실 기록까지 맞춰 보죠."}},
            [this](const std::string &) {
                state.surveyStationInvestigated = true;
                RefreshNodeStates();
            });
        return true;

    case OpNodeKind::OldCampRollCall:
        if (state.oldCampInvestigated && state.kainRetreatRevealed)
        {
            Game::Get().ShowNotice("옛 야영지 점호 기록 확인과 카인 대화를 이미 마쳤습니다.");
            return true;
        }
        if (HasNearbyHostiles(node->position, 8.f))
        {
            Game::Get().ShowNotice("야영지 주변의 위협을 먼저 정리하세요.");
            return true;
        }
        OpenS22KainConfession();
        return true;

    case OpNodeKind::RelaySwitch:
        if (!state.surveyStationInvestigated || !state.kainRetreatRevealed)
        {
            Game::Get().ShowNotice("폐측량소 조사와 옛 야영지 카인의 기록을 먼저 확인하세요.");
            return true;
        }
        if (!node->completed && state.relaySwitchesRestored < 2)
        {
            node->completed = true;
            state.restoredRelayMask |= 1u << node->index;
            ++state.relaySwitchesRestored;
            Game::Get().ShowNotice("중계실 보조 전원 복구 (" + std::to_string(state.relaySwitchesRestored) + "/2)");
            RefreshNodeStates();
        }
        return true;

    case OpNodeKind::VeilVaultTerminal:
        if (!state.surveyStationInvestigated || !state.kainRetreatRevealed)
        {
            Game::Get().ShowNotice("폐측량소와 옛 야영지 조사를 마친 뒤 중계실을 열 수 있습니다.");
            return true;
        }
        if (state.relaySwitchesRestored < 2)
        {
            Game::Get().ShowNotice("중계실 남북 보조 전원 2곳을 먼저 복구하세요.");
            return true;
        }
        if (HasNearbyHostiles(node->position, 8.f))
        {
            Game::Get().ShowNotice("중계실 입구의 관측국 경비를 먼저 제압하세요.");
            return true;
        }
        OpenS23VeilComparison();
        return true;

    case OpNodeKind::CutoffActuator:
        if (!node->completed && state.cutoffRelaysDisabled < 3)
        {
            node->completed = true;
            state.disabledCutoffMask |= 1u << node->index;
            ++state.cutoffRelaysDisabled;
            if (state.cutoffRelaysDisabled == 2)
            {
                for (auto &a : state.anomalies)
                {
                    a.stabilized = true;
                }
                int nextId = int(state.enemies.size()) + 30;
                state.enemies.push_back(
                    {nextId++, OpEnemyKind::ObservatoryGuard, {37.f, 15.f}, {37.f, 15.f}, 3.14f, .48f, 94, 94});
                state.enemies.push_back(
                    {nextId++, OpEnemyKind::ObservatoryDrone, {37.f, 27.f}, {37.f, 27.f}, 3.14f, .45f, 72, 72});
                Game::Get().ShowNotice("기동기 선로 차단 (2/3) — 중앙 전기장 해제 · 관측국 증원 접근!");
            }
            else
            {
                Game::Get().ShowNotice("기동기 전력 선로 차단 (" + std::to_string(state.cutoffRelaysDisabled) + "/3)");
            }
            RefreshNodeStates();
        }
        return true;

    case OpNodeKind::MainPowerBreaker:
        if (state.cutoffEchoTriggered)
        {
            Game::Get().ShowNotice("주 차단기는 이미 내려갔습니다. 헤일로 07 대피를 지원하세요!");
            return true;
        }
        if (state.cutoffRelaysDisabled < 3)
        {
            Game::Get().ShowNotice("외곽 기동기 선로 3곳을 먼저 차단하세요.");
            return true;
        }
        Dialogue::Start(
            "MQ03A/forced-activation",
            {{"s30_0", "관측국 현장 책임자", "현장",
              "멈추라니요! 계측판의 탐사대 생체 파형을 보십시오. 여기서 출력을 내리면 안쪽 사람들이 영영 끊깁니다!"},
             {"s30_0b", "관측국 현장 기술자", "현장",
              "책임자님, 안 됩니다! 도시 전력선이 이미 역류하고 있어요— 비상 차단기를 내려야 합니다!"},
             {"s30_1", "관측국 현장 책임자", "현장",
              "도시 전력은 끊겼지만 늦었습니다! 독립 전원으로 이미 내부에 명령이 넘어갔습니다— 본부, "
              "확대 가동을 중단합니다. 응답하십시오!"},
             {"s30_2", "수신기 · 메아리", "수신 기록", "본부, 확대 가동을 중단합니다. 응답하십시오!"},
             {"s30_3", "카인", "현장",
              "방금 건 책임자 본인의 목소리가 되돌아온 겁니다… 저기, 헤일로 쪽 밤하늘과 통로가 뒤틀리고 "
              "있습니다. 관문보다 주민들부터 빼내야 합니다!"}},
            [this](const std::string &) {
                state.cutoffEchoTriggered = true;
                state.cityPhase = CityPhase::Evacuation;
                EnterZone(OperationZone::HaloEvacuation, false);
                if (Game::Get().GetState().surfaceExploration)
                {
                    Game::Get().ShowNotice("긴급 경보 — 헤일로 07구역 대피 좌표를 표시했습니다! 비행체·중계환으로 급히 복귀하세요!");
                }
            });
        return true;

    case OpNodeKind::EvacDebrisBarricade:
        if (state.evacRouteSecured)
        {
            Game::Get().ShowNotice("광장 집결로는 이미 확보되었습니다.");
            return true;
        }
        if (HasNearbyHostiles(node->position, 8.f))
        {
            Game::Get().ShowNotice("집결로를 막은 드론과 이상 개체를 먼저 제압하세요.");
            return true;
        }
        Dialogue::Start(
            "MQ03B/plaza-route",
            {{"s31_1", "리아", "현장",
              w.isPowerRestored
                  ? "마라 씨 집 창문 불빛과 비상 유도등이 켜져 있어서 주민들이 광장으로 바로 모이고 있어!"
                  : "전력이 끊겨 어둡네. 작업등을 세워 뒀으니 광장 쪽으로 안내하자."},
             {"s31_2", "카인", "현장",
              ch.vehicleRepaired
                  ? "수리해 둔 운송 차량이 부상자와 물자를 싣고 출발했습니다. 이제 닫힌 집 측면과 예비 전원을 확인합시다."
                  : "우회로 잔해를 치웠습니다. 운전사가 들것으로 부상자를 옮기고 있으니 닫힌 집과 예비 전원을 확인합시다."}},
            [this](const std::string &) {
                FinishEvacuationTask(OpNodeKind::EvacDebrisBarricade);
            });
        return true;

    case OpNodeKind::ClosedHouseSideAlley:
        if (state.evacSideRescueDone) return true;
        if (HasNearbyHostiles(node->position, 7.5f))
        {
            Game::Get().ShowNotice("측면 통로의 위협을 먼저 제거하세요.");
            return true;
        }
        Dialogue::Start(
            "MQ03B/closed-house",
            {{"s32_1", "거주자", "현장", "안에 있어? 문 좀 열어 봐!"},
             {"s32_2", "닫힌 문 너머", "불명", "안에 있어? 문 좀 열어 봐!"},
             {"s32_3", "카인", "현장",
              "정문은 열지 마십시오. 측면 통로로 실제 거주자 두 분을 빼냈습니다. 목소리가 아닌 사람을 데리고 광장으로 이동합니다."}},
            [this](const std::string &) {
                FinishEvacuationTask(OpNodeKind::ClosedHouseSideAlley);
            });
        return true;

    case OpNodeKind::BackupWarehouseClue:
        if (!node->completed && state.warehouseCluesFound < 2)
        {
            node->completed = true;
            state.warehouseCluesFound = (std::min)(2, state.warehouseCluesFound + 1);
            if (state.warehouseCluesFound >= 2)
            {
                state.backupWarehouseRevealed = true;
                Game::Get().ShowNotice("예비 전원 창고 위치 확인 완료! 북동쪽 창고로 이동하세요.");
            }
            else
            {
                Game::Get().ShowNotice("예비 배선 단서 확보 (1/2) — 스캐너(F)나 다음 단말로 창고를 특정하세요.");
            }
            RefreshNodeStates();
        }
        return true;

    case OpNodeKind::BackupPowerConsole:
        if (state.evacCommsConnected)
        {
            Game::Get().ShowNotice("이미 전력 배분을 마쳤습니다. " + CurrentObjectiveAction());
            return true;
        }
        if (HasNearbyHostiles(node->position, 8.f))
        {
            Game::Get().ShowNotice("예비 전원 창고 주변의 오작동 드론을 먼저 제압하세요.");
            return true;
        }
        OpenS33BackupPowerChoice();
        return true;

    case OpNodeKind::OuterControlPrep:
        Dialogue::Start(
            "MQ03C/outer-control",
            {{"s34_1", "현장 지원 기술자", "현장",
              "예비 전원이랑 통신 중계기, 철수 표식까지 전부 잡아 뒀습니다. 솔직히 말씀드리면… "
              "관측국 내부 도면에는 관문 핵심에 동시 차단 제어점이 두 곳 있다고 적혀 있었습니다. 사본을 넘겨 드리겠습니다."},
             {"s34_1b", "카인", "현장",
              "도면 확인했습니다. 안쪽 생존자를 먼저 확인하고, 필요하면 내부와 외부에서 동시에 핵심을 멈추겠습니다."},
             {"s34_2", "리아", "현장",
              "바깥 좌표는 내가 붙들고 있을게. 이상하면 나도 바로 무전 칠 거니까… 들어가서 본 걸 그대로 "
              "말해 줘. 이해는 돌아와서 같이 하자."}},
            [this](const std::string &) {
                state.outerControlChecked = true;
                RefreshNodeStates();
            });
        return true;

    case OpNodeKind::GateThresholdPortal:
        state.gateEntryReached = true;
        EnterZone(OperationZone::GateInterior);
        return true;

    case OpNodeKind::ProofMarker:
        if (HasNearbyHostiles(node->position, 9.f))
        {
            Game::Get().ShowNotice("주변 공간 파수꾼을 먼저 제압하세요.");
            return true;
        }
        Game::Get().ShowNotice("윤서진 통신관이 새 표식 뒷면 번호를 정확히 읽었습니다.");
        FinishProof(kind);
        return true;

    case OpNodeKind::ProofRadio:
        if (HasNearbyHostiles(node->position, 9.f))
        {
            Game::Get().ShowNotice("주변 공간 파수꾼을 먼저 제압하세요.");
            return true;
        }
        Dialogue::Start(
            "MQ03D/proof-radio",
            {{"s35_1", "리아", "외부 무전",
              "좋아, 즉석으로 물을게. 지금 바깥에서 가장 먼저 떠오르는 단어—바람, 불, 돌 중에 하나만 골라 줘."},
             {"s35_2", "윤서진 · 탐사 통신관", "현장",
              "'바람'이요. 지금 바깥에서 물으신 거 맞죠? 여긴 공기가 아예 멈춰 있어서…"}},
            [this](const std::string &) { FinishProof(OpNodeKind::ProofRadio); });
        return true;

    case OpNodeKind::ProofScanner:
        if (HasNearbyHostiles(node->position, 9.f))
        {
            Game::Get().ShowNotice("주변 공간 파수꾼을 먼저 제압하세요.");
            return true;
        }
        Dialogue::Start(
            "MQ03D/proof-scanner",
            {{"s35_3", "리아", "외부 무전",
              "목소리는 또렷하게 들리는데… 내 계측기에는 네 앞이 텅 빈 공간으로만 떠. 진짜 사람이 만져지는 거야?"},
             {"s35_4", "카인", "현장",
              "손을 잡고 있습니다. 셋 다 숨을 쉬고, 지금 묻는 말에 답합니다. …늦었습니다. 이번엔 제가 여기 있습니다."}},
            [this](const std::string &) { FinishProof(OpNodeKind::ProofScanner); });
        return true;

    case OpNodeKind::BoundaryTestConsole:
        Dialogue::Start(
            "MQ03D/boundary-test",
            {{"s36_1", "윤서진 · 탐사 통신관", "현장",
              "빈 표식은 경계를 넘어갔는데… 제가 줄을 매고 한 걸음 딛자마자 바깥 좌표가 끊기며 다시 제자리로 돌아왔어요."},
             {"s36_2", "미확인 채널", "무전 · 채널 B", "다음 표식에서 멈춰"},
             {"s36_3", "리아", "외부 무전 · 채널 A", "다음 표식에서 기다려"},
             {"s36_4", "카인", "현장",
              "두 채널 끝말이 달랐습니다. 우선 전원 이름부터 점호합니다. 리아 씨, 외부 기록에 현재 응답을 묶어 주십시오."}},
            [this](const std::string &) {
                state.boundaryTestDone = true;
                state.chapter3Complete = true;
                int nextId = int(state.enemies.size()) + 10;
                state.enemies.push_back(
                    {nextId++, OpEnemyKind::VoidSentinel, {24.f, 22.f}, {24.f, 22.f}, 3.14f, .50f, 80, 80});
                RefreshNodeStates();
            });
        return true;

    case OpNodeKind::SurvivorExtract:
    {
        if (std::find(state.survivors.begin(), state.survivors.end(), SurvivorStatus::Crossing) != state.survivors.end())
        {
            Game::Get().ShowNotice("현재 이동 중인 대원이 안전선에 도착하면 다음 대원을 호출하세요.");
            return true;
        }
        int nextIdx = -1;
        for (int i = 0; i < 3; ++i)
        {
            if (state.survivors[size_t(i)] == SurvivorStatus::Inside)
            {
                nextIdx = i;
                break;
            }
        }
        if (nextIdx >= 0)
        {
            state.survivors[size_t(nextIdx)] = SurvivorStatus::Crossing;
            for (auto &npc : state.npcs)
            {
                if (npc.survivorIndex == nextIdx)
                {
                    npc.escorting = true;
                    npc.target = {10.5f, 22.f};
                }
            }
            static constexpr const char *kExtractLines[3] = {
                "윤서진: '현재 시각과 바람 표식 확인! 리아 씨 무전 따라 경계로 이동합니다!'",
                "강도현: '카인 씨, 뒤를 부탁합니다! 외부 안전선 불빛이 보입니다!'",
                "박민재: '마지막 인원 이동 시작! 전부 빠져나가면 핵심 차단 신호를 보내겠습니다!'"};
            Game::Get().ShowNotice(kExtractLines[nextIdx]);
            if (nextIdx == 1)
            {
                int eid = int(state.enemies.size()) + 20;
                state.enemies.push_back(
                    {eid, OpEnemyKind::VoidSentinel, {26.f, 19.f}, {26.f, 19.f}, 3.14f, .50f, 82, 82});
            }
        }
        else
        {
            Game::Get().ShowNotice("이동 중인 탐사대원이 경계 지점에 도착할 때까지 엄호하세요.");
        }
        RefreshNodeStates();
        return true;
    }

    case OpNodeKind::AdvanceToCore:
        Dialogue::Start(
            "MQ04B/core-brief",
            {{"s42_1", "리아", "외부 무전",
              "생존자 세 명 전부 안전선 뒤로 넘겼어! 외부 예비 전원이랑 지원팀은 내가 묶어 둘게. "
              "안쪽 제어점 두 곳을 끊으면 핵심 결합부 차폐가 열릴 거야."},
             {"s42_2", "카인", "현장",
              "귀환 표식과 탈출선 확인했습니다. 파동 경고가 청록색으로 바뀔 때 스캔(F)하면 파동이 상쇄되고 근처 방어체도 잠시 멈춥니다."}},
            [this](const std::string &) { EnterZone(OperationZone::GateCore); });
        return true;

    case OpNodeKind::CoreControlPoint:
        if (idx >= 0 && idx < 2 && !state.controlPointsDisabled[size_t(idx)])
        {
            state.controlPointsDisabled[size_t(idx)] = true;
            const int done = (state.controlPointsDisabled[0] ? 1 : 0) + (state.controlPointsDisabled[1] ? 1 : 0);
            if (done == 2)
            {
                Game::Get().ShowNotice("내부 제어점 2곳 모두 해제! 이제 관문 핵심 결합부 4곳을 사격해 파괴하세요!");
            }
            else
            {
                Game::Get().ShowNotice("내부 제어점 해제 (" + std::to_string(done) + "/2) — 반대편 제어점을 해제하세요.");
            }
            RefreshNodeStates();
        }
        return true;

    case OpNodeKind::CoreReturnLine:
        if (!state.coreStopped)
        {
            Game::Get().ShowNotice("내부 제어점 2곳을 해제하고 핵심 결합부 4곳을 파괴한 뒤 귀환하세요.");
            return true;
        }
        TriggerSectorLossSequence();
        return true;

    // ------------------------------------------------------------------------
    // Part 2 — Chapter 2 《물 위의 메아리》 (Nereus, S60-S74)
    // ------------------------------------------------------------------------
    case OpNodeKind::BrinaArrival:
        Dialogue::Start(
            "CH2/s60-brina",
            {{"s60_1", "세라", "브리나 간조 부두",
              "외곽에서 온 개척선 맞지? 난 브리나 해양 정비공 세라야. 네레우스 바다는 요즘 간조 때마다 "
              "이상한 저주파를 토해 내고 있어."},
             {"s60_2", "카인", "현장",
              "에르마 N-0 폐쇄 17일 뒤에 잡힌 리아의 잔류 신호가 이 해역으로 이어졌습니다. "
              "해저 중계선과 간조 부표를 먼저 점검하겠습니다."},
             {"s60_3", "세라", "현장",
              "부표에서 부력통 두 개가 뜯겨 나갔어. 한 통은 1번 잔교에, 한 통은 2번 잔교에 있어. 물에 들어가지 말고 잔교 위에서 인양 줄 끝의 원을 따라가 줘. 내가 줄을 걸게."}},
            [this](const std::string &) {
                state.ch2BrinaArrived = true;
                Game::Get().ShowNotice("부력통 회수 · 이동하는 원 안에서 1.65초간 따라가세요. [V]");
                RefreshNodeStates();
            });
        return true;

    case OpNodeKind::TidalBuoyRepair:
        if (!state.ch2BrinaArrived)
        {
            Game::Get().ShowNotice("부표를 수리할 정비공 세라를 부두에서 먼저 만나세요. [V]");
            return true;
        }
        Dialogue::Start(
            "CH2/s61-buoy",
            {{"s61_1", "세라", "간조 부표",
              "부표 배터리랑 접지선을 새로 물렸어! 파형이 잡힌다… 잠깐, 이건 해양 관측 주파수가 아니야."},
             {"s61_2", "카인", "현장",
              "에르마 헤일로 07구역 비상 중계망과 완전히 같은 대역입니다. 해저 전선이 2번 잔교 분기점에서 암초 해역으로 뻗어 있습니다."}},
            [this](const std::string &) {
                state.ch2BuoyRepaired = true;
                Game::Get().ShowNotice("간조 중계 부표 수리 완료 — 해저 전선 분기점을 추적하세요.");
                RefreshNodeStates();
            });
        return true;

    case OpNodeKind::SubseaCableScan:
        if (!state.ch2BuoyRepaired)
        {
            Game::Get().ShowNotice("먼저 간조 중계 부표를 수리해 수신 잡음을 제거하세요.");
            return true;
        }
        if (!fromScanner)
        {
            Game::Get().ShowNotice("부표에서 내려오는 전선의 응답을 스캐너(F)로 대조하세요.");
            return true;
        }
        Dialogue::Start(
            "CH2/s62-cable",
            {{"s62_1", "세라", "해저 케이블 분기점",
              "관측국이 수면 아래로 깔아 둔 비공식 중계선이야. 끝점 좌표가… 조간대 너머 암초 지대, '수몰 관문 N-4'로 찍혀."},
             {"s62_2", "세라", "합류",
              "나도 같이 갈게. 몇 년 전 사라진 오빠 구조등 신호도 저쪽 해역에서 마지막으로 끊겼거든. 내 배와 장비면 N-4 격벽까지 뚫을 수 있어."},
             {"s62_3", "카인", "현장",
              "세라 씨 합류 감사합니다. 수몰 관문 N-4 암초 좌표를 지도에 표시했습니다."}},
            [this](const std::string &) {
                state.ch2CableScanned = true;
                state.ch2SeraJoined = true;
                if (auto approach = NextOutdoorObjectivePoint())
                {
                    Game::Get().GetState().planetDestination = *approach;
                    ActivityJournal::TriggerGuidance();
                }
                Game::Get().ShowNotice("세라 합류 완료! 수몰 관문 N-4 암초로 이동하세요. (세라 개인 의뢰 해금)");
                RebuildActiveZone();
            });
        return true;

    case OpNodeKind::HaloReefInspect:
        Dialogue::Start(
            "CH2/s64-reef",
            {{"s64_1", "카인", "수몰 암초",
              "…말도 안 됩니다. 이 콘크리트 보행로와 횡단보도 경계석, 에르마 헤일로 07구역 동부 소실 구획과 똑같습니다."},
             {"s64_2", "세라", "현장",
              "소실돼서 여기로 떨어진 게 아니야. 산호와 해조류가 붙은 두께를 봐… 이건 헤일로가 깎이기 훨씬 전부터 이미 여기 겹쳐져 있었어."}},
            [this](const std::string &) {
                state.ch2HaloReefFound = true;
                Game::Get().ShowNotice("조명 발신음 포착 · 서로 다른 방향 두 곳에서 스캔 [F] · 추천 지점 [V]");
                RefreshNodeStates();
            });
        return true;

    case OpNodeKind::DuplicateLampCheck:
        Dialogue::Start(
            "CH2/s66-lamp",
            {{"s66_1", "현장 기록", "수몰 가로등 · 휴대 조명",
              "기판 각인 번호 [HL-07-0419]. 에르마 헤일로 대피소에 남아 있는 휴대 조명과 소수점 하나 다르지 않은 동일 일련번호다."},
             {"s66_2", "카인", "현장",
              "이동이 아니라 '복제 중첩'입니다. 관문은 물질을 옮기는 문이 아니라 서로 다른 두 장소를 같은 좌표로 겹쳐 버리는 장치였습니다."}},
            [this](const std::string &) {
                state.ch2LampSerialChecked = true;
                Game::Get().ShowNotice("동일 일련번호 확인(중첩 증명) — 암초 안쪽의 기록관 오린과 접촉하세요.");
                RefreshNodeStates();
            });
        return true;

    case OpNodeKind::OrinMeet:
        Dialogue::Start(
            "CH2/s67-orin",
            {{"s67_1", "오린", "관측국 전직 기록관",
              "드디어 헤일로에서 온 생존자가 도착했군. 난 관측국 기록관 오린이다. N-0과 N-4는 개별 유적이 아니라 "
              "중심 성계 아르카의 원점 관문 'N-00'에 종속된 보정 앵커다."},
             {"s67_2", "세라", "현장",
              "관측국 사람이 왜 여기서 숨어 있어? 우리 바다에 남의 도시 조각을 가라앉혀 놓고!"},
             {"s67_3", "오린", "현장",
              "나도 진실을 확인하러 내려온 거다. 리아의 음성이 갇힌 N-4 심부 격벽 보안 코드를 열어 주지. 수몰 아치 아래 격벽으로 들어가자."}},
            [this](const std::string &) {
                state.ch2OrinJoined = true;
                Game::Get().ShowNotice("오린 합류 — 수몰 관문 N-4 심부 격벽으로 진입하세요. (오린 개인 의뢰 해금)");
                RebuildActiveZone();
            });
        return true;

    case OpNodeKind::N4BulkheadPortal:
        if (!state.ch2HaloReefFound || !state.ch2LampSerialChecked || !state.ch2OrinJoined)
        {
            Game::Get().ShowNotice("헤일로 단면 조사, 휴대 조명 대조, 오린 합류를 먼저 완료하세요.");
            return true;
        }
        EnterZone(OperationZone::N4SubmergedCore);
        Game::Get().ShowNotice(CurrentObjectiveAction());
        return true;

    case OpNodeKind::N4VoiceTerminal:
        Dialogue::Start(
            "CH2/s69-voice",
            {{"s69_1", "N-4 잔향 음성 · 리아", "시각 미확인",
              "…수신 확인. 여기 조명이 하나 켜졌어. 혹시 카인? 그리고… 아직 안 물어본 질문에 미리 답할게. "
              "문은 닫혀도 지도는 하늘에 그대로 남아 있어."},
             {"s69_2", "카인", "현장",
              "우리가 아직 묻지 않은 질문에 답하고 있습니다. 리아 본인의 실시간 무전이 아니라 관문이 시간 차를 두고 되비춘 잔향(메아리)입니다."},
             {"s69_3", "세라", "현장",
              "격벽이 버티지 못해! 서쪽 배수판은 해수를 차단하고 동쪽은 무인기를 멈춰. 어느 쪽부터든 판 위에서 3초만 버텨 줘. 물살이 덮치면 스캔으로 막아!"}},
            [this](const std::string &) {
                state.ch2N4VoiceVerified = true;
                Game::Get().ShowNotice("배수판 두 곳 가동 · 수압이 닿기 전 [F] 또는 기둥 뒤로 대피");
                RefreshNodeStates();
            });
        return true;

    case OpNodeKind::N4SyncOverride:
    {
        if (!state.ch2N4VoiceVerified)
        {
            Game::Get().ShowNotice("먼저 N-4 잔향 음성 검증 단말을 확인하세요.");
            return true;
        }
        const bool anyHostile = std::any_of(state.enemies.begin(), state.enemies.end(),
                                            [](const OpEnemy &e) { return e.active && e.health > 0; });
        if (anyHostile)
        {
            Game::Get().ShowNotice("남은 관측국 강경파 경비대를 먼저 모두 제압하세요.");
            return true;
        }
        state.ch2HardlinersDefeated = true;
        if (state.ch2ChannelChoice == NereusChannelChoice::None)
        {
            OpenS73ChannelChoice();
        }
        else
        {
            Game::Get().ShowNotice("동조 채널 결정 완료 — 동쪽 격벽에서 오린의 움직임을 확인하세요.");
        }
        return true;
    }

    case OpNodeKind::N4OrinLockdown:
        if (state.chapter2NereusComplete)
        {
            Game::Get().ShowNotice("아르카의 항로 좌표를 이미 확보했습니다. 서쪽 출구로 복귀하세요.");
            return true;
        }
        if (state.ch2ChannelChoice == NereusChannelChoice::None)
        {
            Game::Get().ShowNotice("먼저 N-4 동조 채널 제어를 완료하세요.");
            return true;
        }
        Dialogue::Start(
            "CH2/s74-orin-defect",
            {{"s74_1", "오린", "격벽 너머 무전",
              "미안하군. 너희가 보듯 N-4는 끝이 아니다. 원점 관문 N-00의 열쇠는 중심 성계 '아르카(Arka)'에 있다. "
              "관측국 본부가 N-00을 영구 봉인하기 전에 내가 먼저 기준점을 손에 넣겠다."},
             {"s74_2", "세라", "현장",
              "저 인간, N-00 접근 키를 들고 잠수정을 띄웠어! 그래도 항로 좌표는 내 단말에 그대로 남았어 — '아르카 성계 · 솔리스 궤도 항만'이야."},
             {"s74_3", "카인", "현장",
              "오린을 막고 리아와 모든 실종 구획의 진실을 확인하려면 아르카로 가야 합니다. 해수면으로 부상한 뒤 우주 지도(M → G)에서 아르카로 항해합시다."}},
            [this](const std::string &) {
                state.ch2OrinDefected = true;
                state.chapter2NereusComplete = true;
                EnterZone(OperationZone::N4HaloReef, false);
                Game::Get().ShowNotice("제2챕터 완료! 우주 지도(M → G)에서 중심 성계 '아르카(Arka)'로 이동해 제3챕터를 시작하세요!");
                RefreshNodeStates();
            });
        return true;

    // ------------------------------------------------------------------------
    // Part 3 — Chapter 3 《관측되지 않는 자리》 (Arka / Solis / Unnamed N-00, S80-S98)
    // ------------------------------------------------------------------------
    case OpNodeKind::SolisPortInspect:
        Dialogue::Start(
            "CH3/s80-solis",
            {{"s80_1", "카인", "솔리스 궤도 항만",
              "항만 전체가 비상 정지 상태입니다. 정박 도크에 화물선 47척이 전력을 켠 채 그대로 멈춰 있는데… 승무원 명부가 전부 비어 있습니다."},
             {"s80_2", "세라", "현장",
              "관제관이 입항 시각 두 건을 요구해. 적하함 세 개 중 둘만 골라 원 안에서 복사하자. 탐조등은 화물 뒤에서 피하거나 스캔으로 교란할 수 있어."}},
            [this](const std::string &) {
                state.ch3SolisArrived = true;
                if (!state.ch3PortInfiltrated) state.field.hint = 2.f;
                state.ch3PortInfiltrated = true;
                Game::Get().ShowNotice("적하함 2곳 확보 · 발각되면 빛을 피해 5초간 숨거나 순찰대를 제압하세요.");
                RefreshNodeStates();
            });
        return true;

    case OpNodeKind::VeraControlMeet:
        if (!state.ch3PortInfiltrated)
        {
            Game::Get().ShowNotice("베라에게 보여 줄 정지 화물선의 기록을 도크에서 확인하세요. [V]");
            return true;
        }
        Dialogue::Start(
            "CH3/s82-vera",
            {{"s82_1", "베라", "솔리스 항만 관제관",
              state.saga.detected
                  ? "경보를 뚫고 두 척의 기록을 구해 왔군요. 관제관 베라입니다. 오린이 강하 허가 코드를 빼내 무명지로 내려갔어요."
                  : "탐조등 하나 건드리지 않으셨네요. 두 항해록의 입항 시각이 일치해요. 난 관제관 베라. "
              "오린이라는 기록관이 방금 강하 허가 코드를 탈취해 지표 봉쇄 구역 '무명지(The Unnamed)'로 내려갔어요."},
             {"s82_2", "카인", "현장",
              "무명지에 원점 관문 N-00이 있습니까?"},
             {"s82_3", "베라", "합류",
              "지도에 이름조차 지워진 구역이죠. 제 관제 권한으로 봉쇄선 우회 코드를 열어 드리겠습니다. 저도 동행할게요 — 저 47척에 탄 사람들이 어디로 갔는지 끝까지 봐야 하니까요."}},
            [this](const std::string &) {
                if (!state.ch3VeraJoined && !state.saga.detected)
                {
                    auto &credits = Game::Get().Player().credits;
                    const int reward = (std::min)(180, game::PlayerStats::kMaximumCredits - credits);
                    credits += reward;
                    Game::Get().ShowNotice("무경보 잠입 +" + std::to_string(reward) + " Cr · 강하장 단말로 이동");
                }
                else Game::Get().ShowNotice("베라 합류 · 강하장 단말로 이동");
                state.ch3VeraJoined = true;
                RebuildActiveZone();
            });
        return true;

    case OpNodeKind::ArkaDescentShuttle:
        if (!state.ch3VeraJoined)
        {
            Game::Get().ShowNotice("먼저 항만 관제관 베라와 접촉해 봉쇄선 우회 코드를 확보하세요.");
            return true;
        }
        Dialogue::Start(
            "CH3/s83-descent",
            {{"s83_1", "베라", "강하 관제 단말",
              "무명지 대공 봉쇄망을 해제했습니다! 이제 '무명지 · 원점 관문 N-00' 구역까지 자유롭게 진입할 수 있어요."},
             {"s83_2", "세라", "현장",
              "좌표 받았어. 바이크든 비행체든 바로 무명지로 가자!"}},
            [this](const std::string &) {
                state.ch3UnnamedDescended = true;
                if (auto approach = NextOutdoorObjectivePoint())
                {
                    Game::Get().GetState().planetDestination = *approach;
                    ActivityJournal::TriggerGuidance();
                }
                Game::Get().ShowNotice("무명지 봉쇄 해제! '무명지 · 원점 관문 N-00'으로 이동하세요.");
                RefreshNodeStates();
            });
        return true;

    case OpNodeKind::UnnamedArchive:
        Dialogue::Start(
            "CH3/s85-archive",
            {{"s85_1", "원점 기록고", "1차 봉인 문서",
              "[기밀 프로젝트 · 관측 좌표망] N-0(에르마), N-4(네레우스), N-00(아르카)은 초공간 도약문이 아니다. "
              "우주의 서로 다른 좌표를 단일 기준점에 겹쳐 항로를 고정하는 '공간 투영 앵커'다."},
             {"s85_2", "베라", "현장",
              "그래서 헤일로 동부 구획이 네레우스 바다에 겹쳐 있었고, 솔리스 47척의 승무원들도 좌표 틈새에 묶인 거군요…"},
             {"s85_3", "카인", "현장",
              "항해 일지에 이런 구절이 있습니다. 등대가 파도를 비추자 별이 관문을 열었다. 네 문양을 그 순서대로 밟아 보죠. N-4 잔향이 남았다면 순서는 반대입니다."}},
            [this](const std::string &) {
                state.ch3ArchiveDecoded = true;
                Game::Get().ShowNotice("바닥 문양 네 개를 순서대로 연결하세요. 잘못 밟으면 한 단계 후퇴합니다. [F] 힌트");
                RefreshNodeStates();
            });
        return true;

    case OpNodeKind::N00AnchorTerminal:
        Dialogue::Start(
            "CH3/s87-twist",
            {{"s87_1", "기준점 단말 · 최초 발신 기록", "관측자 문양 일치 100%",
              "[재생] …들려? 여기 헤일로 전망대야. 아니, 광산 안쪽인가… 누군가 이 좌표를 보고 있다면, 문을 닫지 말고 하늘을 봐."},
             {"s87_2", "카인", "충격",
              "잠깐… 서장 헤일로 전망대에서 들렸던 그 희미한 목소리와 광산 바닥의 관측자 문양은 외계 신호가 아니었습니다. "
              "원점 관문 N-00이 최초 관측자의 시선을 시간 역순으로 되비춘 잔향 — 바로 우리 여정 자체의 반사음이었습니다!"},
             {"s87_3", "세라", "현장",
              "오린이 지금 돔 안쪽에서 N-00 기준점을 재기록하고 있어. 성도 아치 너머 원점 관문 N-00 돔으로 들어가자!"}},
            [this](const std::string &) {
                state.ch3AnchorVoiceTriggered = true;
                Game::Get().ShowNotice("관측자 문양 진실 확인 — 원점 관문 N-00 돔으로 진입하세요.");
                RefreshNodeStates();
            });
        return true;

    case OpNodeKind::N00DomePortal:
        if (!state.ch3ArchiveDecoded || !state.ch3AnchorVoiceTriggered)
        {
            Game::Get().ShowNotice("무명지 원점 기록고 해독과 관측자 문양 대조를 먼저 완료하세요.");
            return true;
        }
        EnterZone(OperationZone::N00OriginDome);
        Game::Get().ShowNotice(ActiveTask() != SagaTask::Escort ? CurrentObjectiveAction() : state.PulseActive()
            ? "이동하는 빛을 따라 고정점 세 곳을 지키세요 · 청록색 경고에 [F] 파동 상쇄"
            : "이동하는 빛을 따라 고정점 세 곳을 방어하세요 · 이탈 7초 후 해당 구간 재시작");
        return true;

    case OpNodeKind::N00OrinConfront:
    {
        const bool anyHostile = std::any_of(state.enemies.begin(), state.enemies.end(),
                                            [](const OpEnemy &e) { return e.active && e.health > 0; });
        if (anyHostile)
        {
            Game::Get().ShowNotice("오린을 보호하는 방어체들을 먼저 모두 제압하세요.");
            return true;
        }
        std::vector<DialogueLine> lines = {
            {"s89_1", "오린", "원점 관문 N-00 중앙",
             "결국 여기까지 왔군. 위를 올려다봐라 — 관측국이 수십 년간 숨겨 온 진짜 천장이다."},
            {"s90_1", "별자리 성도 개방", "클라이맥스 · S90~S91",
             "돔의 천장이 열리며 쏟아진 밤하늘의 별자리 선들이 그대로 내려앉는다 — "
             "에르마 헤일로의 가로망, 브리나의 해상 철탑, 솔리스의 47개 도크가 별자리와 완벽히 포개진 하나의 거리 지도였다."},
            {"s91_1", "오린", "현장",
             state.personalOrinFootnotesDone
                 ? "네가 내 삭제된 각주까지 읽어 낸 걸 알고 있다. 관측국이 버린 이름들을 되찾으려면 누군가는 이 자리를 쥐어야 해."
                 : "누군가 관측하지 않으면 이 모든 좌표는 흩어진다. 이제 결정은 네 몫이다 — 동쪽 원점 콘솔에서 마지막 명령을 내려라."}};
        Dialogue::Start("CH3/s90-sky-climax", lines, [this](const std::string &) {
            state.ch3OrinConfronted = true;
            state.ch3SkyClimaxSeen = true;
            Game::Get().ShowNotice("밤하늘 성도 개방 완료 — 동쪽 원점 관문 N-00 최종 결정 콘솔로 이동하세요.");
            RefreshNodeStates();
        });
        return true;
    }

    case OpNodeKind::N00EndingConsole:
        if (state.chapter3ArkaComplete)
        {
            Game::Get().ShowNotice(std::string("기록된 결말 / ") + EndingTitle(state.sagaEnding));
            return true;
        }
        if (!state.ch3SkyClimaxSeen)
        {
            Game::Get().ShowNotice("먼저 중앙에서 오린과 대면해 밤하늘 성도를 개방하세요.");
            return true;
        }
        OpenS92EndingChoice();
        return true;

    // ------------------------------------------------------------------------
    // Companion Personal Quests (§11.3)
    // ------------------------------------------------------------------------
    case OpNodeKind::PersonalKainRollCall:
        Dialogue::Start(
            "PQ/kain-rollcall",
            {{"pq_k1", "카인", "지워진 점호부",
              "제가 1차 조사 때 끝까지 챙기지 못했던 대원들의 점호부 사본입니다. "
              "관측국 보고서엔 전부 '행방불명'으로 묶여 있었지만, 여기엔 각자의 귀환 주소와 가족 이름이 적혀 있습니다."},
             {"pq_k2", "카인", "다짐",
              "이제는 도망치지 않고 끝까지 기록하겠습니다. 함께 확인해 주셔서 감사합니다."}},
            [this](const std::string &) {
                state.personalKainRollCallDone = true;
                Game::Get().ShowNotice("동료 개인 의뢰 완료 — 카인 《지워진 점호부》");
                RefreshNodeStates();
            });
        return true;

    case OpNodeKind::PersonalSeraLighthouse:
        Dialogue::Start(
            "PQ/sera-lighthouse",
            {{"pq_s1", "세라", "가라앉은 신호등",
              "오빠가 마지막으로 정비했던 외해 등대 발신기야. 녹이 슬었지만 아직 3초 간격으로 불이 깜빡이고 있었어."},
             {"pq_s2", "세라", "결심",
              "이제야 알겠어. 오빠는 사고로 떠난 게 아니라 암초 쪽 이상 파형을 경고하려고 끝까지 불을 켜 둔 거야. "
              "이 신호등, 브리나 부두에 다시 세워 둘게."}},
            [this](const std::string &) {
                state.personalSeraLighthouseDone = true;
                Game::Get().ShowNotice("세라 《가라앉은 신호등》 완료 · 작전 스캔 주기 2.25초");
                RefreshNodeStates();
            });
        return true;

    case OpNodeKind::PersonalOrinFootnotes:
        Dialogue::Start(
            "PQ/orin-footnotes",
            {{"pq_o1", state.ch2OrinDefected ? "오린 · 녹음" : "오린", "삭제된 각주",
              "관측국 공식 연대기에서 도려낸 14쪽의 각주다. 에르마 이전에도 세 개의 외곽 정착지가 "
              "관문 보정 오차로 지도에서 지워졌다는 기록이지."},
             {"pq_o2", state.ch2OrinDefected ? "오린 · 녹음" : "오린", "독백",
              "네가 이 각주를 기억해 둔다면… 나중에 우리가 서로 다른 선택을 하더라도 진실만큼은 사라지지 않겠군."}},
            [this](const std::string &) {
                state.personalOrinFootnotesDone = true;
                Game::Get().ShowNotice("동료 개인 의뢰 완료 — 오린 《삭제된 각주》");
                RefreshNodeStates();
            });
        return true;

    case OpNodeKind::PersonalVera47Ships:
        Dialogue::Start(
            "PQ/vera-47ships",
            {{"pq_v1", "베라", "도착하지 않은 47척",
              "47척의 항해 기록을 전부 복원했어요. 배들은 모두 제시간에 솔리스에 입항했지만, "
              "승무원들은 관문 위상 지연 때문에 0.4초 뒤의 좌표에 묶여 멈춰 있었던 거예요."},
             {"pq_v2", "베라", "결심",
              "원점 관문 N-00의 위상만 바로잡으면 이 배들의 선원들도 돌아올 수 있어요. 반드시 끝까지 가야 합니다."}},
            [this](const std::string &) {
                state.personalVera47ShipsDone = true;
                Game::Get().ShowNotice("베라 《도착하지 않은 47척》 완료 · 파동 상쇄 시 방어체 3초 정지");
                RefreshNodeStates();
            });
        return true;

    default:
        break;
    }

    return false;
}

void StoryArc::FinishProof(OpNodeKind kind)
{
    if (kind == OpNodeKind::ProofMarker) state.proofMarkerRead = true;
    if (kind == OpNodeKind::ProofRadio) state.proofLiveQuestion = true;
    if (kind == OpNodeKind::ProofScanner) state.proofInstrumentGap = true;
    if (state.proofMarkerRead && state.proofLiveQuestion && state.proofInstrumentGap &&
        !state.missingExpeditionConfirmedAlive)
    {
        state.missingExpeditionConfirmedAlive = true;
        Game::Get().ShowNotice("탐사대원 3명 생존 증명 완료 — 서쪽 경계 지점에서 횡단 시험을 진행하세요.");
    }
    RefreshNodeStates();
}

bool StoryArc::InteractHaloReceiver()
{
    if (!IsActTwoUnlocked())
    {
        return false;
    }
    if (state.nereusSignalReceived)
    {
        Dialogue::Start(
            "MQE02/nereus-replay",
            {{"s52_rep", "수신 기록 · 리아의 음성", "네레우스 · 송신 시각 미확인",
              "수신 확인. 여기 조명이 하나 켜졌어. 누가 듣고 있으면…"}},
            {}, true);
        return true;
    }
    if (state.chapter4Complete)
    {
        if (state.epilogueShelterVisited && state.epilogueClinicVisited && state.epilogueWorkshopVisited)
        {
            OpenS52NereusChoice();
        }
        else
        {
            Dialogue::Start(
                "MQE01/receiver-status",
                {{"s50_st", "수신망 단말", "복구 현황",
                  "대피소(마라), 임시 의료소(구조 탐사대 3명), 정비소(카인·정비팀)의 복구 확인을 마친 뒤 17일간의 수신 기록을 정리할 수 있습니다."}},
                {}, true);
        }
        return true;
    }
    if (state.sectorLossTriggered && !state.chapter4Complete)
    {
        if (!state.safetyLineChecked)
        {
            InteractHaloSafetyLine();
            return true;
        }
        Dialogue::Start(
            "MQ04C/file-missing",
            {{"s44_1", "지원팀 기록", "단말",
              "외부 안전선 계측과 지원팀 기록 회수를 마쳤다. N-0의 확대는 멈췄고, 탐사대원 세 명은 무사히 "
              "인계됐다. 대신 헤일로 동부 구획과 외부 제어소가 지도에서 빠졌다."},
             {"s44_2", "마라", "현장", "…명부에 리아 씨 이름은 뭐라고 적어야 할까요."},
             {"s44_3", "카인", "현장", "실종으로 남겨 주십시오. 마지막으로 확인한 위치와 시각도 빠짐없이요."}},
            [this](const std::string &) {
                state.supportLogsRecovered = true;
                state.missingFiled = true;
                state.chapter4Complete = true;
                Game::Get().ShowNotice("4장 완료 — 대피소·의료소·정비소에서 남은 사람들을 확인하세요.");
            });
        return true;
    }
    if (state.chapter3Committed)
    {
        const OperationZone next = state.resumeZone != OperationZone::None
                                       ? state.resumeZone
                                       : (state.allSurvivorsReceived     ? OperationZone::GateCore
                                          : state.gateEntryReached       ? OperationZone::GateInterior
                                          : state.haloEvacuationComplete ? OperationZone::OuterControl
                                          : state.cutoffEchoTriggered    ? OperationZone::HaloEvacuation
                                                                         : OperationZone::CutoffFacility);
        if (Game::Get().GetState().surfaceExploration && IsOutdoorZone(next))
        {
            EnterZone(next, false);
            Game::Get().ShowNotice("현재 3장 목표 구역 좌표를 지도에 표시했습니다. 비행체·차량·중계환으로 이동하세요! (V 경로 안내)");
            return true;
        }
        EnterZone(next);
        return true;
    }
    if (state.veilHypothesisFound && state.observatoryDocsFound && !state.chapter2Reported)
    {
        Dialogue::Start(
            "MQ02D/report-halo",
            {{"s24_1", "헤일로 수신망", "보고 접수",
              "외곽 수로 폐측량소·봉쇄 중계실 시험 기록과 관측국 승인 문서를 접수했습니다."},
             {"s24_2", "리아", "현장",
              "당국은 승인된 시험이라고만 하네… 하지만 보안대 일부는 대피로를 점검하기 시작했어. 마라 씨한테도 들렀다가 준비되면 차단 설비로 출발하자."}},
            [this](const std::string &) {
                state.chapter2Reported = true;
                RefreshNodeStates();
            });
        return true;
    }
    if (state.chapter2Reported && !state.chapter3Committed)
    {
        OpenS25CommitChoice();
        return true;
    }
    Dialogue::Start(
        "MQ02A/depart-waterway",
        {{"s20_hub", "리아 · 카인", "2장 출발 브리핑",
          "N-0 외곽 옛 수로는 협곡 너머에 있어. 공용 비행체(Courier)나 차량, 국지 중계환을 이용해 직접 "
          "N-0 외곽 수로까지 이동해 조사하자! (E 탑승 · Space 이륙 · Shift+W 고속 비행 · V 경로 안내)",
          {{"waterway", "2장 · 외곽 수로 조사 시작 (좌표·경로 안내)"},
           {"revisit", "1장 빛나는 개척지 좌표 표시"},
           {"stay", "나중에 출발한다"}}}},
        [this](const std::string &choice) {
            if (choice == "waterway")
            {
                EnterZone(OperationZone::Waterway, false);
                if (Game::Get().GetState().surfaceExploration)
                {
                    Game::Get().ShowNotice(
                        "2장 시작 — N-0 외곽 수로 좌표를 지도에 표시했습니다. 비행체·차량·중계환으로 이동하세요! (V 경로 안내)");
                }
            }
            else if (choice == "revisit")
            {
                auto &g = Game::Get();
                auto &w = g.GetState();
                if (!w.surfaceExploration)
                {
                    game::GameLevels::Chapter().Enter();
                }
                else
                {
                    if (g.Surface() && g.Surface()->Ready())
                    {
                        w.planetDestination = g.Surface()->Stream().Snapshot()->planet->Region("frontier").access.position;
                        ActivityJournal::TriggerGuidance();
                    }
                    g.ShowNotice("1장 빛나는 개척지 좌표를 지도에 표시했습니다. 공용 비행체나 차량으로 이동하세요.");
                }
            }
            else
            {
                auto &g = Game::Get();
                auto &w = g.GetState();
                if (w.surfaceExploration && g.Surface() && g.Surface()->Ready())
                {
                    w.planetDestination =
                        g.Surface()->Stream().Snapshot()->planet->Region("n0_outskirts").access.position;
                    ActivityJournal::TriggerGuidance();
                }
                g.ShowNotice(
                    "공용 비행체(E 탑승 · Space 이륙 · Shift+W 가속)로 N-0 외곽 작전 구역까지 비행해 진입하세요! (V 경로 안내)");
            }
        },
        true);
    return true;
}

bool StoryArc::InteractHaloMara()
{
    // Main story progression (S24, S44, Epilogue S50-S52) NEVER softlocks when Mara's optional Act 0
    // residential quest is unfinished (GAME_DOCUMENTATION.md §5.2: optional quests never block main story).
    if (state.sectorLossTriggered && !state.chapter4Complete)
    {
        return InteractHaloReceiver();
    }
    if (state.chapter4Complete)
    {
        const auto &w = Game::Get().GetState();
        const auto &ch = game::GameLevels::Chapter().GetState();
        std::vector<DialogueLine> lines = {
            {"s50_m1", "마라", "대피소",
             "늘 놓던 자리에 컵을 하나 더 꺼냈어요. 치우려다… 그냥 뒀어요."},
            {"s50_m2", "마라", "대피소",
             (w.isPowerRestored || state.sideEmergencyGridReady)
                 ? "그때 고쳐 주신 집 창문 불빛과 비상 전력망 덕분에 사람들이 광장까지 헤매지 않았어요."
                 : "대피소 아이들 방 조명이 자꾸 깜빡여서 예비 부품으로 다시 손을 봐야 해요. 옆 탁자에서 조명을 손봐 주실 수 있나요?"},
        };
        if (ch.portableLightRepaired)
        {
            lines.push_back(
                {"s50_m3", "마라", "대피소",
                 "수로에서 회수해 온 리아 씨 휴대 조명은 대피소 탁자에 놓아두었어요. 켜고 싶으실 때 켜 두세요."});
        }
        Dialogue::Start("MQE01/mara-shelter", lines,
                        [this](const std::string &) { state.epilogueShelterVisited = true; }, true);
        return true;
    }
    if (state.chapter2Reported && !state.chapter3Committed)
    {
        Dialogue::Start(
            "MQ02D/mara-date",
            {{"s24_m1", "마라", "현장",
              "어라, 벌써 또 나가세요? 어제도 같은 장비를 메고 수로 쪽으로 가시던데… 잠깐, 제 장부에 "
              "같은 물건을 두 번 산 줄이 왜 적혀 있죠? 광장 상인분도 오늘 아침 배송 시각이 두 번 찍혔다던데, 제가 날짜를 헷갈렸나 봐요."},
             {"s24_m2", "리아", "현장",
              "마라 씨 착각이 아닐 수도 있어. 이쪽 시간까지 어긋나기 시작했네… 준비 끝나면 나나 카인에게 말 걸거나 "
              "N-0 외곽 차단 설비로 바로 출발하자."}},
            {}, true);
        return true;
    }
    return false;
}

bool StoryArc::InteractHaloKain()
{
    if (state.chapter4Complete)
    {
        if (state.epilogueShelterVisited && state.epilogueClinicVisited && state.epilogueWorkshopVisited &&
            !state.nereusSignalReceived)
        {
            OpenS52NereusChoice();
            return true;
        }
        const auto &ch = game::GameLevels::Chapter().GetState();
        std::string kainChoiceLine =
            state.kainChoice == KainChoice::Understand
                ? "이해해 주신 말은 기억합니다. 확인하지 못한 이름까지 지우지는 않겠습니다."
            : state.kainChoice == KainChoice::Criticize
                ? "오늘 기록도 먼저 보여 드리겠습니다. 모르는 부분은 따로 표시했습니다."
                : "오늘 할 일은 셋입니다. 명단 대조, 물자 전달, 새 응답 확인.";
        std::string evacLine =
            state.evacPriority == EvacuationPriority::ShelterPower
                ? "대피소 전력을 먼저 묶어 둔 덕분에 보급은 여유가 있습니다. 일부 유실된 장거리 수신 로그는 복구 중입니다."
                : "수신 기록을 먼저 보존한 덕분에 관측국 단서가 온전합니다. 대피소 소모품 보급도 방금 마쳤습니다.";
        std::vector<DialogueLine> lines = {
            {"s51_k1", "카인", "정비소",
             "오늘 확인한 분들은 모두 답했습니다. 리아 씨 채널에는 새 응답이 없습니다. 내일도 확인하겠습니다."},
            {"s51_k2", "카인", "정비소", kainChoiceLine},
            {"s51_k3", "정비팀 · 기록관", "현장", evacLine},
            {"s51_k4", "운송대 · 기술자", "현장",
             (ch.vehicleRepaired ? "수리한 차량으로 임시 거처 이사를 돕고 있습니다. "
                                 : "남겨 둔 화물과 차량 소유자 확인 작업을 이어가고 있습니다. ") +
                 std::string(ch.detailLedgerFound
                                 ? "세부 장부 서명과 삭제된 중단 권고안을 대조해 증언자를 찾았습니다."
                                 : "관측국 내부에서 가동을 반대한 인물을 계속 추적하고 있습니다.")},
        };
        Dialogue::Start("MQE01/kain-workshop", lines, [this](const std::string &) {
            state.epilogueWorkshopVisited = true;
            state.epilogueRecoveryTaskDone = true;
        }, true);
        return true;
    }
    if (IsActTwoUnlocked())
    {
        return InteractHaloReceiver();
    }
    return false;
}

bool StoryArc::InteractHaloSafetyLine()
{
    if (!state.sectorLossTriggered || state.chapter4Complete)
    {
        return false;
    }
    Dialogue::Start(
        "MQ04C/safety-line",
        {{"s44_s1", "나", "없는 거리",
          "도로 표시선이 칼로 자른 듯 끊겨 있고 그림자도 맞물리지 않는다. 돌아가면 다른 거리가 나오지만, 외부 제어소가 있던 좌표로 이어지는 길은 어디에도 없다."},
         {"s44_s2", "카인", "현장",
          "마지막 수신을 다시 재생해도 같은 문장뿐입니다. 광장의 마라 씨에게 가서 지원팀 기록을 넘기고 실종 접수를 마칩시다."}},
        [this](const std::string &) { state.safetyLineChecked = true; });
    return true;
}

bool StoryArc::InteractHaloShelterLamp()
{
    if (!state.chapter4Complete)
    {
        return false;
    }
    auto &ch = game::GameLevels::Chapter().GetState();
    if (!ch.portableLightRepaired)
    {
        // Post-incident converted quest: repair Mara's shelter lamp if Frontier portable light wasn't repaired.
        ch.portableLightRepaired = true;
        state.shelterLampOn = true;
        state.epilogueRecoveryTaskDone = true;
        Dialogue::Start(
            "MQE01/shelter-lamp-repair",
            {{"s50_lr1", "마라", "대피소",
              "접점을 갈아 끼우니 대피소 탁자 조명이 환하게 들어왔어요! 아이들이 밤에 무서워하지 않겠네요. 정말 고마워요."}});
        Game::Get().ShowNotice("복구 의뢰 완료 / 대피소 비상 조명 수리 및 점등");
        return true;
    }
    state.shelterLampOn = !state.shelterLampOn;
    Game::Get().ShowNotice(state.shelterLampOn ? "대피소 휴대 조명을 켰습니다." : "대피소 휴대 조명을 껐습니다.");
    return true;
}

bool StoryArc::InteractHaloEpilogueClinic()
{
    if (!state.chapter4Complete)
    {
        return false;
    }
    Dialogue::Start(
        "MQE01/clinic-survivors",
        {{"s50_c1", "윤서진 · 탐사 통신관", "임시 의료소",
          "강도현 씨와 박민재 씨도 모두 안정을 찾았습니다. 리아 씨 소식은 들었어요… 우리가 받았던 응답 기록은 전부 남겨 두겠습니다."},
         {"s50_c2", "박민재", "임시 의료소",
          state.sideMissingBelongingsDelivered
              ? "제 수첩에 적힌 집 번호로 연락하셨다면서요. 어머니가 제 목소리를 듣기도 전에 제 이름부터 부르셨어요."
              : "여기 종이 한 장만 주시겠어요? 집에 보낼 편지 첫 줄부터 적어 두려고요. 살아서 돌아왔다고."}},
        [this](const std::string &) { state.epilogueClinicVisited = true; }, true);
    return true;
}

bool StoryArc::InteractHaloEpilogueWorkshop()
{
    return InteractHaloKain();
}

void StoryArc::OpenS52NereusChoice()
{
    Dialogue::Start(
        "MQE02/day-skip-confirm",
        {{"s52_c", "헤일로 수신망", "기록 정리",
          "대피소·임시 의료소·정비소의 복구 기록이 모두 올라왔다. 지금까지의 수신 로그를 묶어 마감할까?",
          {{"finish", "수신 기록 정리를 마친다 (17일 후)"}, {"later", "아직 도시를 더 둘러본다"}}}},
        [this](const std::string &choice) {
            if (choice != "finish")
            {
                return;
            }
            state.epilogueDaySkipped = true;
            state.epilogueTransitionSeconds = 4.2f;
            const bool firstReception = !state.nereusSignalReceived;
            state.nereusSignalReceived = true;
            if (firstReception)
            {
                Dialogue::Start(
                    "MQE02/nereus-signal",
                    {{"s52_1", "수신망 로그", "붕괴 후 17일",
                      "다른 항성계 관문들에서도 위치 오차와 반복 통신이 보고되고 있습니다. 은하 규모의 장막 약화가 확인되었습니다."},
                     {"s52_2", "수신 기록 · 리아의 음성", "네레우스 / 미확인 행성 · 송신 시각 미확인",
                      "수신 확인. 여기 조명이 하나 켜졌어. 누가 듣고 있으면…"},
                     {"s52_3", "카인", "현장", "음성은 일치합니다. 송신 시각은 확인되지 않습니다."},
                     {"s52_4", "나", "현장", "새로 들어온 기록은 맞지?"},
                     {"s52_5", "카인", "현장",
                      "예. 오늘 처음 수신됐습니다. 어디서 온 건지부터 확인하죠."}},
                    [](const std::string &) {
                        Game::Get().ShowNotice(
                            "제1부 에필로그 완료 — 제2챕터 해금! 우주 지도(M → G)에서 해양 행성 '네레우스(Nereus)'로 출발하세요!");
                    });
            }
        },
        true);
}

void StoryArc::OpenS73ChannelChoice()
{
    Dialogue::Start(
        "CH2/s73-channel-choice",
        {{"s73_q", "수몰 관문 N-4 동조 콘솔", "중요 결정 · S73",
          "관문 N-4의 동조 채널이 에르마와 아르카 양쪽에 잔향을 뿜어내고 있다. 이 메아리 회선을 어떻게 처리할까?",
          {{"close_channel", "채널을 폐쇄한다 (브리나 해역 안정화 · 리아의 잔향 차단)"},
           {"keep_echo", "메아리 회선 유지 (리아의 잔향 보존 · 원점 돔에 파동 발생)"}}}},
        [this](const std::string &choice) {
            if (choice == "close_channel")
            {
                state.ch2ChannelChoice = NereusChannelChoice::CloseChannel;
                for (auto &anomaly : state.anomalies) anomaly.stabilized = true;
                Dialogue::Start(
                    "CH2/s73-close",
                    {{"s73_c1", "세라", "현장",
                      "파형이 뚝 떨어졌어! 브리나 항만 조위 경보가 해제되고 있어. 리아의 잔향은 끊겼지만… 바다는 지켰어."},
                     {"s73_c2", "카인", "현장",
                      "잠깐 — 오린이 동쪽 격벽 비상 밸브를 잠그고 있습니다! 막아야 합니다!"}});
            }
            else if (choice == "keep_echo")
            {
                state.ch2ChannelChoice = NereusChannelChoice::KeepEcho;
                Dialogue::Start(
                    "CH2/s73-keep",
                    {{"s73_k1", "카인", "현장",
                      "최소 출력으로 메아리 회선을 고정했습니다. 리아의 주파수가 아직 살아 있습니다… 끝까지 놓지 않겠습니다."},
                     {"s73_k2", "세라", "현장",
                      "위험하지만 네 선택을 존중해. 어, 잠깐! 오린이 동쪽 격벽에서 잠수정 발진 코드를 넣고 있어!"}});
            }
            RefreshNodeStates();
        },
        true);
}

const char *StoryArc::EndingTitle(SagaEnding ending)
{
    switch (ending)
    {
    case SagaEnding::SilentRoutes:
        return "END-01 · 침묵의 항로";
    case SagaEnding::OpenRecord:
        return "END-02 · 열린 기록";
    case SagaEnding::NamelessAnchor:
        return "END-03 · 이름 없는 기준점";
    case SagaEnding::BeyondBoundary:
        return "END-04 · 경계 너머";
    default:
        return "미결정";
    }
}

void StoryArc::TriggerSagaEnding(SagaEnding ending)
{
    if (ending == SagaEnding::None || ending == SagaEnding::Count)
    {
        return;
    }
    state.sagaEnding = ending;
    state.chapter3ArkaComplete = true;
    std::string memories;
    auto remember = [&](bool done, const char *name) {
        if (!done) return;
        if (!memories.empty()) memories += ", ";
        memories += name;
    };
    remember(state.personalKainRollCallDone, "카인의 점호부");
    remember(state.personalSeraLighthouseDone, "세라의 등대 신호");
    remember(state.personalOrinFootnotesDone, "오린의 각주");
    remember(state.personalVera47ShipsDone, "베라의 47척 항해록");
    const bool echo = state.ch2ChannelChoice == NereusChannelChoice::KeepEcho;

    std::vector<DialogueLine> lines;
    if (ending == SagaEnding::SilentRoutes)
    {
        lines = {
            {"end1_1", "END-01 · 침묵의 항로", "결말 · S95",
             "원점 관문 N-00의 영구 차단 스위치를 내리자 은하 관문망이 완전히 멈춘다. "
             "밤하늘의 별자리 투영이 천천히 걷히며 장막이 강제 복원되고, 에르마·네레우스·아르카 전역의 잔향과 중첩이 일제히 침묵한다."},
            {"end1_2", "카인", "에필로그",
             state.personalKainRollCallDone
                 ? "점호부의 마지막 주소에 편지를 보냈습니다. 이제 그 집은 지도에서 지워지지 않을 겁니다."
                 : "행성들은 다시 멀어졌지만, 더 이상 어느 도시의 거리도 지도에서 지워지지 않을 겁니다."},
            {"end1_3", "세라 · 베라", "에필로그",
             state.personalSeraLighthouseDone
                 ? "밤마다 브리나 부두에서 오빠의 등대가 깜빡여. 삼 초에 한 번씩. 이젠 그 빛을 보고 배들이 집으로 돌아와."
                 : "브리나의 파도는 고요해졌고, 솔리스 항만 관제탑도 시민들의 손으로 넘어갔어."}};
    }
    else if (ending == SagaEnding::OpenRecord)
    {
        lines = {
            {"end2_1", "END-02 · 열린 기록", "결말 · S96",
             "항로청 기밀과 장막의 진실을 은하 전역에 송출하고 관문 출력을 최소 안전선으로 분산 제한한다. "
             "관측국의 독점은 그 순간 붕괴하고, 혼란 속에서도 인류는 숨겨진 기록을 정면으로 감당하기로 한다."},
            {"end2_2", "베라", "에필로그",
             state.personalVera47ShipsDone
                 ? "복구한 항해록과 입항 명단을 대조했어요. 마흔일곱 번째 배의 마지막 선원까지, 전원 귀환입니다."
                 : "화물선 선원들이 위상 지연에서 풀려나 솔리스 도크로 돌아오고 있어요!"},
            {"end2_3", "오린", "에필로그",
             state.personalOrinFootnotesDone
                 ? "14쪽의 각주가 이번에는 본문 첫 줄에 실렸군. 사라진 세 정착지의 이름까지 전부."
                 : "네가 열어젖힌 기록은 무거운 짐이 되겠지. 그래도… 지워지지 않을 역사로 남겠군."}};
    }
    else if (ending == SagaEnding::NamelessAnchor)
    {
        lines = {
            {"end3_1", "END-03 · 이름 없는 기준점", "결말 · S97",
             "플레이어는 스스로 원점 관문 N-00의 영구 기준점이 되어 장막과 모든 도시를 지킨다. "
             "에르마와 네레우스, 아르카의 소실된 좌표들이 평온을 되찾는 대신 나의 이름과 기억은 세계의 모든 기록에서 조용히 지워진다."},
            {"end3_2", "카인", "에필로그",
             state.personalKainRollCallDone
                 ? "점호부 맨 첫 줄이 비어 있습니다. 누군가 우리와 함께 걸었던 기억만… 휴대 조명의 불빛처럼 남아 있습니다."
                 : "이 자리에 분명 누군가 서 있었는데, 이름이 떠오르지 않습니다. 그래도 그 사람이 지킨 거리 위에서 계속 살아가겠습니다."},
            {"end3_3", "빈 채널 · 수신 기록", "송신 시각 미확인",
             echo ? "…수신 확인. 여기 조명이 하나 켜졌어. 네가 지켜 준 덕분에."
                  : "발신자 없음. 매일 같은 시각, 브리나에서 끊긴 회선에 한 사람 몫의 수신 확인이 찍힌다."}};
    }
    else
    {
        lines = {
            {"end4_1", "END-04 · 경계 너머", "결말 · S98",
             "오린의 제안을 받아들여 N-00의 차폐를 해제하고 경계 너머의 현상과 동조한다. "
             "솔리스와 브리나, 그리고 에르마 헤일로의 하늘이 새벽빛 속에 겹쳐지며 인류는 관측의 경계 너머로 첫발을 내딛는다."},
            {"end4_2", "카인 · 세라 · 베라", "에필로그",
             memories.empty()
                 ? "겹쳐진 하늘 너머에 무엇이 있든 직접 걸어가서 기록하자."
                 : memories + ". 우리가 모은 기록들이 새 하늘의 첫 지도가 됐어."},
            {"end4_3", "헤일로 전망대 · 새벽", "최종 장",
             echo ? "N-4에서 지켜 낸 주파수에 발소리가 섞인다. 이번에는 전망대 난간 옆에서도 같은 소리가 난다. "
                    "\"오래 기다렸지? 이제 진짜 지도를 그려 보자.\""
                  : "브리나의 바다는 고요하다. 꺼 둔 수신기 너머가 아니라, 전망대 난간 바로 옆에서 목소리가 들린다. "
             "\"오래 기다렸지? 이제 진짜 지도를 그려 보자.\""}};
    }

    Dialogue::Start("CH3/ending-sequence", lines, [this, ending](const std::string &) {
        EnterZone(OperationZone::UnnamedN00, false);
        Game::Get().ShowNotice(std::string("전체 스토리 완결 — ") + EndingTitle(ending) +
                               " · 이제 5개 행성 전역을 자유롭게 탐사할 수 있습니다!");
        RefreshNodeStates();
    });
}

void StoryArc::OpenS92EndingChoice()
{
    Dialogue::Start(
        "CH3/s92-ending-choice",
        {{"s92_q", "원점 관문 N-00 최종 결정 콘솔", "최종 분기 · S92",
          state.ch2ChannelChoice == NereusChannelChoice::KeepEcho
              ? "N-4에 남겨 둔 리아의 신호가 들린다. 수신기 옆에는 솔리스의 조난 신호가 쌓인다. N-00에 내릴 마지막 명령은?"
              : "N-4를 닫은 뒤 브리나의 조위는 정상이다. 리아의 채널은 조용하다. 모든 도시와 연결된 N-00에 내릴 마지막 명령은?",
          {{"end01", "END-01 · 침묵의 항로 (관문망 영구 차단 · 장막 강제 복원)"},
           {"end02", "END-02 · 열린 기록 (기밀 전역 송출 · 관문 최소 출력 분산 제한)"},
           {"end03", "END-03 · 이름 없는 기준점 (스스로 N-00 기준점이 되어 도시를 지킨다)"},
           {"end04", "END-04 · 경계 너머 (차폐 해제 · 경계 너머 현상과 동조)"}}}},
        [this](const std::string &choice) {
            if (choice == "end01")
            {
                TriggerSagaEnding(SagaEnding::SilentRoutes);
            }
            else if (choice == "end02")
            {
                TriggerSagaEnding(SagaEnding::OpenRecord);
            }
            else if (choice == "end03")
            {
                TriggerSagaEnding(SagaEnding::NamelessAnchor);
            }
            else if (choice == "end04")
            {
                TriggerSagaEnding(SagaEnding::BeyondBoundary);
            }
        },
        true);
}

bool StoryArc::HandleMedevacRecovery()
{
    if (!IsActive())
    {
        return false;
    }
    state.bullets.clear();
    state.tracers.clear();
    if (state.activeZone >= OperationZone::BrinaHarbor && IsOutdoorZone(state.activeZone))
    {
        const auto zone = state.activeZone;
        EnterZone(zone, true);
        Game::Get().ShowNotice("현지 구조팀이 이송했습니다. 완료한 현장 작업은 유지됩니다.");
        return true;
    }
    if (state.activeZone == OperationZone::N4SubmergedCore)
    {
        EnterZone(OperationZone::N4HaloReef, true);
        Game::Get().ShowNotice("수몰 관문 N-4 암초 부상 거점에서 회복했습니다. 진행 상태는 유지됩니다.");
        return true;
    }
    if (state.activeZone == OperationZone::N00OriginDome)
    {
        EnterZone(OperationZone::UnnamedN00, true);
        Game::Get().ShowNotice("무명지 전진 거점에서 회복했습니다. 진행 상태는 유지됩니다.");
        return true;
    }
    if (state.outerControlChecked &&
        (state.activeZone == OperationZone::GateInterior || state.activeZone == OperationZone::GateCore))
    {
        EnterZone(OperationZone::OuterControl, true);
        Game::Get().ShowNotice("외부 제어소 안전 거점 의료소에서 회복했습니다. 진행한 인수와 제어 상태는 유지됩니다.");
        return true;
    }
    LeaveZoneToHalo(true);
    return true;
}

void StoryArc::PrepareActTwoEntry()
{
    Reset();
    auto &ch = game::GameLevels::Chapter().GetState();
    ch.unlocked = true;
    ch.generatorInspected = ch.generatorRestored = true;
    ch.convoyBriefed = ch.convoyEvacuated = ch.convoyRescued = ch.kainJoined = true;
    ch.surveyMarkers = 3;
    ch.ledgerFound = true;
    ch.recordsCompared = true;
    ch.waterwayUnlocked = true;
    Game::Get().GetState().missions.Complete(MissionId::Frontier);
    EnterZone(OperationZone::Waterway, true);
}

void StoryArc::PrepareActThreeEntry()
{
    PrepareActTwoEntry();
    state.returnBeaconPlaced = true;
    state.stabilizedPylons = 2;
    state.stabilizedPylonMask = 3;
    state.surveyStationInvestigated = true;
    state.oldCampInvestigated = true;
    state.kainRetreatRevealed = true;
    state.kainChoice = KainChoice::Understand;
    state.relaySwitchesRestored = 2;
    state.restoredRelayMask = 3;
    state.veilHypothesisFound = true;
    state.observatoryDocsFound = true;
    state.chapter2Reported = true;
    state.chapter3Committed = true;
    state.cityPhase = CityPhase::Uneasy;
    EnterZone(OperationZone::CutoffFacility, true);
}

void StoryArc::PrepareActFourEntry()
{
    PrepareActThreeEntry();
    state.cutoffRelaysDisabled = 3;
    state.disabledCutoffMask = 7;
    state.cutoffEchoTriggered = true;
    state.cityPhase = CityPhase::Evacuation;
    state.evacRouteSecured = true;
    state.evacSideRescueDone = true;
    state.evacCommsConnected = true;
    state.evacPriority = EvacuationPriority::ShelterPower;
    state.haloEvacuationComplete = true;
    state.outerControlChecked = true;
    state.gateEntryReached = true;
    state.proofMarkerRead = state.proofLiveQuestion = state.proofInstrumentGap = true;
    state.missingExpeditionConfirmedAlive = true;
    state.boundaryTestDone = true;
    state.chapter3Complete = true;
    state.survivors = {SurvivorStatus::Received, SurvivorStatus::Received, SurvivorStatus::Received};
    state.allSurvivorsReceived = true;
    EnterZone(OperationZone::GateCore);
}

void StoryArc::PrepareEpilogueEntry()
{
    PrepareActFourEntry();
    state.controlPointsDisabled = {true, true};
    state.couplingsDestroyed = 4;
    state.coreStopped = true;
    state.returnConfirmed = true;
    state.sectorLossTriggered = true;
    state.riaStatus = RiaStatus::Missing;
    state.cityPhase = CityPhase::Recovery;
    state.safetyLineChecked = true;
    state.supportLogsRecovered = true;
    state.missingFiled = true;
    state.chapter4Complete = true;
    LeaveZoneToHalo(false);
}

void StoryArc::PrepareChapterTwoNereusEntry()
{
    PrepareEpilogueEntry();
    state.epilogueShelterVisited = true;
    state.epilogueClinicVisited = true;
    state.epilogueWorkshopVisited = true;
    state.epilogueRecoveryTaskDone = true;
    state.epilogueDaySkipped = true;
    state.nereusSignalReceived = true;
}

void StoryArc::PrepareChapterThreeArkaEntry()
{
    PrepareChapterTwoNereusEntry();
    state.saga.floats = 3;
    state.saga.bearings = 2;
    state.saga.pumps = 3;
    state.ch2BrinaArrived = true;
    state.ch2BuoyRepaired = true;
    state.ch2CableScanned = true;
    state.ch2SeraJoined = true;
    state.ch2HaloReefFound = true;
    state.ch2LampSerialChecked = true;
    state.ch2OrinJoined = true;
    state.ch2N4VoiceVerified = true;
    state.ch2HardlinersDefeated = true;
    state.ch2ChannelChoice = NereusChannelChoice::KeepEcho;
    state.ch2OrinDefected = true;
    state.chapter2NereusComplete = true;
}

std::string StoryArc::ActiveZoneTitle() const
{
    switch (state.activeZone)
    {
    case OperationZone::Waterway:
        return "2장 · 외곽 수로";
    case OperationZone::CutoffFacility:
        return "3장 · 외곽 차단 설비";
    case OperationZone::HaloEvacuation:
        return "3장 · 헤일로 07구역 대피";
    case OperationZone::OuterControl:
        return "3장 · N-0 외부 제어소";
    case OperationZone::GateInterior:
        return state.chapter3Complete ? "4장 · 관문 N-0 내부 (생존자 인수)" : "3장 · 관문 N-0 내부";
    case OperationZone::GateCore:
        return "4장 · 관문 N-0 핵심 제어 구역";
    case OperationZone::BrinaHarbor:
        return "제2챕터 · 브리나 간조 부두";
    case OperationZone::N4HaloReef:
        return "제2챕터 · 수몰 관문 N-4 암초";
    case OperationZone::N4SubmergedCore:
        return "제2챕터 · 수몰 관문 N-4 심부";
    case OperationZone::SolisPort:
        return "제3챕터 · 솔리스 궤도 항만";
    case OperationZone::UnnamedN00:
        return "제3챕터 · 무명지 (원점 관문 N-00)";
    case OperationZone::N00OriginDome:
        return "제3챕터 · 원점 관문 N-00 성도 돔";
    default:
        return "";
    }
}

std::string StoryArc::CurrentObjectiveTitle() const
{
    if (state.chapter3ArkaComplete)
    {
        return std::string("완결 · ") + EndingTitle(state.sagaEnding);
    }
    if (state.chapter2NereusComplete)
    {
        return "제3챕터 · 관측되지 않는 자리";
    }
    if (state.nereusSignalReceived)
    {
        return "제2챕터 · 물 위의 메아리";
    }
    if (state.chapter4Complete)
    {
        return "에필로그 · 복구된 헤일로";
    }
    if (state.chapter3Complete)
    {
        return "4장 · 닫히는 문";
    }
    if (state.chapter2Reported || state.chapter3Committed)
    {
        return "3장 · 관문이 열리는 밤";
    }
    if (IsActTwoUnlocked())
    {
        return "2장 · 돌아오지 않은 사람들";
    }
    return "";
}

const OpNode *StoryArc::NearbyCompanionTask() const
{
    const auto *surf = Game::Get().Surface();
    if (!IsOutdoorSurfaceActive() || !surf || !surf->Ready()) return nullptr;
    const auto from = SurfaceLocalFrom(surf->Pose().origin);
    if (!from) return nullptr;
    const OpNode *closest = nullptr;
    using N = OpNodeKind;
    for (const auto &n : state.nodes)
    {
        if (!n.visible || n.completed) continue;
        if (n.kind != N::SideEmergencyGrid && n.kind != N::SideMissingBelongings &&
            n.kind != N::PersonalKainRollCall && n.kind != N::PersonalSeraLighthouse &&
            n.kind != N::PersonalOrinFootnotes && n.kind != N::PersonalVera47Ships) continue;
        if (!closest || Game::Distance(*from, n.position) < Game::Distance(*from, closest->position))
            closest = &n;
    }
    return closest;
}

std::string StoryArc::ProgressReport() const
{
    std::string report;
    auto check = [&](bool done, const char *text) {
        report += done ? "완료  " : "남음  ";
        report += text;
        report += "\n";
    };
    if (state.chapter4Complete)
    {
        if (!state.nereusSignalReceived)
        {
            check(state.epilogueShelterVisited, "헤일로 광장 · 마라의 대피소");
            check(state.epilogueClinicVisited, "의료소 · 탐사대 안부");
            check(state.epilogueWorkshopVisited, "정비소 · 카인의 명단");
        }
        else
        {
            switch (ActiveTask())
            {
            case SagaTask::Drift:
                check(state.saga.floats & 1, "1번 잔교 부력통 인양");
                check(state.saga.floats & 2, "2번 잔교 부력통 인양");
                report += "하차 후 원 안에서 1.65초간 추적 · 조류 예측 [F]\n";
                break;
            case SagaTask::Bearings:
                report += FieldAction() + "\n관측점 밖에서도 신호가 잡힙니다. 첫 신호선과 직각으로 이동하세요.\n";
                break;
            case SagaTask::Pumps:
                check(state.saga.pumps & 1, "서쪽 배수판 · 해수 유입 차단");
                check(state.saga.pumps & 2, "동쪽 배수판 · 무인기 전원 분리");
                report += "3초간 점유 · 기둥 서쪽에서 수압 회피 · 역위상 보호 [F]\n";
                break;
            case SagaTask::Manifests:
                report += FieldAction() + "\n";
                report += state.saga.detected ? "발각 기록 있음 · 복사한 항해록은 유지됩니다.\n"
                                              : "선택 · 경보 없이 베라에게 전달하면 최대 180 Cr\n";
                break;
            case SagaTask::Constellation:
                report += state.ch2ChannelChoice == NereusChannelChoice::KeepEcho
                    ? "잔향이 돌아온다. 마지막 문양부터 거꾸로 밟는다.\n" : "일지에 나온 순서대로 문양을 밟는다.\n";
                report += "복원 " + std::to_string(state.saga.glyphs) + "/4 · 다음 문양 강조 [F]\n";
                break;
            case SagaTask::Escort:
                report += FieldAction() + "\n이동 중 7초간 이탈하면 직전 고정점에서 재개합니다.\n";
                break;
            default: break;
            }
            if (state.ch2ChannelChoice != NereusChannelChoice::None)
                report += state.ch2ChannelChoice == NereusChannelChoice::KeepEcho
                    ? "N-4 · 리아의 잔향 보존\n" : "N-4 · 회선 폐쇄, 브리나 해역 안정\n";
            if (state.chapter3ArkaComplete)
                report += std::string("결말  ") + EndingTitle(state.sagaEnding) + "\n";
            check(state.personalKainRollCallDone, "브리나 화물 창고 · 카인의 점호부");
            if (state.ch2SeraJoined) check(state.personalSeraLighthouseDone, "브리나 신호탑 · 세라의 신호등");
            if (state.ch2OrinJoined) check(state.personalOrinFootnotesDone,
                state.ch2OrinDefected ? "N-4 암초 · 오린의 각주 사본" : "N-4 암초 · 오린의 각주");
            if (state.ch3VeraJoined) check(state.personalVera47ShipsDone, "솔리스 물류 사무소 · 베라의 47척 항해록");
        }
    }
    else if (!state.chapter3Committed)
    {
        check(state.surveyStationInvestigated, "폐측량소 단말");
        check(state.kainRetreatRevealed, "옛 야영지 점호 기록");
        if (state.chapter2Reported && (!state.sideMissingBelongingsDelivered || !state.sideEmergencyGridReady))
            report += "3장 출발 전 N-0 수로로 돌아가 동료 의뢰를 마칠 수 있습니다.\n";
        if (state.returnBeaconPlaced) check(state.sideEmergencyGridReady, "선택 · 서쪽 교각의 비상망 / 구호품 확보");
        if (state.kainRetreatRevealed) check(state.sideMissingBelongingsDelivered, "선택 · 수로 입구 유류품 / 귀환 속도 향상");
    }
    else if (state.cutoffEchoTriggered && !state.haloEvacuationComplete)
    {
        check(state.evacRouteSecured, "광장 집결로");
        check(state.evacSideRescueDone, "닫힌 집 측면 통로");
        check(state.evacCommsConnected, state.backupWarehouseRevealed ? "예비 전원 창고" : "배선 단서 두 곳 또는 F 스캔");
        if (state.sideEmergencyGridReady) report += "리아의 비상망이 대피소 전력을 보장합니다.\n";
    }
    else if (state.haloEvacuationComplete && !state.sectorLossTriggered)
    {
        if (!state.missingExpeditionConfirmedAlive)
        {
            check(state.proofMarkerRead, "야영지 · 새 표식 번호");
            check(state.proofLiveQuestion, "야영지 · 무전 응답");
            check(state.proofInstrumentGap, "야영지 · 계측 공백");
        }
        else report += "안전 구획 도착  " + std::to_string(ReceivedSurvivorCount()) + " / 3\n";
        if (state.evacPriority == EvacuationPriority::SignalRecords)
            report += "수신 기록 분석 · 파동 2.6초 전 경고\n";
    }
    return report;
}

std::string StoryArc::CurrentObjectiveAction() const
{
    if (ActiveTask() != SagaTask::None) return FieldAction();
    if ((state.activeZone == OperationZone::N4SubmergedCore && state.chapter2NereusComplete) ||
        (state.activeZone == OperationZone::N00OriginDome && state.chapter3ArkaComplete))
        return "서쪽 출구에서 지표로 복귀 [E]";
    if (state.chapter3ArkaComplete)
    {
        return "전 성계 자유 탐사 및 미완료 동료 개인 의뢰 진행";
    }
    if (state.chapter2NereusComplete)
    {
        const auto *surf = Game::Get().Surface();
        const bool onArka = surf && surf->Ready() && surf->Planet().id == "arka";
        if (!onArka)
        {
            return "우주 지도(M → G)에서 중심 성계 '아르카(Arka)'로 항해";
        }
        if (!state.ch3PortInfiltrated)
        {
            return "솔리스 궤도 화물 항만 · 세관 출입구 조사";
        }
        if (!state.ch3VeraJoined)
        {
            if (!state.saga.HasManifestPair()) return "솔리스 항만으로 돌아가 적하함 두 곳의 운항 기록 확보";
            return "솔리스 관제탑의 항만 관제관 베라와 접촉";
        }
        if (!state.ch3UnnamedDescended)
        {
            return "강하 관제 단말에서 무명지 봉쇄선 우회 코드 확보";
        }
        if (!state.ch3ArchiveDecoded || !state.ch3AnchorVoiceTriggered)
        {
            if (state.ch3ArchiveDecoded && state.saga.glyphs < 4) return "무명지로 돌아가 별자리 문양 연결";
            if (state.ch3ArchiveDecoded) return "무명지 기준점 단말에서 관측자 문양 대조 [E]";
            if (state.ch3AnchorVoiceTriggered) return "무명지 원점 기록고 해독 [E]";
            return "무명지 원점 기록고 해독 및 관측자 문양 대조";
        }
        if (!state.ch3SkyClimaxSeen)
        {
            if (state.activeZone == OperationZone::N00OriginDome)
                return "방어체를 제압하고 중앙에서 오린과 대화 [E]";
            return "원점 관문 N-00 돔에 진입 [E]";
        }
        if (state.activeZone != OperationZone::N00OriginDome) return "무명지 성도 아치에서 원점 관문 N-00 돔으로 복귀 [E]";
        return "원점 관문 N-00 최종 결정 콘솔에서 결말 선택";
    }
    if (state.nereusSignalReceived)
    {
        const auto *surf = Game::Get().Surface();
        const bool onNereus = surf && surf->Ready() && surf->Planet().id == "nereus";
        if (!onNereus)
        {
            return "우주 지도(M → G)에서 해양 행성 '네레우스(Nereus)'로 출발";
        }
        if (!state.ch2BrinaArrived)
        {
            return "브리나 간조 부두의 정비소 앞에서 세라와 조우";
        }
        if (!state.ch2BuoyRepaired || !state.ch2SeraJoined)
        {
            if (state.saga.floats != 3 && !state.ch2BuoyRepaired) return "브리나 부두로 돌아가 표류한 부력통 인양";
            return state.ch2BuoyRepaired ? "해저 전선 분기점에 접근해 스캔 [F]" : "간조 중계 부표 수리 [E]";
        }
        if (!state.ch2HaloReefFound || !state.ch2LampSerialChecked || !state.ch2OrinJoined)
        {
            if (!state.ch2HaloReefFound) return "수몰 관문 N-4 암초에서 헤일로 단면 조사 [E]";
            if (state.saga.bearings < 2 && !state.ch2LampSerialChecked) return "N-4 암초로 돌아가 음파 교차 측정";
            if (!state.ch2LampSerialChecked) return "N-4 암초에서 휴대 조명 일련번호 확인 [E]";
            return "N-4 암초의 기록관 오린과 대화 [E]";
        }
        if (state.activeZone != OperationZone::N4SubmergedCore) return "N-4 암초 수몰 아치에서 심부로 진입 [E]";
        if (!state.ch2N4VoiceVerified)
        {
            return "N-4 심부에서 리아의 잔향 음성 검증 [E]";
        }
        if (state.ch2ChannelChoice == NereusChannelChoice::None)
        {
            for (const auto &e : state.enemies)
                if (e.active && e.health > 0) return "관측국 강경파 제압 후 N-4 동조 채널 결정";
            return "N-4 동조 제어 단말에서 회선 처리 결정 [E]";
        }
        return "동쪽 격벽에서 오린을 추적하고 아르카 좌표 확보";
    }
    if (const auto *ermaSurf = Game::Get().Surface();
        ermaSurf && ermaSurf->Ready() && !Game::Get().IsStoryWorld() && IsActTwoUnlocked())
    {
        return "우주 지도(M → G)에서 '에르마(Erma)'로 귀환";
    }
    if (state.chapter4Complete)
    {
        if (!state.epilogueShelterVisited || !state.epilogueClinicVisited || !state.epilogueWorkshopVisited)
        {
            return "대피소(마라)·의료소(탐사대)·정비소(카인) 방문";
        }
        return "전망대 콘솔 또는 카인과 17일 후 기록 정리 진행";
    }
    if (state.sectorLossTriggered)
    {
        return state.safetyLineChecked ? "광장의 마라에게 지원팀 기록 전달 및 실종 접수"
                                       : "헤일로 동부 소실 구역 안전선 확인";
    }
    if (state.coreStopped)
    {
        return "녹색 귀환선을 따라 외부 제어소로 즉시 탈출";
    }
    if (state.activeZone == OperationZone::OuterControl && state.gateEntryReached)
        return "외부 제어소의 관문으로 재진입 [E] · 구조 기록 유지";
    if (state.allSurvivorsReceived)
    {
        if (state.activeZone == OperationZone::GateInterior) return "동쪽 통로에서 핵심부로 진입 [E]";
        if (!state.controlPointsDisabled[0] || !state.controlPointsDisabled[1])
        {
            if (state.controlPointsDisabled[0]) return "남쪽 제어점 B 해제 [E]";
            if (state.controlPointsDisabled[1]) return "북쪽 제어점 A 해제 [E]";
            return "관문 내부 제어점 A·B 2곳 해제";
        }
        return "관문 핵심 결합부 파괴 (" + std::to_string(state.couplingsDestroyed) + "/4)";
    }
    if (state.chapter3Complete)
    {
        if (std::find(state.survivors.begin(), state.survivors.end(), SurvivorStatus::Crossing) != state.survivors.end())
            return "생존자 이동 중 · 안전선에 도착하면 다음 대원 호출 [E]";
        return "안전 구획에서 생존자 3명 순차 귀환 인수 (" + std::to_string(ReceivedSurvivorCount()) + "/3)";
    }
    if (state.gateEntryReached)
    {
        if (!state.missingExpeditionConfirmedAlive)
        {
            const int p = (state.proofMarkerRead ? 1 : 0) + (state.proofLiveQuestion ? 1 : 0) +
                          (state.proofInstrumentGap ? 1 : 0);
            return "안쪽 야영지 탐사대 3명 생존 증거 확인 (" + std::to_string(p) + "/3)";
        }
        return "서쪽 경계 지점에서 횡단 시험 및 점호 진행";
    }
    if (state.haloEvacuationComplete)
    {
        return state.outerControlChecked ? "외부 제어소에서 관문 N-0 내부 진입"
                                         : "외부 제어소 예비 전원·통신·철수 표식 점검";
    }
    if (state.cutoffEchoTriggered)
    {
        const int done = (state.evacRouteSecured ? 1 : 0) + (state.evacSideRescueDone ? 1 : 0) +
                         (state.evacCommsConnected ? 1 : 0);
        std::string tasks;
        if (!state.evacRouteSecured) tasks += " · 광장 집결로";
        if (!state.evacSideRescueDone) tasks += " · 닫힌 집 측면";
        if (!state.evacCommsConnected) tasks += state.backupWarehouseRevealed ? " · 예비 전원" : " · 배선 탐색 [F]";
        return "07구역 대피 " + std::to_string(done) + "/3" + tasks;
    }
    if (state.chapter3Committed)
    {
        return state.cutoffRelaysDisabled < 3
                   ? "외곽 차단 설비 기동기 선로 차단 (" + std::to_string(state.cutoffRelaysDisabled) + "/3)"
                   : "도시 전력 주 차단기 실행 및 독립 전원 확인";
    }
    if (state.chapter2Reported)
    {
        return "준비 완료 후 리아·카인 또는 N-0 외곽에서 3장 출발";
    }
    if (state.veilHypothesisFound && state.observatoryDocsFound)
    {
        return "헤일로의 리아·카인에게 수로 시험 기록 보고";
    }
    if (IsActTwoUnlocked())
    {
        if (state.activeZone != OperationZone::Waterway)
        {
            return "공용 비행체(E 탑승 · Space 이륙)로 N-0 외곽 작전 구역 이동 (V 경로)";
        }
        if (!state.returnBeaconPlaced)
        {
            return "수로 입구 교각에 귀환 표식 설치";
        }
        if (!state.surveyStationInvestigated || !state.kainRetreatRevealed)
        {
            if (state.surveyStationInvestigated) return "남쪽 옛 야영지에서 점호 기록 확인 [E]";
            if (state.kainRetreatRevealed) return "북쪽 폐측량소에서 점검 단말 조사 [E]";
            return "폐측량소 점검 단말 및 옛 야영지 조사 (자유 순서)";
        }
        if (state.relaySwitchesRestored < 2)
        {
            return "봉쇄 중계실 보조 전원 복구 (" + std::to_string(state.relaySwitchesRestored) + "/2)";
        }
        return "봉쇄 중계실에서 관문 도식과 관측국 문서 대조";
    }
    return "";
}

std::string StoryArc::CurrentObjectiveLocation() const
{
    if (IsStandaloneInteriorActive()) return ActiveZoneTitle();
    if (state.chapter3ArkaComplete)
    {
        return "전 성계 자유 탐사";
    }
    if (state.chapter2NereusComplete)
    {
        return state.ch3UnnamedDescended ? "아르카 · 무명지 (N-00)" : "아르카 · 솔리스 항만";
    }
    if (state.nereusSignalReceived)
    {
        return state.ch2SeraJoined ? "네레우스 · 수몰 관문 N-4 암초" : "네레우스 · 브리나 간조 부두";
    }
    if (state.cityPhase == CityPhase::Recovery)
    {
        return "헤일로 · 복구 구역";
    }
    if (state.haloEvacuationComplete) return "N-0 외곽 · 외부 제어소";
    if (state.cityPhase == CityPhase::Evacuation)
    {
        return "헤일로 · 대피 구역";
    }
    if (state.chapter3Committed) return "N-0 외곽 · 북부 차단 설비";
    if (IsActTwoUnlocked() && !state.veilHypothesisFound)
    {
        return "N-0 외곽 · 수로";
    }
    return "헤일로 · 중앙 광장";
}
} // namespace story
