#include "stdafx.h"
#include "WorldStreaming.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <deque>
#include <map>
#include <limits>
#include <mutex>
#include <set>
#include <stdexcept>
#include <thread>

namespace world
{
namespace
{
using G = SurfaceGeometry;
void Require(bool value, const char *message)
{
    if (!value)
    {
        throw std::invalid_argument(message);
    }
}
Vector3d Add(Vector3d a, Vector3d b)
{
    return {a.x + b.x, a.y + b.y, a.z + b.z};
}
Vector3d Mul(Vector3d a, double n)
{
    return {a.x * n, a.y * n, a.z * n};
}
double Length(Vector3d v)
{
    return std::hypot(std::hypot(v.x, v.y), v.z);
}
double Distance(const PlanetDefinition &p, SurfacePoint a, SurfacePoint b)
{
    return G::Distance(p.radiusMeters, a, b);
}
GroundContact FieldContact(const PlanetTerrain &terrain, const SurfacePoint &point)
{
    auto frame = G::Frame(point);
    double radius = terrain.Planet().radiusMeters;
    constexpr double step = 4;
    double x = (terrain.Height(G::Advance(frame, step, 0, radius).origin) -
                terrain.Height(G::Advance(frame, -step, 0, radius).origin)) /
               (2 * step);
    double y = (terrain.Height(G::Advance(frame, 0, step, radius).origin) -
                terrain.Height(G::Advance(frame, 0, -step, radius).origin)) /
               (2 * step);
    double height = terrain.Height(point);
    return {height, std::hypot(x, y),
            G::Unit(Add(point.normal, Add(Mul(frame.right, -x), Mul(frame.forward, -y)))),
            height >= PlanetTerrain::SeaLevelMeters, false};
}
SurfacePoint Along(const PlanetDefinition &p, SurfacePoint a, SurfacePoint b, double t)
{
    auto frame = G::Frame(a);
    auto delta = G::ToLocal(frame, b, p.radiusMeters);
    return G::Advance(frame, delta.x * t, delta.y * t, p.radiusMeters).origin;
}
bool SameKeyWorld(const ChunkKey &key, const PlanetDefinition &planet)
{
    return key.planetId == planet.id && key.planetSeed == planet.seed &&
           key.generatorVersion == planet.generatorVersion;
}
} // namespace

void StreamSettings::Validate() const
{
    Require(cells >= 4 && cells <= 32 && (cells & (cells - 1)) == 0,
            "Chunk cells must be a power of two, 4..32");
    Require(maxResident >= 8 && maxResident <= 256 && maxQueued >= 1 && maxQueued <= 256 &&
                maxCompleted >= 1 && maxCompleted <= 8 && publishPerUpdate >= 1 && publishPerUpdate <= 8,
            "Invalid stream queue budgets");
    for (double value : {targetChunkMeters, loadRadiusMeters, retainRadiusMeters, predictionSeconds,
                         maxPredictionMeters, originRadiusMeters})
    {
        Require(std::isfinite(value) && value > 0, "Invalid streaming distance/time");
    }
    Require(targetChunkMeters >= 16 && loadRadiusMeters >= 64 && retainRadiusMeters > loadRadiusMeters &&
                originRadiusMeters >= 16 && originRadiusMeters <= 4096,
            "Invalid streaming coverage/origin");
    Require(memoryBudgetBytes >= 4 * 1024 * 1024 && memoryBudgetBytes <= 256 * 1024 * 1024,
            "Invalid stream memory budget");
}
std::uint8_t StreamSettings::Level(const PlanetDefinition &planet) const
{
    Validate();
    planet.Validate();
    return std::uint8_t(
        std::clamp(std::ceil(std::log2(2 * planet.radiusMeters / targetChunkMeters)), 0., 30.));
}
std::size_t SurfaceChunk::Bytes() const
{
    std::size_t bytes = sizeof(*this) + key.planetId.capacity() +
                        vertices.capacity() * sizeof(TerrainVertex) +
                        regions.capacity() * sizeof(std::size_t) + roads.capacity() * sizeof(RoadRibbon) +
                        paintRoads.capacity() * sizeof(RoadRibbon) +
                        intersections.capacity() * sizeof(SurfaceIntersection) +
                        structures.capacity() * sizeof(SurfaceStructure) +
                        contactRoads.capacity() * sizeof(RoadContactSegment) + traversalPads.capacity() * sizeof(Vector3d);
    for (const auto &road : roads)
    {
        bytes += road.points.capacity() * sizeof(SurfacePoint);
    }
    for (const auto &road : paintRoads)
    {
        bytes += road.points.capacity() * sizeof(SurfacePoint);
    }
    for (const auto &structure : structures)
    {
        bytes += structure.id.capacity() + structure.regionId.capacity() + structure.assetName.capacity();
    }
    return bytes;
}
GroundContact SurfaceChunk::TerrainContact(const SurfacePoint &point) const
{
    Require(cells >= 4 && vertices.size() == std::size_t(cells + 1) * (cells + 1),
            "Invalid terrain contact grid");
    auto uv = CubeSphere::Coordinates(key, point);
    Require(uv[0] >= -1.e-5 && uv[0] <= 1 + 1.e-5 && uv[1] >= -1.e-5 && uv[1] <= 1 + 1.e-5,
            "Contact outside chunk");
    double x = std::clamp(uv[0], 0., 1.) * cells, y = std::clamp(uv[1], 0., 1.) * cells;
    unsigned ix = (std::min)(cells - 1, unsigned(x)), iy = (std::min)(cells - 1, unsigned(y));
    double u = x - ix, v = y - iy;
    std::array<unsigned, 3> indices;
    std::array<double, 3> weights;
    unsigned a = iy * (cells + 1) + ix, b = a + 1, c = a + cells + 1, d = c + 1;
    if (u + v <= 1)
    {
        indices = {a, b, c};
        weights = {1 - u - v, u, v};
    }
    else
    {
        indices = {d, c, b};
        weights = {u + v - 1, 1 - u, 1 - v};
    }
    GroundContact result;
    result.normal = {};
    result.detailed = true;
    for (unsigned i = 0; i < 3; ++i)
    {
        result.heightMeters += vertices[indices[i]].point.altitudeMeters * weights[i];
        result.normal = Add(result.normal, Mul(vertices[indices[i]].normal, weights[i]));
    }
    result.normal = G::Unit(result.normal);
    double up = std::clamp(G::Dot(result.normal, point.normal), 1.e-9, 1.);
    result.slope = std::sqrt((std::max)(0., 1 - up * up)) / up;
    result.land = result.heightMeters >= PlanetTerrain::SeaLevelMeters;
    return result;
}
GroundContact SurfaceChunk::Contact(const SurfacePoint &point) const
{
    auto result = TerrainContact(point);
    const double terrainZ = result.heightMeters;
    bool matchedUnderpass = false;
    // Actor contact follows the same road plane as the rendered module, not the
    // lower/interpolated terrain beneath it. This also supports the authored 14.5cm curb.
    bool onRoadDeck = false;
    bool matchedLayered = false;
    if (!contactRoads.empty())
    {
        const auto local = G::ToLocal(frame, point, planetRadiusMeters);
        double bestLayeredScore = std::numeric_limits<double>::max();
        double bestSurfaceScore = std::numeric_limits<double>::max();
        double layeredHeight = terrainZ, layeredSlope = result.slope;
        Vector3d layeredNormal = result.normal;
        bool hasLayered = false;
        double surfaceHeight = terrainZ, surfaceSlope = result.slope;
        Vector3d surfaceNormal = result.normal;
        bool hasSurface = false;
        for (const auto &road : contactRoads)
        {
            const double dx = road.b.x - road.a.x, dy = road.b.y - road.a.y;
            const double length2 = dx * dx + dy * dy;
            if (length2 < .01)
                continue;
            const double len = std::sqrt(length2);
            const double rawT = ((local.x - road.a.x) * dx + (local.y - road.a.y) * dy) / length2;
            // Reject points beyond a tiny 28cm joint margin so sloped ramp segments never project a
            // flat 7.6m-wide shelf past their endpoints (which previously caused ramp stair-stepping and sinking!).
            const double alongMargin = .28 / len;
            if (rawT < -alongMargin || rawT > 1. + alongMargin)
                continue;
            const double t = std::clamp(rawT, 0., 1.);
            const double overhang = (rawT < 0. ? -rawT : (rawT > 1. ? rawT - 1. : 0.)) * len;
            const double ox = local.x - road.a.x - dx * t, oy = local.y - road.a.y - dy * t;
            const double lateral = std::hypot(ox, oy);
            const double width = road.startHalfWidth + (road.halfWidth - road.startHalfWidth) * t;
            if (lateral > width + road.sidewalk)
                continue;
            const auto floorPoint = G::FromLocal(
                frame, {road.a.x + dx * t, road.a.y + dy * t, road.a.z + (road.b.z - road.a.z) * t},
                planetRadiusMeters);
            const double floor =
                floorPoint.altitudeMeters + .004 + (road.sidewalk > 1.2 && lateral > width + .15 ? .145 : 0.);
            const double dz = road.b.z - road.a.z;
            const double roadSlope = std::abs(dz) / len;
            const double nxLocal = -dx * dz / length2;
            const double nyLocal = -dy * dz / length2;
            const Vector3d roadWorldNormal = G::Unit(
                Add(Add(Mul(frame.right, nxLocal), Mul(frame.forward, nyLocal)), frame.origin.normal));
            if (road.layered)
            {
                const double layerDiff = std::abs(point.altitudeMeters - floor);
                const bool nearRampMouth =
                    std::abs(floor - terrainZ) <= .75 && std::abs(point.altitudeMeters - terrainZ) <= 1.35;
                if (layerDiff > 1.55 && !nearRampMouth)
                    continue;
                // Strongly prefer exact in-span segments (overhang == 0) over joint overlaps so altitude
                // tracks ramps continuously with zero flat-shelf pinning or stair-stepping.
                const double score = overhang * 8.0 + layerDiff * .35 + lateral * .02;
                if (score < bestLayeredScore)
                {
                    bestLayeredScore = score;
                    layeredHeight = floor;
                    layeredSlope = roadSlope;
                    layeredNormal = roadWorldNormal;
                    hasLayered = true;
                }
            }
            else if (floor >= terrainZ || std::abs(floor - terrainZ) <= .35)
            {
                const double score = overhang * 8.0 + lateral;
                if (score < bestSurfaceScore)
                {
                    // Keep paved surface road deck authoritative so minor terrain triangle poke-through
                    // never creates invisible vertical bumps/steps ("단차") along straight roads.
                    surfaceHeight = floor;
                    surfaceSlope = (std::min)(roadSlope, .25);
                    surfaceNormal = roadWorldNormal;
                    bestSurfaceScore = score;
                    hasSurface = true;
                }
            }
        }
        if (hasSurface)
        {
            result.heightMeters = surfaceHeight;
            result.slope = surfaceSlope;
            result.normal = surfaceNormal;
            onRoadDeck = true;
        }
        if (hasLayered)
        {
            const double layeredDiff = std::abs(point.altitudeMeters - layeredHeight);
            const double surfaceDiff = std::abs(point.altitudeMeters - result.heightMeters);
            const bool rampMouthEntry =
                std::abs(layeredHeight - terrainZ) <= .65 && std::abs(point.altitudeMeters - terrainZ) <= 1.2;
            if (layeredDiff <= surfaceDiff + .45 || rampMouthEntry)
            {
                result.heightMeters = layeredHeight;
                result.slope = layeredSlope;
                result.normal = layeredNormal;
                matchedLayered = true;
                onRoadDeck = true;
                matchedUnderpass = layeredHeight < terrainZ - .25;
            }
        }
    }
    const auto &juncList = contactIntersections.empty() ? intersections : contactIntersections;
    for (const auto &junction : juncList)
    {
        if (junction.control == IntersectionControl::GradeSeparated || matchedUnderpass)
            continue;
        if (matchedLayered && std::abs(result.heightMeters - junction.center.altitudeMeters) > .35)
            continue;
        if (point.altitudeMeters < junction.center.altitudeMeters - 1.5)
            continue;
        const double dist = G::Distance(planetRadiusMeters, point, junction.center);
        if (dist >= junction.radiusMeters)
            continue;
        if (junction.arms < 3 && junction.control != IntersectionControl::Roundabout)
        {
            const auto offset = G::ToLocal(junction.frame, point, planetRadiusMeters);
            const double widest = *std::max_element(junction.approachWidths.begin(), junction.approachWidths.end()) * .5;
            bool paved = std::hypot(offset.x, offset.y) < widest;
            for (size_t arm = 0; arm < junction.approachWidths.size() && !paved; ++arm)
            {
                const double yaw = junction.mainAxisYaw + arm * G::Pi * .5;
                paved = offset.x * std::cos(yaw) + offset.y * std::sin(yaw) > 0 &&
                        std::abs(offset.x * std::sin(yaw) - offset.y * std::cos(yaw)) <
                            junction.approachWidths[arm] * .5;
            }
            if (!paved)
                continue;
        }
        // Match road deck lift (+0.004m) and blend smoothly over the outer 2m rim so vehicles never hit a step.
        const double jAlt = junction.center.altitudeMeters + .004;
        const double edge = junction.radiusMeters - dist;
        if (edge < 2.0)
        {
            const double alpha = std::clamp(edge / 2.0, 0., 1.);
            const double blended = result.heightMeters + (jAlt - result.heightMeters) * alpha;
            result.heightMeters = (std::max)(result.heightMeters, blended);
            result.normal = G::Unit(Add(Mul(result.normal, 1. - alpha), Mul(point.normal, alpha)));
        }
        else
        {
            result.heightMeters = (std::max)(result.heightMeters, jAlt);
            result.normal = point.normal;
        }
        result.slope = (std::min)(result.slope, .10);
        onRoadDeck = true;
        break;
    }
    if (!traversalPads.empty() && !matchedUnderpass)
    {
        const auto local = G::ToLocal(frame,point,planetRadiusMeters);
        for (auto pad : traversalPads)
        {
            const double d = std::hypot(local.x-pad.x,local.y-pad.y);
            if (d > 3.2) continue;
            const double lift = d <= 1.8 ? .129 : .129-(d-1.8)/1.4*(.129-.037);
            const auto floor = G::FromLocal(frame,{pad.x,pad.y,pad.z},planetRadiusMeters);
            result.heightMeters = (std::max)(result.heightMeters,floor.altitudeMeters+lift);
        }
    }
    // Paved underpasses in coastal cities dip below sea level but are dry enclosed decks, never ocean!
    result.land = onRoadDeck || (result.heightMeters >= PlanetTerrain::SeaLevelMeters);
    return result;
}
bool SurfaceChunk::RoadWallBlocked(const SurfacePoint &point, double radius) const
{
    // Check rural highway roundabout central islands (hwy.inter.* exist only in chunk intersections).
    const auto &juncList = contactIntersections.empty() ? intersections : contactIntersections;
    for (const auto &inter : juncList)
    {
        if (inter.control != IntersectionControl::Roundabout || inter.islandRadiusMeters <= 1.5)
        {
            continue;
        }
        if (point.altitudeMeters < inter.center.altitudeMeters - 1.5 ||
            point.altitudeMeters > inter.center.altitudeMeters + 3.0)
        {
            continue;
        }
        const double islandR = (std::max)(2.2, inter.islandRadiusMeters - .3);
        if (G::Distance(planetRadiusMeters, point, inter.center) < islandR + radius)
        {
            return true;
        }
    }
    if (contactRoads.empty())
    {
        return false;
    }
    const auto local = G::ToLocal(frame, point, planetRadiusMeters);
    const double terrainZ = TerrainContact(point).heightMeters;
    for (const auto &road : contactRoads)
    {
        if (!road.layered)
        {
            continue;
        }
        const double dx = road.b.x - road.a.x, dy = road.b.y - road.a.y;
        const double length2 = dx * dx + dy * dy;
        if (length2 < .01)
        {
            continue;
        }
        const double len = std::sqrt(length2);
        const double endCap = (.35 + radius) / len;
        const double rawT = ((local.x - road.a.x) * dx + (local.y - road.a.y) * dy) / length2;
        if (rawT < -endCap || rawT > 1. + endCap)
        {
            continue;
        }
        const double t = std::clamp(rawT, 0., 1.);
        const double ox = local.x - road.a.x - dx * t, oy = local.y - road.a.y - dy * t;
        const double lateral = std::hypot(ox, oy);
        const double width = road.startHalfWidth + (road.halfWidth - road.startHalfWidth) * t;
        const double innerHalf = width + road.sidewalk;
        if (lateral > innerHalf + 3.2 + radius)
        {
            continue;
        }
        const auto floorPoint = G::FromLocal(
            frame, {road.a.x + dx * t, road.a.y + dy * t, road.a.z + (road.b.z - road.a.z) * t},
            planetRadiusMeters);
        const double roadZ = floorPoint.altitudeMeters;
        const double roadSlope = std::abs(road.b.z - road.a.z) / len;
        if (road.kind == StreetKind::Underpass || road.kind == StreetKind::UnderpassRamp)
        {
            const double depth = terrainZ - roadZ;
            const double wallOuter = innerHalf + .72;
            if (depth <= .40)
            {
                // Clamp endCap at shallow ramp mouths so walls never jut into adjacent crosswalks.
                if (rawT < 0. || rawT > 1.)
                {
                    continue;
                }
                // The open ramp's rendered side wall starts at the flush deck mouth, even
                // where the terrain is slightly below the deck (Scene.cpp's minimum .75m coping).
                // Only the wall band is solid; the center stays open and points above it pass.
                const double wallTop = (std::max)(roadZ + .75, terrainZ + .46);
                if ((road.kind == StreetKind::UnderpassRamp || depth > .10) &&
                    point.altitudeMeters <= wallTop &&
                    lateral > innerHalf - radius && lateral < wallOuter + radius)
                {
                    return true;
                }
                continue;
            }
            const bool onSurfaceAbove = point.altitudeMeters > roadZ + (std::min)(1.25, depth * .5);
            if (onSurfaceAbove)
            {
                // Open-cut ramp (< 3.35m) is a sheer trench drop; the 1.8m concrete portal headwall lintel
                // directly above the tunnel mouth (depth in [3.35, 3.35 + 1.8*slope]) is also solid.
                const double portalBand = 3.35 + (std::max)(.15, 1.8 * roadSlope);
                if (depth < portalBand && lateral < wallOuter + radius)
                {
                    return true;
                }
            }
            else
            {
                // Actor is inside the sunken underpass/ramp: block lateral passage through concrete retaining walls.
                if (lateral > innerHalf - radius && lateral < wallOuter + 2.6)
                {
                    return true;
                }
            }
        }
        else if (road.kind == StreetKind::Elevated || road.kind == StreetKind::ElevatedRamp ||
                 road.kind == StreetKind::Bridge)
        {
            const double heightAboveGround = roadZ - terrainZ;
            const double railInner = (std::max)(width, innerHalf - .42);
            const double outerFace = innerHalf + .05;
            if (heightAboveGround <= .45)
            {
                if (rawT < 0. || rawT > 1.)
                {
                    continue;
                }
                if (heightAboveGround > .15 && lateral > railInner - radius && lateral < outerFace + radius)
                {
                    return true;
                }
                continue;
            }
            const bool onDeck = point.altitudeMeters >= roadZ - (std::min)(1.35, heightAboveGround * .45);
            if (onDeck)
            {
                // Actor is on the elevated viaduct/ramp deck: concrete parapet guardrails prevent falling off.
                if (lateral > railInner - radius && lateral < outerFace + 2.8)
                {
                    return true;
                }
            }
            else if (point.altitudeMeters < roadZ - .35)
            {
                // Actor is on ground level: lower solid ramp embankment (< 3.2m clear) is solid concrete;
                // high viaduct (>= 3.2m clear) passes overhead on twin piers.
                if (heightAboveGround < 3.2 && lateral < outerFace + radius)
                {
                    return true;
                }
                // Match Scene.cpp:3584-3616 twin concrete support pier columns (1.7m x 1.7m at +/- innerHalf*0.45).
                if (road.hasPier && heightAboveGround >= 3.2 && point.altitudeMeters < roadZ - 1.35)
                {
                    const double mx = (road.a.x + road.b.x) * .5, my = (road.a.y + road.b.y) * .5;
                    const double tx = dx / len, ty = dy / len;
                    const double pnx = -ty, pny = tx;
                    const double relX = local.x - mx, relY = local.y - my;
                    const double along = std::abs(relX * tx + relY * ty);
                    if (along < .85 + radius)
                    {
                        const double across = relX * pnx + relY * pny;
                        const double colOff = innerHalf * .45;
                        if (std::abs(std::abs(across) - colOff) < .85 + radius)
                        {
                            return true;
                        }
                    }
                }
            }
        }
    }
    return false;
}
bool SurfaceChunk::InUnderpassAirVolume(const SurfacePoint &point) const
{
    if (contactRoads.empty())
    {
        return false;
    }
    const auto local = G::ToLocal(frame, point, planetRadiusMeters);
    const double terrainZ = TerrainContact(point).heightMeters;
    for (const auto &road : contactRoads)
    {
        if (!road.layered || (road.kind != StreetKind::Underpass && road.kind != StreetKind::UnderpassRamp))
        {
            continue;
        }
        const double dx = road.b.x - road.a.x, dy = road.b.y - road.a.y;
        const double length2 = dx * dx + dy * dy;
        if (length2 < .01)
        {
            continue;
        }
        const double rawT = ((local.x - road.a.x) * dx + (local.y - road.a.y) * dy) / length2;
        if (rawT < -.05 || rawT > 1.05)
        {
            continue;
        }
        const double t = std::clamp(rawT, 0., 1.);
        const double lateral = std::hypot(local.x - road.a.x - dx * t, local.y - road.a.y - dy * t);
        const double width = road.startHalfWidth + (road.halfWidth - road.startHalfWidth) * t;
        if (lateral >= width + road.sidewalk - .05)
        {
            continue;
        }
        const auto floorPoint = G::FromLocal(
            frame, {road.a.x + dx * t, road.a.y + dy * t, road.a.z + (road.b.z - road.a.z) * t},
            planetRadiusMeters);
        const double roadZ = floorPoint.altitudeMeters;
        const double depth = terrainZ - roadZ;
        if (depth <= .35)
        {
            continue;
        }
        const double ceilingZ = depth >= 3.35 ? (terrainZ - .35) : (terrainZ + 100.);
        if (point.altitudeMeters > roadZ + .05 && point.altitudeMeters < ceilingZ)
        {
            return true;
        }
    }
    return false;
}
std::shared_ptr<const SurfaceChunk> SurfaceChunk::Build(const GeneratedPlanet &plan, const ChunkKey &key,
                                                        unsigned cells, const std::atomic_bool &cancel)
{
    key.Validate();
    const auto &p = plan.terrain.Planet();
    Require(SameKeyWorld(key, p) && key.layer == 0, "Surface job belongs to another world/layer");
    Require(cells >= 4 && cells <= 32 && (cells & (cells - 1)) == 0, "Invalid surface mesh resolution");
    auto result = std::make_shared<SurfaceChunk>();
    result->key = key;
    result->planetRadiusMeters = p.radiusMeters;
    result->cells = cells;
    auto center = CubeSphere::Center(key);
    center.altitudeMeters = (std::max)(PlanetTerrain::SeaLevelMeters, plan.terrain.Height(center));
    result->frame = G::Frame(center);
    result->regions = plan.RegionsInChunk(key);
    result->vertices.reserve((cells + 1) * (cells + 1));
    for (unsigned y = 0; y <= cells; ++y)
    {
        if (cancel.load())
        {
            return {};
        }
        for (unsigned x = 0; x <= cells; ++x)
        {
            auto point = CubeSphere::Point(key, double(x) / cells, double(y) / cells);
            auto contact = FieldContact(plan.terrain, point);
            point.altitudeMeters = contact.heightMeters;
            auto env = plan.terrain.Environment(point, contact.heightMeters, contact.slope);
            result->vertices.push_back(
                {point, contact.normal, env.biome, float(env.temperature), float(env.moisture), float(env.slope)});
        }
    }
    for (unsigned i = 0; i < 4; ++i)
    {
        result->radiusMeters =
            (std::max)(result->radiusMeters, Distance(p, center, CubeSphere::Corner(key, i % 2, i / 2)));
    }
    struct SettlementClip
    {
        Vector3d normal;
        double cosInner;
    };
    std::vector<SettlementClip> settlementClips;
    std::vector<const GeneratedRegion *> nearbySettlements;
    const bool plannedRoads = plan.HasSurfaceRoadNetwork();
    if (plan.layoutRevision >= 5 && !plannedRoads)
    {
        for (const auto &region : plan.regions)
        {
            if (region.center.space != SpaceKind::Surface)
            {
                continue;
            }
            if (region.definition.kind == RegionKind::Settlement)
            {
                const double reach = (std::max)(220., region.boundingRadiusMeters * 1.15);
                if (Distance(p, center, region.center.position) <= reach + result->radiusMeters + 40.)
                {
                    nearbySettlements.push_back(&region);
                }
                const auto gridInfo = ContentLayout::SettlementGrid(plan, region);
                for (const auto &portalLocal : gridInfo.cardinalPortals)
                {
                    auto portalPt = G::FromLocal(region.frame, portalLocal, p.radiusMeters);
                    if (Distance(p, center, portalPt) <= result->radiusMeters + 40.)
                    {
                        // Let incoming unpaved country road tuck cleanly under the paved gateway intersection deck.
                        settlementClips.push_back({portalPt.normal, std::cos(5.5 / p.radiusMeters)});
                    }
                }
            }
            else if (region.definition.kind == RegionKind::Outlaw ||
                     region.definition.kind == RegionKind::AncientRuins ||
                     region.definition.kind == RegionKind::Wilderness)
            {
                // Unpaved wild/ruin/outlaw camps: end country trail right at the camp entrance margin.
                constexpr double kCampClearMeters = 18.;
                if (Distance(p, center, region.access.position) <= kCampClearMeters + result->radiusMeters + 24.)
                {
                    settlementClips.push_back(
                        {region.access.position.normal, std::cos(kCampClearMeters / p.radiusMeters)});
                }
            }
        }
    }
    auto insideBuiltCity = [&](const SurfacePoint &pt) {
        for (const auto &clip : settlementClips)
        {
            if (G::Dot(pt.normal, clip.normal) > clip.cosInner)
            {
                return true;
            }
        }
        for (const auto *reg : nearbySettlements)
        {
            if (ContentLayout::InsideSettlementGrid(plan, *reg, pt, 4.5))
            {
                return true;
            }
        }
        return false;
    };
    auto makeHighwayRibbon = [&](RoadSurface surf) {
        RoadRibbon r;
        if (plan.layoutRevision >= 5)
        {
            r.surface = surf;
            r.widthMeters = (surf == RoadSurface::Dirt) ? 6.2 : 7.6;
            r.sidewalkMeters = 0.;
            r.lanes = 2;
            r.kind = StreetKind::Surface;
        }
        return r;
    };
    std::size_t roadPoints = 0;
    for (const auto &edge : plan.SurfaceRoutes())
    {
        if (cancel.load())
        {
            return {};
        }
        if (edge.mode != RouteMode::Road)
        {
            continue;
        }
        // In Rev 5+, intra-settlement logical graph edges (site <-> portal, portal <-> portal) are
        // physically represented by the city's own hierarchical street grid and 4-lane Ring Road.
        RoadSurface edgeSurface = edge.surface;
        if (plan.layoutRevision >= 5 && !plannedRoads && edge.from < plan.nodes.size() && edge.to < plan.nodes.size())
        {
            const auto &fromNode = plan.nodes[edge.from];
            const auto &toNode = plan.nodes[edge.to];
            auto findRegion = [&](const std::string &id) -> const GeneratedRegion * {
                for (const auto &reg : plan.regions)
                {
                    if (reg.definition.id == id)
                    {
                        return &reg;
                    }
                }
                return nullptr;
            };
            const auto *fromReg = findRegion(fromNode.regionId);
            const auto *toReg = findRegion(toNode.regionId);
            if (fromNode.regionId == toNode.regionId && fromReg &&
                fromReg->definition.kind == RegionKind::Settlement && fromReg->center.space == SpaceKind::Surface)
            {
                continue;
            }
            // Inter-city trunk roads use compacted rural gravel; frontier/outpost/mine/wilderness routes use dirt tracks.
            if (fromReg && toReg &&
                fromReg->definition.kind == RegionKind::Settlement &&
                toReg->definition.kind == RegionKind::Settlement)
            {
                edgeSurface = RoadSurface::Gravel;
            }
        }
        RoadRibbon ribbon = makeHighwayRibbon(edgeSurface);
        RoadRibbon paintRibbon = makeHighwayRibbon(edgeSurface);
        auto flush = [&] {
            if (ribbon.points.size() > 1)
            {
                result->roads.push_back(std::move(ribbon));
                ribbon = makeHighwayRibbon(edgeSurface);
            }
        };
        auto flushPaint = [&] {
            if (paintRibbon.points.size() > 1)
            {
                result->paintRoads.push_back(std::move(paintRibbon));
                paintRibbon = makeHighwayRibbon(edgeSurface);
            }
        };
        const double paintReachMeters = result->radiusMeters + 16.0;
        const double paintCosLimit = paintReachMeters / p.radiusMeters < G::Pi
                                         ? std::cos(paintReachMeters / p.radiusMeters)
                                         : -1.;
        for (std::size_t i = 1; i < edge.points.size(); ++i)
        {
            auto a = edge.points[i - 1], b = edge.points[i];
            double length = Distance(p, a, b);
            if (length < .01)
            {
                continue;
            }
            auto middle = G::Unit(Add(a.normal, b.normal));
            double cap = (length * .5 + result->radiusMeters + 20) / p.radiusMeters;
            if (cap < G::Pi && G::Dot(center.normal, middle) < std::cos(cap))
            {
                flush();
                flushPaint();
                continue;
            }
            unsigned steps = unsigned(std::ceil(length / 4));
            for (unsigned step = 0; step < steps; ++step)
            {
                if ((step & 31) == 0 && cancel.load())
                {
                    return {};
                }
                auto left = Along(p, a, b, double(step) / steps),
                     right = Along(p, a, b, double(step + 1) / steps);
                auto midpoint = Along(p, a, b, (step + .5) / steps);
                const bool blockedCity = insideBuiltCity(midpoint);
                // Collect border-overlapping unpaved segments for seamless cross-chunk terrain painting.
                if (paintRibbon.surface != RoadSurface::Paved && !blockedCity &&
                    G::Dot(center.normal, midpoint.normal) >= paintCosLimit)
                {
                    if (paintRibbon.points.empty())
                    {
                        paintRibbon.points.push_back(left);
                    }
                    paintRibbon.points.push_back(right);
                }
                else
                {
                    flushPaint();
                }
                if (!(CubeSphere::Address(p, midpoint, key.level) == key) || blockedCity)
                {
                    flush();
                    continue;
                }
                if (!plannedRoads && roadPoints + (ribbon.points.empty() ? 2u : 1u) > 1024)
                {
                    flush();
                    roadPoints = 1024;
                    break;
                } // Fixed per-chunk route payload budget.
                if (ribbon.points.empty())
                {
                    left.altitudeMeters = plan.terrain.Height(left) + .08;
                    ribbon.points.push_back(left);
                    ++roadPoints;
                }
                right.altitudeMeters = plan.terrain.Height(right) + .08;
                ribbon.points.push_back(right);
                ++roadPoints;
            }
        }
        flush();
        flushPaint();
        if (!plannedRoads && roadPoints >= 1024)
        {
            break;
        }
    }
    auto content = ContentLayout::Publish(plan, key, result->radiusMeters, cancel);
    if (cancel.load())
    {
        return {};
    }
    result->structures = std::move(content.structures);
    result->intersections = std::move(content.intersections);
    // Rural unpaved country roads meet naturally as continuous terrain-painted T-junctions & Y-forks
    // without synthesizing artificial paved roundabout circles in the countryside.
    for (auto &street : content.streets)
    {
        RoadRibbon ribbon;
        ribbon.points = std::move(street.points);
        ribbon.widthMeters = street.widthMeters;
        ribbon.sidewalkMeters = street.sidewalkMeters;
        ribbon.lanes = street.lanes;
        ribbon.kind = street.kind;
        ribbon.startWidthMeters = street.startWidthMeters;
        ribbon.elevationOffsetMeters = street.elevationOffsetMeters;
        ribbon.hasMedian = street.hasMedian;
        ribbon.hasLeftPocket = street.hasLeftPocket;
        result->roads.push_back(std::move(ribbon));
    }
    // Fit visible decks to the same terrain grid used by physical contact.
    auto terrainBelow = [&](const SurfacePoint &point) {
        const auto coords = CubeSphere::Coordinates(key, point);
        if (coords[0] >= 0 && coords[0] <= 1 && coords[1] >= 0 && coords[1] <= 1)
            return result->TerrainContact(point).heightMeters;
        return plan.terrain.Height(point);
    };
    auto liftJunction = [&](SurfaceIntersection &junction) {
        if (junction.control == IntersectionControl::GradeSeparated)
            return;
        const auto frame = G::Frame(junction.center);
        double floor = terrainBelow(junction.center);
        for (unsigned i = 0; i < 8; ++i)
        {
            const double angle = i * G::Pi / 4;
            const double reach = junction.radiusMeters * (i % 2 && junction.control != IntersectionControl::Roundabout ? 1.32 : .97);
            floor = (std::max)(floor, terrainBelow(G::Advance(frame, reach * std::cos(angle),
                                      reach * std::sin(angle), p.radiusMeters).origin));
        }
        junction.center.altitudeMeters = (std::max)(junction.center.altitudeMeters, floor + .09);
        junction.frame.origin.altitudeMeters = junction.center.altitudeMeters;
    };
    for (auto &junction : result->intersections)
    {
        liftJunction(junction);
    }
    // Include border-overlapping streets & intersections from neighboring cells in contact geometry
    // (never duplicating rendered roads/intersections) so crossing chunk boundaries has zero altitude cliffs.
    std::vector<SurfaceIntersection> nearbyJuncs;
    const auto nearbyStreets = ContentLayout::NearbyStreets(plan, result->frame.origin,
                                                            result->radiusMeters + 34., nearbyJuncs);
    result->contactIntersections = result->intersections;
    for (auto j : nearbyJuncs)
    {
        if (G::Distance(p.radiusMeters, j.center, result->frame.origin) > result->radiusMeters + j.radiusMeters + 12.)
            continue;
        const bool dup = std::any_of(result->contactIntersections.begin(), result->contactIntersections.end(),
                                     [&](const auto &ex) { return ex.id == j.id; });
        if (dup)
            continue;
        liftJunction(j);
        result->contactIntersections.push_back(std::move(j));
    }
    for (auto &road : result->roads)
    {
        if (road.kind != StreetKind::Surface && road.kind != StreetKind::Taper &&
            road.kind != StreetKind::RingRoad && road.kind != StreetKind::PedestrianPlaza)
            continue;
        std::vector<double> minFloors(road.points.size(), 0.);
        for (size_t i = 0; i < road.points.size(); ++i)
        {
            auto &point = road.points[i];
            const auto frame = G::Frame(point);
            const auto direction = G::ToLocal(frame, road.points[i + 1 < road.points.size() ? i + 1 : i - 1],
                                               p.radiusMeters);
            const double length = std::hypot(direction.x, direction.y);
            double floor = terrainBelow(point);
            if (length > .01)
            {
                const double reach = (road.widthMeters * .5 + road.sidewalkMeters) * .96;
                for (double side : {-reach, reach})
                    floor = (std::max)(floor, terrainBelow(G::Advance(frame, -direction.y / length * side,
                                    direction.x / length * side, p.radiusMeters).origin));
            }
            minFloors[i] = floor + .045;
            point.altitudeMeters = (std::max)(point.altitudeMeters, floor + .05);
            for (const auto &junction : result->contactIntersections)
            {
                if (junction.control == IntersectionControl::GradeSeparated) continue;
                const double d = G::Distance(p.radiusMeters, point, junction.center) - junction.radiusMeters;
                if (d >= -4. && d < 8.)
                {
                    const double blend = std::clamp((8. - (std::max)(0., d)) / 8., 0., 1.);
                    point.altitudeMeters += (junction.center.altitudeMeters - point.altitudeMeters) * blend;
                    break;
                }
            }
        }
        // Smooth interior road profile to eliminate cross-slope vertex-to-vertex altitude sawtooths.
        if (road.points.size() >= 3)
        {
            for (int pass = 0; pass < 2; ++pass)
            {
                std::vector<double> smoothed(road.points.size());
                smoothed.front() = road.points.front().altitudeMeters;
                smoothed.back() = road.points.back().altitudeMeters;
                for (size_t i = 1; i + 1 < road.points.size(); ++i)
                {
                    const double avg = 0.25 * road.points[i - 1].altitudeMeters +
                                       0.50 * road.points[i].altitudeMeters +
                                       0.25 * road.points[i + 1].altitudeMeters;
                    smoothed[i] = (std::max)(minFloors[i], avg);
                }
                for (size_t i = 1; i + 1 < road.points.size(); ++i)
                {
                    road.points[i].altitudeMeters = smoothed[i];
                }
            }
        }
    }
    for (const auto &relay : plan.relays)
        if (G::Distance(p.radiusMeters,result->frame.origin,relay.Position()) <= result->radiusMeters+4.)
            result->traversalPads.push_back(G::ToLocal(result->frame,relay.Position(),p.radiusMeters));
    auto segmentHasPier = [&](StreetKind kind, size_t segIdx, const Vector3d &a, const Vector3d &b) {
        if ((kind != StreetKind::Elevated && kind != StreetKind::ElevatedRamp && kind != StreetKind::Bridge) ||
            (segIdx % 2 != 1))
        {
            return false;
        }
        const double mx = (a.x + b.x) * .5, my = (a.y + b.y) * .5;
        const auto &jList =
            result->contactIntersections.empty() ? result->intersections : result->contactIntersections;
        for (const auto &inter : jList)
        {
            const auto ic = G::ToLocal(result->frame, inter.center, p.radiusMeters);
            if (std::hypot(mx - ic.x, my - ic.y) < inter.radiusMeters + 4.5)
            {
                return false;
            }
        }
        return true;
    };
    for (const auto &road : result->roads)
    {
        if (road.kind == StreetKind::PedestrianPlaza) continue;
        const double wStart = road.startWidthMeters > 0 ? road.startWidthMeters * .5 : road.widthMeters * .5;
        const double wEnd = road.widthMeters * .5;
        const double invSegs = road.points.size() > 1 ? 1. / double(road.points.size() - 1) : 1.;
        for (size_t i = 1; i < road.points.size(); ++i)
        {
            const auto a = G::ToLocal(result->frame, road.points[i - 1], p.radiusMeters);
            const auto b = G::ToLocal(result->frame, road.points[i], p.radiusMeters);
            const bool layered = road.kind == StreetKind::Elevated || road.kind == StreetKind::ElevatedRamp ||
                                 road.kind == StreetKind::Underpass || road.kind == StreetKind::UnderpassRamp ||
                                 road.kind == StreetKind::Bridge;
            const double segW0 = wStart + (wEnd - wStart) * (double(i - 1) * invSegs);
            const double segW1 = wStart + (wEnd - wStart) * (double(i) * invSegs);
            result->contactRoads.push_back({a, b, segW1, road.sidewalkMeters, segW0, layered, road.kind,
                                            segmentHasPier(road.kind, i, a, b)});
        }
    }
    // Add border-overlapping neighbor streets to contactRoads so vehicles near chunk edges never lose road height.
    for (const auto &st : nearbyStreets)
    {
        if (st.kind == StreetKind::PedestrianPlaza || st.points.size() < 2)
            continue;
        const bool layered = st.kind == StreetKind::Elevated || st.kind == StreetKind::ElevatedRamp ||
                             st.kind == StreetKind::Underpass || st.kind == StreetKind::UnderpassRamp ||
                             st.kind == StreetKind::Bridge;
        const double maxW = (std::max)(st.widthMeters, st.startWidthMeters) * .5 + st.sidewalkMeters + 2.;
        const double wStart = st.startWidthMeters > 0 ? st.startWidthMeters * .5 : st.widthMeters * .5;
        const double wEnd = st.widthMeters * .5;
        const double invSegs = 1. / double(st.points.size() - 1);
        for (size_t i = 1; i < st.points.size(); ++i)
        {
            auto p0 = st.points[i - 1], p1 = st.points[i];
            const auto mid = G::Unit(Add(p0.normal, p1.normal));
            SurfacePoint midPt{mid, (p0.altitudeMeters + p1.altitudeMeters) * .5};
            if (CubeSphere::Address(p, midPt, key.level) == key)
                continue; // Already owned & added from result->roads.
            const auto a = G::ToLocal(result->frame, p0, p.radiusMeters);
            const auto b = G::ToLocal(result->frame, p1, p.radiusMeters);
            const double minX = (std::min)(a.x, b.x) - maxW, maxX = (std::max)(a.x, b.x) + maxW;
            const double minY = (std::min)(a.y, b.y) - maxW, maxY = (std::max)(a.y, b.y) + maxW;
            if (maxX < -result->radiusMeters || minX > result->radiusMeters ||
                maxY < -result->radiusMeters || minY > result->radiusMeters)
                continue;
            if (!layered)
            {
                auto blendEndpoint = [&](SurfacePoint &pt) {
                    pt.altitudeMeters = (std::max)(pt.altitudeMeters, terrainBelow(pt) + .05);
                    for (const auto &junction : result->contactIntersections)
                    {
                        if (junction.control == IntersectionControl::GradeSeparated)
                            continue;
                        const double d = G::Distance(p.radiusMeters, pt, junction.center) - junction.radiusMeters;
                        if (d >= -4. && d < 8.)
                        {
                            const double blend = std::clamp((8. - (std::max)(0., d)) / 8., 0., 1.);
                            pt.altitudeMeters += (junction.center.altitudeMeters - pt.altitudeMeters) * blend;
                            break;
                        }
                    }
                };
                blendEndpoint(p0);
                blendEndpoint(p1);
            }
            const auto a2 = G::ToLocal(result->frame, p0, p.radiusMeters);
            const auto b2 = G::ToLocal(result->frame, p1, p.radiusMeters);
            const double segW0 = wStart + (wEnd - wStart) * (double(i - 1) * invSegs);
            const double segW1 = wStart + (wEnd - wStart) * (double(i) * invSegs);
            result->contactRoads.push_back({a2, b2, segW1, st.sidewalkMeters, segW0, layered, st.kind,
                                            segmentHasPier(st.kind, i, a2, b2)});
        }
    }
    // Authoritatively mark true paved road dead-ends using complete chunk-independent topology
    // (neighbor streets, neighbor intersections/roundabouts, intercity rural roads, and portal nodes)
    // so barriers never spawn at chunk borders, roundabout approaches, junctions, or gateway roads.
    if (!cancel.load() && !result->roads.empty())
    {
        auto pointToSegDist2D = [](double px, double py, double ax, double ay, double bx, double by) -> double {
            const double dx = bx - ax, dy = by - ay;
            const double l2 = dx * dx + dy * dy;
            if (l2 < 1e-6)
                return std::hypot(px - ax, py - ay);
            const double t = std::clamp(((px - ax) * dx + (py - ay) * dy) / l2, 0., 1.);
            return std::hypot(px - (ax + dx * t), py - (ay + dy * t));
        };
        struct LocalSeg
        {
            double ax, ay, bx, by, reach;
            const RoadRibbon *owner;
        };
        std::vector<LocalSeg> allSegs;
        allSegs.reserve(result->contactRoads.size() + 64);
        for (const auto &r : result->roads)
        {
            if (r.points.size() < 2)
                continue;
            const double reach =
                (std::max)(8.0, (std::max)(r.widthMeters, r.startWidthMeters) * .5 + r.sidewalkMeters + 3.0);
            for (size_t i = 1; i < r.points.size(); ++i)
            {
                const auto a = G::ToLocal(result->frame, r.points[i - 1], p.radiusMeters);
                const auto b = G::ToLocal(result->frame, r.points[i], p.radiusMeters);
                allSegs.push_back({a.x, a.y, b.x, b.y, reach, &r});
            }
        }
        std::vector<LocalSeg> nearbySegs;
        for (const auto &st : nearbyStreets)
        {
            if (st.points.size() < 2)
                continue;
            const double reach =
                (std::max)(7.5, (std::max)(st.widthMeters, st.startWidthMeters) * .5 + st.sidewalkMeters + 2.5);
            for (size_t i = 1; i < st.points.size(); ++i)
            {
                const auto a = G::ToLocal(result->frame, st.points[i - 1], p.radiusMeters);
                const auto b = G::ToLocal(result->frame, st.points[i], p.radiusMeters);
                nearbySegs.push_back({a.x, a.y, b.x, b.y, reach, nullptr});
            }
        }
        // Pre-collect nearby rural/intercity road segments and portal nodes once per chunk.
        std::vector<std::array<double, 4>> ruralSegs;
        const double ruralCosLimit = std::cos((std::min)(G::Pi * .99, (result->radiusMeters + 90.) / p.radiusMeters));
        for (const auto &edge : plan.SurfaceRoutes())
        {
            if (edge.mode != RouteMode::Road || edge.points.size() < 2)
                continue;
            for (size_t i = 1; i < edge.points.size(); ++i)
            {
                const auto &ea = edge.points[i - 1];
                const auto &eb = edge.points[i];
                const auto midN = G::Unit(Add(ea.normal, eb.normal));
                const double segCap = std::cos((std::min)(
                    G::Pi * .99, (result->radiusMeters + 90. + Distance(p, ea, eb) * .5) / p.radiusMeters));
                if (G::Dot(result->frame.origin.normal, midN) < segCap)
                    continue;
                const auto a = G::ToLocal(result->frame, ea, p.radiusMeters);
                const auto b = G::ToLocal(result->frame, eb, p.radiusMeters);
                ruralSegs.push_back({a.x, a.y, b.x, b.y});
            }
        }
        std::vector<SurfacePoint> nearbyPortals;
        for (const auto &node : plan.nodes)
        {
            if (node.location.space == SpaceKind::Surface &&
                G::Dot(result->frame.origin.normal, node.location.position.normal) >= ruralCosLimit)
            {
                nearbyPortals.push_back(node.location.position);
            }
        }
        auto isTrueDeadEnd = [&](const RoadRibbon &road, bool atStart) -> bool {
            if (road.surface != RoadSurface::Paved || road.points.size() < 2)
                return false;
            if (road.kind != StreetKind::Surface && road.kind != StreetKind::RingRoad &&
                road.kind != StreetKind::Taper)
                return false;
            const auto &pt = atStart ? road.points.front() : road.points.back();
            const auto &inner = atStart ? road.points[1] : road.points[road.points.size() - 2];
            for (const auto &inter : result->contactIntersections)
            {
                const double reach =
                    inter.radiusMeters + (inter.control == IntersectionControl::Roundabout ? 12.0 : 8.5);
                if (G::Distance(p.radiusMeters, pt, inter.center) <= reach)
                    return false;
            }
            for (const auto &portal : nearbyPortals)
            {
                if (G::Distance(p.radiusMeters, pt, portal) <= 45.0)
                    return false;
            }
            const auto locPt = G::ToLocal(result->frame, pt, p.radiusMeters);
            const auto locIn = G::ToLocal(result->frame, inner, p.radiusMeters);
            const double dx = locPt.x - locIn.x, dy = locPt.y - locIn.y;
            const double dLen = std::hypot(dx, dy);
            const double outX = dLen > 1e-4 ? dx / dLen : 1.;
            const double outY = dLen > 1e-4 ? dy / dLen : 0.;
            const double probe14X = locPt.x + outX * 14.0, probe14Y = locPt.y + outY * 14.0;
            const double probe18X = locPt.x + outX * 18.0, probe18Y = locPt.y + outY * 18.0;
            for (const auto &seg : allSegs)
            {
                if (seg.owner == &road)
                    continue;
                if (pointToSegDist2D(locPt.x, locPt.y, seg.ax, seg.ay, seg.bx, seg.by) <= seg.reach ||
                    pointToSegDist2D(probe14X, probe14Y, seg.ax, seg.ay, seg.bx, seg.by) <= seg.reach)
                    return false;
            }
            auto belongsToSelf = [&](const LocalSeg &seg) -> bool {
                const double mx = (seg.ax + seg.bx) * .5, my = (seg.ay + seg.by) * .5;
                for (const auto &own : allSegs)
                {
                    if (own.owner != &road)
                        continue;
                    if (pointToSegDist2D(mx, my, own.ax, own.ay, own.bx, own.by) <= 0.45)
                        return true;
                }
                return false;
            };
            for (const auto &seg : nearbySegs)
            {
                if (belongsToSelf(seg))
                    continue;
                if (pointToSegDist2D(locPt.x, locPt.y, seg.ax, seg.ay, seg.bx, seg.by) <= seg.reach ||
                    pointToSegDist2D(probe14X, probe14Y, seg.ax, seg.ay, seg.bx, seg.by) <= seg.reach)
                    return false;
            }
            for (const auto &rseg : ruralSegs)
            {
                if (pointToSegDist2D(locPt.x, locPt.y, rseg[0], rseg[1], rseg[2], rseg[3]) <= 32.0 ||
                    pointToSegDist2D(probe18X, probe18Y, rseg[0], rseg[1], rseg[2], rseg[3]) <= 32.0)
                    return false;
            }
            return true;
        };
        for (auto &road : result->roads)
        {
            road.startDeadEnd = isTrueDeadEnd(road, true);
            road.endDeadEnd = isTrueDeadEnd(road, false);
        }
    }
    // Populate open overworld chunks between settlements/regions with deterministic biome flora,
    // boulders, crystal outcrops, and occasional wilderness vignettes (runs on worker thread; zero main-thread cost).
    if (!cancel.load() && plan.layoutRevision >= 5)
    {
        auto mix64 = [](std::uint64_t x) {
            x ^= x >> 30;
            x *= 0xbf58476d1ce4e5b9ULL;
            x ^= x >> 27;
            x *= 0x94d049bb133111ebULL;
            return x ^ (x >> 31);
        };
        const std::uint64_t chunkSeed = mix64(
            plan.terrain.Planet().seed ^ (std::uint64_t(key.face) * 0x9e3779b97f4a7c15ULL) ^
            (std::uint64_t(key.x) * 0x517cc1b727220a95ULL) ^ (std::uint64_t(key.y) * 0x94d049bb133111ebULL) ^
            (std::uint64_t(key.level) * 31ULL));
        const double span = result->radiusMeters * 0.88;
        auto clearForScatter = [&](const SurfacePoint &pt, const Vector3d &local, double clearMeters) -> bool {
            if (plan.terrain.FieldReserved(pt, clearMeters)) return false;
            if (pt.altitudeMeters < PlanetTerrain::SeaLevelMeters + 1.4)
            {
                return false;
            }
            for (const auto *reg : nearbySettlements)
            {
                // 32m margin covers 26.0m cardinal portal roundabouts + prop footprint.
                if (ContentLayout::InsideSettlementGrid(plan, *reg, pt, 32.))
                {
                    return false;
                }
            }
            if (plan.cityCores)
            {
                for (const auto &cc : plan.cityCores->cities)
                {
                    for (const auto &cr : plan.regions)
                    {
                        if (cr.definition.id == cc.regionId)
                        {
                            if (Distance(p, pt, cr.center.position) < cc.radiusMeters + clearMeters + 8.)
                            {
                                return false;
                            }
                            break;
                        }
                    }
                }
            }
            for (const auto &reg : plan.regions)
            {
                if (reg.center.space != SpaceKind::Surface)
                {
                    continue;
                }
                if (Distance(p, pt, reg.access.position) < 34.)
                {
                    return false;
                }
                // Keep the N-0 Outskirts outdoor StoryArc operational basin (Waterway, Cutoff, OuterControl)
                // completely clear of random wilderness boulders, trees, and glowing flora!
                if (reg.definition.id == "n0_outskirts" &&
                    Distance(p, pt, reg.access.position) < 145.)
                {
                    const auto n0f = G::Frame(reg.access.position);
                    const auto n0Loc = G::ToLocal(n0f, pt, p.radiusMeters);
                    if (n0Loc.x >= -18. && n0Loc.x <= 132. && n0Loc.y >= -52. && n0Loc.y <= 52.)
                    {
                        return false;
                    }
                }
            }
            for (const auto &relay : plan.relays)
            {
                if (Distance(p, pt, relay.Position()) < 16.)
                {
                    return false;
                }
            }
            for (const auto &inter : result->contactIntersections)
            {
                const double rClear = inter.control == IntersectionControl::Roundabout
                                          ? (inter.radiusMeters + 5.5)
                                          : inter.radiusMeters;
                if (Distance(p, pt, inter.center) < rClear + clearMeters + 4.)
                {
                    return false;
                }
            }
            for (const auto &road : result->contactRoads)
            {
                const double dx = road.b.x - road.a.x, dy = road.b.y - road.a.y;
                const double l2 = dx * dx + dy * dy;
                if (l2 < .01)
                {
                    continue;
                }
                const double t = std::clamp(((local.x - road.a.x) * dx + (local.y - road.a.y) * dy) / l2, 0., 1.);
                const double d = std::hypot(local.x - (road.a.x + dx * t), local.y - (road.a.y + dy * t));
                if (d < (std::max)(road.halfWidth, road.startHalfWidth) + road.sidewalk + clearMeters + 4.0)
                {
                    return false;
                }
            }
            for (const auto &node : plan.nodes)
            {
                if (Distance(p, pt, node.location.position) < 20. + clearMeters)
                {
                    return false;
                }
            }
            for (const auto &edge : plan.SurfaceRoutes())
            {
                if (edge.mode != RouteMode::Road || edge.points.size() < 2)
                {
                    continue;
                }
                // Quick bounding skip using edge endpoints & midpoint before segment check.
                const double chord = Distance(p, edge.points.front(), edge.points.back());
                if (Distance(p, pt, edge.points[edge.points.size() / 2]) > chord * .75 + 80.)
                {
                    continue;
                }
                for (size_t ei = 1; ei < edge.points.size(); ++ei)
                {
                    const auto ea = G::ToLocal(result->frame, edge.points[ei - 1], p.radiusMeters);
                    const auto eb = G::ToLocal(result->frame, edge.points[ei], p.radiusMeters);
                    const double dx = eb.x - ea.x, dy = eb.y - ea.y, l2 = dx * dx + dy * dy;
                    const double t = l2 > .01 ? std::clamp(((local.x - ea.x) * dx + (local.y - ea.y) * dy) / l2, 0., 1.) : 0.;
                    if (std::hypot(local.x - (ea.x + dx * t), local.y - (ea.y + dy * t)) < 8.5 + clearMeters)
                    {
                        return false;
                    }
                }
            }
            for (const auto &s : result->structures)
            {
                if (Distance(p, pt, s.frame.origin) < std::hypot(s.sizeMeters.x, s.sizeMeters.y) * .5 + clearMeters + 2.)
                {
                    return false;
                }
            }
            return true;
        };
        const unsigned baseCount = 30u;
        for (unsigned i = 0; i < baseCount; ++i)
        {
            const std::uint64_t h = mix64(chunkSeed + std::uint64_t(i) * 0x9e3779b97f4a7c15ULL);
            const double fx = (double(h & 0xffffu) / 65535. - .5) * 2. * span;
            const double fy = (double((h >> 16) & 0xffffu) / 65535. - .5) * 2. * span;
            auto pt = G::FromLocal(result->frame, {fx, fy, 0.}, p.radiusMeters);
            const auto uv = CubeSphere::Coordinates(key, pt);
            if (uv[0] < .04 || uv[0] > .96 || uv[1] < .04 || uv[1] > .96)
            {
                continue;
            }
            const auto contact = result->TerrainContact(pt);
            if (!contact.land || contact.slope > 0.62)
            {
                continue;
            }
            pt.altitudeMeters = contact.heightMeters;
            if (!clearForScatter(pt, {fx, fy, 0.}, 5.5))
            {
                continue;
            }
            const auto env = plan.terrain.Environment(pt, pt.altitudeMeters, contact.slope);
            if (env.biome == Biome::Ocean)
            {
                continue;
            }
            SurfaceStructure prop;
            prop.id = "wild." + std::to_string(unsigned(key.face)) + "." + std::to_string(key.x) + "." +
                      std::to_string(key.y) + "." + std::to_string(i);
            prop.regionId = "wilderness";
            prop.use = ContentUse::Expedition;
            prop.solid = false;
            prop.appearance = h;
            prop.yaw = (double((h >> 32) & 0xffffu) / 65535.) * 2. * G::Pi;
            const double scaleF = 0.78 + double((h >> 48) & 0xffu) / 255. * 0.55;
            const unsigned roll = unsigned((h >> 56) & 0xffu);
            if (env.biome == Biome::Forest)
            {
                if (roll < 175u)
                {
                    prop.form = ContentForm::Scenery;
                    prop.variant = 33u; // SceneryType::SailTree
                    prop.sizeMeters = {5.5 * scaleF, 5.5 * scaleF, 7.5 * scaleF};
                }
                else if (roll < 225u)
                {
                    prop.form = ContentForm::Reeds;
                    prop.sizeMeters = {4.5 * scaleF, 4.5 * scaleF, 2.4 * scaleF};
                }
                else
                {
                    prop.form = ContentForm::Rock;
                    prop.sizeMeters = {4.2 * scaleF, 4.2 * scaleF, 2.8 * scaleF};
                }
            }
            else if (env.biome == Biome::Grassland)
            {
                if (roll < 115u)
                {
                    prop.form = ContentForm::Scenery;
                    prop.variant = 33u; // SceneryType::SailTree
                    prop.sizeMeters = {4.8 * scaleF, 4.8 * scaleF, 6.4 * scaleF};
                }
                else if (roll < 185u)
                {
                    prop.form = ContentForm::Rock;
                    prop.sizeMeters = {3.8 * scaleF, 4.2 * scaleF, 2.5 * scaleF};
                }
                else if (roll < 225u)
                {
                    prop.form = ContentForm::Scenery;
                    prop.variant = 32u; // SceneryType::PrismBloom
                    prop.sizeMeters = {3.2 * scaleF, 3.2 * scaleF, 2.6 * scaleF};
                }
                else
                {
                    prop.form = ContentForm::Reeds;
                    prop.sizeMeters = {4.0 * scaleF, 4.0 * scaleF, 2.0 * scaleF};
                }
            }
            else if (env.biome == Biome::Desert)
            {
                if (roll < 170u)
                {
                    prop.form = ContentForm::Rock;
                    prop.sizeMeters = {5.5 * scaleF, 5.2 * scaleF, 3.6 * scaleF};
                }
                else
                {
                    prop.form = ContentForm::Scenery;
                    prop.variant = 33u; // desert flora / prop_plant_seira_v4
                    prop.sizeMeters = {3.8 * scaleF, 3.8 * scaleF, 4.0 * scaleF};
                }
            }
            else if (env.biome == Biome::Rocky || env.biome == Biome::Alpine || env.biome == Biome::Ice)
            {
                if (roll < 185u)
                {
                    prop.form = ContentForm::Rock;
                    prop.sizeMeters = {5.8 * scaleF, 5.4 * scaleF, 4.0 * scaleF};
                }
                else
                {
                    prop.form = ContentForm::Scenery;
                    prop.variant = 32u; // SceneryType::PrismBloom
                    prop.sizeMeters = {3.4 * scaleF, 3.4 * scaleF, 4.2 * scaleF};
                }
            }
            else // Coast
            {
                prop.form = roll < 140u ? ContentForm::Reeds : ContentForm::Rock;
                prop.sizeMeters = {4.5 * scaleF, 4.5 * scaleF, 2.4 * scaleF};
            }
            prop.frame = G::Advance(result->frame, fx, fy, p.radiusMeters);
            prop.frame.origin = pt;
            const auto primaryForm = prop.form;
            const auto primaryVar = prop.variant;
            result->structures.push_back(std::move(prop));
            // Natural companion clustering (groves & rock outcrops) so wilderness feels organic, not uniform dots.
            if ((roll & 3u) == 0u && (primaryForm == ContentForm::Rock || primaryForm == ContentForm::Scenery))
            {
                const double cAngle = double((h >> 24) & 0xffu) / 255. * 2. * G::Pi;
                const double cDist = 2.8 + double((h >> 40) & 0xffu) / 255. * 2.2;
                const double cfx = fx + std::cos(cAngle) * cDist;
                const double cfy = fy + std::sin(cAngle) * cDist;
                auto cpt = G::FromLocal(result->frame, {cfx, cfy, 0.}, p.radiusMeters);
                const auto cuv = CubeSphere::Coordinates(key, cpt);
                if (cuv[0] > .04 && cuv[0] < .96 && cuv[1] > .04 && cuv[1] < .96 &&
                    clearForScatter(cpt, {cfx, cfy, 0.}, 2.6))
                {
                    const auto cc = result->TerrainContact(cpt);
                    if (cc.land && cc.slope <= 0.62)
                    {
                        cpt.altitudeMeters = cc.heightMeters;
                        SurfaceStructure comp;
                        comp.id = "wild.c." + std::to_string(unsigned(key.face)) + "." + std::to_string(key.x) + "." +
                                  std::to_string(key.y) + "." + std::to_string(i);
                        comp.regionId = "wilderness";
                        comp.use = ContentUse::Expedition;
                        comp.solid = false;
                        comp.appearance = h ^ 0x55aa33ccULL;
                        comp.yaw = cAngle;
                        comp.form = primaryForm == ContentForm::Rock ? ContentForm::Rock : ContentForm::Reeds;
                        comp.variant = primaryForm == ContentForm::Rock ? primaryVar : 0u;
                        comp.sizeMeters = {3.0 * scaleF, 3.0 * scaleF, 1.9 * scaleF};
                        comp.frame = G::Advance(result->frame, cfx, cfy, p.radiusMeters);
                        comp.frame.origin = cpt;
                        result->structures.push_back(std::move(comp));
                    }
                }
            }
        }
        // Periodic wilderness vignette (~1 in 3 chunks) for rich non-city discovery & flight landmarks.
        if ((chunkSeed % 3u) == 0u)
        {
            const double vx = (double((chunkSeed >> 8) & 0xffu) / 255. - .5) * span;
            const double vy = (double((chunkSeed >> 16) & 0xffu) / 255. - .5) * span;
            auto vpt = G::FromLocal(result->frame, {vx, vy, 0.}, p.radiusMeters);
            const auto vuv = CubeSphere::Coordinates(key, vpt);
            if (vuv[0] < .04 || vuv[0] > .96 || vuv[1] < .04 || vuv[1] > .96)
            {
                return result;
            }
            const auto vc = result->TerrainContact(vpt);
            if (vc.land && vc.slope < 0.38)
            {
                vpt.altitudeMeters = vc.heightMeters;
                if (clearForScatter(vpt, {vx, vy, 0.}, 6.5))
                {
                    const unsigned kind = unsigned((chunkSeed >> 24) % 6u);
                    SurfaceStructure lm;
                    lm.id = "wild.lm." + std::to_string(unsigned(key.face)) + "." + std::to_string(key.x) + "." +
                            std::to_string(key.y);
                    lm.regionId = "wilderness";
                    lm.use = ContentUse::Expedition;
                    lm.solid = false;
                    lm.appearance = chunkSeed;
                    lm.yaw = double((chunkSeed >> 32) & 0xffu) / 255. * 2. * G::Pi;
                    if (kind == 0u)
                    {
                        lm.form = ContentForm::Shelter;
                        lm.sizeMeters = {7.0, 8.0, 4.0};
                    }
                    else if (kind == 1u)
                    {
                        lm.form = ContentForm::Arch;
                        lm.sizeMeters = {9.5, 4.5, 8.5};
                    }
                    else if (kind == 2u)
                    {
                        lm.form = ContentForm::Monolith;
                        lm.sizeMeters = {4.2, 4.2, 9.5};
                    }
                    else if (kind == 3u)
                    {
                        lm.form = ContentForm::Cargo;
                        lm.sizeMeters = {4.2, 3.6, 2.8};
                    }
                    else if (kind == 4u)
                    {
                        lm.form = ContentForm::Scenery;
                        lm.variant = 32u; // PrismBloom mineral/crystal outcrop
                        lm.sizeMeters = {4.8, 4.8, 4.2};
                    }
                    else
                    {
                        lm.form = ContentForm::Rock;
                        lm.sizeMeters = {7.2, 6.8, 4.8};
                    }
                    lm.frame = G::Advance(result->frame, vx, vy, p.radiusMeters);
                    lm.frame.origin = vpt;
                    result->structures.push_back(std::move(lm));
                }
            }
        }
    }
    return result;
}

// ============================================================================
// TerrainStream — worker owns CPU scratch; game/GL/resource registries stay on main
// ============================================================================
struct TerrainStream::Data
{
    struct Job
    {
        ChunkKey key;
        std::shared_ptr<std::atomic_bool> cancel;
    };
    struct Result
    {
        Job job;
        std::shared_ptr<const SurfaceChunk> chunk;
        std::string error;
    };
    mutable std::mutex mutex;
    std::condition_variable changed;
    std::thread worker;
    std::atomic_bool stopping{false};
    std::deque<Job> jobs;
    std::deque<Result> completed;
    std::map<ChunkKey, std::shared_ptr<std::atomic_bool>> pending;
    std::map<ChunkKey, std::shared_ptr<const SurfaceChunk>> resident;
    std::set<ChunkKey> desired;
    std::set<ChunkKey> failed;
    std::shared_ptr<const GeneratedPlanet> prepared, planet;
    std::shared_ptr<const SurfaceSnapshot> published = std::make_shared<SurfaceSnapshot>();
    std::string prepareError;
    StreamStatistics stats;
};
TerrainStream::TerrainStream(StreamSettings s, Builder b)
    : data(std::make_unique<Data>()), settings(s), builder(std::move(b))
{
    settings.Validate();
    Require(bool(builder), "Missing terrain builder");
}
TerrainStream::~TerrainStream()
{
    Close();
}
void TerrainStream::Close()
{
    auto &d = *data;
    d.stopping.store(true);
    {
        std::lock_guard<std::mutex> lock(d.mutex);
        for (auto &entry : d.pending)
        {
            entry.second->store(true);
        }
    }
    d.changed.notify_all();
    if (d.worker.joinable())
    {
        d.worker.join();
    }
    std::lock_guard<std::mutex> lock(d.mutex);
    auto epoch = d.stats.epoch + 1;
    d.jobs.clear();
    d.completed.clear();
    d.pending.clear();
    d.resident.clear();
    d.desired.clear();
    d.failed.clear();
    d.prepared.reset();
    d.planet.reset();
    d.prepareError.clear();
    d.stats = {};
    d.stats.epoch = epoch;
    auto snapshot = std::make_shared<SurfaceSnapshot>();
    snapshot->statistics = d.stats;
    std::atomic_store(&d.published, std::shared_ptr<const SurfaceSnapshot>(snapshot));
}
void TerrainStream::Start(
    std::function<std::shared_ptr<const GeneratedPlanet>(const std::atomic_bool &)> prepare)
{
    Close();
    auto &d = *data;
    d.stopping.store(false);
    d.stats.preparing = true;
    d.worker = std::thread([this, prepare = std::move(prepare)] {
        auto &work = *data;
        std::shared_ptr<const GeneratedPlanet> plan;
        try
        {
            plan = prepare(work.stopping);
            if (work.stopping.load())
            {
                return;
            }
            Require(bool(plan), "Planet preparation returned no world");
            plan->terrain.Planet().Validate();
            {
                std::lock_guard<std::mutex> lock(work.mutex);
                work.prepared = plan;
            }
        }
        catch (const std::exception &error)
        {
            std::lock_guard<std::mutex> lock(work.mutex);
            if (!work.stopping.load())
            {
                work.prepareError = error.what();
            }
            return;
        }
        for (;;)
        {
            Data::Job job;
            {
                std::unique_lock<std::mutex> lock(work.mutex);
                work.changed.wait(lock, [&] { return work.stopping.load() || !work.jobs.empty(); });
                if (work.stopping.load())
                {
                    return;
                }
                job = std::move(work.jobs.front());
                work.jobs.pop_front();
            }
            Data::Result result;
            result.job = job;
            try
            {
                if (!job.cancel->load())
                {
                    result.chunk = builder(*plan, job.key, settings.cells, *job.cancel);
                }
            }
            catch (const std::exception &error)
            {
                result.error = error.what();
            }
            std::unique_lock<std::mutex> lock(work.mutex);
            work.changed.wait(lock, [&] {
                return work.stopping.load() || job.cancel->load() ||
                       work.completed.size() < settings.maxCompleted;
            });
            if (work.stopping.load())
            {
                return;
            }
            if (job.cancel->load())
            {
                ++work.stats.cancelled;
                continue;
            }
            work.completed.push_back(std::move(result));
        }
    });
}
void TerrainStream::Open(PlanetGenerator generator)
{
    Start([generator = std::move(generator)](const std::atomic_bool &cancel) {
        return std::make_shared<GeneratedPlanet>(generator.Generate(&cancel));
    });
}
void TerrainStream::Open(std::shared_ptr<const GeneratedPlanet> planet)
{
    Require(bool(planet), "Cannot stream a null planet");
    Start([planet](const std::atomic_bool &) { return planet; });
}
std::shared_ptr<const SurfaceSnapshot> TerrainStream::Snapshot() const
{
    return std::atomic_load(&data->published);
}
bool TerrainStream::Detailed(const SurfacePoint &point, double radius) const
{
    auto snapshot = Snapshot();
    if (!snapshot->planet || !std::isfinite(radius) || radius < 0 || radius > 256)
    {
        return false;
    }
    const auto &p = snapshot->planet->terrain.Planet();
    std::deque<ChunkKey> pending{CubeSphere::Address(p, point, settings.Level(p))};
    std::set<ChunkKey> visited;
    while (!pending.empty())
    {
        auto key = pending.front();
        pending.pop_front();
        if (!visited.insert(key).second)
        {
            continue;
        }
        if (visited.size() > 1024)
        {
            return false;
        }
        const auto center = CubeSphere::Center(key);
        double bound = 0;
        for (unsigned i = 0; i < 4; ++i)
        {
            bound = (std::max)(bound, Distance(p, center, CubeSphere::Corner(key, i % 2, i / 2)));
        }
        if (Distance(p, point, center) > radius + bound)
        {
            continue;
        }
        if (std::none_of(snapshot->chunks.begin(), snapshot->chunks.end(),
                         [&](const auto &chunk) { return chunk->key == key; }))
        {
            return false;
        }
        for (unsigned i = 0; i < 4; ++i)
        {
            pending.push_back(CubeSphere::Neighbor(key, ChunkEdge(i)));
        }
    }
    return true;
}
bool TerrainStream::FailedAt(const SurfacePoint &point, double radius) const
{
    const auto snapshot = Snapshot();
    if (!snapshot->planet || !std::isfinite(radius) || radius < 0 || radius > 256)
    {
        return false;
    }
    const auto &p = snapshot->planet->terrain.Planet();
    const auto frame = G::Frame(point);
    std::lock_guard<std::mutex> lock(data->mutex);
    for (unsigned i = 0; i < 9; ++i)
    {
        auto sample = i == 0 ? point
                             : G::Advance(frame, radius * std::cos((i - 1) * G::Pi / 4),
                                          radius * std::sin((i - 1) * G::Pi / 4), p.radiusMeters)
                                   .origin;
        if (data->failed.count(CubeSphere::Address(p, sample, settings.Level(p))))
        {
            return true;
        }
    }
    return false;
}
void TerrainStream::Update(const TangentFrame &focus, Vector3d velocity,
                           std::optional<SurfacePoint> destination, std::optional<SurfaceView> view)
{
    G::Validate(focus);
    if (destination)
    {
        G::Validate(*destination);
    }
    if (view)
    {
        G::Validate(view->center);
        Require(std::isfinite(view->radiusMeters) && view->radiusMeters > 0 && view->radiusMeters <= 512,
                "Invalid camera ground coverage");
    }
    Require(std::isfinite(Length(velocity)), "Invalid streaming velocity");
    auto &d = *data;
    // Only this main-thread method mutates retained chunks and publishes snapshots.
    {
        std::lock_guard<std::mutex> lock(d.mutex);
        if (d.prepared)
        {
            d.planet = std::move(d.prepared);
            d.stats.preparing = false;
        }
        if (!d.prepareError.empty())
        {
            d.stats.error = d.prepareError;
            d.stats.preparing = false;
        }
        unsigned published = 0;
        while (!d.completed.empty() && published < settings.publishPerUpdate)
        {
            auto result = std::move(d.completed.front());
            d.completed.pop_front();
            auto pending = d.pending.find(result.job.key);
            bool current = pending != d.pending.end() && pending->second == result.job.cancel;
            if (current)
            {
                d.pending.erase(pending);
            }
            if (!current || result.job.cancel->load() || !d.desired.count(result.job.key))
            {
                ++d.stats.discarded;
                continue;
            }
            if (!result.error.empty())
            {
                d.stats.error = result.error;
                d.failed.insert(result.job.key);
                continue;
            }
            if (!result.chunk || !(result.chunk->key == result.job.key) ||
                result.chunk->cells != settings.cells ||
                result.chunk->vertices.size() != std::size_t(settings.cells + 1) * (settings.cells + 1))
            {
                d.stats.error = "Invalid worker terrain publication";
                d.failed.insert(result.job.key);
                continue;
            }
            d.resident[result.job.key] = std::move(result.chunk);
            ++d.stats.generated;
            ++d.stats.revision;
            ++published;
        }
    }
    if (d.planet)
    {
        const auto &p = d.planet->terrain.Planet();
        auto level = settings.Level(p);
        double speed = std::hypot(velocity.x, velocity.y),
               ahead = (std::min)(settings.maxPredictionMeters, speed * settings.predictionSeconds);
        auto lead = speed > .001 ? G::Advance(focus, velocity.x / speed * ahead, velocity.y / speed * ahead,
                                              p.radiusMeters)
                                       .origin
                                 : focus.origin;
        struct Candidate
        {
            ChunkKey key;
            double priority;
        };
        std::vector<Candidate> candidates;
        std::set<ChunkKey> visited;
        std::deque<ChunkKey> search;
        auto enqueue = [&](ChunkKey key) {
            if (visited.insert(key).second)
            {
                search.push_back(std::move(key));
            }
        };
        enqueue(CubeSphere::Address(p, focus.origin, level));
        enqueue(CubeSphere::Address(p, lead, level));
        if (view)
        {
            enqueue(CubeSphere::Address(p, view->center, level));
        }
        if (destination)
        {
            enqueue(CubeSphere::Address(p, *destination, level));
        }
        while (!search.empty() && visited.size() <= 1024)
        {
            auto key = search.front();
            search.pop_front();
            auto center = CubeSphere::Center(key);
            double bound = 0;
            for (unsigned i = 0; i < 4; ++i)
            {
                bound = (std::max)(bound, Distance(p, center, CubeSphere::Corner(key, i % 2, i / 2)));
            }
            double here = Distance(p, focus.origin, center), there = Distance(p, lead, center);
            double remote =
                destination ? Distance(p, *destination, center) : std::numeric_limits<double>::infinity();
            const double visible =
                view ? Distance(p, view->center, center) : std::numeric_limits<double>::infinity();
            if ((std::min)({here, there, remote}) > settings.loadRadiusMeters + bound &&
                (!view || visible > view->radiusMeters + bound))
            {
                continue;
            }
            candidates.push_back(
                {key, (std::min)({here, visible, there + settings.loadRadiusMeters * .35, remote})});
            for (unsigned edge = 0; edge < 4; ++edge)
            {
                enqueue(CubeSphere::Neighbor(key, ChunkEdge(edge)));
            }
        }
        std::sort(candidates.begin(), candidates.end(), [](const auto &a, const auto &b) {
            return a.priority != b.priority ? a.priority < b.priority : a.key < b.key;
        });
        if (candidates.size() > settings.maxResident)
        {
            candidates.resize(settings.maxResident);
        }
        d.desired.clear();
        for (const auto &candidate : candidates)
        {
            d.desired.insert(candidate.key);
        }
        std::lock_guard<std::mutex> lock(d.mutex);
        for (auto it = d.failed.begin(); it != d.failed.end();)
        {
            if (!d.desired.count(*it))
            {
                it = d.failed.erase(it);
            }
            else
            {
                ++it;
            }
        }
        for (auto it = d.pending.begin(); it != d.pending.end();)
        {
            if (!d.desired.count(it->first))
            {
                it->second->store(true);
                it = d.pending.erase(it);
            }
            else
            {
                ++it;
            }
        }
        d.jobs.erase(
            std::remove_if(d.jobs.begin(), d.jobs.end(), [](const auto &job) { return job.cancel->load(); }),
            d.jobs.end());
        for (const auto &candidate : candidates)
        {
            if (d.pending.size() >= settings.maxQueued)
            {
                break;
            }
            if (d.resident.count(candidate.key) || d.pending.count(candidate.key) ||
                d.failed.count(candidate.key))
            {
                continue;
            }
            auto cancel = std::make_shared<std::atomic_bool>(false);
            d.pending[candidate.key] = cancel;
            d.jobs.push_back({candidate.key, cancel});
        }
        std::map<ChunkKey, double> priorities;
        for (const auto &candidate : candidates)
        {
            priorities.emplace(candidate.key, candidate.priority);
        }
        std::sort(d.jobs.begin(), d.jobs.end(), [&](const auto &a, const auto &b) {
            double x = priorities.at(a.key), y = priorities.at(b.key);
            return x != y ? x < y : a.key < b.key;
        });
        std::size_t bytes = 0;
        for (const auto &entry : d.resident)
        {
            bytes += entry.second->Bytes();
        }
        for (auto it = d.resident.begin(); it != d.resident.end();)
        {
            auto center = it->second->frame.origin;
            if ((std::min)({Distance(p, focus.origin, center), Distance(p, lead, center),
                            destination ? Distance(p, *destination, center)
                                        : std::numeric_limits<double>::infinity(),
                            view ? (std::max)(0., Distance(p, view->center, center) - view->radiusMeters)
                                 : std::numeric_limits<double>::infinity()}) >
                settings.retainRadiusMeters + it->second->radiusMeters)
            {
                bytes -= it->second->Bytes();
                it = d.resident.erase(it);
                ++d.stats.evicted;
                ++d.stats.revision;
            }
            else
            {
                ++it;
            }
        }
        while (d.resident.size() > settings.maxResident || bytes > settings.memoryBudgetBytes)
        {
            auto far = d.resident.begin();
            double farthest = -1;
            for (auto it = d.resident.begin(); it != d.resident.end(); ++it)
            {
                double distance =
                    (std::min)({Distance(p, focus.origin, it->second->frame.origin),
                                destination ? Distance(p, *destination, it->second->frame.origin)
                                            : std::numeric_limits<double>::infinity(),
                                view ? Distance(p, view->center, it->second->frame.origin)
                                     : std::numeric_limits<double>::infinity()});
                if (distance > farthest)
                {
                    farthest = distance;
                    far = it;
                }
            }
            bytes -= far->second->Bytes();
            d.resident.erase(far);
            ++d.stats.evicted;
            ++d.stats.revision;
        }
        d.stats.bytes = bytes;
        d.stats.resident = d.resident.size();
    }
    auto snapshot = std::make_shared<SurfaceSnapshot>();
    snapshot->planet = d.planet;
    if (d.planet)
    {
        snapshot->chunkLevel = settings.Level(d.planet->terrain.Planet());
        snapshot->hasChunkLevel = true;
    }
    snapshot->chunks.reserve(d.resident.size());
    snapshot->chunkLookup.reserve(d.resident.size());
    for (const auto &entry : d.resident)
    {
        const std::size_t idx = snapshot->chunks.size();
        snapshot->chunks.push_back(entry.second);
        snapshot->chunkLookup.push_back(
            {CubeSphere::PackCell(entry.first.face, entry.first.x, entry.first.y), idx});
    }
    std::sort(snapshot->chunkLookup.begin(), snapshot->chunkLookup.end(),
              [](const auto &a, const auto &b) { return a.cell < b.cell; });
    {
        std::lock_guard<std::mutex> lock(d.mutex);
        d.stats.queued = d.pending.size();
        d.stats.completed = d.completed.size();
        snapshot->statistics = d.stats;
    }
    std::atomic_store(&d.published, std::shared_ptr<const SurfaceSnapshot>(snapshot));
    d.changed.notify_all();
}
GroundContact TerrainStream::Contact(const SurfaceSnapshot &snapshot, const SurfacePoint &point) const
{
    G::Validate(point);
    Require(bool(snapshot.planet), "Surface world is not ready");
    const std::uint8_t level =
        snapshot.hasChunkLevel ? snapshot.chunkLevel : settings.Level(snapshot.planet->terrain.Planet());
    if (!snapshot.chunkLookup.empty())
    {
        const std::uint64_t cell = CubeSphere::FastCell(point, level);
        auto found = std::lower_bound(snapshot.chunkLookup.begin(), snapshot.chunkLookup.end(), cell,
                                      [](const auto &entry, std::uint64_t value) { return entry.cell < value; });
        if (found != snapshot.chunkLookup.end() && found->cell == cell)
        {
            return snapshot.chunks[found->index]->Contact(point);
        }
        return FieldContact(snapshot.planet->terrain, point);
    }
    auto key = CubeSphere::Address(snapshot.planet->terrain.Planet(), point, level);
    auto found = std::lower_bound(snapshot.chunks.begin(), snapshot.chunks.end(), key,
                                  [](const auto &chunk, const auto &value) { return chunk->key < value; });
    if (found != snapshot.chunks.end() && (*found)->key == key)
    {
        return (*found)->Contact(point);
    }
    return FieldContact(snapshot.planet->terrain, point);
}
GroundContact TerrainStream::Contact(const SurfacePoint &point) const
{
    auto snapshot = Snapshot();
    return Contact(*snapshot, point);
}
bool TerrainStream::RoadWallBlocked(const SurfaceSnapshot &snapshot, const SurfacePoint &point,
                                    double radiusMeters) const
{
    if (!snapshot.planet)
    {
        return false;
    }
    const std::uint8_t level =
        snapshot.hasChunkLevel ? snapshot.chunkLevel : settings.Level(snapshot.planet->terrain.Planet());
    if (!snapshot.chunkLookup.empty())
    {
        const std::uint64_t cell = CubeSphere::FastCell(point, level);
        auto found = std::lower_bound(snapshot.chunkLookup.begin(), snapshot.chunkLookup.end(), cell,
                                      [](const auto &entry, std::uint64_t value) { return entry.cell < value; });
        if (found != snapshot.chunkLookup.end() && found->cell == cell)
        {
            return snapshot.chunks[found->index]->RoadWallBlocked(point, radiusMeters);
        }
        return false;
    }
    auto key = CubeSphere::Address(snapshot.planet->terrain.Planet(), point, level);
    auto found = std::lower_bound(snapshot.chunks.begin(), snapshot.chunks.end(), key,
                                  [](const auto &chunk, const auto &value) { return chunk->key < value; });
    if (found != snapshot.chunks.end() && (*found)->key == key)
    {
        return (*found)->RoadWallBlocked(point, radiusMeters);
    }
    return false;
}
bool TerrainStream::InUnderpassAirVolume(const SurfaceSnapshot &snapshot, const SurfacePoint &point) const
{
    if (!snapshot.planet)
    {
        return false;
    }
    const std::uint8_t level =
        snapshot.hasChunkLevel ? snapshot.chunkLevel : settings.Level(snapshot.planet->terrain.Planet());
    if (!snapshot.chunkLookup.empty())
    {
        const std::uint64_t cell = CubeSphere::FastCell(point, level);
        auto found = std::lower_bound(snapshot.chunkLookup.begin(), snapshot.chunkLookup.end(), cell,
                                      [](const auto &entry, std::uint64_t value) { return entry.cell < value; });
        if (found != snapshot.chunkLookup.end() && found->cell == cell)
        {
            return snapshot.chunks[found->index]->InUnderpassAirVolume(point);
        }
        return false;
    }
    auto key = CubeSphere::Address(snapshot.planet->terrain.Planet(), point, level);
    auto found = std::lower_bound(snapshot.chunks.begin(), snapshot.chunks.end(), key,
                                  [](const auto &chunk, const auto &value) { return chunk->key < value; });
    if (found != snapshot.chunks.end() && (*found)->key == key)
    {
        return (*found)->InUnderpassAirVolume(point);
    }
    return false;
}

// ============================================================================
// SurfaceSession — travel never waits on a detailed chunk and never wraps a rectangle
// ============================================================================
SurfaceSession::SurfaceSession(PlanetDefinition p, SurfacePoint spawn, StreamSettings settings)
    : planet(std::move(p)), pose(G::Frame(spawn)), origin(pose), stream(settings)
{
    planet.Validate();
}
void SurfaceSession::Start(PlanetGenerator generator)
{
    Require(generator.Planet().SameWorld(planet), "Session generator belongs to another world");
    contentCollision.Clear();
    stream.Open(std::move(generator));
}
void SurfaceSession::Start(std::shared_ptr<const GeneratedPlanet> plan)
{
    Require(plan && plan->terrain.Planet().SameWorld(planet), "Session world mismatch");
    contentCollision.Clear();
    stream.Open(std::move(plan));
}
void SurfaceSession::Stop()
{
    stream.Close();
    contentCollision.Clear();
}
bool SurfaceSession::Ready() const
{
    auto snapshot = stream.Snapshot();
    return snapshot->planet && snapshot->planet->terrain.Planet().SameWorld(planet);
}
void SurfaceSession::Update(Vector3d velocity, std::optional<SurfacePoint> destination, bool airborne,
                            std::optional<SurfaceView> view)
{
    stream.Update(pose, velocity, destination, view);
    if (Ready() && !airborne)
    {
        const auto c = stream.Contact(pose.origin);
        pose.origin.altitudeMeters = c.land ? c.heightMeters : (std::max)(PlanetTerrain::SeaLevelMeters, c.heightMeters);
        // Also provides a tiny CPU-only object fallback before a detailed render chunk is published.
        auto body = pose.origin;
        body.altitudeMeters += .45;
        contentCollision.Blocked(*stream.Snapshot()->planet, body, .32, true);
    }
}
Vector3d SurfaceSession::Local(const SurfacePoint &point) const
{
    return G::ToLocal(origin, point, planet.radiusMeters);
}
SurfacePoint SurfaceSession::PointAt(double x, double y) const
{
    return G::FromLocal(origin, {x, y, 0}, planet.radiusMeters);
}
GroundContact SurfaceSession::ContactAt(double x, double y) const
{
    auto point = PointAt(x, y);
    point.altitudeMeters = pose.origin.altitudeMeters;
    return stream.Contact(point);
}
bool SurfaceSession::Blocked(double x, double y, bool hovering, double overrideRadius) const
{
    auto snapshot = stream.Snapshot();
    if (!snapshot->planet || !snapshot->planet->terrain.Planet().SameWorld(planet))
    {
        return true;
    }
    auto point = PointAt(x, y);
    point.altitudeMeters = pose.origin.altitudeMeters;
    const double radius = overrideRadius > 0. ? overrideRadius : (hovering ? .65 : .32);
    if (exclusionZone && exclusionZone(*snapshot->planet, point, radius + 1.0))
    {
        return true;
    }
    if (dynamicObstacle && dynamicObstacle(point, radius, hovering))
    {
        return true;
    }
    if (stream.RoadWallBlocked(*snapshot, point, radius))
    {
        return true;
    }
    const auto contact = stream.Contact(*snapshot, point);
    const auto curLocal = Local(pose.origin);
    const double horizDist = std::hypot(x - curLocal.x, y - curLocal.y);
    if (horizDist <= 3.5 && std::abs(contact.heightMeters - pose.origin.altitudeMeters) > 1.05)
    {
        return true;
    }
    point.altitudeMeters = (contact.land ? contact.heightMeters : (std::max)(PlanetTerrain::SeaLevelMeters, contact.heightMeters)) + .45;
    return (!contact.land && !hovering) || (contact.land && contact.slope > (hovering ? .35 : .65)) ||
           contentCollision.Blocked(*snapshot->planet, point, radius, true);
}
bool SurfaceSession::AirClear(const SurfacePoint &base, double radius, double height) const
{
    G::Validate(base);
    Require(std::isfinite(radius) && radius > 0 && radius <= 16 && std::isfinite(height) && height > 0 &&
                height <= 16,
            "Invalid flight hull");
    if (!Ready())
    {
        return false;
    }
    const auto snap = stream.Snapshot();
    if (!snap || !snap->planet)
    {
        return false;
    }
    const auto centerGround = stream.Contact(*snap, base);
    const double centerFloor =
        centerGround.land ? centerGround.heightMeters : (std::max)(PlanetTerrain::SeaLevelMeters, centerGround.heightMeters);
    if (base.altitudeMeters + .05 < centerFloor)
    {
        return false;
    }
    const double centerAgl = base.altitudeMeters - centerFloor;
    if (exclusionZone && centerAgl < 55.)
    {
        if (exclusionZone(*snap->planet, base, radius + 2.0))
        {
            return false;
        }
    }
    if (centerAgl <= 16. && stream.RoadWallBlocked(*snap, base, radius))
        return false;
    const auto frame = G::Frame(base);
    // Terrain or a raised deck at the edge of the hull may be higher than the ground below its center.
    for (unsigned i = 0; i < 16; ++i)
    {
        const double angle = i * G::Pi / 8;
        const auto p = G::FromLocal(frame, {radius * std::cos(angle), radius * std::sin(angle), 0}, planet.radiusMeters);
        const auto ground = stream.Contact(*snap, p);
        if (base.altitudeMeters + .05 < (std::max)(PlanetTerrain::SeaLevelMeters, ground.heightMeters))
            return false;
    }
    auto center = base;
    center.altitudeMeters += height / 2;
    return !contentCollision.Blocked(*snap->planet, center, radius, true, height / 2);
}
bool SurfaceSession::Fly(Vector3d delta, double radius, double height,
                         const std::function<bool(const SurfacePoint &)> &occupied)
{
    const double length = std::sqrt(G::Dot(delta, delta));
    Require(std::isfinite(length) && length <= 4096, "Invalid flight sweep");
    // Takeoff, descent and flight across a ridge use the same swept footprint resolution.
    const unsigned steps = (std::max)(1u, unsigned(std::ceil(length / .65)));
    const double sx = delta.x / steps, sy = delta.y / steps, sz = delta.z / steps;
    auto tryFly = [&](double dx, double dy, double dz, TangentFrame &out) -> bool {
        if (dx * dx + dy * dy + dz * dz < 1e-12) return false;
        out = G::Advance(pose, dx, dy, planet.radiusMeters);
        out.origin.altitudeMeters = pose.origin.altitudeMeters + dz;
        return AirClear(out.origin, radius, height) && (!occupied || !occupied(out.origin));
    };
    bool complete = true;
    for (unsigned i = 0; i < steps; ++i)
    {
        TangentFrame next;
        if (tryFly(sx, sy, sz, next))
        {
            pose = next;
            continue;
        }
        complete = false;
        // Slide smoothly along unblocked 3D axes when grazing cliffs, buildings, ground, or ceiling.
        if (tryFly(sx, sy, 0., next) || tryFly(sx, 0., sz, next) || tryFly(0., sy, sz, next) ||
            tryFly(sx, 0., 0., next) || tryFly(0., sy, 0., next) || tryFly(0., 0., sz, next))
        {
            pose = next;
            continue;
        }
        break;
    }
    return complete;
}
void SurfaceSession::Move(double x, double y, bool hovering, double overrideRadius)
{
    Require(std::isfinite(x) && std::isfinite(y) && std::hypot(x, y) <= 4096,
            "Invalid surface movement sweep");
    if (!Ready())
    {
        return;
    }
    auto snapshot = stream.Snapshot();
    if (!snapshot || !snapshot->planet)
    {
        return;
    }
    // Small object sweeps with smooth tangential wall-sliding; zero tunnelling through props,
    // retaining walls, buildings, or sudden cliff/viaduct drop-offs.
    const double radius = overrideRadius > 0. ? overrideRadius : (hovering ? .65 : .32);
    const double totalLen = std::hypot(x, y);
    unsigned steps = (std::max)(1u, unsigned(std::ceil(totalLen / .4)));
    const double stepX = x / steps, stepY = y / steps;
    const double stepLen = std::hypot(stepX, stepY);
    auto tryStep = [&](double dx, double dy, TangentFrame &out) -> bool {
        out = G::Advance(pose, dx, dy, planet.radiusMeters);
        out.origin.altitudeMeters = pose.origin.altitudeMeters;
        if (exclusionZone && exclusionZone(*snapshot->planet, out.origin, radius + 1.0)) return false;
        if (dynamicObstacle && dynamicObstacle(out.origin, radius, hovering)) return false;
        if (stream.RoadWallBlocked(*snapshot, out.origin, radius)) return false;
        const auto contact = stream.Contact(*snapshot, out.origin);
        const double nextHeight =
            contact.land ? contact.heightMeters : (std::max)(PlanetTerrain::SeaLevelMeters, contact.heightMeters);
        if (std::abs(nextHeight - pose.origin.altitudeMeters) > .78) return false;
        auto body = out.origin;
        body.altitudeMeters = nextHeight + .45;
        if ((!contact.land && !hovering) || (contact.land && contact.slope > (hovering ? .35 : .65)) ||
            contentCollision.Blocked(*snapshot->planet, body, radius, true))
            return false;
        out.origin.altitudeMeters = nextHeight;
        return true;
    };
    const double baseAngle = stepLen > 1e-9 ? std::atan2(stepY, stepX) : 0.;
    constexpr double kSlideAngles[] = {.26, -.26, .52, -.52, .79, -.79, 1.05, -1.05, 1.26, -1.26, 1.43, -1.43};
    for (unsigned step = 0; step < steps; ++step)
    {
        TangentFrame next;
        if (tryStep(stepX, stepY, next))
        {
            pose = next;
            continue;
        }
        if (stepLen < 1e-6)
        {
            break;
        }
        // Tangential wall slide: project intended step onto the best clear forward-hemisphere direction.
        bool slid = false;
        double bestProj = 0.;
        TangentFrame bestNext{};
        for (double off : kSlideAngles)
        {
            const double ang = baseAngle + off;
            const double ux = std::cos(ang), uy = std::sin(ang);
            const double proj = stepX * ux + stepY * uy;
            if (proj <= stepLen * .08 || proj <= bestProj) continue;
            TangentFrame cand;
            if (tryStep(ux * proj, uy * proj, cand))
            {
                bestProj = proj;
                bestNext = cand;
                slid = true;
            }
        }
        if (slid)
        {
            pose = bestNext;
        }
        else
        {
            break;
        }
    }
}
bool SurfaceSession::Relocate(const SurfacePoint &point, double clearance, double searchRadius)
{
    G::Validate(point);
    Require(std::isfinite(clearance) && clearance >= 0 && clearance <= 4 && std::isfinite(searchRadius) &&
                searchRadius >= 0 && searchRadius <= 32,
            "Invalid surface landing search");
    if (!Ready())
    {
        return false;
    }
    auto snapshot = stream.Snapshot();
    auto plan = snapshot->planet;
    auto frame = G::Frame(point);
    unsigned rings = unsigned(std::ceil(searchRadius));
    for (unsigned ring = 0; ring <= rings; ++ring)
    {
        for (unsigned step = 0; step < (ring == 0 ? 1u : 8u); ++step)
        {
            double angle = step * G::Pi / 4;
            double distance = (std::min)(double(ring), searchRadius);
            auto candidate = G::Advance(frame, distance * std::cos(angle), distance * std::sin(angle),
                                        planet.radiusMeters);
            candidate.origin.altitudeMeters = point.altitudeMeters;
            if (exclusionZone && exclusionZone(*plan, candidate.origin, clearance + 1.0))
            {
                continue;
            }
            auto contact = stream.Contact(*snapshot, candidate.origin);
            candidate.origin.altitudeMeters = contact.heightMeters;
            if (!contact.land || contact.slope > .45 ||
                stream.RoadWallBlocked(*snapshot, candidate.origin, clearance))
            {
                continue;
            }
            auto body = candidate.origin;
            body.altitudeMeters = contact.heightMeters + .45;
            if (contentCollision.Blocked(*plan, body, clearance, true))
            {
                continue;
            }
            pose = origin = candidate;
            stream.Update(pose);
            return true;
        }
    }
    return false;
}
bool SurfaceSession::LandingClear(const SurfacePoint &point, double clearance) const
{
    if (!std::isfinite(clearance) || clearance < 0 || clearance > 4)
    {
        return false;
    }
    auto snapshot = stream.Snapshot();
    if (!snapshot->planet || !snapshot->planet->terrain.Planet().SameWorld(planet))
    {
        return false;
    }
    if (exclusionZone && exclusionZone(*snapshot->planet, point, clearance + 1.0))
    {
        return false;
    }
    const auto contact = stream.Contact(*snapshot, point);
    if (!contact.land || contact.slope > .3)
    {
        return false;
    }
    auto grounded = point;
    grounded.altitudeMeters = contact.heightMeters;
    if ((dynamicObstacle && dynamicObstacle(grounded, clearance, false)) ||
        stream.RoadWallBlocked(*snapshot, grounded, clearance))
    {
        return false;
    }
    auto body = grounded;
    body.altitudeMeters = contact.heightMeters + .45;
    return !contentCollision.Blocked(*snapshot->planet, body, clearance, true);
}
bool SurfaceSession::ContentBlocked(const SurfacePoint &point, double clearance) const
{
    if (!std::isfinite(clearance) || clearance < 0 || clearance > 4)
    {
        return true;
    }
    auto snapshot = stream.Snapshot();
    if (!snapshot->planet || !snapshot->planet->terrain.Planet().SameWorld(planet))
    {
        return true;
    }
    if (exclusionZone && exclusionZone(*snapshot->planet, point, clearance + 1.0))
    {
        return true;
    }
    const auto contact = stream.Contact(*snapshot, point);
    auto body = point;
    body.altitudeMeters = contact.heightMeters + .45;
    return !contact.land || contentCollision.Blocked(*snapshot->planet, body, clearance, true);
}
bool SurfaceSession::LandingClearIsolated(const SurfacePoint &point, double clearance,
                                          ContentCollision &isolatedCache) const
{
    if (!std::isfinite(clearance) || clearance < 0 || clearance > 4)
    {
        return false;
    }
    auto snapshot = stream.Snapshot();
    if (!snapshot->planet || !snapshot->planet->terrain.Planet().SameWorld(planet))
    {
        return false;
    }
    if (exclusionZone && exclusionZone(*snapshot->planet, point, clearance + 1.5))
    {
        return false;
    }
    if (stream.RoadWallBlocked(*snapshot, point, clearance))
    {
        return false;
    }
    const auto contact = stream.Contact(*snapshot, point);
    auto body = point;
    body.altitudeMeters = contact.heightMeters + .45;
    return contact.land && contact.slope <= .3 &&
           !isolatedCache.Blocked(*snapshot->planet, body, clearance, true);
}
bool SurfaceSession::ShotBlocked(const SurfacePoint &point, double clearance) const
{
    auto snapshot = stream.Snapshot();
    if (!snapshot->planet || !snapshot->planet->terrain.Planet().SameWorld(planet))
    {
        return false;
    }
    if (stream.RoadWallBlocked(*snapshot, point, clearance))
    {
        return true;
    }
    if (contentCollision.Blocked(*snapshot->planet, point, clearance, true))
    {
        return true;
    }
    // Bullets flying inside an underpass/ramp air corridor are below surface terrain but NOT inside ground.
    if (stream.InUnderpassAirVolume(*snapshot, point))
    {
        return false;
    }
    return point.altitudeMeters <= stream.Contact(*snapshot, point).heightMeters + .03;
}
bool SurfaceSession::RestorePose(const TangentFrame &savedPose, const TangentFrame &savedOrigin,
                                 bool hovering)
{
    G::Validate(savedPose);
    G::Validate(savedOrigin);
    if (!Ready() ||
        Distance(planet, savedPose.origin, savedOrigin.origin) >
            (std::max)(stream.Settings().originRadiusMeters, 384.) + 2 ||
        std::fabs(savedPose.origin.altitudeMeters - savedOrigin.origin.altitudeMeters) > 130)
    {
        return false;
    }
    auto snapshot = stream.Snapshot();
    const auto contact = stream.Contact(*snapshot, savedPose.origin);
    auto body = savedPose.origin;
    body.altitudeMeters = contact.heightMeters + .45;
    if ((!contact.land && !hovering) || (contact.land && contact.slope > (hovering ? .35 : .65)) ||
        contentCollision.Blocked(*snapshot->planet, body, hovering ? .65 : .32, true))
    {
        return false;
    }
    pose = savedPose;
    origin = savedOrigin;
    stream.Update(pose);
    return true;
}
std::optional<TangentFrame> SurfaceSession::Rebase(bool airborne)
{
    const double horizLimit = airborne ? (std::max)(stream.Settings().originRadiusMeters, 384.)
                                       : stream.Settings().originRadiusMeters;
    const double vertLimit = airborne ? 128. : 64.;
    if (Distance(planet, pose.origin, origin.origin) < horizLimit &&
        std::fabs(pose.origin.altitudeMeters - origin.origin.altitudeMeters) < vertLimit)
    {
        return std::nullopt;
    }
    auto old = origin;
    origin = pose;
    return old;
}
WorldLocation SurfaceSession::Location() const
{
    WorldLocation location;
    location.planetId = planet.id;
    location.planetSeed = planet.seed;
    location.generatorVersion = planet.generatorVersion;
    location.regionId = "overworld";
    location.position = pose.origin;
    auto snapshot = stream.Snapshot();
    if (!snapshot->planet)
    {
        return location;
    }
    for (const auto &site : snapshot->planet->terrain.Districts())
    {
        if (G::Distance(planet.radiusMeters, pose.origin, site.frame.origin) < 85.)
        {
            location.regionId = site.regionId;
            return location;
        }
    }
    auto key = CubeSphere::Address(planet, pose.origin, stream.Settings().Level(planet));
    for (auto index : snapshot->planet->RegionsInChunk(key))
    {
        const auto &r = snapshot->planet->regions[index];
        if (r.center.space != SpaceKind::Surface)
        {
            continue;
        }
        auto local = G::ToLocal(r.frame, pose.origin, planet.radiusMeters);
        bool positive = false, negative = false;
        for (std::size_t i = 0; i < r.footprint.size(); ++i)
        {
            auto a = r.footprint[i], b = r.footprint[(i + 1) % r.footprint.size()];
            const double cross = (b.x - a.x) * (local.y - a.y) - (b.y - a.y) * (local.x - a.x);
            positive |= cross > 1.e-9;
            negative |= cross < -1.e-9;
            if (positive && negative)
            {
                break;
            }
        }
        if (!(positive && negative))
        {
            location.regionId = r.definition.id;
            break;
        }
    }
    return location;
}
} // namespace world
