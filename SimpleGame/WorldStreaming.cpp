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
                        intersections.capacity() * sizeof(SurfaceIntersection) +
                        structures.capacity() * sizeof(SurfaceStructure) +
                        contactRoads.capacity() * sizeof(RoadContactSegment) + traversalPads.capacity() * sizeof(Vector3d);
    for (const auto &road : roads)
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
    // Actor contact follows the same road plane as the rendered module, not the
    // lower/interpolated terrain beneath it. This also supports the authored 14.5cm curb.
    if (!contactRoads.empty())
    {
        const auto local = G::ToLocal(frame, point, planetRadiusMeters);
        double best = std::numeric_limits<double>::max();
        for (const auto &road : contactRoads)
        {
            const double dx = road.b.x-road.a.x, dy = road.b.y-road.a.y;
            const double length2 = dx*dx+dy*dy;
            if (length2 < .01) continue;
            const double t = std::clamp(((local.x-road.a.x)*dx+(local.y-road.a.y)*dy)/length2, 0., 1.);
            const double ox = local.x-road.a.x-dx*t, oy = local.y-road.a.y-dy*t;
            const double lateral = std::hypot(ox,oy);
            const double width = road.startHalfWidth+(road.halfWidth-road.startHalfWidth)*t;
            if (lateral > width+road.sidewalk || lateral >= best) continue;
            const auto floorPoint = G::FromLocal(frame, {road.a.x+dx*t, road.a.y+dy*t,
                                                 road.a.z+(road.b.z-road.a.z)*t}, planetRadiusMeters);
            if (road.layered && point.altitudeMeters+1.0 < floorPoint.altitudeMeters) continue;
            if (road.layered && floorPoint.altitudeMeters + 1.25 < result.heightMeters &&
                point.altitudeMeters > floorPoint.altitudeMeters + .65)
                continue;
            const double floor = floorPoint.altitudeMeters + .004 +
                                 (road.sidewalk > 1.2 && lateral > width ? .145 : 0.);
            if (road.layered || floor >= result.heightMeters)
            {
                result.heightMeters = floor;
                result.slope = std::abs(road.b.z - road.a.z) / std::sqrt(length2);
            }
            best = lateral;
        }
    }
    for (const auto &junction : intersections)
    {
        if (junction.control == IntersectionControl::GradeSeparated ||
            G::Distance(planetRadiusMeters, point, junction.center) >= junction.radiusMeters)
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
        result.heightMeters = (std::max)(result.heightMeters, junction.center.altitudeMeters + .015);
        result.slope = (std::min)(result.slope, .10);
        break;
    }
    if (!traversalPads.empty())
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
    result.land = result.heightMeters >= PlanetTerrain::SeaLevelMeters;
    return result;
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
            auto biome = plan.terrain.Environment(point, contact.heightMeters, contact.slope).biome;
            result->vertices.push_back({point, contact.normal, biome});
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
    if (plan.layoutRevision >= 5)
    {
        for (const auto &region : plan.regions)
        {
            if (region.center.space != SpaceKind::Surface)
            {
                continue;
            }
            if (region.definition.kind == RegionKind::Settlement)
            {
                double clipRadius = (std::max)(160., region.boundingRadiusMeters * .66);
                if (plan.cityCores)
                {
                    if (const auto *core = plan.cityCores->Find(region.definition.id);
                        core && (!core->lots.empty() || !core->roads.empty()))
                    {
                        clipRadius = (std::max)(clipRadius, core->radiusMeters + 100.);
                    }
                }
                if (Distance(p, center, region.center.position) <= clipRadius + result->radiusMeters + 24.)
                {
                    settlementClips.push_back(
                        {region.center.position.normal,
                         std::cos((std::max)(10., clipRadius - 6.) / p.radiusMeters)});
                }
            }
            else if (region.definition.kind == RegionKind::Outlaw ||
                     region.definition.kind == RegionKind::AncientRuins ||
                     region.definition.kind == RegionKind::Wilderness)
            {
                // Unpaved wild/ruin/outlaw camps: terminate paved intercity highways cleanly outside
                // the camp perimeter instead of slicing through ruins or barricades at acute angles.
                constexpr double kCampClearMeters = 26.;
                if (Distance(p, center, region.access.position) <= kCampClearMeters + result->radiusMeters + 24.)
                {
                    settlementClips.push_back(
                        {region.access.position.normal, std::cos(kCampClearMeters / p.radiusMeters)});
                }
            }
        }
        // Trim incoming highway ribbons cleanly at every non-settlement paved junction/roundabout rim
        // so converging rural roads never stab/cross each other at acute V-angles.
        for (std::size_t nIdx = 0; nIdx < plan.nodes.size(); ++nIdx)
        {
            const auto &node = plan.nodes[nIdx];
            if (Distance(p, center, node.location.position) > result->radiusMeters + 24.)
            {
                continue;
            }
            unsigned roadDeg = 0;
            for (const auto &edge : plan.connections)
            {
                if (edge.mode == RouteMode::Road && (edge.from == nIdx || edge.to == nIdx))
                {
                    ++roadDeg;
                }
            }
            if (roadDeg >= 2)
            {
                bool alreadyClipped = false;
                for (const auto &clip : settlementClips)
                {
                    if (G::Dot(node.location.position.normal, clip.normal) > clip.cosInner)
                    {
                        alreadyClipped = true;
                        break;
                    }
                }
                if (!alreadyClipped)
                {
                    settlementClips.push_back(
                        {node.location.position.normal, std::cos(6.8 / p.radiusMeters)});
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
        return false;
    };
    auto makeHighwayRibbon = [&]() {
        RoadRibbon r;
        if (plan.layoutRevision >= 5)
        {
            r.widthMeters = 9.0;
            r.sidewalkMeters = .85;
            r.lanes = 2;
            r.kind = StreetKind::Surface;
        }
        return r;
    };
    std::size_t roadPoints = 0;
    for (const auto &edge : plan.connections)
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
        if (plan.layoutRevision >= 5 && edge.from < plan.nodes.size() && edge.to < plan.nodes.size() &&
            plan.nodes[edge.from].regionId == plan.nodes[edge.to].regionId)
        {
            const auto &reg = plan.Region(plan.nodes[edge.from].regionId);
            if (reg.definition.kind == RegionKind::Settlement && reg.center.space == SpaceKind::Surface)
            {
                continue;
            }
        }
        RoadRibbon ribbon = makeHighwayRibbon();
        auto flush = [&] {
            if (ribbon.points.size() > 1)
            {
                result->roads.push_back(std::move(ribbon));
                ribbon = makeHighwayRibbon();
            }
        };
        for (std::size_t i = 1; i < edge.points.size(); ++i)
        {
            auto a = edge.points[i - 1], b = edge.points[i];
            double length = Distance(p, a, b);
            if (length < .01)
            {
                continue;
            }
            auto middle = G::Unit(Add(a.normal, b.normal));
            double cap = (length * .5 + result->radiusMeters + 8) / p.radiusMeters;
            if (cap < G::Pi && G::Dot(center.normal, middle) < std::cos(cap))
            {
                flush();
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
                if (!(CubeSphere::Address(p, midpoint, key.level) == key) || insideBuiltCity(midpoint))
                {
                    flush();
                    continue;
                }
                if (roadPoints + (ribbon.points.empty() ? 2u : 1u) > 1024)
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
        if (roadPoints >= 1024)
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
    // CQ-04B (Rev 5+): Emit clean circular roundabout pads at non-settlement paved highway junctions
    // (outposts/mines/relays) matching the 6.8m ribbon trim so converging highways join smoothly at any angle.
    if (plan.layoutRevision >= 5 && !plan.nodes.empty())
    {
        for (std::size_t nIdx = 0; nIdx < plan.nodes.size(); ++nIdx)
        {
            const auto &node = plan.nodes[nIdx];
            if (!(CubeSphere::Address(p, node.location.position, key.level) == key))
            {
                continue;
            }
            bool insideSettlementOrWildCamp = false;
            for (const auto &region : plan.regions)
            {
                if (region.center.space != SpaceKind::Surface)
                {
                    continue;
                }
                if (region.definition.kind == RegionKind::Settlement)
                {
                    double clipR = (std::max)(160., region.boundingRadiusMeters * .66);
                    if (plan.cityCores)
                    {
                        if (const auto *core = plan.cityCores->Find(region.definition.id);
                            core && (!core->lots.empty() || !core->roads.empty()))
                        {
                            clipR = (std::max)(clipR, core->radiusMeters + 100.);
                        }
                    }
                    if (Distance(p, node.location.position, region.center.position) < clipR - 6.)
                    {
                        insideSettlementOrWildCamp = true;
                        break;
                    }
                }
                else if ((region.definition.kind == RegionKind::Outlaw ||
                          region.definition.kind == RegionKind::AncientRuins ||
                          region.definition.kind == RegionKind::Wilderness) &&
                         Distance(p, node.location.position, region.access.position) < 26.)
                {
                    insideSettlementOrWildCamp = true;
                    break;
                }
            }
            if (insideSettlementOrWildCamp)
            {
                continue;
            }
            unsigned roadDeg = 0;
            for (const auto &edge : plan.connections)
            {
                if (edge.mode == RouteMode::Road && (edge.from == nIdx || edge.to == nIdx))
                {
                    ++roadDeg;
                }
            }
            if (roadDeg >= 2 && !node.relay)
            {
                SurfaceIntersection inter;
                inter.id = WorldIdentity::ContentKey(p, node.regionId, "hwy.inter." + std::to_string(nIdx));
                inter.regionId = node.regionId;
                inter.center = node.location.position;
                inter.center.altitudeMeters = plan.terrain.Height(inter.center);
                inter.frame = G::Frame(inter.center);
                inter.control = IntersectionControl::Roundabout;
                inter.radiusMeters = 12.5;
                inter.islandRadiusMeters = 4.2;
                inter.maxLanes = 2;
                inter.arms = (std::min)(4u, roadDeg);
                result->intersections.push_back(std::move(inter));
            }
        }
    }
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
    for (auto &junction : result->intersections)
    {
        if (junction.control == IntersectionControl::GradeSeparated)
            continue;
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
    }
    for (auto &road : result->roads)
    {
        if (road.kind != StreetKind::Surface && road.kind != StreetKind::Taper &&
            road.kind != StreetKind::RingRoad && road.kind != StreetKind::PedestrianPlaza)
            continue;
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
            point.altitudeMeters = (std::max)(point.altitudeMeters, floor + .05);
            for (const auto &junction : result->intersections)
            {
                if (junction.control == IntersectionControl::GradeSeparated) continue;
                const double d = G::Distance(p.radiusMeters, point, junction.center) - junction.radiusMeters;
                if (d >= -1. && d < 8.)
                {
                    const double blend = std::clamp((8. - d) / 8., 0., 1.);
                    point.altitudeMeters += (junction.center.altitudeMeters - point.altitudeMeters) * blend;
                    break;
                }
            }
        }
    }
    for (const auto &relay : plan.relays)
        if (G::Distance(p.radiusMeters,result->frame.origin,relay.Position()) <= result->radiusMeters+4.)
            result->traversalPads.push_back(G::ToLocal(result->frame,relay.Position(),p.radiusMeters));
    for (const auto &road : result->roads)
    {
        if (road.kind == StreetKind::PedestrianPlaza) continue;
        for (size_t i = 1; i < road.points.size(); ++i)
        {
            const auto a = G::ToLocal(result->frame, road.points[i-1], p.radiusMeters);
            const auto b = G::ToLocal(result->frame, road.points[i], p.radiusMeters);
            const bool layered = road.kind == StreetKind::Elevated || road.kind == StreetKind::ElevatedRamp ||
                                 road.kind == StreetKind::Underpass || road.kind == StreetKind::UnderpassRamp ||
                                 road.kind == StreetKind::Bridge;
            result->contactRoads.push_back({a,b,road.widthMeters*.5,road.sidewalkMeters,
                road.startWidthMeters > 0 ? road.startWidthMeters*.5 : road.widthMeters*.5, layered});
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
        pose.origin.altitudeMeters =
            (std::max)(PlanetTerrain::SeaLevelMeters, stream.Contact(pose.origin).heightMeters);
        // Also provides a tiny CPU-only object fallback before a detailed render chunk is published.
        contentCollision.Blocked(*stream.Snapshot()->planet, pose.origin, .32);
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
    return stream.Contact(PointAt(x, y));
}
bool SurfaceSession::Blocked(double x, double y, bool hovering) const
{
    auto snapshot = stream.Snapshot();
    if (!snapshot->planet || !snapshot->planet->terrain.Planet().SameWorld(planet))
    {
        return true;
    }
    auto point = PointAt(x, y);
    point.altitudeMeters = pose.origin.altitudeMeters;
    const auto contact = stream.Contact(*snapshot, point);
    point.altitudeMeters = (std::max)(PlanetTerrain::SeaLevelMeters, contact.heightMeters) + .45;
    return (!contact.land && !hovering) || (contact.land && contact.slope > (hovering ? .35 : .65)) ||
           contentCollision.Blocked(*snapshot->planet, point, hovering ? .65 : .32, true);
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
    const auto frame = G::Frame(base);
    for (unsigned i = 0; i <= 8; ++i)
    {
        const double angle = i * G::Pi / 4;
        const double r = i == 8 ? 0 : radius;
        const auto p =
            G::FromLocal(frame, {r * std::cos(angle), r * std::sin(angle), 0}, planet.radiusMeters);
        const auto ground = stream.Contact(p);
        if (base.altitudeMeters + .05 < (std::max)(PlanetTerrain::SeaLevelMeters, ground.heightMeters))
        {
            return false;
        }
    }
    auto center = base;
    center.altitudeMeters += height / 2;
    return !contentCollision.Blocked(*stream.Snapshot()->planet, center, radius, true, height / 2);
}
bool SurfaceSession::Fly(Vector3d delta, double radius, double height,
                         const std::function<bool(const SurfacePoint &)> &occupied)
{
    const double length = std::sqrt(G::Dot(delta, delta));
    Require(std::isfinite(length) && length <= 4096, "Invalid flight sweep");
    const unsigned steps = (std::max)(1u, unsigned(std::ceil(length / .4)));
    bool complete = true;
    for (unsigned i = 0; i < steps; ++i)
    {
        auto next = G::Advance(pose, delta.x / steps, delta.y / steps, planet.radiusMeters);
        next.origin.altitudeMeters = pose.origin.altitudeMeters + delta.z / steps;
        if (!AirClear(next.origin, radius, height) || (occupied && occupied(next.origin)))
        {
            complete = false;
            break;
        }
        pose = next;
    }
    return complete;
}
void SurfaceSession::Move(double x, double y, bool hovering)
{
    Require(std::isfinite(x) && std::isfinite(y) && std::hypot(x, y) <= 4096,
            "Invalid surface movement sweep");
    if (!Ready())
    {
        return;
    }
    // Small object sweeps complement the existing local sliding solver; no tunnelling through props.
    unsigned steps = (std::max)(1u, unsigned(std::ceil(std::hypot(x, y) / .4)));
    for (unsigned step = 0; step < steps; ++step)
    {
        auto next = G::Advance(pose, x / steps, y / steps, planet.radiusMeters);
        auto contact = stream.Contact(next.origin);
        auto body = next.origin;
        body.altitudeMeters = (std::max)(PlanetTerrain::SeaLevelMeters, contact.heightMeters) + .45;
        if ((!contact.land && !hovering) || (contact.land && contact.slope > (hovering ? .35 : .65)) ||
            contentCollision.Blocked(*stream.Snapshot()->planet, body, hovering ? .65 : .32, true))
        {
            break;
        }
        next.origin.altitudeMeters = (std::max)(PlanetTerrain::SeaLevelMeters, contact.heightMeters);
        pose = next;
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
    auto plan = stream.Snapshot()->planet;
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
            auto contact = stream.Contact(candidate.origin);
            if (!contact.land || contact.slope > .3 ||
                contentCollision.Blocked(*plan, candidate.origin, clearance))
            {
                continue;
            }
            candidate.origin.altitudeMeters = contact.heightMeters;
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
    const auto contact = stream.Contact(*snapshot, point);
    return contact.land && contact.slope <= .3 &&
           !contentCollision.Blocked(*snapshot->planet, point, clearance);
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
    const auto contact = stream.Contact(*snapshot, point);
    return contact.land && contact.slope <= .3 &&
           !isolatedCache.Blocked(*snapshot->planet, point, clearance);
}
bool SurfaceSession::ShotBlocked(const SurfacePoint &point, double clearance) const
{
    auto snapshot = stream.Snapshot();
    if (!snapshot->planet || !snapshot->planet->terrain.Planet().SameWorld(planet))
    {
        return false;
    }
    return point.altitudeMeters <= stream.Contact(*snapshot, point).heightMeters + .03 ||
           contentCollision.Blocked(*snapshot->planet, point, clearance, true);
}
bool SurfaceSession::RestorePose(const TangentFrame &savedPose, const TangentFrame &savedOrigin,
                                 bool hovering)
{
    G::Validate(savedPose);
    G::Validate(savedOrigin);
    if (!Ready() ||
        Distance(planet, savedPose.origin, savedOrigin.origin) > stream.Settings().originRadiusMeters + 2 ||
        std::fabs(savedPose.origin.altitudeMeters - savedOrigin.origin.altitudeMeters) > 66)
    {
        return false;
    }
    const auto contact = stream.Contact(savedPose.origin);
    if ((!contact.land && !hovering) || (contact.land && contact.slope > (hovering ? .35 : .65)) ||
        contentCollision.Blocked(*stream.Snapshot()->planet, savedPose.origin, hovering ? .65 : .32))
    {
        return false;
    }
    pose = savedPose;
    origin = savedOrigin;
    stream.Update(pose);
    return true;
}
std::optional<TangentFrame> SurfaceSession::Rebase()
{
    if (Distance(planet, pose.origin, origin.origin) < stream.Settings().originRadiusMeters &&
        std::fabs(pose.origin.altitudeMeters - origin.origin.altitudeMeters) < 64)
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
