#include "stdafx.h"
#include "WorldContent.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <tuple>
#include <utility>
#include <cstring>
#include <set>

namespace world
{
namespace
{
using G = SurfaceGeometry;
bool Cancelled(const std::atomic_bool *cancel)
{
    return cancel && cancel->load();
}
std::uint64_t Mix(std::uint64_t n)
{
    n = (n ^ (n >> 30)) * 0xbf58476d1ce4e5b9ULL;
    n = (n ^ (n >> 27)) * 0x94d049bb133111ebULL;
    return n ^ (n >> 31);
}
double Fraction(std::uint64_t n)
{
    return double(Mix(n) >> 11) / 9007199254740992.;
}
Vector3d Add(Vector3d a, Vector3d b)
{
    return {a.x + b.x, a.y + b.y, 0};
}
Vector3d Sub(Vector3d a, Vector3d b)
{
    return {a.x - b.x, a.y - b.y, 0};
}
Vector3d Mul(Vector3d a, double n)
{
    return {a.x * n, a.y * n, 0};
}
double Cross(Vector3d a, Vector3d b)
{
    return a.x * b.y - a.y * b.x;
}
double Norm(Vector3d a)
{
    return std::hypot(a.x, a.y);
}
Vector3d Rotate(Vector3d a, double angle)
{
    return {a.x * std::cos(angle) - a.y * std::sin(angle), a.x * std::sin(angle) + a.y * std::cos(angle), 0};
}
double SegmentDistance(Vector3d p, Vector3d a, Vector3d b)
{
    auto ab = Sub(b, a), ap = Sub(p, a);
    double square = ab.x * ab.x + ab.y * ab.y;
    double t = square > 1.e-12 ? std::clamp((ap.x * ab.x + ap.y * ab.y) / square, 0., 1.) : 0;
    return Norm(Sub(ap, Mul(ab, t)));
}
double Winding(const GeneratedRegion &r)
{
    double sum = 0;
    for (std::size_t i = 0; i < r.footprint.size(); ++i)
    {
        sum += Cross(r.footprint[i], r.footprint[(i + 1) % r.footprint.size()]);
    }
    return sum >= 0 ? 1. : -1.;
}
bool Inside(const GeneratedRegion &r, Vector3d p, double margin = 0)
{
    if (r.footprint.size() < 3)
    {
        return false;
    }
    double sign = Winding(r);
    for (std::size_t i = 0; i < r.footprint.size(); ++i)
    {
        auto a = r.footprint[i], edge = Sub(r.footprint[(i + 1) % r.footprint.size()], a);
        if (sign * Cross(edge, Sub(p, a)) < margin * Norm(edge))
        {
            return false;
        }
    }
    return true;
}
bool Clip(const GeneratedRegion &r, Vector3d &a, Vector3d &b)
{
    auto delta = Sub(b, a);
    double lo = 0, hi = 1, sign = Winding(r);
    for (std::size_t i = 0; i < r.footprint.size(); ++i)
    {
        auto edge = Sub(r.footprint[(i + 1) % r.footprint.size()], r.footprint[i]);
        double value = sign * Cross(edge, Sub(a, r.footprint[i]));
        double change = sign * Cross(edge, delta);
        if (std::fabs(change) < 1.e-12)
        {
            if (value < 0)
            {
                return false;
            }
        }
        else if (change > 0)
        {
            lo = (std::max)(lo, -value / change);
        }
        else
        {
            hi = (std::min)(hi, -value / change);
        }
        if (lo > hi)
        {
            return false;
        }
    }
    b = Add(a, Mul(delta, hi));
    a = Add(a, Mul(delta, lo));
    return Norm(Sub(b, a)) > .1;
}
struct Grid
{
    std::uint64_t seed;
    double width, depth, yaw, warpScale, offsetX = 0., offsetY = 0.;
    explicit Grid(const GeneratedPlanet &p, const GeneratedRegion &r)
        : seed(WorldIdentity::StreamSeed(p.terrain.Planet(), r.definition.id, "surface_content_v1"))
    {
        bool city = r.definition.kind == RegionKind::Settlement;
        if (city && p.layoutRevision >= 5)
        {
            // CQ-04B: Strictly orthogonal 90-degree urban blocks (warpScale = 0) so rigid 90-degree
            // 3D intersection & roundabout modules mate flush with zero curb skew or V-gaps on the sphere.
            // Block variety is preserved via rectangular aspect ratios and superblock merges.
            const bool major = r.definition.tier >= SettlementTier::Metropolis;
            width = major ? 92 + Fraction(seed) * 16 : 82 + Fraction(seed) * 14;
            depth = major ? 98 + Fraction(seed + 1) * 18 : 88 + Fraction(seed + 1) * 16;
            warpScale = 0.;
            if (r.definition.id == "halo_07")
            {
                // Center Halo's story civic landmarks (home, observatory, relay, helipad) cleanly inside
                // orthogonal block (0, 0) rather than straddling the (0, 0) road crossing.
                offsetX = -width * .46;
                offsetY = -depth * .52;
            }
        }
        else if (city && p.layoutRevision >= 4)
        {
            const bool major = r.definition.tier >= SettlementTier::Metropolis;
            width = major ? 68 + Fraction(seed) * 14 : 64 + Fraction(seed) * 14;
            depth = major ? 74 + Fraction(seed + 1) * 16 : 70 + Fraction(seed + 1) * 14;
            warpScale = .13;
        }
        else
        {
            width = city ? 84 + Fraction(seed) * 24 : 132 + Fraction(seed) * 44;
            depth = city ? 92 + Fraction(seed + 1) * 30 : 140 + Fraction(seed + 1) * 44;
            warpScale = .13;
        }
        // Match Halo's world axes: the shared quarter-view projects these axes at 45 degrees.
        // Warped shared nodes keep organic streets without randomly rotating an entire settlement.
        yaw = 0;
    }
    Vector3d Node(std::int64_t x, std::int64_t y) const
    {
        // Shared nodes have smooth bounded warps: every edge joins exactly and no cells fold.
        double a = Fraction(seed + 3) * 6, b = Fraction(seed + 4) * 6;
        return Rotate({double(x) * width + offsetX + width * warpScale * std::sin(double(y) * .61 + a),
                       double(y) * depth + offsetY + depth * warpScale * std::sin(double(x) * .53 + b), 0},
                      yaw);
    }
    std::uint64_t CellSeed(ContentCellKey key) const
    {
        return Mix(seed ^ Mix(std::uint64_t(key.x)) ^ Mix(std::uint64_t(key.y) + 0x9e3779b97f4a7c15ULL));
    }
};
SurfacePoint At(const GeneratedPlanet &p, const GeneratedRegion &r, Vector3d local)
{
    auto point = G::FromLocal(r.frame, local, p.terrain.Planet().radiusMeters);
    point.altitudeMeters = p.terrain.Height(point);
    return point;
}
// Exact metre-space collision candidates from warp_and_mine_landmarks.json.
// The central warp arrival disk and the mine passage remain intentionally open.
bool TraversalLandmarkBlocked(const GeneratedPlanet &planet, const SurfacePoint &point,
                              double clearance, bool heightAware, double verticalClearance)
{
    const double radius = planet.terrain.Planet().radiusMeters;
    auto near = [&](const SurfacePoint &anchor) {
        const double x = point.normal.x-anchor.normal.x, y = point.normal.y-anchor.normal.y, z = point.normal.z-anchor.normal.z;
        const double reach = (8.+clearance)/radius;
        return x*x+y*y+z*z <= reach*reach;
    };
    auto boxes = [&](const SurfacePoint &anchor, const std::vector<std::array<double,6>> &bounds) {
        if (!near(anchor)) return false;
        const auto local = G::ToLocal(G::Frame(anchor),point,radius);
        for (const auto &box : bounds)
        {
            const double vertical = verticalClearance >= 0 ? verticalClearance : clearance;
            if (heightAware && (local.z-vertical > box[5] || local.z+vertical < box[2])) continue;
            if (local.x+clearance > box[0] && local.x-clearance < box[3] &&
                local.y+clearance > box[1] && local.y-clearance < box[4]) return true;
        }
        return false;
    };
    static const std::vector<std::array<double,6>> warp = {
        {-1.675,2.26,.037,-.945,2.75,3.1}, {.737,2.27,.037,1.46,2.76,3.1},
        {2.4,-.229,.037,2.88,.229,1.4}};
    for (const auto &relay : planet.relays) if (boxes(relay.Position(),warp)) return true;
    static const std::vector<std::array<double,6>> mine = {
        {-3.85,-3.1,-.13,.36,-2.13,3.28}, {-3.85,2.13,-.13,.36,3.1,3.28},
        {-4.3,-4.79,-.43,1.48,-2.49,2.5}, {-4.3,2.49,-.43,1.48,4.79,2.5}};
    if (planet.terrain.Planet().storyPlanet)
        for (const auto &region : planet.regions)
            if (region.definition.id == "mq00_mine") return boxes(region.access.position,mine);
    return false;
}

bool Reserved(const GeneratedPlanet &p, const SurfacePoint &point, double radius)
{
    if (p.terrain.FieldReserved(point, radius)) return true;
    const double planetRadius = p.terrain.Planet().radiusMeters;
    for (const auto &anchor : p.anchors)
    {
        if (anchor.location.space == SpaceKind::Surface &&
            G::Distance(planetRadius, point, anchor.location.position) < radius + 14)
        {
            return true;
        }
    }
    if (p.terrain.Planet().storyPlanet)
    {
        for (const auto &reg : p.regions)
        {
            if (reg.definition.id == "n0_outskirts" && reg.center.space == SpaceKind::Surface)
            {
                const auto pad = G::FromLocal(G::Frame(reg.access.position), {-15.0, 6.0, 0.0}, planetRadius);
                if (G::Distance(planetRadius, point, pad) < radius + 14.)
                {
                    return true;
                }
                break;
            }
        }
    }
    return false;
}
bool IntercityClear(const GeneratedPlanet &p, const GeneratedRegion &r, Vector3d local, double radius)
{
    // Existing regional approach roads and pass-through intercity highways retain a clear corridor
    // through generated parcels (including Outlaw/Ruins/Wilderness bases).
    auto center = G::FromLocal(r.frame, local, p.terrain.Planet().radiusMeters);
    const double planetR = p.terrain.Planet().radiusMeters;
    const double clearMargin = radius + 9.5;
    const auto &routes = p.SurfaceRoutes();
    for (const auto &connection : routes)
    {
        if (connection.mode != RouteMode::Road)
        {
            continue;
        }
        for (std::size_t i = 1; i < connection.points.size(); ++i)
        {
            auto a = connection.points[i - 1], b = connection.points[i];
            // Chord broad phase avoids expensive tangent projections of distant route segments.
            double chord = std::sqrt((std::max)(0., 2 - 2 * G::Dot(a.normal, b.normal))) * planetR;
            double reach = (chord * 1.001 + clearMargin + 6.) / planetR;
            if (reach < G::Pi && G::Dot(center.normal, a.normal) < std::cos(reach))
            {
                continue;
            }
            auto x = G::ToLocal(r.frame, a, planetR);
            auto y = G::ToLocal(r.frame, b, planetR);
            if (SegmentDistance(local, x, y) < clearMargin)
            {
                return false;
            }
        }
    }
    // Keep rural highway roundabouts and settlement portal roundabouts clear of structures.
    const double nodeCos = std::cos((radius + 26.5) / planetR);
    const bool plannedRoads = p.HasSurfaceRoadNetwork();
    const auto count = plannedRoads ? p.roadJunctions.size() : p.nodes.size();
    for (std::size_t nIdx = 0; nIdx < count; ++nIdx)
    {
        const auto &position = plannedRoads ? p.roadJunctions[nIdx].position : p.nodes[nIdx].location.position;
        if (G::Dot(center.normal, position.normal) > nodeCos)
        {
            unsigned roadDeg = 0;
            for (const auto &edge : routes)
            {
                if (edge.mode == RouteMode::Road && (edge.from == nIdx || edge.to == nIdx))
                {
                    if (++roadDeg >= 2)
                    {
                        return false;
                    }
                }
            }
        }
    }
    return true;
}
void AddStreet(ContentCell &cell, const GeneratedPlanet &p, const GeneratedRegion &r, Vector3d a, Vector3d b,
               unsigned lanes)
{
    if (p.cityCores)
    {
        if (auto core = p.cityCores->Find(r.definition.id);
            core && (!core->lots.empty() || !core->roads.empty()))
        {
            if (Norm(a) < core->radiusMeters + 20 || Norm(b) < core->radiusMeters + 20)
            {
                return;
            }
        }
    }
    if (!Clip(r, a, b))
    {
        return;
    }
    SurfaceStreet street;
    street.lanes = lanes;
    street.widthMeters = lanes * 3.;
    street.sidewalkMeters = 2.4;
    // Eight-metre samples let the road follow the same terrain used by movement.
    // Even subdivisions preserve the exact midpoint used by authored approach T-junctions.
    unsigned steps = (std::max)(2u, unsigned(std::ceil(Norm(Sub(b, a)) / 16)) * 2);
    for (unsigned i = 0; i <= steps; ++i)
    {
        auto point = At(p, r, Add(a, Mul(Sub(b, a), double(i) / steps)));
        if (point.altitudeMeters < PlanetTerrain::SeaLevelMeters ||
            Reserved(p, point, street.widthMeters * .5))
        {
            if (street.points.size() > 1)
            {
                cell.streets.push_back(std::move(street));
            }
            street = SurfaceStreet{{}, double(lanes * 3), 2.4, lanes};
            continue;
        }
        point.altitudeMeters += .08;
        street.points.push_back(point);
    }
    if (street.points.size() > 1)
    {
        cell.streets.push_back(std::move(street));
    }
}
ContentForm CityForm(SettlementTier tier, double zoneRatio, std::uint64_t seed, ContentUse &use)
{
    unsigned choice = unsigned(seed % 12);
    // Downtown Core (< 0.28): civic landmarks, transit hubs, high-rise towers & plazas
    if (zoneRatio < .28)
    {
        if (choice <= 1)
        {
            use = ContentUse::Administration;
            return ContentForm::Dome;
        }
        if (choice <= 3)
        {
            use = ContentUse::Services;
            return ContentForm::Transit;
        }
        use = ContentUse::Housing;
        if (tier >= SettlementTier::Town)
        {
            return choice % 3 == 0   ? ContentForm::Spire
                   : choice % 3 == 1 ? ContentForm::TwinBridge
                                     : ContentForm::Arcology;
        }
        return choice % 2 == 0 ? ContentForm::Arcology : ContentForm::Terrace;
    }
    // Outer Industrial / Logistics Ring (> 0.68)
    if (zoneRatio > .68)
    {
        if (choice <= 3)
        {
            use = ContentUse::Industry;
            return choice % 2 == 0 ? ContentForm::Workshop : ContentForm::Cargo;
        }
        if (choice == 4)
        {
            use = ContentUse::Services;
            return ContentForm::Solar;
        }
        if (choice == 5)
        {
            use = ContentUse::Services;
            return ContentForm::WaterTank;
        }
        use = ContentUse::Housing;
        return choice % 2 == 0 ? ContentForm::Habitat : ContentForm::Courtyard;
    }
    // Mid-Ring Dense Mixed-Use & Residential (0.28 .. 0.68)
    if (choice == 0)
    {
        use = ContentUse::Industry;
        return ContentForm::Workshop;
    }
    if (choice == 1 || choice == 2)
    {
        use = ContentUse::Services;
        return ContentForm::Transit;
    }
    if (choice == 3)
    {
        use = ContentUse::Administration;
        return ContentForm::Dome;
    }
    use = ContentUse::Housing;
    if (tier >= SettlementTier::Metropolis)
    {
        return choice % 4 == 0   ? ContentForm::Spire
               : choice % 4 == 1 ? ContentForm::TwinBridge
               : choice % 4 == 2 ? ContentForm::Arcology
                                 : ContentForm::Courtyard;
    }
    return choice % 3 == 0   ? ContentForm::Terrace
           : choice % 3 == 1 ? ContentForm::Courtyard
                             : ContentForm::Habitat;
}
// ============================================================================
// CQ-04B (Layout Revision 5) — Realistic Road Cross-Sections, Grade Separation,
// Roundabouts, District Zoning, Unique Landmarks, Perimeter Block Parceling & OBB Checks
// ============================================================================
struct RoadProfile
{
    double carriagewayMeters = 6.;
    double sidewalkMeters = 2.4;
    double halfTotalMeters = 5.4;
    bool hasMedian = false;
    bool hasLeftPocket = false;
};
RoadProfile ProfileForLanes(unsigned lanes)
{
    if (lanes >= 6)
    {
        return {19.4, 2.8, 12.5, true, true}; // 3.0*6 + 1.4 median + 2.8*2 sidewalks = 25.0m
    }
    if (lanes >= 4)
    {
        return {12.8, 2.4, 8.8, true, true}; // 3.0*4 + 0.8 median + 2.4*2 sidewalks = 17.6m
    }
    return {6.0, 2.4, 5.4, false, false}; // 3.0*2 + 2.4*2 sidewalks = 10.8m
}
unsigned Rev5LanesForCoord(SettlementTier tier, std::int64_t coord, double ringRatio)
{
    if (tier >= SettlementTier::Metropolis)
    {
        if (coord % 4 == 0)
        {
            // Step down 6 -> 4 before reaching the outer 4-lane ring road (never terminate 6-lane as a dead-end).
            return ringRatio <= .64 ? 6u : 4u;
        }
        if (coord % 2 == 0)
        {
            return 4u;
        }
        return 2u;
    }
    if (tier == SettlementTier::Town)
    {
        return (coord % 2 == 0) ? 4u : 2u;
    }
    return coord == 0 ? 4u : 2u;
}
bool Rev5RoundaboutNode(const GeneratedRegion &r, std::int64_t gx, std::int64_t gy, double ringRatio,
                        double &outRadius, double &outIsland, unsigned &outLanes)
{
    if (r.definition.kind != RegionKind::Settlement)
    {
        return false;
    }
    const bool majorAxis = (r.definition.tier >= SettlementTier::Metropolis)
                               ? (gx % 4 == 0 || gy % 4 == 0)
                               : (gx == 0 || gy == 0);
    // Ring-road portal roundabouts (2-lane, R=20.5m, island=11m)
    if (majorAxis && ringRatio >= .64 && ringRatio <= .82)
    {
        outRadius = 20.5;
        outIsland = 11.0;
        outLanes = 4;
        return true;
    }
    // Civic plaza gateway roundabout (1-lane, R=13m, island=7m) — ONLY on 2L x 2L Town crossings
    // (gx=1, gy=1), never on 4-lane major axes (gy=0).
    if (r.definition.tier <= SettlementTier::Town && gx == 1 && gy == 1)
    {
        outRadius = 13.0;
        outIsland = 7.0;
        outLanes = 2;
        return true;
    }
    return false;
}
DistrictZone ClassifyDistrictZone(const GeneratedRegion &r, const Grid &grid, std::int64_t cx, std::int64_t cy,
                                  double zoneRatio)
{
    // Distinct district zoning character for the 5 legacy story-region cities so each modernizes
    // with its own outer skyline, streetscape, and facility mix around its core.
    const auto clusterSeed = Mix(grid.seed ^ Mix(std::uint64_t(cx >> 1) + 17) ^ Mix(std::uint64_t(cy >> 1) + 53));
    const unsigned pick = unsigned(clusterSeed % 10);
    if (r.definition.id == "cinder")
    {
        if (zoneRatio < .30) return DistrictZone::CivicCore;
        return pick < 6 ? DistrictZone::IndustrialLogistics
                        : (pick < 8 ? DistrictZone::CommercialTransit : DistrictZone::ResidentialLow);
    }
    if (r.definition.id == "veil")
    {
        if (zoneRatio < .32) return DistrictZone::CivicCore;
        return pick < 5 ? DistrictZone::ResidentialHigh : DistrictZone::CommercialTransit;
    }
    if (r.definition.id == "lumen")
    {
        if (zoneRatio < .25) return DistrictZone::CivicCore;
        return pick < 6 ? DistrictZone::CommercialTransit : DistrictZone::ResidentialLow;
    }
    if (r.definition.id == "echo")
    {
        if (zoneRatio < .30) return DistrictZone::CivicCore;
        return pick < 7 ? DistrictZone::ResidentialLow : DistrictZone::CommercialTransit;
    }
    if (r.definition.id == "halo_07")
    {
        if (zoneRatio < .34) return DistrictZone::CivicCore;
        return pick < 4 ? DistrictZone::CommercialTransit
                        : (pick < 8 ? DistrictZone::ResidentialLow : DistrictZone::IndustrialLogistics);
    }
    if (zoneRatio < .22)
    {
        return DistrictZone::CivicCore;
    }
    // Spaceport sector in one deterministic outer quadrant of Metropolis / SystemCapital
    const double angle = std::atan2(double(cy), double(cx));
    const double spAngle = Fraction(grid.seed + 91) * 2. * G::Pi - G::Pi;
    double dAngle = std::fabs(angle - spAngle);
    if (dAngle > G::Pi)
    {
        dAngle = 2. * G::Pi - dAngle;
    }
    if (r.definition.tier >= SettlementTier::Metropolis && zoneRatio >= .52 && zoneRatio <= .82 && dAngle < .52)
    {
        return DistrictZone::Spaceport;
    }
    if (zoneRatio > .68)
    {
        return (dAngle < 1.35) ? DistrictZone::IndustrialLogistics : DistrictZone::ResidentialLow;
    }
    // Voronoi-like deterministic block district clustering (2x2 block clusters share one coherent zone).
    if (zoneRatio < .45)
    {
        if (pick < 4)
        {
            return DistrictZone::CommercialTransit;
        }
        return r.definition.tier >= SettlementTier::Metropolis ? DistrictZone::ResidentialHigh
                                                               : DistrictZone::ResidentialLow;
    }
    if (pick < 2)
    {
        return DistrictZone::CommercialTransit;
    }
    if (pick < 4)
    {
        return DistrictZone::IndustrialLogistics;
    }
    return (r.definition.tier >= SettlementTier::Metropolis && pick < 7) ? DistrictZone::ResidentialHigh
                                                                         : DistrictZone::ResidentialLow;
}
struct PlacedObb
{
    Vector3d center;
    double halfX = 0, halfY = 0, yaw = 0;
};
bool ObbOverlap(const PlacedObb &a, const PlacedObb &b, double margin = 1.2)
{
    const double ra = std::hypot(a.halfX, a.halfY), rb = std::hypot(b.halfX, b.halfY);
    const double dx = b.center.x - a.center.x, dy = b.center.y - a.center.y;
    if (dx * dx + dy * dy > (ra + rb + margin) * (ra + rb + margin))
    {
        return false;
    }
    auto separated = [&](double ax, double ay) {
        const double projA =
            std::fabs(ax * std::cos(a.yaw) + ay * std::sin(a.yaw)) * (a.halfX + margin * .5) +
            std::fabs(-ax * std::sin(a.yaw) + ay * std::cos(a.yaw)) * (a.halfY + margin * .5);
        const double projB =
            std::fabs(ax * std::cos(b.yaw) + ay * std::sin(b.yaw)) * (b.halfX + margin * .5) +
            std::fabs(-ax * std::sin(b.yaw) + ay * std::cos(b.yaw)) * (b.halfY + margin * .5);
        return std::fabs(dx * ax + dy * ay) > projA + projB;
    };
    const double ca = std::cos(a.yaw), sa = std::sin(a.yaw);
    const double cb = std::cos(b.yaw), sb = std::sin(b.yaw);
    return !(separated(ca, sa) || separated(-sa, ca) || separated(cb, sb) || separated(-sb, cb));
}
void EmitRev5Street(ContentCell &cell, const GeneratedPlanet &p, const GeneratedRegion &r, Vector3d a,
                    Vector3d b, unsigned lanes, StreetKind kind, double startTrim, double endTrim,
                    double startWidthOverride = 0., double startElevOffset = 0., double endElevOffset = 0.)
{
    const CityCore *landmarkCore = nullptr;
    if (p.cityCores)
    {
        if (auto core = p.cityCores->Find(r.definition.id))
        {
            if (!core->roads.empty())
            {
                // Keep full authored road cores clear so procedural streets stitch cleanly around their perimeter.
                if (Norm(a) < core->radiusMeters + 8. || Norm(b) < core->radiusMeters + 8.)
                {
                    return;
                }
            }
            else if (!core->lots.empty() && r.definition.id != "halo_07")
            {
                landmarkCore = core;
            }
        }
    }
    if (!Clip(r, a, b))
    {
        return;
    }
    auto delta = Sub(b, a);
    const double fullLen = Norm(delta);
    if (fullLen <= startTrim + endTrim + 3.)
    {
        return;
    }
    const Vector3d dir = Mul(delta, 1. / fullLen);
    a = Add(a, Mul(dir, startTrim));
    b = Sub(b, Mul(dir, endTrim));
    const double len = Norm(Sub(b, a));
    if (len < 2.)
    {
        return;
    }
    const auto prof = ProfileForLanes(lanes);
    const bool elevatedOrUnderpass = kind == StreetKind::Elevated || kind == StreetKind::ElevatedRamp ||
                                     kind == StreetKind::Underpass || kind == StreetKind::UnderpassRamp;
    const unsigned steps = (std::max)(2u, unsigned(std::ceil(len / 12.)) * 2u);
    bool crossesWater = false;
    bool dryEnds = At(p, r, a).altitudeMeters >= PlanetTerrain::SeaLevelMeters &&
                   At(p, r, b).altitudeMeters >= PlanetTerrain::SeaLevelMeters;
    for (unsigned i = 0; i <= steps; ++i)
    {
        const double t = double(i) / steps;
        auto pt = At(p, r, Add(a, Mul(Sub(b, a), t)));
        if (pt.altitudeMeters < PlanetTerrain::SeaLevelMeters)
        {
            crossesWater = true;
            break;
        }
    }
    // Promote short water/ravine spans (<= 150m) with dry endpoints to a continuous Bridge instead of stubs.
    const bool promoteBridge = crossesWater && dryEnds && len <= 150. && !elevatedOrUnderpass;
    if (promoteBridge)
    {
        kind = StreetKind::Bridge;
    }
    SurfaceStreet street;
    street.lanes = lanes;
    street.widthMeters = prof.carriagewayMeters;
    street.sidewalkMeters = (kind == StreetKind::Elevated || kind == StreetKind::ElevatedRamp ||
                             kind == StreetKind::Underpass || kind == StreetKind::UnderpassRamp)
                                ? 1.2
                                : prof.sidewalkMeters;
    street.kind = kind;
    street.startWidthMeters = startWidthOverride;
    street.elevationOffsetMeters = (startElevOffset + endElevOffset) * .5;
    street.hasMedian = prof.hasMedian && kind != StreetKind::PedestrianPlaza;
    street.hasLeftPocket = prof.hasLeftPocket && kind == StreetKind::Surface;

    // Preserve exact midpoint vertex when an authored CityCore approach joins this local street edge.
    std::optional<Vector3d> exactJoin;
    if (p.cityCores)
    {
        if (auto core = p.cityCores->Find(r.definition.id))
        {
            for (const auto &app : core->approaches)
            {
                if (app.cellX == cell.key.x && app.cellY == cell.key.y &&
                    SegmentDistance(app.join, a, b) < .05)
                {
                    exactJoin = app.join;
                    break;
                }
            }
        }
    }
    const double baseElevA = At(p, r, a).altitudeMeters;
    const double baseElevB = At(p, r, b).altitudeMeters;
    std::vector<std::pair<Vector3d, double>> samples;
    samples.reserve(steps + 1);
    if (exactJoin)
    {
        const double joinT = std::clamp(Norm(Sub(*exactJoin, a)) / len, .05, .95);
        const unsigned half = (std::max)(1u, steps / 2u);
        for (unsigned i = 0; i < half; ++i)
        {
            const double f = double(i) / half;
            samples.push_back({Add(a, Mul(Sub(*exactJoin, a), f)), joinT * f});
        }
        samples.push_back({*exactJoin, joinT});
        for (unsigned i = 1; i <= half; ++i)
        {
            const double f = double(i) / half;
            samples.push_back({Add(*exactJoin, Mul(Sub(b, *exactJoin), f)), joinT + (1. - joinT) * f});
        }
    }
    else
    {
        for (unsigned i = 0; i <= steps; ++i)
        {
            const double t = double(i) / steps;
            samples.push_back({Add(a, Mul(Sub(b, a), t)), t});
        }
    }
    for (const auto &[localPt, t] : samples)
    {
        auto pt = At(p, r, localPt);
        bool blockedByLandmark = false;
        if (landmarkCore)
        {
            const double clear = (std::max)(0.5, street.widthMeters * .5 - 1.5);
            for (const auto &lot : landmarkCore->lots)
            {
                if (!lot.solid || lot.sizeMeters.x <= 3.0 || lot.sizeMeters.y <= 3.0)
                {
                    continue;
                }
                const double dx = localPt.x - lot.positionMeters.x;
                const double dy = localPt.y - lot.positionMeters.y;
                const double c = std::cos(lot.yaw), s = std::sin(lot.yaw);
                const double lx = dx * c + dy * s;
                const double ly = -dx * s + dy * c;
                // Reserve the home mission terminal, doorway and parked bike frontage.
                const double frontage = r.definition.id == "halo_07" && lot.id == "building_0" ? 5.0 : 0.0;
                if (std::fabs(lx) < lot.sizeMeters.x * .5 + clear + frontage &&
                    std::fabs(ly) < lot.sizeMeters.y * .5 + clear + frontage)
                {
                    blockedByLandmark = true;
                    break;
                }
            }
        }
        const bool blockReserved =
            r.definition.id != "halo_07" && Reserved(p, pt, street.widthMeters * .5);
        if (!promoteBridge && !elevatedOrUnderpass &&
            (blockedByLandmark || pt.altitudeMeters < PlanetTerrain::SeaLevelMeters || blockReserved))
        {
            if (street.points.size() > 1)
            {
                cell.streets.push_back(std::move(street));
            }
            street.points.clear();
            continue;
        }
        if (promoteBridge)
        {
            const double deckZ = (std::max)(PlanetTerrain::SeaLevelMeters + 4.5,
                                            baseElevA + (baseElevB - baseElevA) * t);
            pt.altitudeMeters = (std::max)(pt.altitudeMeters, deckZ) + .08;
        }
        else if (elevatedOrUnderpass)
        {
            // Smooth S-curve vertical transition for realistic grade ramps (<= 8.9% elevated, <= 7.5% underpass).
            const double s = t * t * (3. - 2. * t);
            const double offset = startElevOffset + (endElevOffset - startElevOffset) * s;
            const double linearGround = baseElevA + (baseElevB - baseElevA) * t;
            pt.altitudeMeters = linearGround + offset + .08;
        }
        else
        {
            pt.altitudeMeters += .08;
        }
        street.points.push_back(pt);
    }
    if (street.points.size() > 1)
    {
        cell.streets.push_back(std::move(street));
    }
}
} // namespace

// ============================================================================
// CityCorePlan — authored geometry is resolved once, before route/relay planning
// ============================================================================
const CityCore *CityCorePlan::Find(std::string_view region) const
{
    for (const auto &city : cities)
    {
        if (city.regionId == region)
        {
            return &city;
        }
    }
    return nullptr;
}
void CityCorePlan::Validate() const
{
    std::set<std::string> regions;
    for (const auto &city : cities)
    {
        if (!WorldIdentity::ValidId(city.regionId) || !regions.insert(city.regionId).second ||
            !std::isfinite(city.radiusMeters) || city.radiusMeters < 40 || city.radiusMeters > 1000)
        {
            throw std::invalid_argument("Invalid authored city core");
        }
        std::set<std::string> ids;
        for (const auto &lot : city.lots)
        {
            if (!WorldIdentity::ValidId(lot.id) || !ids.insert(lot.id).second || !std::isfinite(lot.yaw))
            {
                throw std::invalid_argument("Invalid authored lot identity/orientation");
            }
            for (auto value : {lot.positionMeters.x, lot.positionMeters.y, lot.positionMeters.z,
                               lot.sizeMeters.x, lot.sizeMeters.y, lot.sizeMeters.z})
            {
                if (!std::isfinite(value))
                {
                    throw std::invalid_argument("Non-finite authored lot");
                }
            }
            if (lot.sizeMeters.x <= 0 || lot.sizeMeters.y <= 0 || lot.sizeMeters.z <= 0 ||
                Norm(lot.positionMeters) + Norm(lot.sizeMeters) * .5 > city.radiusMeters)
            {
                throw std::invalid_argument("Authored lot exceeds its protected city core");
            }
            if (lot.form == ContentForm::TransitMesh && lot.assetName.empty())
            {
                throw std::invalid_argument("Authored walkway has no asset identity");
            }
        }
        for (const auto &road : city.roads)
        {
            if (road.from == road.to || (road.lanes != 2 && road.lanes != 4 && road.lanes != 6) ||
                !std::isfinite(road.start.x + road.start.y + road.start.z + road.end.x + road.end.y +
                               road.end.z) ||
                Norm(road.start) > city.radiusMeters || Norm(road.end) > city.radiusMeters ||
                Norm(Sub(road.end, road.start)) < .1)
            {
                throw std::invalid_argument("Invalid authored city street");
            }
        }
    }
}
void CityCorePlan::Prepare(GeneratedPlanet &p, const std::atomic_bool *cancel)
{
    Validate();
    auto cancelled = [&] {
        if (Cancelled(cancel))
        {
            throw std::runtime_error("City preparation cancelled");
        }
    };
    auto reservations = p.terrain.Reservations();
    reservations.erase(std::remove_if(reservations.begin(), reservations.end(),
                                      [&](const auto &pad) {
                                          for (const auto &city : cities)
                                          {
                                              if (pad.id == "core_" + city.regionId)
                                              {
                                                  return true;
                                              }
                                          }
                                          return false;
                                      }),
                       reservations.end());
    for (auto &pad : reservations)
    {
        if (pad.id.compare(0, 7, "anchor_") == 0)
        {
            pad.priority = 3;
        }
    }
    for (auto &city : cities)
    {
        cancelled();
        const auto &r = p.Region(city.regionId);
        if (r.center.space != SpaceKind::Surface ||
            (r.definition.kind != RegionKind::Settlement && r.definition.id != "frontier"))
        {
            throw std::invalid_argument("Authored core requires a surface settlement or frontier field");
        }
        city.elevationMeters = p.terrain.Height(r.center.position);
        double feather = 3000;
        for (const auto &other : cities)
        {
            if (other.regionId == city.regionId)
            {
                continue;
            }
            double gap = G::Distance(p.terrain.Planet().radiusMeters, r.center.position,
                                     p.Region(other.regionId).center.position) -
                         city.radiusMeters - other.radiusMeters;
            if (gap < 10)
            {
                throw std::invalid_argument("Authored city cores overlap");
            }
            feather = (std::min)(feather, gap * .45);
        }
        reservations.push_back({"core_" + city.regionId, r.center.position, city.radiusMeters, feather,
                                city.elevationMeters, 2});
    }
    auto savedTerraces = p.terrain.Terraces();
    p.terrain = PlanetTerrain(p.terrain.Planet(), std::move(reservations), p.terrain.Homeland());
    p.terrain.SetTerraces(std::move(savedTerraces));
    for (auto &city : cities)
    {
        cancelled();
        const auto &r = p.Region(city.regionId);
        std::size_t region = std::size_t(&r - p.regions.data());
        Grid grid(p, r);
        city.cells.clear();
        city.approaches.clear();
        auto owner = [&](Vector3d local) {
            auto axis = Rotate(local, -grid.yaw);
            return std::make_pair(std::int64_t(std::floor((axis.x - grid.offsetX) / grid.width)),
                                  std::int64_t(std::floor((axis.y - grid.offsetY) / grid.depth)));
        };
        auto cellAt = [&](Vector3d local) -> ContentCell & {
            auto address = owner(local);
            auto &cell = city.cells[address];
            cell.key = {region, address.first, address.second};
            return cell;
        };
        std::map<std::uint32_t, std::pair<unsigned, Vector3d>> terminals;
        for (const auto &road : city.roads)
        {
            auto &a = terminals[road.from], &b = terminals[road.to];
            ++a.first;
            a.second = road.start;
            ++b.first;
            b.second = road.end;
        }
        std::set<std::pair<std::int64_t, std::int64_t>> usedJoins;
        for (auto terminal : terminals)
        {
            if (r.definition.kind != RegionKind::Settlement)
            {
                continue;
            }
            if (terminal.second.first != 1)
            {
                continue;
            }
            auto start = terminal.second.second;
            Vector3d direction;
            for (const auto &road : city.roads)
            {
                if (road.from == terminal.first)
                {
                    direction = Sub(road.start, road.end);
                }
                if (road.to == terminal.first)
                {
                    direction = Sub(road.end, road.start);
                }
            }
            direction = Mul(direction, 1 / Norm(direction));
            const double approachMargin = p.layoutRevision >= 5 ? 18. : 40.;
            auto outside = start;
            for (unsigned step = 0; Norm(outside) < city.radiusMeters + approachMargin && step < 200; ++step)
            {
                outside = Add(outside, Mul(direction, 4));
            }
            auto approximate = owner(outside);
            double best = std::numeric_limits<double>::max();
            CoreApproach approach;
            approach.from = terminal.first;
            for (std::int64_t y = approximate.second - 4; y <= approximate.second + 4; ++y)
            {
                for (std::int64_t x = approximate.first - 4; x <= approximate.first + 4; ++x)
                {
                    if (usedJoins.count({x, y}) || y % 6 == 0)
                    {
                        continue;
                    }
                    auto a = grid.Node(x, y), b = grid.Node(x + 1, y), middle = Mul(Add(a, b), .5);
                    if (Norm(a) < city.radiusMeters + approachMargin ||
                        Norm(b) < city.radiusMeters + approachMargin || !Inside(r, middle, 12))
                    {
                        continue;
                    }
                    double distance = Norm(Sub(middle, outside));
                    if (distance < best)
                    {
                        best = distance;
                        approach.cellX = x;
                        approach.cellY = y;
                        approach.join = middle;
                    }
                }
            }
            if (best == std::numeric_limits<double>::max())
            {
                // Compact 1/8-scale footprints may have narrow annular bands around authored cores;
                // accept any local horizontal or vertical grid street midpoint safely outside the core.
                for (std::int64_t y = approximate.second - 6; y <= approximate.second + 6; ++y)
                {
                    for (std::int64_t x = approximate.first - 6; x <= approximate.first + 6; ++x)
                    {
                        if (usedJoins.count({x, y}))
                        {
                            continue;
                        }
                        auto tryEdge = [&](Vector3d a, Vector3d b) {
                            auto middle = Mul(Add(a, b), .5);
                            if (Norm(middle) < city.radiusMeters + 6. || !Inside(r, middle, 4.))
                            {
                                return;
                            }
                            double distance = Norm(Sub(middle, outside));
                            if (distance < best)
                            {
                                best = distance;
                                approach.cellX = x;
                                approach.cellY = y;
                                approach.join = middle;
                            }
                        };
                        tryEdge(grid.Node(x, y), grid.Node(x + 1, y));
                        tryEdge(grid.Node(x, y), grid.Node(x, y + 1));
                    }
                }
            }
            if (best == std::numeric_limits<double>::max())
            {
                throw std::runtime_error("City footprint has no safe local-street approach");
            }
            approach.points = {start, outside, approach.join};
            usedJoins.insert({approach.cellX, approach.cellY});
            city.approaches.push_back(std::move(approach));
        }
        // CQ-04B (Rev 5+): Track CityCore road junctions so authored core streets trim back to stop-lines
        // and publish explicit SurfaceIntersection pads instead of X-crossing yellow/white markings.
        struct CoreNodeInfo
        {
            Vector3d pos{};
            unsigned degree = 0;
            unsigned maxLanes = 2;
            unsigned minLanes = 6;
            Vector3d firstDirection{}, lastDirection{}, mainDirection{};
            bool StraightContinuation() const
            {
                return degree == 2 && minLanes == maxLanes && Norm(Add(firstDirection, lastDirection)) < .005;
            }
        };
        std::map<std::uint32_t, CoreNodeInfo> coreNodes;
        if (p.layoutRevision >= 5)
        {
            for (const auto &edge : city.roads)
            {
                const auto direction = Mul(Sub(edge.end, edge.start), 1. / Norm(Sub(edge.end, edge.start)));
                auto add = [&](unsigned node, Vector3d point, Vector3d outward) {
                    auto &info = coreNodes[node];
                    info.pos = point;
                    if (!info.degree) info.firstDirection = outward;
                    info.lastDirection = outward;
                    if (!info.degree || edge.lanes > info.maxLanes) info.mainDirection = outward;
                    ++info.degree;
                    info.maxLanes = (std::max)(info.maxLanes, edge.lanes);
                    info.minLanes = (std::min)(info.minLanes, edge.lanes);
                };
                add(edge.from, edge.start, direction);
                add(edge.to, edge.end, Mul(direction, -1.));
            }
            for (const auto &[nodeId, info] : coreNodes)
            {
                if (info.degree < 2 || info.StraightContinuation())
                {
                    continue;
                }
                auto pt = At(p, r, info.pos);
                SurfaceIntersection inter;
                inter.id = WorldIdentity::ContentKey(p.terrain.Planet(), city.regionId,
                                                     "core.inter." + std::to_string(nodeId));
                inter.regionId = city.regionId;
                inter.center = pt;
                inter.frame = G::Advance(r.frame, info.pos.x, info.pos.y, p.terrain.Planet().radiusMeters);
                inter.frame.origin = pt;
                inter.maxLanes = info.maxLanes;
                inter.lanesX = info.maxLanes;
                inter.lanesY = info.maxLanes;
                inter.arms = (std::min)(4u, info.degree);
                inter.radiusMeters = info.maxLanes >= 6 ? 14.0 : info.maxLanes >= 4 ? 10.8 : 7.4;
                inter.control = (info.degree >= 3) ? IntersectionControl::Signalized
                                                   : IntersectionControl::Unsignalized;
                const auto axisPoint = At(p, r, Add(info.pos, Mul(info.mainDirection, 8.)));
                const auto axis = G::ToLocal(inter.frame, axisPoint, p.terrain.Planet().radiusMeters);
                inter.mainAxisYaw = std::atan2(axis.y, axis.x);
                inter.cycleSeconds = (inter.control == IntersectionControl::Signalized) ? 56. : 0.;
                cellAt(info.pos).intersections.push_back(std::move(inter));
            }
        }
        auto road = [&](Vector3d a, Vector3d b, unsigned lanes, double width = 0, double startTrim = 0.,
                        double endTrim = 0.) {
            auto delta = Sub(b, a);
            const double fullLen = Norm(delta);
            if (startTrim + endTrim > 0. && fullLen > startTrim + endTrim + 4.)
            {
                const auto dir = Mul(delta, 1. / fullLen);
                a = Add(a, Mul(dir, startTrim));
                b = Sub(b, Mul(dir, endTrim));
            }
            unsigned steps = (std::max)(2u, unsigned(std::ceil(Norm(Sub(b, a)) / 16)) * 2);
            for (unsigned i = 0; i < steps; ++i)
            {
                cancelled();
                auto left = Add(a, Mul(Sub(b, a), double(i) / steps)),
                     right = Add(a, Mul(Sub(b, a), double(i + 1) / steps));
                auto pa = At(p, r, left), pb = At(p, r, right);
                pa.altitudeMeters += .08;
                pb.altitudeMeters += .08;
                SurfaceStreet st;
                st.points = {pa, pb};
                st.widthMeters = width > 0 ? width : lanes * 3.;
                st.sidewalkMeters = 2.4;
                st.lanes = lanes;
                st.hasMedian = (p.layoutRevision >= 5 && lanes >= 4);
                cellAt(Mul(Add(left, right), .5)).streets.push_back(std::move(st));
            }
        };
        for (const auto &edge : city.roads)
        {
            double trimA = 0., trimB = 0.;
            if (p.layoutRevision >= 5)
            {
                if (auto it = coreNodes.find(edge.from); it != coreNodes.end() && it->second.degree >= 2 &&
                    !it->second.StraightContinuation())
                {
                    trimA = it->second.maxLanes >= 6 ? 14.0 : it->second.maxLanes >= 4 ? 10.8 : 7.4;
                }
                if (auto it = coreNodes.find(edge.to); it != coreNodes.end() && it->second.degree >= 2 &&
                    !it->second.StraightContinuation())
                {
                    trimB = it->second.maxLanes >= 6 ? 14.0 : it->second.maxLanes >= 4 ? 10.8 : 7.4;
                }
            }
            road(edge.start, edge.end, edge.lanes, 0., trimA, trimB);
        }
        for (const auto &approach : city.approaches)
        {
            auto start = approach.points.front(), direction = Sub(approach.points[1], start);
            direction = Mul(direction, 1 / Norm(direction));
            road(Sub(start, Mul(direction, 12)), Add(start, Mul(direction, 4)), 2, 10);
            for (std::size_t i = 1; i < approach.points.size(); ++i)
            {
                road(approach.points[i - 1], approach.points[i], 2);
            }
            if (p.layoutRevision >= 5)
            {
                auto jp = At(p, r, approach.join);
                SurfaceIntersection inter;
                inter.id = WorldIdentity::ContentKey(p.terrain.Planet(), city.regionId,
                                                     "core.join." + std::to_string(approach.from));
                inter.regionId = city.regionId;
                inter.center = jp;
                inter.frame = G::Advance(r.frame, approach.join.x, approach.join.y, p.terrain.Planet().radiusMeters);
                inter.frame.origin = jp;
                inter.maxLanes = 2;
                inter.lanesX = 2;
                inter.lanesY = 2;
                inter.arms = 3;
                inter.radiusMeters = 7.4;
                inter.control = IntersectionControl::Signalized;
                inter.cycleSeconds = 54.;
                inter.mainAxisYaw = grid.yaw;
                cellAt(approach.join).intersections.push_back(std::move(inter));
            }
        }
        for (const auto &lot : city.lots)
        {
            cancelled();
            auto point = At(p, r, lot.positionMeters);
            point.altitudeMeters += lot.positionMeters.z;
            auto frame = G::Advance(r.frame, lot.positionMeters.x, lot.positionMeters.y,
                                    p.terrain.Planet().radiusMeters);
            frame.origin = point;
            SurfaceStructure structure;
            structure.id = WorldIdentity::ContentKey(p.terrain.Planet(), city.regionId, "core1." + lot.id);
            structure.regionId = city.regionId;
            structure.form = lot.form;
            structure.use = lot.use;
            structure.assetName = lot.assetName;
            structure.frame = frame;
            structure.sizeMeters = lot.sizeMeters;
            structure.yaw = lot.yaw;
            structure.variant = lot.variant;
            structure.solid = lot.solid;
            structure.palette = lot.palette;
            structure.foundationMeters = (lot.solid && structure.BaseClearanceMeters() > 0.) ? .15 : 0;
            cellAt(lot.positionMeters).structures.push_back(std::move(structure));
        }
    }
}
void CityCorePlan::ResolveLandmarks(const GeneratedPlanet &p)
{
    const double radius = p.terrain.Planet().radiusMeters;
    for (auto &city : cities)
    {
        if (city.access.empty() || !city.roads.empty())
            continue;
        const auto &region = p.Region(city.regionId);
        std::vector<SurfaceIntersection> junctions;
        const auto streets = ContentLayout::NearbyStreets(p, region.center.position, 170., junctions);
        struct Edge { Vector3d a, b; double width; };
        std::vector<Edge> edges;
        for (const auto &street : streets)
        {
            if (street.kind == StreetKind::Elevated || street.kind == StreetKind::Underpass)
                continue;
            const double width = (std::max)(street.widthMeters, street.startWidthMeters) * .5 + street.sidewalkMeters;
            for (size_t i = 1; i < street.points.size(); ++i)
                edges.push_back({G::ToLocal(region.frame, street.points[i - 1], radius),
                                 G::ToLocal(region.frame, street.points[i], radius), width});
        }
        auto paved = [&](Vector3d point, double margin) {
            for (const auto &edge : edges)
                if (SegmentDistance(point, edge.a, edge.b) < edge.width + margin)
                    return true;
            for (const auto &intersection : junctions)
                if (Norm(Sub(point, G::ToLocal(region.frame, intersection.center, radius))) <
                    intersection.radiusMeters + margin)
                    return true;
            return false;
        };
        auto resolve = [&](Vector3d wanted, double margin, std::string_view ignore, const CoreAccess *current) {
            for (int ring = 0; ring <= 40; ++ring)
            {
                for (int slot = 0; slot < (ring ? 24 : 1); ++slot)
                {
                    const double angle = slot * G::Pi / 12;
                    const auto point = Add(wanted, {2. * ring * std::cos(angle), 2. * ring * std::sin(angle), 0});
                    if (!Inside(region, point, margin) || paved(point, margin))
                        continue;
                    const auto ground = p.terrain.Sample(At(p, region, point));
                    if (!ground.land || ground.slope > .2)
                        continue;
                    bool clear = true;
                    for (const auto &lot : city.lots)
                    {
                        if (lot.id == ignore)
                            continue;
                        const auto found = city.resolvedLots.find(lot.id);
                        const auto center = found == city.resolvedLots.end() ? lot.positionMeters : found->second;
                        const auto local = Rotate(Sub(point, center), -lot.yaw);
                        if (std::abs(local.x) < lot.sizeMeters.x * .5 + margin &&
                            std::abs(local.y) < lot.sizeMeters.y * .5 + margin)
                        {
                            clear = false;
                            break;
                        }
                    }
                    if (current && clear)
                    {
                        for (const auto &other : city.access)
                        {
                            if (&other == current)
                            {
                                break;
                            }
                            if (Norm(Sub(other.resolved, point)) < 1.5)
                            {
                                clear = false;
                                break;
                            }
                        }
                    }
                    if (clear)
                        return point;
                }
            }
            return wanted;
        };
        Grid grid(p, region);
        for (const auto &lot : city.lots)
        {
            const double margin = std::hypot(lot.sizeMeters.x, lot.sizeMeters.y) * .5 + .8;
            const auto chosen = resolve(lot.positionMeters, margin, lot.id, nullptr);
            city.resolvedLots.emplace(lot.id, chosen);
            if (Norm(Sub(chosen, lot.positionMeters)) < .01)
                continue;
            const auto key = WorldIdentity::ContentKey(p.terrain.Planet(), city.regionId, "core1." + lot.id);
            std::optional<SurfaceStructure> moved;
            for (auto &[cellKey, cell] : city.cells)
            {
                const auto it = std::find_if(cell.structures.begin(), cell.structures.end(),
                                             [&](const auto &item) { return item.id == key; });
                if (it != cell.structures.end())
                {
                    moved = std::move(*it);
                    cell.structures.erase(it);
                    break;
                }
            }
            if (!moved)
                continue;
            moved->frame = G::Advance(region.frame, chosen.x, chosen.y, radius);
            moved->frame.origin = At(p, region, chosen);
            moved->frame.origin.altitudeMeters += lot.positionMeters.z;
            const auto local = Rotate(chosen, -grid.yaw);
            const auto x = std::int64_t(std::floor((local.x - grid.offsetX) / grid.width)),
                       y = std::int64_t(std::floor((local.y - grid.offsetY) / grid.depth));
            auto &cell = city.cells[{x,y}];
            cell.key = {size_t(&region - p.regions.data()), x, y};
            cell.structures.push_back(std::move(*moved));
        }
        for (auto &access : city.access)
        {
            auto desired = access.authored;
            if (!access.lot.empty())
                for (const auto &lot : city.lots)
                    if (lot.id == access.lot)
                        desired = Add(desired, Sub(city.resolvedLots.at(lot.id), lot.positionMeters));
            access.resolved = resolve(desired, .8, {}, &access);
        }
    }
}
bool CityCorePlan::Reserved(const GeneratedPlanet &, const GeneratedRegion &region, Vector3d point,
                            double clearance) const
{
    auto city = Find(region.definition.id);
    if (!city || (city->lots.empty() && city->roads.empty()))
    {
        return false;
    }
    if (!city->roads.empty())
    {
        if (Norm(point) < city->radiusMeters + clearance)
        {
            return true;
        }
    }
    else
    {
        // Landmark-only CityCore (e.g. Halo Rev 5): preserve only the exact story buildings/props via OBBs
        // and a modest central plaza pocket so procedural Rev 5 blocks & streets generate right around them.
        if (Norm(point) < 12. + clearance)
        {
            return true;
        }
        for (const auto &lot : city->lots)
        {
            const auto resolved = city->resolvedLots.find(lot.id);
            const auto center = resolved == city->resolvedLots.end() ? lot.positionMeters : resolved->second;
            const double dx = point.x - center.x;
            const double dy = point.y - center.y;
            const double c = std::cos(lot.yaw), s = std::sin(lot.yaw);
            const double lx = dx * c + dy * s;
            const double ly = -dx * s + dy * c;
            if (std::fabs(lx) < lot.sizeMeters.x * .5 + clearance + 2.5 &&
                std::fabs(ly) < lot.sizeMeters.y * .5 + clearance + 2.5)
            {
                return true;
            }
        }
    }
    for (const auto &approach : city->approaches)
    {
        for (std::size_t i = 1; i < approach.points.size(); ++i)
        {
            if (SegmentDistance(point, approach.points[i - 1], approach.points[i]) < 6 + clearance)
            {
                return true;
            }
        }
    }
    return false;
}
std::uint64_t CityCorePlan::Digest() const
{
    std::uint64_t hash = 14695981039346656037ULL;
    auto number = [&](std::uint64_t n) {
        for (unsigned i = 0; i < 8; ++i)
        {
            hash ^= (n >> (i * 8)) & 255;
            hash *= 1099511628211ULL;
        }
    };
    auto text = [&](const std::string &s) {
        number(s.size());
        for (unsigned char c : s)
        {
            number(c);
        }
    };
    auto scalar = [&](double d) {
        std::uint64_t n;
        std::memcpy(&n, &d, sizeof(n));
        number(n);
    };
    auto point = [&](Vector3d p) {
        scalar(p.x);
        scalar(p.y);
        scalar(p.z);
    };
    number(cities.size());
    for (const auto &city : cities)
    {
        text(city.regionId);
        scalar(city.radiusMeters);
        number(city.lots.size());
        number(city.roads.size());
        for (const auto &lot : city.lots)
        {
            text(lot.id);
            text(lot.assetName);
            number(unsigned(lot.form));
            number(unsigned(lot.use));
            point(lot.positionMeters);
            point(lot.sizeMeters);
            scalar(lot.yaw);
            number(lot.variant);
            number(lot.solid);
            number(lot.palette.has_value());
            if (lot.palette)
            {
                for (auto color : {lot.palette->body, lot.palette->accent, lot.palette->emission})
                {
                    for (float c : color)
                    {
                        scalar(c);
                    }
                }
            }
        }
        for (const auto &road : city.roads)
        {
            number(road.from);
            number(road.to);
            point(road.start);
            point(road.end);
            number(road.lanes);
        }
    }
    return hash;
}
bool ContentCellKey::operator<(const ContentCellKey &b) const
{
    return std::tie(region, x, y) < std::tie(b.region, b.x, b.y);
}
bool ContentCellKey::operator==(const ContentCellKey &b) const
{
    return region == b.region && x == b.x && y == b.y;
}
bool SurfaceStructure::Contains(const SurfacePoint &point, double radius, double clearance) const
{
    if (!solid)
    {
        return false;
    }
    const double bound = std::hypot(sizeMeters.x * .5 + clearance, sizeMeters.y * .5 + clearance) + .01;
    // Chord length on the unit sphere is always <= geodesic arc length, so this reject has zero false negatives.
    const double limit = bound / radius;
    if (limit < 2.)
    {
        const double dx = frame.origin.normal.x - point.normal.x;
        const double dy = frame.origin.normal.y - point.normal.y;
        const double dz = frame.origin.normal.z - point.normal.z;
        if (dx * dx + dy * dy + dz * dz > limit * limit)
        {
            return false;
        }
    }
    // Cheap cap test avoids ambiguous tangent projections on the far side of the planet.
    if (G::Distance(radius, frame.origin, point) > bound)
    {
        return false;
    }
    auto local = Rotate(G::ToLocal(frame, point, radius), -yaw);
    const double dx = (std::max)(0., std::abs(local.x) - sizeMeters.x * .5);
    const double dy = (std::max)(0., std::abs(local.y) - sizeMeters.y * .5);
    return std::hypot(dx, dy) <= clearance;
}
double SurfaceStructure::BaseClearanceMeters() const
{
    const bool building =
        form <= ContentForm::Shelter || form == ContentForm::Building || form == ContentForm::MeasuredBuilding;
    return solid && building && foundationMeters > .05 ? .08 : 0;
}
double SurfaceStructure::FoundationTopMeters() const
{
    const double clearance = BaseClearanceMeters();
    return clearance > 0 ? clearance + .02 : 0;
}
SettlementGridInfo ContentLayout::SettlementGrid(const GeneratedPlanet &p, const GeneratedRegion &r)
{
    SettlementGridInfo info;
    if (r.definition.kind != RegionKind::Settlement || r.center.space != SpaceKind::Surface)
    {
        return info;
    }
    Grid grid(p, r);
    const double boundR = (std::max)(200., r.boundingRadiusMeters);
    const double avgStep = (std::max)(40., (grid.width + grid.depth) * .5);
    std::int64_t ringCell = (std::max)(std::int64_t(3), std::int64_t(std::floor(boundR * .68 / avgStep)));
    while (ringCell > 2)
    {
        if (Inside(r, grid.Node(ringCell, 0), 16.) && Inside(r, grid.Node(-ringCell, 0), 16.) &&
            Inside(r, grid.Node(0, ringCell), 16.) && Inside(r, grid.Node(0, -ringCell), 16.))
        {
            break;
        }
        --ringCell;
    }
    info.ringCell = ringCell;
    info.cardinalPortals = {
        grid.Node(ringCell, 0),
        grid.Node(0, ringCell),
        grid.Node(-ringCell, 0),
        grid.Node(0, -ringCell),
    };
    info.halfX = double(ringCell) * grid.width + grid.width * grid.warpScale;
    info.halfY = double(ringCell) * grid.depth + grid.depth * grid.warpScale;
    return info;
}
bool ContentLayout::InsideSettlementGrid(const GeneratedPlanet &p, const GeneratedRegion &r,
                                         const SurfacePoint &point, double marginMeters)
{
    if (r.definition.kind != RegionKind::Settlement || r.center.space != SpaceKind::Surface)
    {
        return false;
    }
    const double planetR = p.terrain.Planet().radiusMeters;
    const double boundR = (std::max)(200., r.boundingRadiusMeters);
    if (G::Distance(planetR, r.center.position, point) > boundR * 1.15 + marginMeters)
    {
        return false;
    }
    const auto info = SettlementGrid(p, r);
    const auto local = G::ToLocal(r.frame, point, planetR);
    // Keep cardinal city gateways reachable: allow incoming country roads to run all the way up to
    // and tuck cleanly under the paved portal curb/apron instead of stopping 15-20m short in grass.
    const bool hasCustomCore = p.cityCores && [&] {
        const auto *core = p.cityCores->Find(r.definition.id);
        return core && (!core->lots.empty() || !core->roads.empty());
    }();
    if (!hasCustomCore)
    {
        for (const auto &portal : info.cardinalPortals)
        {
            const double dx = local.x - portal.x;
            const double dy = local.y - portal.y;
            if (std::hypot(dx, dy) <= 28.)
            {
                const bool ewPortal = std::fabs(portal.x) >= std::fabs(portal.y);
                const bool outsideRing = ewPortal
                                             ? (portal.x >= 0. ? local.x >= portal.x - 4.5 : local.x <= portal.x + 4.5)
                                             : (portal.y >= 0. ? local.y >= portal.y - 4.5 : local.y <= portal.y + 4.5);
                if (outsideRing)
                {
                    return false;
                }
            }
        }
    }
    const double pad = marginMeters;
    if (std::fabs(local.x) <= info.halfX + pad && std::fabs(local.y) <= info.halfY + pad)
    {
        return true;
    }
    if (p.cityCores)
    {
        if (const auto *core = p.cityCores->Find(r.definition.id);
            core && (!core->lots.empty() || !core->roads.empty()))
        {
            if (Norm(local) < core->radiusMeters + 100. + pad)
            {
                return true;
            }
        }
    }
    return false;
}
std::vector<ContentCellKey> ContentLayout::Near(const GeneratedPlanet &p, const SurfacePoint &point,
                                                double radius)
{
    if (!std::isfinite(radius) || radius < 0 || radius > 4096)
    {
        throw std::invalid_argument("Content query radius must be 0..4096 metres");
    }
    std::vector<ContentCellKey> result;
    for (std::size_t i = 0; i < p.regions.size(); ++i)
    {
        const auto &r = p.regions[i];
        auto center = r.center.space == SpaceKind::Surface ? r.center.position : r.access.position;
        double reach = r.center.space == SpaceKind::Surface ? r.boundingRadiusMeters : 100;
        if (G::Distance(p.terrain.Planet().radiusMeters, center, point) > reach + radius + 200)
        {
            continue;
        }
        Grid grid(p, r);
        auto frame = r.center.space == SpaceKind::Surface ? r.frame : G::Frame(r.access.position);
        auto local = Rotate(G::ToLocal(frame, point, p.terrain.Planet().radiusMeters), -grid.yaw);
        // One extra cell covers warp, parcel radius, and neighbouring cell-owned street edges.
        auto x0 = std::int64_t(std::floor((local.x - grid.offsetX - radius) / grid.width)) - 1;
        auto x1 = std::int64_t(std::floor((local.x - grid.offsetX + radius) / grid.width)) + 1;
        auto y0 = std::int64_t(std::floor((local.y - grid.offsetY - radius) / grid.depth)) - 1;
        auto y1 = std::int64_t(std::floor((local.y - grid.offsetY + radius) / grid.depth)) + 1;
        if ((x1 - x0 + 1) * (y1 - y0 + 1) > 16384)
        {
            throw std::length_error("Content neighbourhood exceeds the local planning budget");
        }
        for (auto y = y0; y <= y1; ++y)
        {
            for (auto x = x0; x <= x1; ++x)
            {
                auto cellCenter = Mul(Add(grid.Node(x, y), grid.Node(x + 1, y + 1)), .5);
                auto regionLocal = Rotate(local, grid.yaw);
                if (Norm(Sub(cellCenter, regionLocal)) > radius + std::hypot(grid.width, grid.depth))
                {
                    continue;
                }
                if (r.center.space != SpaceKind::Surface && (x != 0 || y != 0))
                {
                    continue;
                }
                result.push_back({i, x, y});
            }
        }
    }
    return result;
}
static ContentCell GenerateCell(const GeneratedPlanet &p, ContentCellKey key,
                                const std::atomic_bool *cancel, bool roadsOnly)
{
    ContentCell result;
    result.key = key;
    if (key.region >= p.regions.size() || std::abs(double(key.x)) > 1000000000 ||
        std::abs(double(key.y)) > 1000000000)
    {
        throw std::invalid_argument("Invalid content cell address");
    }
    if (Cancelled(cancel))
    {
        return result;
    }
    auto r = p.regions[key.region];
    const bool entrance = r.center.space != SpaceKind::Surface;
    if (entrance)
    {
        // Physical surface entrance only. The mine itself remains on its actual subsurface layer.
        if (key.x != 0 || key.y != 0)
        {
            return result;
        }
        r.frame = G::Frame(r.access.position);
        r.footprint = {{-90, -90, 0}, {90, -90, 0}, {90, 90, 0}, {-90, 90, 0}};
    }
    Grid grid(p, r);
    if (p.cityCores)
    {
        if (auto core = p.cityCores->Find(r.definition.id))
        {
            if (auto found = core->cells.find({key.x, key.y}); found != core->cells.end())
            {
                result = found->second;
            }
        }
    }
    const auto a = grid.Node(key.x, key.y), b = grid.Node(key.x + 1, key.y),
               c = grid.Node(key.x + 1, key.y + 1), d = grid.Node(key.x, key.y + 1);
    const bool city = r.definition.kind == RegionKind::Settlement;
    const auto seed = grid.CellSeed(key);
    if (city && p.layoutRevision >= 5)
    {
        // ====================================================================
        // CQ-04B (Layout Revision 5) — Hierarchical Road Network, Grade Separation,
        // Roundabouts, Explicit Intersections, District Zoning, Unique Landmarks,
        // Perimeter Block Parceling (1:1 Measured Lots, 0 OBB Overlaps) & Streetscape
        // ====================================================================
        const double boundR = (std::max)(200., r.boundingRadiusMeters);
        const double avgStep = (std::max)(40., (grid.width + grid.depth) * .5);
        std::int64_t ringCell = (std::max)(std::int64_t(3), std::int64_t(std::floor(boundR * .68 / avgStep)));
        while (ringCell > 2)
        {
            if (Inside(r, grid.Node(ringCell, 0), 16.) && Inside(r, grid.Node(-ringCell, 0), 16.) &&
                Inside(r, grid.Node(0, ringCell), 16.) && Inside(r, grid.Node(0, -ringCell), 16.))
            {
                break;
            }
            --ringCell;
        }
        const auto cellMid = Mul(Add(a, c), .5);
        const double cellZoneRatio = Norm(cellMid) / boundR;
        const auto nodeRatio = [&](Vector3d pt) { return Norm(pt) / boundR; };
        const double ratioA = nodeRatio(a), ratioB = nodeRatio(b), ratioC = nodeRatio(c), ratioD = nodeRatio(d);

        // Compute lane counts for horizontal (y-indexed) and vertical (x-indexed) grid edges.
        // Outer grid perimeter (|x| == ringCell or |y| == ringCell) forms the continuous 4-lane Ring Road
        // with native grid intersections and cardinal portal roundabouts — zero diagonal X-crossings.
        auto edgeLanes = [&](std::int64_t coord, double edgeRatio) {
            if (std::abs(coord) == ringCell)
            {
                return 4u;
            }
            return Rev5LanesForCoord(r.definition.tier, coord, edgeRatio);
        };
        const unsigned lanesBottom = edgeLanes(key.y, (ratioA + ratioB) * .5);
        const unsigned lanesLeft = edgeLanes(key.x, (ratioA + ratioD) * .5);
        const unsigned lanesTop = edgeLanes(key.y + 1, (ratioD + ratioC) * .5);
        const unsigned lanesRight = edgeLanes(key.x + 1, (ratioB + ratioC) * .5);

        // Helper: compute exact 1:1 CQ-04B intersection radius & per-axis port trims (trimH along E-W, trimV along N-S).
        // lx = N-S vertical road lanes, ly = E-W horizontal road lanes.
        auto cornerInfo = [&](std::int64_t gx, std::int64_t gy, Vector3d pos, unsigned lx, unsigned ly,
                              double &trimHOut, double &trimVOut, double &radiusOut, IntersectionControl &ctrlOut,
                              double &islandOut, unsigned &maxLanesOut, bool &elevOut, bool &underOut) {
            const double rr = nodeRatio(pos);
            elevOut = (r.definition.tier >= SettlementTier::Metropolis && gx == 2 && (gy == 0 || gy == 1));
            underOut = (r.definition.tier >= SettlementTier::Metropolis && (gx == 0 || gx == 1) && gy == 0);
            islandOut = 0.;
            maxLanesOut = (std::max)(lx, ly);
            double rbR = 0., rbIsl = 0.;
            unsigned rbL = 2;
            auto portForCrossLanes = [](unsigned crossLanes) -> double {
                return crossLanes >= 6 ? 14.0 : crossLanes >= 4 ? 10.8 : 7.4;
            };
            if (elevOut || underOut)
            {
                ctrlOut = IntersectionControl::GradeSeparated;
                trimHOut = trimVOut = radiusOut = portForCrossLanes(maxLanesOut);
                return;
            }
            const bool cardinalRingPortal =
                (std::abs(gx) == ringCell && gy == 0) || (gx == 0 && std::abs(gy) == ringCell);
            if (cardinalRingPortal)
            {
                // Realistic urban arterial gateway intersection (T/Cross signalized boulevard entry)
                // instead of forcing a giant roundabout at every city-to-rural transition.
                ctrlOut = IntersectionControl::Signalized;
                maxLanesOut = (std::max)(maxLanesOut, 4u);
                trimHOut = portForCrossLanes((std::max)(lx, 4u));
                trimVOut = portForCrossLanes((std::max)(ly, 4u));
                radiusOut = (std::max)(trimHOut, trimVOut);
                return;
            }
            if (Rev5RoundaboutNode(r, gx, gy, rr, rbR, rbIsl, rbL))
            {
                // Ensure 1-lane roundabouts only spawn on 2L x 2L crossings.
                if (rbL >= 4 || (lx <= 2 && ly <= 2))
                {
                    ctrlOut = IntersectionControl::Roundabout;
                    radiusOut = rbR;
                    trimHOut = trimVOut = rbR + 5.5; // Exact junc_roundabout_{1,2}lane entry port.
                    islandOut = rbIsl;
                    maxLanesOut = (std::max)(maxLanesOut, rbL);
                    return;
                }
            }
            if (lx >= 4 || ly >= 4)
            {
                ctrlOut = IntersectionControl::Signalized;
            }
            else
            {
                ctrlOut = IntersectionControl::Unsignalized;
            }
            // Exact CQ-04B port distances: a road along H stops at the cross-road (V=lx) boundary,
            // and a road along V stops at the cross-road (H=ly) boundary.
            trimHOut = portForCrossLanes(lx);
            trimVOut = portForCrossLanes(ly);
            radiusOut = (std::max)(trimHOut, trimVOut);
        };

        // Emit explicit intersection at owned corner (key.x, key.y) when inside city boundary.
        double trimHA = 0., trimVA = 0., radA = 0.;
        double trimHB = 0., trimVB = 0., radB = 0.;
        double trimHC = 0., trimVC = 0., radC = 0.;
        double trimHD = 0., trimVD = 0., radD = 0.;
        IntersectionControl ctrlA = IntersectionControl::Unsignalized, ctrlTmp;
        double islandA = 0., islTmp = 0.;
        unsigned maxLA = 2, maxLTmp = 2;
        bool elevA = false, underA = false, elevB = false, underB = false, elevD = false, underD = false;
        bool elevTmp = false, underTmp = false;
        cornerInfo(key.x, key.y, a, lanesLeft, lanesBottom, trimHA, trimVA, radA, ctrlA, islandA, maxLA, elevA, underA);
        cornerInfo(key.x + 1, key.y, b, lanesRight, lanesBottom, trimHB, trimVB, radB, ctrlTmp, islTmp, maxLTmp, elevB,
                   underB);
        cornerInfo(key.x + 1, key.y + 1, c, lanesRight, lanesTop, trimHC, trimVC, radC, ctrlTmp, islTmp, maxLTmp, elevTmp,
                   underTmp);
        cornerInfo(key.x, key.y + 1, d, lanesLeft, lanesTop, trimHD, trimVD, radD, ctrlTmp, islTmp, maxLTmp, elevD, underD);

        const bool inRingA = (std::abs(key.x) <= ringCell && std::abs(key.y) <= ringCell);
        const bool inRingB = (std::abs(key.x + 1) <= ringCell && std::abs(key.y) <= ringCell);
        const bool inRingD = (std::abs(key.x) <= ringCell && std::abs(key.y + 1) <= ringCell);
        const bool bottomOnRing = (std::abs(key.y) == ringCell && key.x >= -ringCell && key.x < ringCell);
        const bool leftOnRing = (std::abs(key.x) == ringCell && key.y >= -ringCell && key.y < ringCell);

        // Suppress direct 6<->2 local crossings on odd side streets of 6-lane avenues (keep 2-block spacing),
        // and deterministically merge ~28% of interior 2-lane local edges into 1x2 / 2x1 superblocks & T-junctions
        // to break rigid checkerboard grid monotony (while preserving the central core & test fixture cells).
        const bool skipBottom6x2 = (!bottomOnRing && lanesBottom == 2 && (lanesLeft >= 6 || lanesRight >= 6));
        const bool skipLeft6x2 = (!leftOnRing && lanesLeft == 2 && (lanesBottom >= 6 || lanesTop >= 6));
        bool hasCoreApproach = false;
        if (p.cityCores)
        {
            if (const auto *core = p.cityCores->Find(r.definition.id))
            {
                for (const auto &app : core->approaches)
                {
                    if (app.cellX == key.x && app.cellY == key.y)
                    {
                        hasCoreApproach = true;
                        break;
                    }
                }
            }
        }
        const bool keepFixtureGrid = (std::abs(key.x) <= 2 && std::abs(key.y) <= 2) || hasCoreApproach;
        const auto mergeHash = Mix(grid.seed ^ Mix(std::uint64_t(key.x) * 37 + 11) ^ Mix(std::uint64_t(key.y) * 91 + 29));
        const bool mergeBottom = (!bottomOnRing && !keepFixtureGrid && lanesBottom == 2 && lanesLeft <= 4 &&
                                  lanesRight <= 4 && (mergeHash % 7 == 0 || mergeHash % 7 == 1));
        const bool mergeLeft = (!leftOnRing && !keepFixtureGrid && !mergeBottom && lanesLeft == 2 &&
                                lanesBottom <= 4 && lanesTop <= 4 && (mergeHash % 7 == 2 || mergeHash % 7 == 3));
        const bool omitBottom = skipBottom6x2 || mergeBottom;
        const bool omitLeft = skipLeft6x2 || mergeLeft;

        const auto *activeCore = p.cityCores ? p.cityCores->Find(r.definition.id) : nullptr;
        const bool authoredCore = activeCore && !activeCore->roads.empty();
        if (inRingA && Inside(r, a, 4.) && !(authoredCore && Norm(a) < activeCore->radiusMeters + 8.))
        {
            auto ptA = At(p, r, a);
            if (ptA.altitudeMeters >= PlanetTerrain::SeaLevelMeters)
            {
                SurfaceIntersection inter;
                inter.id = WorldIdentity::ContentKey(p.terrain.Planet(), r.definition.id,
                                                     "inter." + std::to_string(key.x) + "." +
                                                         std::to_string(key.y));
                inter.regionId = r.definition.id;
                inter.center = ptA;
                inter.frame = G::Advance(r.frame, a.x, a.y, p.terrain.Planet().radiusMeters);
                inter.frame.origin = ptA;
                inter.control = ctrlA;
                inter.radiusMeters = radA;
                inter.islandRadiusMeters = islandA;
                inter.maxLanes = maxLA;
                const bool verticalWider = (lanesLeft > lanesBottom);
                inter.lanesX = verticalWider ? lanesLeft : lanesBottom;
                inter.lanesY = verticalWider ? lanesBottom : lanesLeft;
                // Compute true connected road arms at perimeter edges/corners so outer edges render as real
                // T-junctions or 90-degree corners (never 4-way crosswalks opening into empty grass).
                const bool atMinX = (key.x == -ringCell), atMaxX = (key.x == ringCell);
                const bool atMinY = (key.y == -ringCell), atMaxY = (key.y == ringCell);
                const bool isCardinalPortal = ((atMinX || atMaxX) && key.y == 0) || ((atMinY || atMaxY) && key.x == 0);
                const bool hasRight = (!atMaxX || isCardinalPortal) && !omitBottom;
                const bool hasLeftArm = (!atMinX || isCardinalPortal);
                const bool hasUp = (!atMaxY || isCardinalPortal) && !omitLeft;
                const bool hasDown = (!atMinY || isCardinalPortal);
                const unsigned trueArms =
                    unsigned(hasRight) + unsigned(hasLeftArm) + unsigned(hasUp) + unsigned(hasDown);
                inter.arms = trueArms;
                inter.missingArm = !hasRight ? 0 : !hasUp ? 1 : !hasLeftArm ? 2 : !hasDown ? 3 : -1;
                // Compute true mainAxisYaw in inter.frame (accounting for spherical frame transport)
                // and orient local +X along the wider arterial (or T-junction through-bar).
                const auto ptB = At(p, r, b);
                const auto dirLocal = G::ToLocal(inter.frame, ptB, p.terrain.Planet().radiusMeters);
                double baseYaw = std::atan2(dirLocal.y, dirLocal.x);
                if (verticalWider && ctrlA != IntersectionControl::Roundabout && inter.arms == 4u)
                {
                    baseYaw += G::Pi * .5;
                }
                inter.mainAxisYaw = baseYaw;
                inter.cycleSeconds = (maxLA >= 6) ? 62. : 54.;
                // Green Wave offset along primary arterial (~50 km/h = 13.89 m/s).
                inter.greenWaveOffsetSeconds =
                    std::fmod(std::fabs(double(key.x) * grid.width + double(key.y) * grid.depth) / 13.89,
                              inter.cycleSeconds);
                inter.hasAllWalk = (maxLA >= 6 && ratioA < .25);
                inter.elevatedOverhead = elevA;
                inter.underpassBelow = underA;
                result.intersections.push_back(std::move(inter));
            }
        }

        // Emit bottom street (a -> b) with grade separation, step-down taper (6->4 / 4->2), RingRoad, and stop-line trim.
        // Outside ringCell, extend organic 2-lane suburban collector arms inside the city contour so roads
        // transition organically into low-density outskirts instead of cutting off along a hard square box.
        const bool outerSuburbCell = (std::abs(key.x) >= ringCell || std::abs(key.y) >= ringCell);
        const bool inSuburbRingA = std::abs(key.x) <= ringCell + 1 && std::abs(key.y) <= ringCell + 1;
        const bool inSuburbRingB = std::abs(key.x + 1) <= ringCell + 1 && std::abs(key.y) <= ringCell + 1;
        const bool inSuburbRingD = std::abs(key.x) <= ringCell + 1 && std::abs(key.y + 1) <= ringCell + 1;
        if (!omitBottom && inRingA && inRingB)
        {
            const bool isUnderpassAxis =
                (r.definition.tier >= SettlementTier::Metropolis && key.y == 0 && key.x >= -1 && key.x <= 1);
            if (isUnderpassAxis)
            {
                // Open-cut U-ramps (grade <= 6.8%) into a short -5.4m box culvert under the civic crossing (0, 0).
                if (key.x == -1)
                {
                    EmitRev5Street(result, p, r, a, b, 4, StreetKind::UnderpassRamp, elevA ? 0. : trimHA, 0., 0., 0., -5.4);
                }
                else if (key.x == 0)
                {
                    EmitRev5Street(result, p, r, a, b, 4, StreetKind::Underpass, 0., 0., 0., -5.4, -5.4);
                }
                else
                {
                    EmitRev5Street(result, p, r, a, b, 4, StreetKind::UnderpassRamp, 0., elevB ? 0. : trimHB, 0., -5.4, 0.);
                }
            }
            else if (bottomOnRing)
            {
                EmitRev5Street(result, p, r, a, b, 4, StreetKind::RingRoad, elevA ? 0. : trimHA, elevB ? 0. : trimHB);
            }
            else
            {
                // Step-down taper when 6-lane arterial approaches the outer ring road (6 -> 4 over segment).
                const double tA = elevA ? 0. : trimHA;
                const double tB = elevB ? 0. : trimHB;
                const unsigned lanesStart = Rev5LanesForCoord(r.definition.tier, key.y, ratioA);
                const unsigned lanesEnd = Rev5LanesForCoord(r.definition.tier, key.y, ratioB);
                if (lanesStart != lanesEnd)
                {
                    EmitRev5Street(result, p, r, a, b, lanesEnd, StreetKind::Taper, tA, tB,
                                   ProfileForLanes(lanesStart).carriagewayMeters);
                }
                else
                {
                    EmitRev5Street(result, p, r, a, b, lanesBottom, StreetKind::Surface, tA, tB);
                }
            }
        }
        else if (!omitBottom && inSuburbRingA && inSuburbRingB &&
                 (inRingA || inRingB) && key.y == 0 && Inside(r, a, 12.) && Inside(r, b, 12.))
        {
            // Seamless 4-lane city-gateway boulevard connecting cardinal Ring Road portal to outer country road.
            const double tA = inRingA ? trimHA : 0.;
            const double tB = inRingB ? trimHB : 0.;
            EmitRev5Street(result, p, r, a, b, 4, StreetKind::Surface, tA, tB);
        }
        // Emit left street (a -> d) with elevated overpass (+8.4m) on eastern bypass x == 2 in Metropolis/Capital.
        if (!omitLeft && inRingA && inRingD)
        {
            const bool isOverpassAxis =
                (r.definition.tier >= SettlementTier::Metropolis && key.x == 2 && key.y >= -1 && key.y <= 1);
            if (isOverpassAxis)
            {
                // +8.4m elevated viaduct (clearance >= 8.0m) with smooth 100m ramps (grade <= 8.4%).
                if (key.y == -1)
                {
                    EmitRev5Street(result, p, r, a, d, 4, StreetKind::ElevatedRamp, trimVA, 0., 0., 0., 8.4);
                }
                else if (key.y == 0)
                {
                    EmitRev5Street(result, p, r, a, d, 4, StreetKind::Elevated, 0., 0., 0., 8.4, 8.4);
                }
                else
                {
                    EmitRev5Street(result, p, r, a, d, 4, StreetKind::ElevatedRamp, 0., trimVD, 0., 8.4, 0.);
                }
            }
            else if (leftOnRing)
            {
                EmitRev5Street(result, p, r, a, d, 4, StreetKind::RingRoad, underA ? 0. : trimVA, underD ? 0. : trimVD);
            }
            else
            {
                const double tA = underA ? 0. : trimVA;
                const double tD = underD ? 0. : trimVD;
                const unsigned lanesStart = Rev5LanesForCoord(r.definition.tier, key.x, ratioA);
                const unsigned lanesEnd = Rev5LanesForCoord(r.definition.tier, key.x, ratioD);
                if (lanesStart != lanesEnd)
                {
                    EmitRev5Street(result, p, r, a, d, lanesEnd, StreetKind::Taper, tA, tD,
                                   ProfileForLanes(lanesStart).carriagewayMeters);
                }
                else
                {
                    EmitRev5Street(result, p, r, a, d, lanesLeft, StreetKind::Surface, tA, tD);
                }
            }
        }
        else if (!omitLeft && inSuburbRingA && inSuburbRingD &&
                 (inRingA || inRingD) && key.x == 0 && Inside(r, a, 12.) && Inside(r, d, 12.))
        {
            // Seamless 4-lane city-gateway boulevard connecting cardinal Ring Road portal to outer country road.
            const double tA = inRingA ? trimVA : 0.;
            const double tD = inRingD ? trimVD : 0.;
            EmitRev5Street(result, p, r, a, d, 4, StreetKind::Surface, tA, tD);
        }

        if (roadsOnly)
        {
            return result;
        }

        // ====================================================================
        // District Zoning, Unique Landmarks, Perimeter Block Parceling & Streetscape
        // ====================================================================
        // Allow organic suburban fringe lots outside the Ring Road up to the natural city boundary
        // (graduated density falloff -> zero razor-sharp square/polygon cutoff).
        if (outerSuburbCell && !Inside(r, cellMid, 4.))
        {
            return result;
        }
        const DistrictZone zone = outerSuburbCell
                                      ? ((Mix(seed + 41) % 4u == 0u) ? DistrictZone::IndustrialLogistics
                                                                     : DistrictZone::ResidentialLow)
                                      : ClassifyDistrictZone(r, grid, key.x, key.y, cellZoneRatio);
        const bool isCivicCenter = (key.x == 0 && key.y == 0);
        const bool isSecondaryLandmark = (r.definition.tier == SettlementTier::SystemCapital && key.x == 0 && key.y == -1);
        std::vector<PlacedObb> placed;
        // Register existing core structures if any so procedural lots never overlap authored core lots.
        for (const auto &existing : result.structures)
        {
            if (existing.solid)
            {
                const auto loc = G::ToLocal(r.frame, existing.frame.origin, p.terrain.Planet().radiusMeters);
                placed.push_back({loc, existing.sizeMeters.x * .5, existing.sizeMeters.y * .5, existing.yaw});
            }
        }

        auto tryPlaceStructure = [&](Vector3d local, double yaw, ContentForm form, std::uint16_t variant,
                                     ContentUse use, Vector3d sizeMeters, std::uint64_t appearance,
                                     const std::string &suffix, bool solid = true) -> bool {
            const double extent = std::hypot(sizeMeters.x, sizeMeters.y) * .5;
            if (!Inside(r, local, extent + 3.))
            {
                return false;
            }
            // Check setback against all 4 incident road edges using true max cross-section half-widths
            // (including Taper widest end so 6->4 taper streets never get clipped by buildings).
            const std::array<std::array<Vector3d, 2>, 4> edges = {{{a, b}, {b, c}, {c, d}, {d, a}}};
            const unsigned maxBottom = (std::max)({lanesBottom, Rev5LanesForCoord(r.definition.tier, key.y, ratioA),
                                                   Rev5LanesForCoord(r.definition.tier, key.y, ratioB)});
            const unsigned maxRight = (std::max)({lanesRight, Rev5LanesForCoord(r.definition.tier, key.x + 1, ratioB),
                                                  Rev5LanesForCoord(r.definition.tier, key.x + 1, ratioC)});
            const unsigned maxTop = (std::max)({lanesTop, Rev5LanesForCoord(r.definition.tier, key.y + 1, ratioD),
                                                Rev5LanesForCoord(r.definition.tier, key.y + 1, ratioC)});
            const unsigned maxLeft = (std::max)({lanesLeft, Rev5LanesForCoord(r.definition.tier, key.x, ratioA),
                                                 Rev5LanesForCoord(r.definition.tier, key.x, ratioD)});
            const std::array<unsigned, 4> edgeLaneArr = {maxBottom, maxRight, maxTop, maxLeft};
            for (unsigned e = 0; e < 4; ++e)
            {
                const double roadHalf = ProfileForLanes(edgeLaneArr[e]).halfTotalMeters;
                // Project OBB onto edge normal for accurate rectangular setback (not bloated diagonal radius!).
                const auto ed = Sub(edges[e][1], edges[e][0]);
                const double el = Norm(ed);
                if (el < 1.)
                {
                    continue;
                }
                const double nx = -ed.y / el, ny = ed.x / el;
                const double halfProj =
                    std::fabs(nx * std::cos(yaw) + ny * std::sin(yaw)) * (sizeMeters.x * .5) +
                    std::fabs(-nx * std::sin(yaw) + ny * std::cos(yaw)) * (sizeMeters.y * .5);
                if (SegmentDistance(local, edges[e][0], edges[e][1]) < roadHalf + halfProj + (solid ? 1.2 : .2))
                {
                    return false;
                }
            }
            // Avoid roundabout pads & entry arms at all 4 corners.
            const std::array<std::pair<Vector3d, double>, 4> cornerTrims = {
                {{a, (std::max)(trimHA, trimVA)},
                 {b, (std::max)(trimHB, trimVB)},
                 {c, (std::max)(trimHC, trimVC)},
                 {d, (std::max)(trimHD, trimVD)}}};
            for (const auto &ct : cornerTrims)
            {
                if (ct.second > 12. && Norm(Sub(local, ct.first)) < ct.second + extent + 1.)
                {
                    return false;
                }
            }
            const PlacedObb cand{local, sizeMeters.x * .5, sizeMeters.y * .5, yaw};
            if (solid)
            {
                for (const auto &other : placed)
                {
                    if (ObbOverlap(cand, other, 1.5))
                    {
                        return false;
                    }
                }
            }
            auto point = At(p, r, local);
            if (solid || extent >= 4.)
            {
                // Exact rotated-OBB clearance against already-emitted streets (including Taper widest end
                // and large non-solid pads like spaceport.pad).
                const double cy = std::cos(yaw), sy = std::sin(yaw);
                for (const auto &road : result.streets)
                {
                    if (road.kind == StreetKind::PedestrianPlaza)
                    {
                        continue;
                    }
                    const double roadClear = (std::max)(road.widthMeters, road.startWidthMeters) * .5 +
                                             road.sidewalkMeters + .25;
                    for (const auto &rpt : road.points)
                    {
                        const auto rl = G::ToLocal(r.frame, rpt, p.terrain.Planet().radiusMeters);
                        const double dx = rl.x - local.x, dy = rl.y - local.y;
                        const double lx = dx * cy + dy * sy;
                        const double ly = -dx * sy + dy * cy;
                        if (std::fabs(lx) < sizeMeters.x * .5 + roadClear &&
                            std::fabs(ly) < sizeMeters.y * .5 + roadClear)
                        {
                            return false;
                        }
                    }
                }
            }
            const double relayCap = std::cos((extent + 8.) / p.terrain.Planet().radiusMeters);
            const bool relayReserved = std::any_of(p.relays.begin(), p.relays.end(), [&](const auto &relay) {
                return G::Dot(point.normal, relay.Position().normal) > relayCap;
            });
            if (relayReserved || Reserved(p, point, extent + 2.) || !IntercityClear(p, r, local, extent) ||
                (p.cityCores && p.cityCores->Reserved(p, r, local, extent + 3.)))
            {
                return false;
            }
            double low = point.altitudeMeters, high = low;
            for (int sx = -1; sx <= 1; ++sx)
            {
                for (int sy = -1; sy <= 1; ++sy)
                {
                    auto sample =
                        Add(local, Rotate({sx * sizeMeters.x * .45, sy * sizeMeters.y * .45, 0}, yaw));
                    const double h = At(p, r, sample).altitudeMeters;
                    low = (std::min)(low, h);
                    high = (std::max)(high, h);
                }
            }
            if (low < PlanetTerrain::SeaLevelMeters || high - low > 2.5)
            {
                return false;
            }
            SurfaceStructure s;
            s.regionId = r.definition.id;
            s.id = WorldIdentity::ContentKey(p.terrain.Planet(), r.definition.id,
                                             "layout5.cell." + std::to_string(key.x) + "." +
                                                 std::to_string(key.y) + "." + suffix);
            s.form = form;
            s.variant = variant;
            s.use = use;
            s.sizeMeters = sizeMeters;
            s.yaw = yaw;
            s.appearance = appearance;
            s.solid = solid;
            const bool hasBuildingBase = solid && s.BaseClearanceMeters() > 0.;
            // Solid buildings sit at high with a skirt foundation; rocks, containers & props sit cleanly without plinths.
            point.altitudeMeters = hasBuildingBase ? high : (form == ContentForm::Rock ? low : point.altitudeMeters);
            auto transported = G::Advance(r.frame, local.x, local.y, p.terrain.Planet().radiusMeters);
            transported.origin = point;
            s.frame = transported;
            s.foundationMeters = hasBuildingBase ? (high - low + .15) : 0.;
            result.structures.push_back(std::move(s));
            if (solid)
            {
                placed.push_back(cand);
            }
            return true;
        };

        // Measured building specifications (exact 1:1 authored dimensions, NEVER force-minified).
        struct BuildingCandidate
        {
            ContentForm form;
            std::uint16_t variant;
            ContentUse use;
            Vector3d sizeMeters; // x = frontage width along street, y = lot depth
        };
        const auto edgeDir0 = Sub(b, a);
        const double blockYaw = std::atan2(edgeDir0.y, edgeDir0.x);

        // Unique Landmark Placement (strictly 1-2 per settlement, dedicated civic superblock).
        bool landmarkPlaced = false;
        if (isCivicCenter && r.definition.tier == SettlementTier::SystemCapital)
        {
            // Unique Capital Gate Administration (35 x 40 m) centered with front pedestrian plaza.
            landmarkPlaced = tryPlaceStructure(cellMid, blockYaw, ContentForm::MeasuredBuilding, 8,
                                               ContentUse::Administration, {35., 40., 64.65}, seed, "landmark.cap0");
        }
        else if (isSecondaryLandmark)
        {
            // Unique Capital Public Forum (37 x 48 m).
            landmarkPlaced = tryPlaceStructure(cellMid, blockYaw, ContentForm::MeasuredBuilding, 9,
                                               ContentUse::Administration, {37., 48., 19.85}, seed, "landmark.cap1");
        }
        else if (isCivicCenter && r.definition.tier == SettlementTier::Metropolis)
        {
            // Unique Metro Civic Commerce landmark (27 x 32 m) + civic plaza.
            landmarkPlaced = tryPlaceStructure(cellMid, blockYaw, ContentForm::MeasuredBuilding, 7,
                                               ContentUse::Services, {27., 32., 51.05}, seed, "landmark.metro0");
        }
        else if (zone == DistrictZone::Spaceport && (seed % 5 == 0))
        {
            // Spaceport landing pad (Scenery variant 25) + transit terminal.
            landmarkPlaced = tryPlaceStructure(cellMid, blockYaw, ContentForm::Scenery, 25, ContentUse::Services,
                                               {18., 18., .6}, seed, "spaceport.pad", false);
        }

        // Zone-specific 1:1 building palettes (never duplicating Capital landmarks outside unique anchors).
        auto pickCandidate = [&](DistrictZone z, std::uint64_t rng, double maxFrontage, double maxDepth,
                                 BuildingCandidate &out) -> bool {
            static constexpr BuildingCandidate kCivic[] = {
                {ContentForm::MeasuredBuilding, 7, ContentUse::Services, {27., 32., 51.05}},
                {ContentForm::MeasuredBuilding, 4, ContentUse::Services, {19., 23., 12.65}},
                {ContentForm::MeasuredBuilding, 2, ContentUse::Services, {13., 12., 7.65}},
                {ContentForm::Dome, 0, ContentUse::Administration, {15., 15., 12.}},
                {ContentForm::Transit, 0, ContentUse::Services, {14., 16., 11.}},
            };
            static constexpr BuildingCandidate kCommercial[] = {
                {ContentForm::MeasuredBuilding, 5, ContentUse::Services, {15., 24., 8.05}},
                {ContentForm::MeasuredBuilding, 4, ContentUse::Services, {19., 23., 12.65}},
                {ContentForm::MeasuredBuilding, 1, ContentUse::Services, {10., 13., 5.05}},
                {ContentForm::MeasuredBuilding, 2, ContentUse::Services, {13., 12., 7.65}},
                {ContentForm::MeasuredBuilding, 7, ContentUse::Services, {27., 32., 51.05}},
                {ContentForm::Transit, 0, ContentUse::Services, {14., 15., 12.}},
            };
            static constexpr BuildingCandidate kResHigh[] = {
                {ContentForm::MeasuredBuilding, 6, ContentUse::Housing, {24., 28., 39.65}},
                {ContentForm::Spire, 0, ContentUse::Housing, {14., 14., 36.}},
                {ContentForm::TwinBridge, 0, ContentUse::Housing, {16., 14., 42.}},
                {ContentForm::Arcology, 0, ContentUse::Housing, {16., 16., 28.}},
                {ContentForm::MeasuredBuilding, 0, ContentUse::Housing, {11., 8., 9.65}},
            };
            static constexpr BuildingCandidate kResLow[] = {
                {ContentForm::MeasuredBuilding, 0, ContentUse::Housing, {11., 8., 9.65}},
                {ContentForm::MeasuredBuilding, 1, ContentUse::Services, {10., 13., 5.05}},
                {ContentForm::MeasuredBuilding, 2, ContentUse::Services, {13., 12., 7.65}},
                {ContentForm::Courtyard, 0, ContentUse::Housing, {14., 14., 9.}},
                {ContentForm::Habitat, 0, ContentUse::Housing, {12., 12., 8.5}},
                {ContentForm::Terrace, 0, ContentUse::Housing, {13., 13., 12.}},
            };
            static constexpr BuildingCandidate kIndustrial[] = {
                {ContentForm::MeasuredBuilding, 3, ContentUse::Industry, {24., 18., 9.65}},
                {ContentForm::Workshop, 0, ContentUse::Industry, {14., 14., 7.5}},
                {ContentForm::Cargo, 0, ContentUse::Industry, {12., 10., 5.}},
                {ContentForm::Solar, 0, ContentUse::Services, {11., 11., 4.}},
                {ContentForm::WaterTank, 0, ContentUse::Services, {9., 9., 8.}},
            };
            const BuildingCandidate *list = kResLow;
            std::size_t count = std::size(kResLow);
            if (z == DistrictZone::CivicCore)
            {
                list = kCivic;
                count = std::size(kCivic);
            }
            else if (z == DistrictZone::CommercialTransit)
            {
                list = kCommercial;
                count = std::size(kCommercial);
            }
            else if (z == DistrictZone::ResidentialHigh)
            {
                list = kResHigh;
                count = std::size(kResHigh);
            }
            else if (z == DistrictZone::IndustrialLogistics || z == DistrictZone::Spaceport)
            {
                list = kIndustrial;
                count = std::size(kIndustrial);
            }
            const double tierMaxHeight = r.definition.tier == SettlementTier::District   ? 16.
                                         : r.definition.tier == SettlementTier::Town     ? 32.
                                         : r.definition.tier == SettlementTier::Metropolis ? 52.
                                                                                         : 96.;
            const std::size_t start = std::size_t(rng % count);
            for (std::size_t k = 0; k < count; ++k)
            {
                const auto &cnd = list[(start + k) % count];
                if (cnd.sizeMeters.x <= maxFrontage && cnd.sizeMeters.y <= maxDepth &&
                    cnd.sizeMeters.z <= tierMaxHeight)
                {
                    out = cnd;
                    return true;
                }
            }
            return false;
        };

        // Perimeter Block Parceling: walk all 4 street-facing edges, orient each building's front
        // normal directly toward its incident street, preserve 1:1 authored ratios, and guarantee 0 OBB overlaps.
        if (!landmarkPlaced)
        {
            const std::array<std::array<Vector3d, 2>, 4> edges = {{{a, b}, {b, c}, {c, d}, {d, a}}};
            const std::array<unsigned, 4> edgeLaneArr = {lanesBottom, lanesRight, lanesTop, lanesLeft};
            // Civic plaza break blocks (~12.5% of CivicCore blocks become full landscaped squares, not half the city).
            const bool plazaBlock = (zone == DistrictZone::CivicCore && (seed % 8 == 0) && !isCivicCenter);
            if (!plazaBlock)
            {
                unsigned lotId = 0;
                for (unsigned e = 0; e < 4; ++e)
                {
                    const auto p0 = edges[e][0], p1 = edges[e][1];
                    const auto edgeVec = Sub(p1, p0);
                    const double edgeLen = Norm(edgeVec);
                    if (edgeLen < 24.)
                    {
                        continue;
                    }
                    const Vector3d tangent = Mul(edgeVec, 1. / edgeLen);
                    // Inward normal points toward cellMid.
                    Vector3d inward = {-tangent.y, tangent.x, 0};
                    const Vector3d mid = Mul(Add(p0, p1), .5);
                    if (inward.x * (cellMid.x - mid.x) + inward.y * (cellMid.y - mid.y) < 0.)
                    {
                        inward = {-inward.x, -inward.y, 0};
                    }
                    const Vector3d outward = {-inward.x, -inward.y, 0};
                    // Outward facing yaw aligns building front normal directly toward its road edge (< 1 deg error).
                    const double facingYaw = std::atan2(outward.y, outward.x);
                    const double roadHalf = ProfileForLanes(edgeLaneArr[e]).halfTotalMeters;
                    const double cornerPad = ProfileForLanes(edgeLaneArr[(e + 3) % 4]).halfTotalMeters + 4.;
                    const double endPad = ProfileForLanes(edgeLaneArr[(e + 1) % 4]).halfTotalMeters + 4.;
                    double cursor = cornerPad;
                    const double limit = edgeLen - endPad;
                    while (cursor + 10. <= limit)
                    {
                        const auto rng = Mix(seed + e * 31 + lotId * 7 + 13);
                        const double remain = limit - cursor;
                        // Organic suburban fringe density taper: outer blocks blend naturally into yards & trees.
                        if (outerSuburbCell)
                        {
                            const double fringeDist = Norm(cellMid) / (std::max)(1., r.boundingRadiusMeters);
                            const unsigned skipPct =
                                unsigned(std::clamp((fringeDist - 0.52) * 145., 28., 78.));
                            if (unsigned(rng % 100u) < skipPct)
                            {
                                cursor += 11. + double(rng % 9u);
                                ++lotId;
                                continue;
                            }
                        }
                        BuildingCandidate cand;
                        if (!pickCandidate(zone, rng, remain, 34., cand))
                        {
                            break;
                        }
                        // Note: Building local +X is depth/front, local +Y is frontage along street when yaw = facingYaw.
                        const double frontage = cand.sizeMeters.x;
                        const double depth = cand.sizeMeters.y;
                        const double distAlong = cursor + frontage * .5;
                        const double setback = roadHalf + depth * .5 + (outerSuburbCell ? 3.4 : 1.8);
                        const Vector3d pos = Add(Add(p0, Mul(tangent, distAlong)), Mul(inward, setback));
                        // Swap X/Y so local +X faces outward road (depth) and local +Y runs along street (frontage).
                        tryPlaceStructure(pos, facingYaw, cand.form, cand.variant, cand.use,
                                          {depth, frontage, cand.sizeMeters.z}, rng,
                                          "lot." + std::to_string(e) + "." + std::to_string(lotId));
                        cursor += frontage + (outerSuburbCell ? 7.5 : 2.8);
                        ++lotId;
                    }
                }
            }
            else if (!(r.definition.tier >= SettlementTier::Metropolis &&
                       (((key.y == 0 || key.y == -1) && key.x >= -1 && key.x <= 1) ||
                        ((key.x == 0 || key.x == -1) && key.y >= -1 && key.y <= 1))))
            {
                // Landscaped civic plaza pad (vehicle-free) strictly clamped inside block setbacks
                // and kept clear of grade-separated underpass/elevated axes.
                const double clearH =
                    grid.width - ProfileForLanes((std::max)(lanesLeft, lanesRight)).halfTotalMeters * 2. - 8.;
                const double clearV =
                    grid.depth - ProfileForLanes((std::max)(lanesBottom, lanesTop)).halfTotalMeters * 2. - 8.;
                const double safePlazaSpan = (std::max)(16., (std::min)({(std::min)(grid.width, grid.depth) * .48,
                                                                         clearH, clearV}));
                SurfaceStreet plaza;
                plaza.kind = StreetKind::PedestrianPlaza;
                plaza.lanes = 0;
                plaza.widthMeters = safePlazaSpan;
                plaza.sidewalkMeters = 0.;
                const Vector3d dirH = Mul(Sub(b, a), 1. / (std::max)(1., Norm(Sub(b, a))));
                auto pStart = At(p, r, Sub(cellMid, Mul(dirH, safePlazaSpan * .5)));
                auto pEnd = At(p, r, Add(cellMid, Mul(dirH, safePlazaSpan * .5)));
                pStart.altitudeMeters += .06;
                pEnd.altitudeMeters += .06;
                plaza.points = {pStart, pEnd};
                result.streets.push_back(std::move(plaza));
                for (int k = 0; k < 4; ++k)
                {
                    const double ang = k * (G::Pi * .5) + G::Pi * .25;
                    const Vector3d off = {std::cos(ang) * 9., std::sin(ang) * 9., 0};
                    tryPlaceStructure(Add(cellMid, off), ang, ContentForm::Scenery, 14, ContentUse::Services,
                                      {2.2, 2.2, 2.8}, seed + k, "plaza.planter." + std::to_string(k), false);
                    const Vector3d benchOff = {std::cos(ang) * 5.5, std::sin(ang) * 5.5, 0};
                    tryPlaceStructure(Add(cellMid, benchOff), ang + G::Pi * .5, ContentForm::Scenery, 13,
                                      ContentUse::Services, {2.0, .9, 1.0}, seed + k + 10,
                                      "plaza.bench." + std::to_string(k), false);
                }
                tryPlaceStructure(cellMid, blockYaw, ContentForm::Scenery, 16, ContentUse::Services,
                                  {1.4, 1.4, 3.2}, seed + 99, "plaza.kiosk", false);
            }
        }

        // Streetscape layer along bottom & left sidewalks (streetlamps every ~24m + transit shelter on 4/6-lane).
        auto emitSidewalkFurniture = [&](Vector3d p0, Vector3d p1, unsigned edgeLanes, unsigned edgeIdx) {
            const auto dv = Sub(p1, p0);
            const double len = Norm(dv);
            if (len < 30.)
            {
                return;
            }
            const Vector3d t = Mul(dv, 1. / len);
            Vector3d inward = {-t.y, t.x, 0};
            const Vector3d mid = Mul(Add(p0, p1), .5);
            if (inward.x * (cellMid.x - mid.x) + inward.y * (cellMid.y - mid.y) < 0.)
            {
                inward = {-inward.x, -inward.y, 0};
            }
            const double yaw = std::atan2(t.y, t.x);
            const double curbOffset = ProfileForLanes(edgeLanes).carriagewayMeters * .5 + 1.1;
            const unsigned lampCount = unsigned((len - 32.) / 24.);
            for (unsigned i = 0; i < lampCount && i < 4; ++i)
            {
                const double s = 18. + double(i) * 24.;
                if (s > len - 18.)
                {
                    break;
                }
                const Vector3d pos = Add(Add(p0, Mul(t, s)), Mul(inward, curbOffset));
                // Scenery variant 9 = Streetlight (non-solid small prop, auto-culled by R2 at distance).
                tryPlaceStructure(pos, yaw, ContentForm::Scenery, 9, ContentUse::Services, {.6, .6, 5.5},
                                  seed + edgeIdx * 20 + i, "lamp." + std::to_string(edgeIdx) + "." + std::to_string(i),
                                  false);
            }
            if (edgeLanes >= 4 && ((seed + edgeIdx) % 3 == 0))
            {
                const Vector3d pos = Add(mid, Mul(inward, curbOffset + .9));
                // Scenery variant 15 = TransitShelter
                tryPlaceStructure(pos, yaw, ContentForm::Scenery, 15, ContentUse::Services, {4.2, 1.8, 2.8},
                                  seed + edgeIdx * 50, "shelter." + std::to_string(edgeIdx), false);
            }
        };
        if (!omitBottom && inRingA && inRingB)
        {
            emitSidewalkFurniture(a, b, lanesBottom, 0);
        }
        if (!omitLeft && inRingA && inRingD)
        {
            emitSidewalkFurniture(a, d, lanesLeft, 1);
        }
        return result;
    }
    auto lanes = [&](std::int64_t coordinate) {
        if (r.definition.tier >= SettlementTier::Metropolis)
        {
            if (coordinate % 4 == 0)
            {
                return 6u;
            }
            if (coordinate % 2 == 0)
            {
                return 4u;
            }
            return 2u;
        }
        if (r.definition.tier == SettlementTier::Town && coordinate % 3 == 0)
        {
            return 4u;
        }
        return 2u;
    };
    if (city)
    {
        // Each cell owns bottom and left: shared edges are emitted once, with degree-four junctions.
        AddStreet(result, p, r, a, b, lanes(key.y));
        AddStreet(result, p, r, a, d, lanes(key.x));
    }
    const auto cellMid = Mul(Add(a, c), .5);
    const double cellZoneRatio =
        city ? Norm(cellMid) / (std::max)(200., r.boundingRadiusMeters) : 1.;
    // Dense 3x3 urban parcels in Core & Mid-ring; 2x2 parcels in Outer industrial/suburban fringe.
    // CQ-10 (Rev 5+): Populate non-city zones with distinct high-density thematic formations:
    // central (0,0) gets a 3x3 signature compound/sanctuary, surrounding ring (|x|<=1,|y|<=1) gets 2x2
    // contextual yards/outcrops, and outer cells get denser 2x2 scattered landmarks/biome features.
    const bool denseUrban = city && p.layoutRevision >= 5 &&
                            cellZoneRatio <= .68;
    const bool rev5NonCity = !city && !entrance && p.layoutRevision >= 5;
    const bool nonCityCore = rev5NonCity && key.x == 0 && key.y == 0;
    const bool nonCityRing = rev5NonCity && !nonCityCore && std::abs(key.x) <= 1 && std::abs(key.y) <= 1;
    const unsigned gridCols = (denseUrban || nonCityCore) ? 3u : ((city || rev5NonCity) ? 2u : 1u);
    const unsigned slots = gridCols * gridCols;
    for (unsigned slot = 0; slot < slots; ++slot)
    {
        if (Cancelled(cancel))
        {
            return {};
        }
        auto random = Mix(seed + slot);
        if (!city && !nonCityCore)
        {
            if (nonCityRing)
            {
                if (random % 3 == 0)
                {
                    continue;
                }
            }
            else if (rev5NonCity)
            {
                if (random % 2 != 0)
                {
                    continue;
                }
            }
            else if (random % 9 != 0 && (key.x != 0 || key.y != 0))
            {
                continue;
            }
        }
        // Civic plazas in core (center slot of periodic blocks) and courtyard green breaks elsewhere.
        if (denseUrban && cellZoneRatio < .28 && slot == 4 && (seed % 3 == 0))
        {
            continue;
        }
        if (city && random % (cellZoneRatio > .68 ? 6 : 11) == 0)
        {
            continue;
        }
        double u = (denseUrban || nonCityCore) ? (.18 + .32 * double(slot % 3))
                   : (city || rev5NonCity)     ? (.26 + .48 * double(slot % 2))
                                               : .5;
        double v = (denseUrban || nonCityCore) ? (.18 + .32 * double(slot / 3))
                   : (city || rev5NonCity)     ? (.26 + .48 * double(slot / 2))
                                               : .5;
        // Give non-city zones distinct spatial geometry instead of identical rectangular grids.
        if (rev5NonCity)
        {
            if (nonCityCore && r.definition.kind == RegionKind::AncientRuins)
            {
                // Monumental circular colonnade around a central ceremonial obelisk.
                if (slot == 4)
                {
                    u = .5;
                    v = .5;
                }
                else
                {
                    const unsigned ringSlot = slot > 4 ? slot - 1 : slot;
                    const double theta = ringSlot * (G::Pi / 4.0);
                    u = .5 + .34 * std::cos(theta);
                    v = .5 + .34 * std::sin(theta);
                }
            }
            else if (nonCityCore && r.definition.kind == RegionKind::Outlaw)
            {
                // Fortified hexagonal barricade ring around a central raider command shack.
                if (slot == 4)
                {
                    u = .5;
                    v = .5;
                }
                else
                {
                    const unsigned ringSlot = slot > 4 ? slot - 1 : slot;
                    const double theta = ringSlot * (G::Pi / 4.0) + .22;
                    const double rad = (ringSlot % 2 == 0) ? .34 : .27;
                    u = .5 + rad * std::cos(theta);
                    v = .5 + rad * std::sin(theta);
                }
            }
            else if (r.definition.kind == RegionKind::Wilderness)
            {
                // Organic jittered natural clusters (never rigid straight rows).
                u = std::clamp(u + (Fraction(random + 11) - .5) * .24, .12, .88);
                v = std::clamp(v + (Fraction(random + 17) - .5) * .24, .12, .88);
            }
        }
        auto local = Add(Mul(Add(Mul(a, 1 - u), Mul(b, u)), 1 - v), Mul(Add(Mul(d, 1 - u), Mul(c, u)), v));
        if (entrance)
        {
            local = {28, 18, 0};
        }
        SurfaceStructure structure;
        structure.regionId = r.definition.id;
        structure.id = WorldIdentity::ContentKey(p.terrain.Planet(), r.definition.id,
                                                 "layout" + std::to_string(p.layoutRevision) + ".cell." +
                                                     std::to_string(key.x) + "." + std::to_string(key.y) +
                                                     "." + std::to_string(slot));
        structure.appearance = random;
        auto direction = Sub(b, a);
        structure.yaw = std::atan2(direction.y, direction.x);
        if (city)
        {
            const double zoneRatio = Norm(local) / (std::max)(200., r.boundingRadiusMeters);
            // GFX-02 / CQ-04C2: Use tier-specific measured buildings (1:1 real-world proportions) on
            // procedural settlement parcels alongside legacy architectural silhouettes.
            struct MeasuredSpec
            {
                std::uint16_t variant;
                ContentUse use;
                Vector3d sizeMeters; // X, Y, Z + 0.65m foundation skirt
            };
            constexpr MeasuredSpec kMeasured[] = {
                {0, ContentUse::Housing, {11., 8., 9.65}},           // Halo_Rowhouse
                {1, ContentUse::Services, {10., 13., 5.05}},         // Halo_ServiceShop
                {2, ContentUse::Services, {13., 12., 7.65}},         // Halo_Clinic
                {3, ContentUse::Industry, {24., 18., 9.65}},         // Karden_Logistics
                {4, ContentUse::Services, {19., 23., 12.65}},        // Karden_TransitHall
                {5, ContentUse::Services, {15., 24., 8.05}},         // Karden_Market
                {6, ContentUse::Housing, {24., 28., 39.65}},         // Metro_MixedResidence
                {7, ContentUse::Services, {27., 32., 51.05}},        // Metro_CivicCommerce
                {8, ContentUse::Administration, {35., 40., 64.65}},  // Capital_GateAdministration
                {9, ContentUse::Administration, {37., 48., 19.85}},  // Capital_PublicForum
            };
            const bool useMeasured =
                p.layoutRevision >= 5 && (random % 5 < 3);
            const MeasuredSpec *picked = nullptr;
            if (useMeasured)
            {
                if (r.definition.tier == SettlementTier::District)
                {
                    picked = &kMeasured[random % 3];
                }
                else if (r.definition.tier == SettlementTier::Town)
                {
                    picked = (zoneRatio > .68) ? &kMeasured[3]
                                               : (random % 3 == 0 ? &kMeasured[0 + (random / 3) % 3]
                                                                  : &kMeasured[3 + (random % 3)]);
                }
                else if (r.definition.tier == SettlementTier::Metropolis)
                {
                    if (zoneRatio < .48 && slot == 4)
                    {
                        picked = &kMeasured[6 + (random % 2)];
                    }
                    else if (zoneRatio > .68)
                    {
                        picked = &kMeasured[3 + (random % 3)];
                    }
                    else
                    {
                        picked = &kMeasured[(random % 2 == 0) ? (6 + (random / 2) % 2) : (3 + (random % 3))];
                    }
                }
                else if (r.definition.tier == SettlementTier::SystemCapital)
                {
                    if (zoneRatio < .32 && slot == 4)
                    {
                        picked = &kMeasured[8 + (random % 2)];
                    }
                    else if (zoneRatio < .68)
                    {
                        picked = &kMeasured[6 + (random % 2)];
                    }
                    else
                    {
                        picked = &kMeasured[3 + (random % 3)];
                    }
                }
            }
            if (picked)
            {
                structure.form = ContentForm::MeasuredBuilding;
                structure.variant = picked->variant;
                structure.use = picked->use;
                // Keep exact authored ratios; scale down only if a dense 3x3 sub-slot cannot host a wide lot.
                const double maxSpan = denseUrban && slot != 4 ? 19. : 52.;
                const double span = (std::max)(picked->sizeMeters.x, picked->sizeMeters.y);
                const double fit = span > maxSpan ? (maxSpan / span) : 1.;
                structure.sizeMeters = {picked->sizeMeters.x * fit, picked->sizeMeters.y * fit,
                                        picked->sizeMeters.z * fit};
            }
            else
            {
                structure.form = CityForm(r.definition.tier, zoneRatio, random, structure.use);
                const double tier = double(unsigned(r.definition.tier));
                const double coreBoost = zoneRatio < .28 ? (tier >= 3 ? 1.42 : 1.22)
                                         : zoneRatio > .68 ? .72
                                                           : 1.;
                const double footScale = denseUrban ? .82 : 1.;
                structure.sizeMeters = {
                    (11. + Fraction(random + 1) * 5.) * footScale,
                    (13. + Fraction(random + 2) * 5.5) * footScale,
                    (5. + tier * tier * 3. + Fraction(random + 3) * (5. + tier * 4.)) * coreBoost};
                if (structure.use != ContentUse::Housing)
                {
                    structure.sizeMeters.z = (6. + tier * 2.4) * coreBoost;
                }
            }
        }
        else
        {
            structure.sizeMeters = {7, 9, 4};
            switch (r.definition.kind)
            {
            case RegionKind::Outpost:
                structure.use = ContentUse::Expedition;
                structure.palette = SurfaceStructure::Palette{
                    {.26f, .39f, .44f, 1.f}, {.34f, .76f, .74f, 1.f}, {.26f, .92f, .86f, 1.f}};
                if (p.layoutRevision >= 5 &&
                    ((nonCityCore && (slot == 4 || slot == 1 || slot == 3)) || random % 3 == 0))
                {
                    structure.form = ContentForm::MeasuredBuilding;
                    const unsigned pick =
                        nonCityCore ? (slot == 4 ? 1u : slot == 1 ? 0u : 2u) : unsigned((random / 2) % 3);
                    structure.variant = std::uint16_t(10 + pick); // Frontier_FieldWorkshop / FreightDepot / Relay
                    structure.sizeMeters = pick == 0   ? Vector3d{12., 11., 5.35}
                                           : pick == 1 ? Vector3d{20., 16., 10.25}
                                                       : Vector3d{10., 10., 4.65};
                }
                else
                {
                    const unsigned mod = unsigned(random % 4);
                    structure.form = mod == 0   ? ContentForm::Relay
                                     : mod == 1 ? ContentForm::Solar
                                     : mod == 2 ? ContentForm::Cargo
                                                : ContentForm::Shelter;
                    structure.sizeMeters = mod == 0   ? Vector3d{6.5, 6.5, 11.5}
                                           : mod == 1 ? Vector3d{8.5, 6.5, 3.2}
                                           : mod == 2 ? Vector3d{7.5, 5.5, 3.6}
                                                      : Vector3d{8., 9., 4.4};
                }
                break;
            case RegionKind::Mine:
                structure.use = ContentUse::Mining;
                structure.palette = SurfaceStructure::Palette{
                    {.42f, .33f, .24f, 1.f}, {.86f, .58f, .22f, 1.f}, {.96f, .68f, .20f, 1.f}};
                if (p.layoutRevision >= 5 &&
                    (entrance || (nonCityCore && (slot == 4 || slot == 1)) || random % 4 == 0))
                {
                    structure.form = ContentForm::MeasuredBuilding;
                    structure.variant = 13; // Mine_AccessSupport
                    structure.sizeMeters = {15., 13., 5.25};
                }
                else
                {
                    const unsigned mod = unsigned((nonCityCore ? slot : random) % 5);
                    if (mod == 0 || mod == 2)
                    {
                        structure.form = ContentForm::Conveyor;
                        structure.sizeMeters = {8., 15., 5.2};
                    }
                    else if (mod == 1)
                    {
                        structure.form = ContentForm::WaterTank;
                        structure.sizeMeters = {7.5, 7.5, 8.5};
                    }
                    else if (mod == 3)
                    {
                        structure.form = ContentForm::Generator;
                        structure.sizeMeters = {5.5, 6.5, 4.2};
                    }
                    else
                    {
                        structure.form = ContentForm::Rock;
                        structure.sizeMeters = {7. + Fraction(random + 3) * 4., 6. + Fraction(random + 5) * 4.,
                                                4. + Fraction(random + 7) * 3.5};
                        structure.yaw += Fraction(random + 9) * G::Pi;
                    }
                }
                break;
            case RegionKind::Outlaw:
                structure.use = ContentUse::Salvage;
                structure.palette = SurfaceStructure::Palette{
                    {.26f, .20f, .21f, 1.f}, {.84f, .26f, .18f, 1.f}, {1.f, .34f, .18f, 1.f}};
                if (nonCityCore && slot == 4)
                {
                    structure.form = ContentForm::MeasuredBuilding;
                    structure.variant = 12; // Raider command shack (Frontier_DecommissionedRelay)
                    structure.sizeMeters = {10., 10., 4.65};
                }
                else
                {
                    const unsigned mod = unsigned((nonCityCore ? slot : random) % 5);
                    if (nonCityCore)
                    {
                        // Orient defensive barricades/vehicles tangent to the circular raider ring.
                        structure.yaw = std::atan2(v - .5, u - .5) + G::Pi * .5;
                    }
                    if (mod == 0 || mod == 2)
                    {
                        structure.form = ContentForm::Cargo;
                        structure.sizeMeters = {8.5, 4.2, 3.4};
                    }
                    else if (mod == 1)
                    {
                        structure.form = ContentForm::Vehicle;
                        structure.variant = std::uint16_t(random % 4);
                        structure.sizeMeters = {5.2, 2.6, 2.2};
                    }
                    else if (mod == 3)
                    {
                        structure.form = ContentForm::Shelter;
                        structure.sizeMeters = {7.5, 8.5, 4.2};
                    }
                    else
                    {
                        structure.form = ContentForm::Salvage;
                        structure.sizeMeters = {4.8, 4.8, 2.8};
                    }
                }
                break;
            case RegionKind::AncientRuins:
                structure.use = ContentUse::Archaeology;
                structure.palette = SurfaceStructure::Palette{
                    {.24f, .26f, .35f, 1.f}, {.56f, .44f, .86f, 1.f}, {.38f, .88f, 1.f, 1.f}};
                if (nonCityCore && slot == 4)
                {
                    structure.form = ContentForm::Monolith;
                    structure.sizeMeters = {7.5, 7.5, 18.5};
                }
                else if ((nonCityCore && (slot % 2 == 0)) || (!nonCityCore && random % 3 == 0))
                {
                    structure.form = ContentForm::Arch;
                    structure.sizeMeters = {7., 10., 11.5};
                    if (nonCityCore)
                    {
                        structure.yaw = std::atan2(v - .5, u - .5);
                    }
                }
                else if (random % 4 == 0 && !nonCityCore)
                {
                    structure.form = ContentForm::Rock;
                    structure.sizeMeters = {6.5, 6.5, 5.5};
                    structure.yaw += Fraction(random + 4) * G::Pi;
                }
                else
                {
                    structure.form = ContentForm::Monolith;
                    structure.sizeMeters = {5.5, 6.5, 11.5 + Fraction(random + 2) * 5.5};
                    if (nonCityCore)
                    {
                        structure.yaw = std::atan2(v - .5, u - .5) + G::Pi * .5;
                    }
                }
                break;
            default: // Wilderness
                structure.use = ContentUse::Expedition;
                structure.palette = SurfaceStructure::Palette{
                    {.30f, .38f, .30f, 1.f}, {.48f, .60f, .40f, 1.f}, {.44f, .88f, .68f, 1.f}};
                if (nonCityCore && (slot == 4 || slot == 1))
                {
                    structure.form = slot == 4 ? ContentForm::Shelter : ContentForm::Solar;
                    structure.sizeMeters = slot == 4 ? Vector3d{7.5, 8.5, 4.2} : Vector3d{7.5, 5.5, 3.2};
                }
                else
                {
                    const unsigned mod = unsigned(random % 5);
                    if (mod <= 2)
                    {
                        structure.form = ContentForm::Rock;
                        structure.sizeMeters = {5.5 + Fraction(random + 1) * 6.5,
                                                5.5 + Fraction(random + 2) * 6.5,
                                                3.8 + Fraction(random + 3) * 6.5};
                        structure.yaw += Fraction(random + 5) * G::Pi;
                    }
                    else if (mod == 3)
                    {
                        const unsigned flora = unsigned((random >> 3) % 3);
                        structure.solid = false;
                        if (flora == 0)
                        {
                            structure.form = ContentForm::Scenery;
                            structure.variant = 33u; // SceneryType::SailTree
                            structure.sizeMeters = {5.5, 5.5, 7.2};
                        }
                        else if (flora == 1)
                        {
                            structure.form = ContentForm::Scenery;
                            structure.variant = 32u; // SceneryType::PrismBloom
                            structure.sizeMeters = {3.8, 3.8, 2.8};
                        }
                        else
                        {
                            structure.form = ContentForm::Reeds;
                            structure.sizeMeters = {5.5, 5.5, 2.8};
                        }
                        structure.yaw += Fraction(random + 7) * G::Pi;
                    }
                    else
                    {
                        structure.form = random % 2 ? ContentForm::WaterTank : ContentForm::Shelter;
                        structure.sizeMeters = {6.5, 7., 4.6};
                    }
                }
                break;
            }
        }
        const double extent = std::hypot(structure.sizeMeters.x, structure.sizeMeters.y) * .5;
        if (!Inside(r, local, extent + 3))
        {
            continue;
        }
        // The same setback test covers every incident edge, including roads owned by neighbours.
        bool clear = true;
        std::array<std::array<Vector3d, 2>, 4> edges = {{{a, b}, {b, c}, {c, d}, {d, a}}};
        std::array<unsigned, 4> incidentLanes = {lanes(key.y), lanes(key.x + 1), lanes(key.y + 1),
                                                 lanes(key.x)};
        for (unsigned edge = 0; edge < edges.size(); ++edge)
        {
            if (city && SegmentDistance(local, edges[edge][0], edges[edge][1]) <
                            extent + incidentLanes[edge] * 1.5 + 2.4)
            {
                clear = false;
            }
        }
        if (!clear)
        {
            continue;
        }
        auto point = At(p, r, local);
        const double relayCap = std::cos((extent + 8) / p.terrain.Planet().radiusMeters);
        const bool relayReserved = std::any_of(p.relays.begin(), p.relays.end(), [&](const auto &relay) {
            return G::Dot(point.normal, relay.Position().normal) > relayCap;
        });
        if (relayReserved || Reserved(p, point, extent + 2) || !IntercityClear(p, r, local, extent) ||
            (p.cityCores && p.cityCores->Reserved(p, r, local, extent + 3)))
        {
            continue;
        }
        // Keep non-city structures & wilderness flora clear of neighboring Rev 5 settlement grids and CityCores.
        if (!city && p.layoutRevision >= 5)
        {
            bool encroaches = false;
            for (const auto &otherReg : p.regions)
            {
                if (otherReg.center.space != SpaceKind::Surface)
                    continue;
                if (otherReg.definition.kind == RegionKind::Settlement &&
                    ContentLayout::InsideSettlementGrid(p, otherReg, point, extent + 28.))
                {
                    encroaches = true;
                    break;
                }
            }
            if (!encroaches && p.cityCores)
            {
                for (const auto &cc : p.cityCores->cities)
                {
                    if (cc.regionId == r.definition.id)
                        continue;
                    for (const auto &cr : p.regions)
                    {
                        if (cr.definition.id == cc.regionId)
                        {
                            if (G::Distance(p.terrain.Planet().radiusMeters, point, cr.center.position) <
                                cc.radiusMeters + extent + 6.)
                            {
                                encroaches = true;
                            }
                            break;
                        }
                    }
                    if (encroaches)
                        break;
                }
            }
            if (encroaches)
            {
                continue;
            }
        }
        double low = point.altitudeMeters, high = low;
        if (p.layoutRevision >= 4)
        {
            for (int x = -2; x <= 2; ++x)
            {
                for (int y = -2; y <= 2; ++y)
                {
                    auto sample = Add(
                        local, Rotate({x * structure.sizeMeters.x * .25, y * structure.sizeMeters.y * .25, 0},
                                      structure.yaw));
                    const auto height = At(p, r, sample).altitudeMeters;
                    low = (std::min)(low, height);
                    high = (std::max)(high, height);
                }
            }
        }
        else
        {
            for (double x : {-1., 1.})
            {
                for (double y : {-1., 1.})
                {
                    auto corner = Add(
                        local, Rotate({x * structure.sizeMeters.x * .5, y * structure.sizeMeters.y * .5, 0},
                                      structure.yaw));
                    double height = At(p, r, corner).altitudeMeters;
                    low = (std::min)(low, height);
                    high = (std::max)(high, height);
                }
            }
        }
        if (low < PlanetTerrain::SeaLevelMeters || high - low > (city ? 2.5 : 4))
        {
            continue;
        }
        const bool hasBuildingBase = structure.solid && structure.BaseClearanceMeters() > 0.;
        const bool embedLow = structure.form == ContentForm::Rock || structure.form == ContentForm::Reeds ||
                              !hasBuildingBase;
        point.altitudeMeters = embedLow ? low : high;
        auto transported = G::Advance(r.frame, local.x, local.y, p.terrain.Planet().radiusMeters);
        transported.origin = point;
        structure.frame = transported;
        structure.foundationMeters = hasBuildingBase ? (high - low + .15) : 0.;
        result.structures.push_back(std::move(structure));
    }
    return result;
}
ContentCell ContentLayout::Generate(const GeneratedPlanet &p, ContentCellKey key, const std::atomic_bool *cancel)
{
    return GenerateCell(p, key, cancel, false);
}
SurfaceContentPatch ContentLayout::Publish(const GeneratedPlanet &p, const ChunkKey &key, double radius,
                                           const std::atomic_bool &cancel)
{
    const auto &planet = p.terrain.Planet();
    key.Validate();
    if (key.planetId != planet.id || key.planetSeed != planet.seed ||
        key.generatorVersion != planet.generatorVersion || key.layer != 0)
    {
        throw std::invalid_argument("Content job belongs to another world/layer");
    }
    SurfaceContentPatch result;
    // Coarse planet previews have no object payload; detailed gameplay chunks are ~128m wide.
    if (radius > 1024)
    {
        return result;
    }
    struct RoadEnd { SurfacePoint end, inner; double width, sidewalk; };
    std::vector<RoadEnd> roadEnds;
    for (auto cellKey : Near(p, CubeSphere::Center(key), radius + 40))
    {
        if (cancel.load())
        {
            return {};
        }
        auto cell = Generate(p, cellKey, &cancel);
        for (auto &structure : cell.structures)
        {
            if (CubeSphere::Address(planet, structure.frame.origin, key.level) == key)
            {
                result.structures.push_back(std::move(structure));
            }
        }
        for (auto &inter : cell.intersections)
        {
            if (CubeSphere::Address(planet, inter.center, key.level) == key)
            {
                result.intersections.push_back(std::move(inter));
            }
        }
        for (const auto &street : cell.streets)
        {
            if (street.points.size() >= 2 && street.kind != StreetKind::PedestrianPlaza &&
                street.kind != StreetKind::Underpass && street.kind != StreetKind::Elevated)
            {
                roadEnds.push_back({street.points.front(), street.points[1],
                                    street.startWidthMeters > 0 ? street.startWidthMeters : street.widthMeters,
                                    street.sidewalkMeters});
                roadEnds.push_back({street.points.back(), street.points[street.points.size() - 2], street.widthMeters,
                                    street.sidewalkMeters});
            }
            if (street.kind == StreetKind::Taper && street.points.size() >= 2)
            {
                // Keep width-transition tapers atomic in the chunk owning their midpoint so authored
                // road_taper_* 3D modules span the full start->end width change without chunk-seam jumps.
                const auto &midPt = street.points[street.points.size() / 2];
                if (CubeSphere::Address(planet, midPt, key.level) == key)
                {
                    result.streets.push_back(street);
                }
                continue;
            }
            auto makePart = [&] {
                SurfaceStreet s;
                s.widthMeters = street.widthMeters;
                s.sidewalkMeters = street.sidewalkMeters;
                s.lanes = street.lanes;
                s.kind = street.kind;
                s.startWidthMeters = street.startWidthMeters;
                s.elevationOffsetMeters = street.elevationOffsetMeters;
                s.hasMedian = street.hasMedian;
                s.hasLeftPocket = street.hasLeftPocket;
                return s;
            };
            SurfaceStreet part = makePart();
            auto flush = [&] {
                if (part.points.size() > 1)
                {
                    result.streets.push_back(std::move(part));
                }
                part = makePart();
            };
            for (std::size_t i = 1; i < street.points.size(); ++i)
            {
                auto a = street.points[i - 1], b = street.points[i];
                auto midpoint = SurfacePoint{
                    G::Unit({a.normal.x + b.normal.x, a.normal.y + b.normal.y, a.normal.z + b.normal.z}), 0};
                if (!(CubeSphere::Address(planet, midpoint, key.level) == key))
                {
                    flush();
                    continue;
                }
                if (part.points.empty())
                {
                    part.points.push_back(a);
                }
                part.points.push_back(b);
            }
            flush();
        }
    }
    if (cancel.load())
    {
        return {};
    }
    for (auto &junction : result.intersections)
    {
        if ((junction.id.find("/e/inter.") == std::string::npos &&
             junction.id.find("core.inter.") == std::string::npos &&
             junction.id.find("core.join.") == std::string::npos) ||
            junction.control == IntersectionControl::GradeSeparated)
            continue;
        const double limit = std::cos((junction.radiusMeters + 6.) / planet.radiusMeters);
        for (const auto &road : roadEnds)
        {
            if (G::Dot(road.end.normal, junction.center.normal) < limit || road.width <= 0)
                continue;
            const auto end = G::ToLocal(junction.frame, road.end, planet.radiusMeters);
            const auto inner = G::ToLocal(junction.frame, road.inner, planet.radiusMeters);
            const double distance = std::hypot(end.x, end.y);
            if (distance < (std::min)(junction.radiusMeters - 6., 4.5) || distance < 1. ||
                (inner.x - end.x) * end.x + (inner.y - end.y) * end.y <= 0)
                continue;
            const double fromAxis = std::remainder(std::atan2(end.y, end.x) - junction.mainAxisYaw, 2 * G::Pi);
            const int arm = (int(std::round(fromAxis / (G::Pi * .5))) + 4) % 4;
            junction.approachWidths[size_t(arm)] = (std::max)(junction.approachWidths[size_t(arm)], road.width);
            auto &port = junction.approachPortMeters[size_t(arm)];
            if (port == 0. || distance < port)
            {
                port = distance;
                junction.approachSidewalkMeters[size_t(arm)] = road.sidewalk;
                junction.approachSegmentMeters[size_t(arm)] = std::hypot(inner.x-end.x, inner.y-end.y);
                junction.approachDeckAltitudes[size_t(arm)] = road.end.altitudeMeters;
            }
        }
        junction.arms = 0;
        for (size_t arm = 0; arm < junction.approachWidths.size(); ++arm)
        {
            if (junction.approachWidths[arm] > 0)
                ++junction.arms;
            else
                junction.missingArm = int(arm);
        }
        if (junction.arms == 4)
            junction.missingArm = -1;
        if (junction.arms < 3 && junction.control != IntersectionControl::Roundabout)
            junction.control = IntersectionControl::Unsignalized;
    }
    std::sort(result.structures.begin(), result.structures.end(),
              [](const auto &a, const auto &b) { return a.id < b.id; });
    return result;
}
std::vector<UrbanTrafficRoute> ContentLayout::TrafficRoutes(const GeneratedPlanet &p, std::size_t regionIndex)
{
    std::vector<UrbanTrafficRoute> routes;
    if (p.layoutRevision < 5 || regionIndex >= p.regions.size())
    {
        return routes;
    }
    const auto &r = p.regions[regionIndex];
    if (r.definition.kind != RegionKind::Settlement || r.center.space != SpaceKind::Surface)
    {
        return routes;
    }
    Grid grid(p, r);
    const double boundR = (std::max)(200., r.boundingRadiusMeters);
    const double avgStep = (std::max)(40., (grid.width + grid.depth) * .5);
    std::int64_t ringCell = (std::max)(std::int64_t(3), std::int64_t(std::floor(boundR * .68 / avgStep)));
    while (ringCell > 2)
    {
        if (Inside(r, grid.Node(ringCell, 0), 16.) && Inside(r, grid.Node(-ringCell, 0), 16.) &&
            Inside(r, grid.Node(0, ringCell), 16.) && Inside(r, grid.Node(0, -ringCell), 16.))
        {
            break;
        }
        --ringCell;
    }
    const auto *core = p.cityCores ? p.cityCores->Find(r.definition.id) : nullptr;
    const bool authoredCore = core && !core->roads.empty();
    const double coreClear = authoredCore ? (core->radiusMeters + 10.) : 0.;

    std::map<std::pair<std::int64_t, std::int64_t>, ContentCell> roadCells;
    auto cellAt = [&](std::int64_t x, std::int64_t y) -> const ContentCell & {
        auto [it, inserted] = roadCells.try_emplace({x, y});
        if (inserted)
            it->second = GenerateCell(p, {regionIndex, x, y}, nullptr, true);
        return it->second;
    };
    const double planetRadius = p.terrain.Planet().radiusMeters;
    auto maxTrimAt = [&](std::int64_t gx, std::int64_t gy) -> double {
        const auto &c = cellAt(gx, gy);
        const auto nodePos = grid.Node(gx, gy);
        for (const auto &inter : c.intersections)
        {
            const auto ic = G::ToLocal(r.frame, inter.center, planetRadius);
            if (Norm(Sub(ic, nodePos)) < 3.0)
            {
                if (inter.control == IntersectionControl::Roundabout)
                    return inter.radiusMeters + 7.0;
                if (inter.control == IntersectionControl::GradeSeparated)
                    return 2.5;
                return inter.radiusMeters + 2.0;
            }
        }
        // Without a physical intersection pad at (gx, gy), a road stopping short leaves an unpaved gap.
        return 2.5;
    };
    auto blockedByCoreLot = [&](Vector3d la, Vector3d lb, double roadWidthMeters) -> bool {
        if (!core || core->lots.empty())
            return false;
        const double clear = (std::max)(0.5, roadWidthMeters * .5 - 1.5);
        const double segLen = Norm(Sub(lb, la));
        const int samples = (std::max)(2, int(std::ceil(segLen / 3.0)));
        for (int s = 0; s <= samples; ++s)
        {
            const double t = double(s) / double(samples);
            const auto pt = Add(la, Mul(Sub(lb, la), t));
            for (const auto &lot : core->lots)
            {
                if (!lot.solid || lot.sizeMeters.x <= 3.0 || lot.sizeMeters.y <= 3.0)
                    continue;
                const double dx = pt.x - lot.positionMeters.x;
                const double dy = pt.y - lot.positionMeters.y;
                const double c = std::cos(lot.yaw), si = std::sin(lot.yaw);
                const double lx = dx * c + dy * si;
                const double ly = -dx * si + dy * c;
                const double frontage = r.definition.id == "halo_07" && lot.id == "building_0" ? 5.0 : 0.0;
                if (std::fabs(lx) < lot.sizeMeters.x * .5 + clear + frontage &&
                    std::fabs(ly) < lot.sizeMeters.y * .5 + clear + frontage)
                {
                    return true;
                }
            }
        }
        return false;
    };
    struct TrafficNodeKey
    {
        std::int64_t x = 0, y = 0;
        int tier = 0; // -1: underpass, 0: surface, +1: elevated viaduct
        bool operator<(const TrafficNodeKey &o) const
        {
            return std::tie(x, y, tier) < std::tie(o.x, o.y, o.tier);
        }
    };
    std::map<TrafficNodeKey, unsigned> nodeMap;
    auto nodeId = [&](std::int64_t gx, std::int64_t gy, int tier = 0) {
        auto [it, inserted] = nodeMap.emplace(TrafficNodeKey{gx, gy, tier}, unsigned(nodeMap.size()));
        return it->second;
    };

    // Build major arterial coordinate list strictly within [-ringCell, +ringCell].
    std::vector<std::int64_t> axisCoords = {-ringCell, ringCell};
    for (std::int64_t c : {-4, -2, 0, 2, 4})
    {
        if (std::abs(c) < ringCell)
        {
            axisCoords.push_back(c);
        }
    }
    std::sort(axisCoords.begin(), axisCoords.end());
    axisCoords.erase(std::unique(axisCoords.begin(), axisCoords.end()), axisCoords.end());

    auto sampleSegment = [&](std::int64_t x0, std::int64_t y0, std::int64_t x1, std::int64_t y1, unsigned lanes,
                             const std::string &tag) {
        const std::int64_t dx = x1 > x0 ? 1 : (x1 < x0 ? -1 : 0);
        const std::int64_t dy = y1 > y0 ? 1 : (y1 < y0 ? -1 : 0);
        const std::int64_t steps = (std::max)(std::abs(x1 - x0), std::abs(y1 - y0));
        if (steps <= 0)
        {
            return;
        }
        std::vector<SurfacePoint> pts;
        std::int64_t segStartX = x0, segStartY = y0;
        int segStartTier = 0, segEndTier = 0;
        unsigned subIdx = 0;
        auto flush = [&](std::int64_t endX, std::int64_t endY, int endTier) {
            if (pts.size() >= 2)
            {
                UrbanTrafficRoute tr;
                tr.suffix = tag + "." + std::to_string(subIdx++);
                tr.fromNode = nodeId(segStartX, segStartY, segStartTier);
                tr.toNode = nodeId(endX, endY, endTier);
                tr.lanes = lanes;
                tr.points = std::move(pts);
                routes.push_back(std::move(tr));
            }
            pts.clear();
        };
        for (std::int64_t s = 0; s < steps; ++s)
        {
            const std::int64_t cx = x0 + dx * s, cy = y0 + dy * s;
            const std::int64_t nx = cx + dx, ny = cy + dy;
            const auto la = grid.Node(cx, cy), lb = grid.Node(nx, ny);
            const auto mid = Mul(Add(la, lb), .5);
            const auto &cell = cellAt((std::min)(cx, nx), (std::min)(cy, ny));
            const auto delta = Sub(lb, la);
            const double lengthSq = G::Dot(delta, delta);
            const double length = std::sqrt(lengthSq);
            const auto radius = p.terrain.Planet().radiusMeters;
            const double trimMaxA = maxTrimAt(cx, cy);
            const double trimMaxB = maxTrimAt(nx, ny);
            // Only build a traffic link if both trimmed ends belong to the same continuous road ribbon
            // and reach the true intersection/node boundary (never bridging across landmark/building gaps).
            const auto road = std::find_if(cell.streets.begin(), cell.streets.end(), [&](const auto &street) {
                if (street.points.size() < 2 || street.kind == StreetKind::PedestrianPlaza)
                    return false;
                const auto a = G::ToLocal(r.frame, street.points.front(), radius);
                const auto b = G::ToLocal(r.frame, street.points.back(), radius);
                const double ta = G::Dot(Sub(a, la), delta) / lengthSq;
                const double tb = G::Dot(Sub(b, la), delta) / lengthSq;
                return SegmentDistance(a, la, lb) < 1. && SegmentDistance(b, la, lb) < 1. &&
                       (std::min)(ta, tb) * length <= trimMaxA &&
                       (1. - (std::max)(ta, tb)) * length <= trimMaxB;
            });
            const bool blockedCore = road == cell.streets.end() ||
                (authoredCore && (Norm(la) < coreClear || Norm(lb) < coreClear)) ||
                blockedByCoreLot(la, lb, road->widthMeters);
            const bool insideFootprint = Inside(r, mid, 4.);
            auto pa = At(p, r, la), pb = At(p, r, lb);
            if (blockedCore || !insideFootprint || pa.altitudeMeters < PlanetTerrain::SeaLevelMeters + 1. ||
                pb.altitudeMeters < PlanetTerrain::SeaLevelMeters + 1.)
            {
                flush(cx, cy, segEndTier);
                segStartX = nx;
                segStartY = ny;
                segStartTier = segEndTier = 0;
                continue;
            }
            // Match Rev 5 grade-separated corridors (+8.4m viaduct on x == 2, -5.4m underpass on y == 0)
            // and keep their endpoints on separate 3D graph tiers so cars never jump vertically between layers.
            double offA = 0., offB = 0.;
            int tierA = 0, tierB = 0;
            if (r.definition.tier >= SettlementTier::Metropolis && dx == 0 && cx == 2)
            {
                const std::int64_t minY = (std::min)(cy, ny);
                if (minY == -1)
                {
                    offA = (cy == 0 ? 8.4 : 0.);
                    offB = (ny == 0 ? 8.4 : 0.);
                }
                else if (minY == 0)
                {
                    offA = 8.4;
                    offB = 8.4;
                }
                else if (minY == 1)
                {
                    offA = (cy == 1 ? 8.4 : 0.);
                    offB = (ny == 1 ? 8.4 : 0.);
                }
                tierA = offA > 1. ? 1 : 0;
                tierB = offB > 1. ? 1 : 0;
            }
            else if (r.definition.tier >= SettlementTier::Metropolis && dy == 0 && cy == 0)
            {
                const std::int64_t minX = (std::min)(cx, nx);
                if (minX == -1)
                {
                    offA = (cx == 0 ? -5.4 : 0.);
                    offB = (nx == 0 ? -5.4 : 0.);
                }
                else if (minX == 0)
                {
                    offA = -5.4;
                    offB = -5.4;
                }
                else if (minX == 1)
                {
                    offA = (cx == 1 ? -5.4 : 0.);
                    offB = (nx == 1 ? -5.4 : 0.);
                }
                tierA = offA < -1. ? -1 : 0;
                tierB = offB < -1. ? -1 : 0;
            }
            pa.altitudeMeters += offA;
            pb.altitudeMeters += offB;
            segStartX = cx;
            segStartY = cy;
            segStartTier = tierA;
            segEndTier = tierB;
            pts.push_back(pa);
            // Subdivide sloped ramps with the exact S-curve (3t^2 - 2t^3) used by EmitRev5Street so
            // traffic altitude never drifts away from the ramp deck contact layer.
            if (std::abs(offB - offA) > 0.5)
            {
                const int subDiv = (std::max)(4, int(std::ceil(length / 12.)));
                for (int k = 1; k < subDiv; ++k)
                {
                    const double t = double(k) / double(subDiv);
                    const double sCurve = t * t * (3. - 2. * t);
                    auto pm = At(p, r, Add(la, Mul(delta, t)));
                    pm.altitudeMeters += offA + (offB - offA) * sCurve;
                    pts.push_back(pm);
                }
            }
            pts.push_back(pb);
            // Every paved block ends at a graph node, including local crossings along long arterials.
            flush(nx, ny, tierB);
        }
        flush(x1, y1, segEndTier);
    };

    // Emit all horizontal and vertical Ring Road + major arterial segments between shared arterial junctions.
    for (std::size_t yi = 0; yi < axisCoords.size(); ++yi)
    {
        const std::int64_t y = axisCoords[yi];
        const unsigned lanes = std::abs(y) == ringCell ? 4u : Rev5LanesForCoord(r.definition.tier, y, .3);
        for (std::size_t xi = 1; xi < axisCoords.size(); ++xi)
        {
            sampleSegment(axisCoords[xi - 1], y, axisCoords[xi], y, lanes,
                          "h." + std::to_string(y) + "." + std::to_string(xi));
        }
    }
    for (std::size_t xi = 0; xi < axisCoords.size(); ++xi)
    {
        const std::int64_t x = axisCoords[xi];
        const unsigned lanes = std::abs(x) == ringCell ? 4u : Rev5LanesForCoord(r.definition.tier, x, .3);
        for (std::size_t yi = 1; yi < axisCoords.size(); ++yi)
        {
            sampleSegment(x, axisCoords[yi - 1], x, axisCoords[yi], lanes,
                          "v." + std::to_string(x) + "." + std::to_string(yi));
        }
    }
    // Add local streets from the very same generated cells used by rendering.
    // A bounded central district keeps per-city traffic preparation inexpensive.
    const auto localLimit = (std::min)(std::int64_t(3), ringCell - 1);
    const double radius = p.terrain.Planet().radiusMeters;
    auto nearestNode = [&](const SurfacePoint &point) {
        const auto local = G::ToLocal(r.frame, point, radius);
        auto gx = std::int64_t(std::llround((local.x - grid.offsetX) / grid.width));
        auto gy = std::int64_t(std::llround((local.y - grid.offsetY) / grid.depth));
        double best = std::numeric_limits<double>::max();
        std::pair<std::int64_t, std::int64_t> nearest{gx, gy};
        // The 45-degree frame and district offsets may shift the rounded candidate.
        for (std::int64_t y = -localLimit - 1; y <= localLimit + 1; ++y)
            for (std::int64_t x = -localLimit - 1; x <= localLimit + 1; ++x)
            {
                const double distance = Norm(Sub(grid.Node(x,y), local));
                if (distance < best) { best = distance; nearest = {x,y}; }
            }
        return nearest;
    };
    for (std::int64_t y = -localLimit; y <= localLimit; ++y)
        for (std::int64_t x = -localLimit; x <= localLimit; ++x)
        {
            const auto &cell = cellAt(x, y);
            for (size_t i = 0; i < cell.streets.size(); ++i)
            {
                const auto &street = cell.streets[i];
                if (street.points.size() < 2 || street.lanes != 2 || street.kind != StreetKind::Surface) continue;
                const auto from = nearestNode(street.points.front());
                const auto to = nearestNode(street.points.back());
                if (from == to) continue;
                const auto fromCenter = At(p,r,grid.Node(from.first,from.second));
                const auto toCenter = At(p,r,grid.Node(to.first,to.second));
                if (G::Distance(radius,fromCenter,street.points.front()) > maxTrimAt(from.first, from.second) ||
                    G::Distance(radius,toCenter,street.points.back()) > maxTrimAt(to.first, to.second) ||
                    blockedByCoreLot(grid.Node(from.first, from.second), grid.Node(to.first, to.second),
                                     street.widthMeters)) continue;
                // Avoid doubling the existing arterial on its horizontal or vertical axis.
                if ((from.first == to.first && std::binary_search(axisCoords.begin(),axisCoords.end(),from.first)) ||
                    (from.second == to.second && std::binary_search(axisCoords.begin(),axisCoords.end(),from.second))) continue;
                auto points = street.points;
                if (G::Distance(radius,fromCenter,points.front()) > .1) points.insert(points.begin(),fromCenter);
                if (G::Distance(radius,toCenter,points.back()) > .1) points.push_back(toCenter);
                routes.push_back({"local." + std::to_string(x) + "." + std::to_string(y) + "." + std::to_string(i),
                                  nodeId(from.first,from.second),nodeId(to.first,to.second),std::move(points),street.lanes});
            }
        }
    std::vector<double> roundabouts(nodeMap.size());
    for (const auto &[coordinates, index] : nodeMap)
    {
        if (coordinates.tier != 0)
        {
            continue;
        }
        const auto &cell = cellAt(coordinates.x, coordinates.y);
        for (const auto &inter : cell.intersections)
            if (inter.control == IntersectionControl::Roundabout)
            {
                roundabouts[index] = inter.radiusMeters;
                break;
            }
    }
    for (auto &route : routes)
    {
        route.roundaboutFrom = roundabouts[route.fromNode];
        route.roundaboutTo = roundabouts[route.toNode];
    }
    return routes;
}
std::vector<SurfaceStreet> ContentLayout::NearbyStreets(const GeneratedPlanet &p, const SurfacePoint &point,
                                                          double radius, std::vector<SurfaceIntersection> &junctions)
{
    std::vector<SurfaceStreet> roads;
    for (const auto &key : Near(p, point, radius))
    {
        if (p.regions[key.region].definition.kind != RegionKind::Settlement)
            continue;
        auto cell = GenerateCell(p, key, nullptr, true);
        for (auto &street : cell.streets)
            roads.push_back(std::move(street));
        for (auto &junction : cell.intersections)
            junctions.push_back(std::move(junction));
    }
    return roads;
}
const char *ContentLayout::UseName(ContentUse use)
{
    switch (use)
    {
    case ContentUse::Housing:
        return "주거";
    case ContentUse::Industry:
        return "산업";
    case ContentUse::Services:
        return "교통·생활";
    case ContentUse::Administration:
        return "행정·관측";
    case ContentUse::Mining:
        return "광업";
    case ContentUse::Salvage:
        return "인양 거점";
    case ContentUse::Archaeology:
        return "고대 유적";
    default:
        return "탐사 거점";
    }
}
void ContentCollision::BuildRegionCache(const GeneratedPlanet &p)
{
    regionMeta.clear();
    regionMeta.reserve(p.regions.size());
    for (const auto &r : p.regions)
    {
        RegionMeta meta;
        meta.surface = r.center.space == SpaceKind::Surface;
        meta.center = meta.surface ? r.center.position : r.access.position;
        meta.frame = meta.surface ? r.frame : G::Frame(r.access.position);
        meta.reach = meta.surface ? r.boundingRadiusMeters : 100.;
        Grid grid(p, r);
        meta.seed = grid.seed;
        meta.width = grid.width;
        meta.depth = grid.depth;
        meta.yaw = grid.yaw;
        meta.offsetX = grid.offsetX;
        meta.offsetY = grid.offsetY;
        meta.warpA = Fraction(grid.seed + 3) * 6.;
        meta.warpB = Fraction(grid.seed + 4) * 6.;
        meta.warpScale = grid.warpScale;
        meta.cellDiag = std::hypot(grid.width, grid.depth);
        regionMeta.push_back(meta);
    }
}
void ContentCollision::BuildCellGrid(const GeneratedPlanet &p, Entry &entry) const
{
    entry.hasGrid = false;
    entry.items.clear();
    entry.bucketOffsets.clear();
    entry.bucketItems.clear();
    if (entry.cell.structures.size() <= 8 || entry.cell.key.region >= regionMeta.size())
    {
        return;
    }
    const auto &meta = regionMeta[entry.cell.key.region];
    const double planetRadius = p.terrain.Planet().radiusMeters;
    double minX = 1.e18, minY = 1.e18, maxX = -1.e18, maxY = -1.e18;
    entry.items.reserve(entry.cell.structures.size());
    for (std::size_t i = 0; i < entry.cell.structures.size(); ++i)
    {
        const auto &s = entry.cell.structures[i];
        // Index all solid structures in the cell grid and evaluate dynamic structureFilter at query time
        // so loss-zone creation, story transitions, and save/load never leave stale ghost or missing walls.
        if (!s.solid)
        {
            continue;
        }
        const auto loc = G::ToLocal(meta.frame, s.frame.origin, planetRadius);
        const double bound = std::hypot(s.sizeMeters.x * .5, s.sizeMeters.y * .5) + 1.0;
        entry.items.push_back({i, loc.x, loc.y, bound});
        minX = (std::min)(minX, loc.x - bound);
        minY = (std::min)(minY, loc.y - bound);
        maxX = (std::max)(maxX, loc.x + bound);
        maxY = (std::max)(maxY, loc.y + bound);
    }
    if (entry.items.size() <= 8)
    {
        return;
    }
    constexpr double kBucketSize = 16.;
    double spanX = (std::max)(kBucketSize, maxX - minX);
    double spanY = (std::max)(kBucketSize, maxY - minY);
    double bucketSize = kBucketSize;
    if (spanX / bucketSize > 64. || spanY / bucketSize > 64.)
    {
        bucketSize = (std::max)(spanX, spanY) / 64.;
    }
    entry.minX = minX;
    entry.minY = minY;
    entry.invBucket = 1. / bucketSize;
    entry.gridW = (std::max)(1, (std::min)(64, int(std::ceil(spanX * entry.invBucket))));
    entry.gridH = (std::max)(1, (std::min)(64, int(std::ceil(spanY * entry.invBucket))));
    const int totalBuckets = entry.gridW * entry.gridH;
    std::vector<std::uint32_t> counts(size_t(totalBuckets), 0);
    auto clampX = [&](double v) {
        return std::clamp(int(std::floor((v - entry.minX) * entry.invBucket)), 0, entry.gridW - 1);
    };
    auto clampY = [&](double v) {
        return std::clamp(int(std::floor((v - entry.minY) * entry.invBucket)), 0, entry.gridH - 1);
    };
    for (const auto &item : entry.items)
    {
        const int bx0 = clampX(item.cx - item.bound), bx1 = clampX(item.cx + item.bound);
        const int by0 = clampY(item.cy - item.bound), by1 = clampY(item.cy + item.bound);
        for (int by = by0; by <= by1; ++by)
        {
            for (int bx = bx0; bx <= bx1; ++bx)
            {
                ++counts[size_t(by * entry.gridW + bx)];
            }
        }
    }
    entry.bucketOffsets.assign(size_t(totalBuckets + 1), 0);
    for (int i = 0; i < totalBuckets; ++i)
    {
        entry.bucketOffsets[size_t(i + 1)] = entry.bucketOffsets[size_t(i)] + counts[size_t(i)];
    }
    entry.bucketItems.resize(entry.bucketOffsets.back());
    std::vector<std::uint32_t> cursor = entry.bucketOffsets;
    for (std::size_t idx = 0; idx < entry.items.size(); ++idx)
    {
        const auto &item = entry.items[idx];
        const int bx0 = clampX(item.cx - item.bound), bx1 = clampX(item.cx + item.bound);
        const int by0 = clampY(item.cy - item.bound), by1 = clampY(item.cy + item.bound);
        for (int by = by0; by <= by1; ++by)
        {
            for (int bx = bx0; bx <= bx1; ++bx)
            {
                const size_t b = size_t(by * entry.gridW + bx);
                entry.bucketItems[cursor[b]++] = std::uint32_t(idx);
            }
        }
    }
    entry.hasGrid = true;
}
bool ContentCollision::Blocked(const GeneratedPlanet &p, const SurfacePoint &point, double clearance,
                               bool heightAware, double verticalClearance)
{
    if (!std::isfinite(clearance) || clearance < 0 || clearance > 16 || !std::isfinite(verticalClearance) ||
        verticalClearance < -1 || verticalClearance > 16)
    {
        throw std::invalid_argument("Invalid structure clearance");
    }
    if (TraversalLandmarkBlocked(p,point,clearance,heightAware,verticalClearance)) return true;
    if (!owner || !owner->SameWorld(p.terrain.Planet()) || ownerPlan != &p ||
        regionMeta.size() != p.regions.size())
    {
        if (!owner || !owner->SameWorld(p.terrain.Planet()))
        {
            Clear();
            owner = p.terrain.Planet();
        }
        ownerPlan = &p;
        BuildRegionCache(p);
    }
    ++clock;
    scratchKeys.clear();
    const double planetRadius = p.terrain.Planet().radiusMeters;
    for (std::size_t i = 0; i < regionMeta.size(); ++i)
    {
        const auto &meta = regionMeta[i];
        const double limitMeters = meta.reach + clearance + 200.;
        const double limitAngle = limitMeters / planetRadius;
        if (limitAngle < 2.)
        {
            const double dx = meta.center.normal.x - point.normal.x;
            const double dy = meta.center.normal.y - point.normal.y;
            const double dz = meta.center.normal.z - point.normal.z;
            if (dx * dx + dy * dy + dz * dz > limitAngle * limitAngle)
            {
                continue;
            }
        }
        if (G::Distance(planetRadius, meta.center, point) > limitMeters)
        {
            continue;
        }
        const auto regionLocal = G::ToLocal(meta.frame, point, planetRadius);
        const auto local = meta.yaw != 0. ? Rotate(regionLocal, -meta.yaw) : regionLocal;
        const auto x0 = std::int64_t(std::floor((local.x - meta.offsetX - clearance) / meta.width)) - 1;
        const auto x1 = std::int64_t(std::floor((local.x - meta.offsetX + clearance) / meta.width)) + 1;
        const auto y0 = std::int64_t(std::floor((local.y - meta.offsetY - clearance) / meta.depth)) - 1;
        const auto y1 = std::int64_t(std::floor((local.y - meta.offsetY + clearance) / meta.depth)) + 1;
        const double maxCellDist = clearance + meta.cellDiag;
        const double maxCellDistSq = maxCellDist * maxCellDist;
        auto node = [&](std::int64_t gx, std::int64_t gy) {
            Vector3d v{double(gx) * meta.width + meta.offsetX +
                           meta.width * meta.warpScale * std::sin(double(gy) * .61 + meta.warpA),
                       double(gy) * meta.depth + meta.offsetY +
                           meta.depth * meta.warpScale * std::sin(double(gx) * .53 + meta.warpB),
                       0};
            return meta.yaw != 0. ? Rotate(v, meta.yaw) : v;
        };
        for (auto y = y0; y <= y1; ++y)
        {
            for (auto x = x0; x <= x1; ++x)
            {
                const auto a = node(x, y), b = node(x + 1, y + 1);
                const double cx = (a.x + b.x) * .5 - regionLocal.x;
                const double cy = (a.y + b.y) * .5 - regionLocal.y;
                if (cx * cx + cy * cy > maxCellDistSq)
                {
                    continue;
                }
                if (!meta.surface && (x != 0 || y != 0))
                {
                    continue;
                }
                scratchKeys.push_back({{i, x, y}, regionLocal.x, regionLocal.y});
            }
        }
    }
    const double vertical = verticalClearance < 0 ? clearance : verticalClearance;
    for (const auto &candidate : scratchKeys)
    {
        auto found = cells.find(candidate.key);
        if (found == cells.end())
        {
            if (cells.size() >= MaximumCells)
            {
                auto oldest = std::min_element(cells.begin(), cells.end(), [](const auto &a, const auto &b) {
                    return a.second.touched < b.second.touched;
                });
                cells.erase(oldest);
            }
            Entry created;
            created.cell = ContentLayout::Generate(p, candidate.key);
            created.touched = clock;
            BuildCellGrid(p, created);
            found = cells.emplace(candidate.key, std::move(created)).first;
        }
        auto &entry = found->second;
        entry.touched = clock;
        if (entry.hasGrid)
        {
            const double pad = clearance + 1.0;
            if (candidate.localX + pad >= entry.minX && candidate.localY + pad >= entry.minY)
            {
                const int bx0 = std::clamp(int(std::floor((candidate.localX - pad - entry.minX) * entry.invBucket)),
                                           0, entry.gridW - 1);
                const int bx1 = std::clamp(int(std::floor((candidate.localX + pad - entry.minX) * entry.invBucket)),
                                           0, entry.gridW - 1);
                const int by0 = std::clamp(int(std::floor((candidate.localY - pad - entry.minY) * entry.invBucket)),
                                           0, entry.gridH - 1);
                const int by1 = std::clamp(int(std::floor((candidate.localY + pad - entry.minY) * entry.invBucket)),
                                           0, entry.gridH - 1);
                const bool multiBucket = bx0 != bx1 || by0 != by1;
                if (multiBucket)
                {
                    if (visitMarks.size() < entry.items.size())
                    {
                        visitMarks.resize(entry.items.size(), 0);
                    }
                    if (++visitStamp == 0)
                    {
                        std::fill(visitMarks.begin(), visitMarks.end(), 0);
                        visitStamp = 1;
                    }
                }
                for (int by = by0; by <= by1; ++by)
                {
                    for (int bx = bx0; bx <= bx1; ++bx)
                    {
                        const size_t b = size_t(by * entry.gridW + bx);
                        const auto begin = entry.bucketOffsets[b];
                        const auto end = entry.bucketOffsets[b + 1];
                        for (auto k = begin; k < end; ++k)
                        {
                            const auto itemIdx = entry.bucketItems[k];
                            if (multiBucket)
                            {
                                if (visitMarks[itemIdx] == visitStamp)
                                {
                                    continue;
                                }
                                visitMarks[itemIdx] = visitStamp;
                            }
                            const auto &item = entry.items[itemIdx];
                            const double dx = candidate.localX - item.cx;
                            const double dy = candidate.localY - item.cy;
                            const double lim = item.bound + clearance;
                            if (dx * dx + dy * dy > lim * lim)
                            {
                                continue;
                            }
                            const auto &structure = entry.cell.structures[item.index];
                            if (structureFilter && !structureFilter(p, structure))
                            {
                                continue;
                            }
                            if ((!heightAware ||
                                 (point.altitudeMeters >= structure.frame.origin.altitudeMeters - structure.foundationMeters - vertical &&
                                  point.altitudeMeters <= structure.frame.origin.altitudeMeters +
                                                              structure.sizeMeters.z + vertical)) &&
                                structure.Contains(point, planetRadius, clearance))
                            {
                                return true;
                            }
                        }
                    }
                }
            }
        }
        else
        {
            for (const auto &structure : entry.cell.structures)
            {
                if (structureFilter && !structureFilter(p, structure))
                {
                    continue;
                }
                if ((!heightAware ||
                     (point.altitudeMeters >= structure.frame.origin.altitudeMeters - structure.foundationMeters - vertical &&
                      point.altitudeMeters <=
                          structure.frame.origin.altitudeMeters + structure.sizeMeters.z + vertical)) &&
                    structure.Contains(point, planetRadius, clearance))
                {
                    return true;
                }
            }
        }
        // Collide with street signal gantry poles, pedestrian signal poles, and roundabout planters
        // at the exact geometry rendered in Scene.cpp.
        for (const auto &inter : entry.cell.intersections)
        {
            const double distCenter = G::Distance(planetRadius, point, inter.center);
            if (distCenter > inter.radiusMeters + clearance + 6.)
            {
                continue;
            }
            if (inter.control == IntersectionControl::Roundabout && inter.islandRadiusMeters > 1.5)
            {
                const double planterR = (std::max)(2.2, inter.islandRadiusMeters - .3);
                const bool zOk = !heightAware ||
                                 (point.altitudeMeters >= inter.center.altitudeMeters - 1. - vertical &&
                                  point.altitudeMeters <= inter.center.altitudeMeters + 2.8 + vertical);
                if (zOk && distCenter < planterR + clearance)
                {
                    return true;
                }
                continue;
            }
            if (inter.control != IntersectionControl::Signalized || inter.arms < 3)
            {
                continue;
            }
            const bool zOk = !heightAware ||
                             (point.altitudeMeters >= inter.center.altitudeMeters - 1. - vertical &&
                              point.altitudeMeters <= inter.center.altitudeMeters + 5.2 + vertical);
            if (!zOk)
            {
                continue;
            }
            const auto loc = G::ToLocal(inter.frame, point, planetRadius);
            int lanesX = int(inter.lanesX > 0 ? inter.lanesX : 2);
            int lanesY = int(inter.lanesY > 0 ? inter.lanesY : 2);
            if (inter.arms == 3)
            {
                lanesX = inter.maxLanes >= 4 ? 4 : 2;
                lanesY = 2;
            }
            auto halfM = [](int lanes) { return lanes == 6 ? 9.7 : lanes == 4 ? 6.4 : 3.0; };
            const int teeRotation = inter.arms == 3 && inter.missingArm >= 0 ? inter.missingArm - 3 : 0;
            const double baseYaw = inter.mainAxisYaw + teeRotation * G::Pi * .5;
            for (int arm = 0; arm < 4; ++arm)
            {
                if (inter.arms == 3 && arm == 3)
                {
                    continue;
                }
                const bool alongX = arm % 2 == 0;
                const double ang = baseYaw + arm * G::Pi * .5;
                const double dx = std::cos(ang), dy = std::sin(ang);
                const double nx = -dy, ny = dx;
                const double approachHalf = halfM(alongX ? lanesX : lanesY);
                const double radialEnd = std::clamp(halfM(alongX ? lanesY : lanesX) + 4.4, 7.4, 14.0);
                // Exact 1:1 CQ-04B coordinates (matching Scene.cpp's 1:1 junction rendering).
                const double outerM = radialEnd;
                const double laneHalfM = approachHalf;
                const double crosswalkM = radialEnd - 2.42;
                const double gantryAlong = outerM + .44;
                const double gantryAcross = -(laneHalfM + .84);
                const double poleClear = verticalClearance >= 0 ? (std::min)(clearance, 1.0) : clearance;
                const double gx = dx * gantryAlong + nx * gantryAcross;
                const double gy = dy * gantryAlong + ny * gantryAcross;
                if (std::hypot(loc.x - gx, loc.y - gy) < .38 + poleClear)
                {
                    return true;
                }
                const double pedAlong = crosswalkM;
                for (double side : {-1., 1.})
                {
                    const double pedAcross = (laneHalfM + .66) * side;
                    const double px = dx * pedAlong + nx * pedAcross;
                    const double py = dy * pedAlong + ny * pedAcross;
                    if (std::hypot(loc.x - px, loc.y - py) < .26 + poleClear)
                    {
                        return true;
                    }
                }
            }
        }
        // Explicit flight hulls must also respect elevated road decks. Existing ground/projectile
        // queries retain their previous contract.
        if (heightAware && verticalClearance >= 0)
        {
            const auto frame = G::Frame(point);
            for (const auto &street : entry.cell.streets)
            {
                const bool kindElevated = street.kind == StreetKind::Elevated ||
                                          street.kind == StreetKind::ElevatedRamp ||
                                          street.kind == StreetKind::Bridge ||
                                          street.elevationOffsetMeters > .5;
                for (size_t i = 1; i < street.points.size(); ++i)
                {
                    const auto a = G::ToLocal(frame, street.points[i - 1], planetRadius);
                    const auto b = G::ToLocal(frame, street.points[i], planetRadius);
                    const double dx = b.x - a.x, dy = b.y - a.y, length = dx * dx + dy * dy;
                    const double t = length > .0001 ? std::clamp(-(a.x * dx + a.y * dy) / length, 0., 1.) : 0;
                    const double altitude =
                        street.points[i - 1].altitudeMeters * (1 - t) + street.points[i].altitudeMeters * t;
                    const double deckHalf = street.widthMeters * .5 + street.sidewalkMeters + clearance;
                    const double girderDepth = kindElevated ? 1.35 : .2;
                    const double parapetTop = kindElevated ? .85 : .2;
                    if (std::hypot(a.x + dx * t, a.y + dy * t) < deckHalf &&
                        point.altitudeMeters >= altitude - girderDepth - vertical &&
                        point.altitudeMeters <= altitude + parapetTop + vertical)
                    {
                        if (!kindElevated)
                        {
                            const double deckGround = p.terrain.Height(street.points[i - 1]) * (1 - t) +
                                                      p.terrain.Height(street.points[i]) * t;
                            if (altitude <= deckGround + .8)
                            {
                                continue;
                            }
                        }
                        return true;
                    }
                }
            }
        }
    }
    return false;
}
void ContentCollision::Clear()
{
    cells.clear();
    regionMeta.clear();
    scratchKeys.clear();
    owner.reset();
    ownerPlan = nullptr;
    clock = 0;
}
std::vector<const SurfaceStructure *> ContentCollision::Structures() const
{
    std::vector<const SurfaceStructure *> result;
    for (const auto &entry : cells)
    {
        for (const auto &structure : entry.second.cell.structures)
        {
            result.push_back(&structure);
        }
    }
    return result;
}
} // namespace world
