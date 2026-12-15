#include "stdafx.h"
#include "WorldGeneration.h"
#include "WorldContent.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <numeric>
#include <queue>
#include <set>
#include <stdexcept>
#include <tuple>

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
Vector3d Mul(Vector3d a, double v)
{
    return {a.x * v, a.y * v, a.z * v};
}
double Length(Vector3d v)
{
    return std::hypot(std::hypot(v.x, v.y), v.z);
}
double Smooth(double x)
{
    x = std::clamp(x, 0., 1.);
    return x * x * (3 - 2 * x);
}
std::uint64_t Mix(std::uint64_t x)
{
    x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ull;
    x = (x ^ (x >> 27)) * 0x94d049bb133111ebull;
    return x ^ (x >> 31);
}
struct Random
{
    std::uint64_t state;
    std::uint64_t Next()
    {
        state += 0x9e3779b97f4a7c15ull;
        return Mix(state);
    }
    double Unit()
    {
        return double(Next() >> 11) * 0x1.0p-53;
    }
};
double Distance(const PlanetDefinition &p, const SurfacePoint &a, const SurfacePoint &b)
{
    return G::Distance(p.radiusMeters, a, b);
}
WorldLocation Location(const PlanetDefinition &p, const std::string &region, SurfacePoint point)
{
    WorldLocation location;
    location.planetId = p.id;
    location.planetSeed = p.seed;
    location.generatorVersion = p.generatorVersion;
    location.regionId = region;
    location.position = point;
    return location;
}
SurfacePoint Arc(const PlanetDefinition &planet, const SurfacePoint &a, const SurfacePoint &b, double t)
{
    auto frame = G::Frame(a);
    double dot = std::clamp(G::Dot(a.normal, b.normal), -1., 1.);
    auto tangent = Add(b.normal, Mul(a.normal, -dot));
    tangent = Length(tangent) > 1.e-12 ? G::Unit(tangent) : frame.right;
    auto result = G::Advance(frame, Distance(planet, a, b) * t * G::Dot(tangent, frame.right),
                             Distance(planet, a, b) * t * G::Dot(tangent, frame.forward), planet.radiusMeters)
                      .origin;
    result.altitudeMeters = a.altitudeMeters + (b.altitudeMeters - a.altitudeMeters) * t;
    return result;
}
double PolygonArea(const PlanetDefinition &planet, const TangentFrame &frame,
                   const std::vector<Vector3d> &points)
{
    double angle = 0;
    for (std::size_t i = 0; i < points.size(); ++i)
    {
        auto a = frame.origin.normal;
        auto b = G::FromLocal(frame, points[i], planet.radiusMeters).normal;
        auto c = G::FromLocal(frame, points[(i + 1) % points.size()], planet.radiusMeters).normal;
        angle += 2 * std::atan2(std::fabs(G::Dot(a, G::Cross(b, c))),
                                1 + G::Dot(a, b) + G::Dot(b, c) + G::Dot(c, a));
    }
    return angle * planet.radiusMeters * planet.radiusMeters;
}
double Area(const PlanetDefinition &p, const RegionDefinition &d)
{
    if (d.kind == RegionKind::Settlement)
    {
        return d.TargetAreaKm2() * 1.e6;
    }
    auto shapePlanet = p;
    if (d.storyFixed)
    {
        shapePlanet.seed = 0;
    }
    Random rng{WorldIdentity::StreamSeed(shapePlanet, d.id, "footprint_area")};
    switch (d.kind)
    {
    case RegionKind::Outpost:
        return (0.04 + rng.Unit() * .09) * 1.e6;
    case RegionKind::Mine:
        return (0.125 + rng.Unit() * .25) * 1.e6;
    case RegionKind::Outlaw:
        return (0.25 + rng.Unit() * .50) * 1.e6;
    case RegionKind::AncientRuins:
        return (0.125 + rng.Unit() * .375) * 1.e6;
    default:
        return (0.375 + rng.Unit() * .375) * 1.e6;
    }
}
void Footprint(GeneratedRegion &region, const PlanetDefinition &planet)
{
    auto shapePlanet = planet;
    if (region.definition.storyFixed)
    {
        shapePlanet.seed = 0;
    }
    Random rng{WorldIdentity::StreamSeed(shapePlanet, region.definition.id, "footprint_shape")};
    // Scale-driven organic silhouette (28..36 smooth vertices instead of a rigid 10-gon).
    // Low-harmonic radial lobes + convex hull normalization guarantee organic natural contours
    // while strictly preserving CCW convexity and exact spherical area invariants.
    const bool isCity = region.definition.kind == RegionKind::Settlement;
    const unsigned sampleCount = isCity ? 36u : 28u;
    const double aspect = 1.04 + rng.Unit() * (isCity ? 0.58 : 0.95);
    const double rotation = rng.Unit() * 2. * G::Pi;
    const double amp2 = 0.05 + rng.Unit() * 0.07;
    const double phase2 = rng.Unit() * 2. * G::Pi;
    const double amp3 = 0.04 + rng.Unit() * 0.06;
    const double phase3 = rng.Unit() * 2. * G::Pi;
    const double amp4 = 0.02 + rng.Unit() * 0.035;
    const double phase4 = rng.Unit() * 2. * G::Pi;
    std::vector<Vector3d> pts;
    pts.reserve(sampleCount);
    for (unsigned i = 0; i < sampleCount; ++i)
    {
        const double angle = (double(i) + 0.12 * (rng.Unit() - 0.5)) * 2. * G::Pi / double(sampleCount);
        const double radial = 1.0 + amp2 * std::cos(2. * angle + phase2) +
                              amp3 * std::cos(3. * angle + phase3) +
                              amp4 * std::cos(4. * angle + phase4);
        const double x = std::cos(angle) * radial * std::sqrt(aspect);
        const double y = std::sin(angle) * radial / std::sqrt(aspect);
        pts.push_back({std::cos(rotation) * x - std::sin(rotation) * y,
                       std::sin(rotation) * x + std::cos(rotation) * y, 0.});
    }
    // Enforce strict CCW convexity (monotone chain hull) so smooth organic lobes never self-intersect.
    std::sort(pts.begin(), pts.end(), [](const Vector3d &a, const Vector3d &b) {
        return a.x != b.x ? a.x < b.x : a.y < b.y;
    });
    auto cross2 = [](const Vector3d &o, const Vector3d &a, const Vector3d &b) {
        return (a.x - o.x) * (b.y - o.y) - (a.y - o.y) * (b.x - o.x);
    };
    std::vector<Vector3d> hull;
    hull.reserve(pts.size() * 2);
    for (const auto &pt : pts)
    {
        while (hull.size() >= 2 && cross2(hull[hull.size() - 2], hull.back(), pt) <= 1e-9)
        {
            hull.pop_back();
        }
        hull.push_back(pt);
    }
    const std::size_t lowerSize = hull.size();
    for (std::size_t i = pts.size() - 1; i-- > 0;)
    {
        const auto &pt = pts[i];
        while (hull.size() > lowerSize && cross2(hull[hull.size() - 2], hull.back(), pt) <= 1e-9)
        {
            hull.pop_back();
        }
        hull.push_back(pt);
    }
    if (!hull.empty())
    {
        hull.pop_back();
    }
    // Recenter hull around origin so frame.origin lies strictly inside the organic boundary.
    Vector3d centroid{};
    for (const auto &v : hull)
    {
        centroid = Add(centroid, v);
    }
    if (!hull.empty())
    {
        centroid = Mul(centroid, 1. / double(hull.size()));
    }
    region.footprint.clear();
    region.footprint.reserve(hull.size());
    for (auto v : hull)
    {
        region.footprint.push_back({v.x - centroid.x, v.y - centroid.y, 0.});
    }
    // Scale using actual spherical area, not a UV rectangle or a planar bounding box.
    // Start at metre scale large enough to avoid cancellation in tiny solid angles.
    for (auto &v : region.footprint)
    {
        v = Mul(v, 1000);
    }
    for (unsigned pass = 0; pass < 4; ++pass)
    {
        double measured = PolygonArea(planet, region.frame, region.footprint);
        Require(measured > 0 && std::isfinite(measured), "Degenerate region footprint");
        double scale = std::sqrt(region.areaMeters2 / measured);
        for (auto &v : region.footprint)
        {
            v = Mul(v, scale);
        }
    }
    region.boundingRadiusMeters = 0;
    for (auto v : region.footprint)
    {
        region.boundingRadiusMeters = (std::max)(region.boundingRadiusMeters, std::hypot(v.x, v.y));
    }
    Require(region.boundingRadiusMeters < planet.radiusMeters * .12,
            "Region too large for its planetary local patch");
}
GeneratedRegion Place(const PlanetDefinition &p, const RegionDefinition &definition, SurfacePoint access,
                      SpaceKind space = SpaceKind::Surface, std::int32_t layer = 0, double depth = 0)
{
    GeneratedRegion r;
    r.definition = definition;
    r.access = Location(p, definition.id, access);
    r.center = r.access;
    r.center.space = space;
    r.center.layer = layer;
    r.center.position.altitudeMeters -= depth;
    r.frame = G::Frame(r.center.position);
    r.areaMeters2 = Area(p, definition);
    Footprint(r, p);
    return r;
}
bool Overlaps(const PlanetDefinition &p, const GeneratedRegion &a, const GeneratedRegion &b, double gap)
{
    if (!a.center.SameSpace(b.center))
    {
        return false;
    }
    return Distance(p, a.center.position, b.center.position) <
           a.boundingRadiusMeters + b.boundingRadiusMeters + gap;
}
std::vector<Vector3d> CoverageSamples(const GeneratedRegion &r, double coverage = 0)
{
    std::vector<Vector3d> result = {{0, 0, 0}};
    for (std::size_t i = 0; i < r.footprint.size(); ++i)
    {
        auto a = r.footprint[i], b = r.footprint[(i + 1) % r.footprint.size()];
        result.push_back(a);
        result.push_back(Mul(Add(a, b), .5));
        result.push_back(Mul(a, .5));
        if (coverage > 0)
        {
            unsigned steps = unsigned(std::ceil(Length(Add(b, Mul(a, -1))) / (.2 * coverage)));
            for (unsigned step = 1; step < steps; ++step)
            {
                result.push_back(Add(Mul(a, 1 - double(step) / steps), Mul(b, double(step) / steps)));
            }
        }
    }
    if (coverage > 0)
    {
        // Interior lattice plus densely sampled edges bounds the distance to a sample.
        // A .7 coverage placement threshold leaves room for the .2 spacing and sphere distortion.
        double spacing = .2 * coverage, bound = r.boundingRadiusMeters;
        Require(std::pow(std::ceil(2 * bound / spacing) + 1, 2) <= 65536,
                "Relay coverage exceeds sampling budget");
        for (double x = -bound; x <= bound; x += spacing)
        {
            for (double y = -bound; y <= bound; y += spacing)
            {
                bool inside = true;
                for (std::size_t i = 0; i < r.footprint.size(); ++i)
                {
                    auto a = r.footprint[i], b = r.footprint[(i + 1) % r.footprint.size()];
                    if ((b.x - a.x) * (y - a.y) - (b.y - a.y) * (x - a.x) < 0)
                    {
                        inside = false;
                        break;
                    }
                }
                if (inside)
                {
                    result.push_back({x, y, 0});
                }
            }
        }
    }
    return result;
}
} // namespace

// ============================================================================
// PlanetTerrain — continuous 3D lattice noise avoids cube-face/longitude seams
// ============================================================================
PlanetTerrain::PlanetTerrain(PlanetDefinition p, std::vector<TerrainReservation> r,
                             std::optional<SurfacePoint> home)
    : planet(std::move(p)), reservations(std::move(r)), homeland(home)
{
    planet.Validate();
    terrainSeed = WorldIdentity::StreamSeed(planet, "overworld", "macro_terrain");
    if (homeland)
    {
        G::Validate(*homeland);
    }
    std::sort(reservations.begin(), reservations.end(), [](const auto &a, const auto &b) {
        return std::tie(a.priority, a.id) < std::tie(b.priority, b.id);
    });
    std::set<std::string> ids;
    for (const auto &pad : reservations)
    {
        G::Validate(pad.center);
        Require(WorldIdentity::ValidId(pad.id) && ids.insert(pad.id).second,
                "Invalid/duplicate terrain reservation");
        Require(std::isfinite(pad.radiusMeters) && pad.radiusMeters > 0 && std::isfinite(pad.featherMeters) &&
                    pad.featherMeters > 0 && std::isfinite(pad.elevationMeters),
                "Invalid reservation dimensions");
        for (const auto &other : reservations)
        {
            if (pad.id < other.id && pad.priority == other.priority &&
                pad.elevationMeters != other.elevationMeters)
            {
                Require(Distance(planet, pad.center, other.center) >=
                            pad.radiusMeters + pad.featherMeters + other.radiusMeters + other.featherMeters,
                        "Conflicting protected terrain elevations");
            }
        }
    }
}
double PlanetTerrain::Noise(Vector3d p, double frequency, std::uint64_t channel) const
{
    double x = p.x * frequency, y = p.y * frequency, z = p.z * frequency;
    auto ix = std::int64_t(std::floor(x)), iy = std::int64_t(std::floor(y)), iz = std::int64_t(std::floor(z));
    double fx = Smooth(x - ix), fy = Smooth(y - iy), fz = Smooth(z - iz), value = 0;
    for (unsigned i = 0; i < 8; ++i)
    {
        auto hash = Mix(terrainSeed ^ channel ^ Mix(std::uint64_t(ix + int(i & 1))) ^
                        Mix(std::uint64_t(iy + int((i >> 1) & 1)) + 0x7337ull) ^
                        Mix(std::uint64_t(iz + int((i >> 2) & 1)) + 0xa57bull));
        value += double(hash >> 11) * 0x1.0p-53 * ((i & 1) ? fx : 1 - fx) * ((i & 2) ? fy : 1 - fy) *
                 ((i & 4) ? fz : 1 - fz);
    }
    return value;
}
double PlanetTerrain::Fractal(Vector3d p, double frequency, unsigned octaves, std::uint64_t channel) const
{
    double value = 0, weight = 1, total = 0;
    for (unsigned i = 0; i < octaves; ++i)
    {
        value += Noise(p, frequency, channel + i * 131) * weight;
        total += weight;
        frequency *= 2.07;
        weight *= .5;
    }
    return value / total;
}
void PlanetTerrain::SetTerraces(std::vector<SettlementTerrace> pads)
{
    for (auto &pad : pads)
    {
        G::Validate(pad.center);
        const double angular = (pad.radiusMeters + pad.featherMeters) / planet.radiusMeters;
        pad.cosBound = angular >= G::Pi ? -1. : std::cos(angular);
    }
    terraces = std::move(pads);
}
std::string GeneratedRegion::DisplayName() const
{
    if (definition.id == "landing_zone" && access.planetId == "nereus") return "브리나 내륙 착륙장";
    if (definition.id == "landing_zone" && access.planetId == "arka") return "솔리스 입국장";
    if (definition.id == "brina") return "브리나 시가지";
    if (definition.id == "solis") return "솔리스 관제 지구";
    if (definition.id == "n4_submerged") return "N-4 해안 전초 유적";
    if (definition.id == "unnamed_n00") return "무명지 외곽 유적";
    return definition.name;
}

const char *FieldDistrict::Name() const
{
    if (regionId == "brina") return "브리나 · 간조 부두";
    if (regionId == "n4_submerged") return "수몰 관문 N-4 · 암초 해안";
    if (regionId == "solis") return "솔리스 · 궤도 화물 항만";
    return "무명지 · 원점 관문 N-00";
}

const FieldDistrict *PlanetTerrain::District(std::string_view regionId) const
{
    for (const auto &site : districts)
        if (site.regionId == regionId) return &site;
    return nullptr;
}

bool PlanetTerrain::FieldReserved(const SurfacePoint &point, double margin) const
{
    for (const auto &site : districts)
    {
        const auto dot = G::Dot(site.frame.origin.normal, point.normal);
        if (dot > std::cos((78. + margin) / planet.radiusMeters)) return true;
        if (dot >= std::cos((site.radiusMeters + margin) / planet.radiusMeters))
        {
            const auto local = G::ToLocal(site.frame, point, planet.radiusMeters);
            if (local.y < 0. && std::abs(local.x) < 6. + margin) return true;
        }
        if (site.approach.size() >= 2)
        {
            const double span = Distance(planet, site.frame.origin, site.approach.front()) + 32. + margin;
            if (dot >= std::cos(span / planet.radiusMeters))
            {
                const double laneCos = std::cos((7.5 + margin) / planet.radiusMeters);
                for (const auto &ap : site.approach)
                {
                    if (G::Dot(ap.normal, point.normal) > laneCos) return true;
                }
            }
        }
    }
    return false;
}

double FieldDistrict::Ground(double x, double y, double distance, double original) const
{
    // Coastal districts sit directly on the planet's real ocean shore, blending the dry apron
    // landward into coastal terrain and seaward directly into open planetary bathymetry.
    const double inner = coastal ? 96. : 64.;
    double target = frame.origin.altitudeMeters;
    if (coastal)
    {
        const double lateral = std::abs(x);
        const double shelf = regionId == "brina"
            ? 10. + 14. * Smooth((lateral - 5.) / 13.) * Smooth((44. - lateral) / 10.)
            : 21. + 3. * std::sin(.13 * x) + 2. * std::cos(.23 * x);
        const double shore = shelf + Smooth((lateral - 44.) / 68.) *
            (13. * std::sin(.055 * x) - 24. + 7. * std::sin(.11 * x));
        target -= 8. * Smooth((y - shore) / 19.);
        target -= 14. * Smooth((y - 55.) / 95.);
        // Keep the harbor mouth open to the planet's ocean without creating a crater rim.
        const double seaMask = Smooth((y - shore) / 24.);
        if (seaMask > 0. && original > PlanetTerrain::SeaLevelMeters - 3.)
        {
            const double channel = 1. - Smooth((lateral - 64.) / 90.);
            const double fadeOut = 1. - Smooth((distance - inner) / (std::max)(1., radiusMeters - inner));
            const double openFloor = PlanetTerrain::SeaLevelMeters - 4.5 - 8. * Smooth((y - 45.) / 80.);
            original += (std::min)(0., openFloor - original) * seaMask * channel * fadeOut;
        }
    }
    // Ease only the ends of the transition to preserve smooth vehicle grades on the approach.
    const double t = std::clamp((distance - inner) / (std::max)(1., radiusMeters - inner), 0., 1.);
    constexpr double end = .08;
    const double weight = t < end ? t * t / (2. * end) :
                          t > 1. - end ? 1. - end - (1. - t) * (1. - t) / (2. * end) : t - end * .5;
    return target + (original - target) * (weight / (1. - end));
}

double PlanetTerrain::Height(const SurfacePoint &point) const
{
    G::Validate(point);
    // Normalize medium/fine terrain wavelengths and macro elevation to physical metres at 1/8 scale
    // so compact planets keep realistic mountain ridges, bays, valleys, and buildable continental slopes.
    const double radiusScale = std::clamp(planet.radiusMeters / 1200000., .04, 4.);
    const double heightScale = std::clamp(std::pow(planet.radiusMeters / 1200000., .78), .10, 1.5);
    const bool isSeira = planet.id == "seira";
    const bool isOrren = planet.id == "orren";
    const bool isNereus = planet.id == "nereus";
    const bool isArka = planet.id == "arka";
    // Domain-warped tectonic coordinates create natural bays, peninsulas, and river basins.
    const double warpAmp = isNereus ? .19 : isSeira ? .12 : isArka ? .17 : .15;
    const Vector3d warp{
        (Noise(point.normal, 3.6, 41) - .5) * warpAmp,
        (Noise(point.normal, 3.6, 43) - .5) * warpAmp,
        (Noise(point.normal, 3.6, 47) - .5) * warpAmp,
    };
    const Vector3d warped = G::Unit({point.normal.x + warp.x, point.normal.y + warp.y, point.normal.z + warp.z});
    double continent = Fractal(warped, isNereus ? 2.7 : isArka ? 2.5 : 2.3, 4, 1);
    if (isSeira)
    {
        // Arid mesa/canyon world: broad ochre highlands & shallow dry basins, rare inland seas.
        continent += .034;
    }
    else if (isOrren)
    {
        // High-gravity cryo-alpine & rain-shadow basin super-world.
        continent += .012;
    }
    else if (isNereus)
    {
        // Oceanic archipelago: deep pelagic seas punctuated by volcanic island arcs & atolls.
        const double arc = std::pow(Fractal(warped, 6.2, 3, 509), 2.1);
        continent = continent - .042 + arc * .115;
    }
    else if (isArka)
    {
        // Fractured basalt highland & tectonic caldera world.
        continent += .016;
    }
    const double ridgeA = 1. - std::fabs(Fractal(warped, 42. * radiusScale, 3, 87) * 2. - 1.);
    const double ridgeB = 1. - std::fabs(Fractal(point.normal, 115. * radiusScale, 2, 131) * 2. - 1.);
    const double ridgeMask = Smooth((continent - .49) * 11.);
    const double mtnGain = isOrren ? 1.28 : isArka ? 1.18 : isSeira ? .78 : isNereus ? .92 : 1.0;
    const double mountains =
        (std::pow(ridgeA, 4) * 760. + std::pow(ridgeA * ridgeB, 3) * 320.) * heightScale * ridgeMask * mtnGain;
    const double hills = (Fractal(point.normal, 240. * radiusScale, 3, 231) - .5) * 140. * (std::max)(.24, heightScale) *
                         (isSeira ? .82 : isOrren ? 1.15 : 1.0);
    const double microRelief = (Fractal(point.normal, 960. * radiusScale, 2, 277) - .5) * 11. * (std::max)(.35, heightScale);
    double height = (continent - .49) * 7200. * heightScale + mountains + hills + microRelief;
    if (isSeira && height > SeaLevelMeters + 55.)
    {
        // Sculpted flat-topped sandstone mesas & gentle arid valleys while keeping settlement plateaus <= 0.055 slope.
        const double step = 28.;
        const double q = std::floor(height / step) * step;
        const double frac = Smooth((height - q) / step);
        const double canyon = std::pow(1. - std::fabs(Fractal(warped, 16. * radiusScale, 2, 419) * 2. - 1.), 5.0);
        const double mesaMask = Smooth((height - (SeaLevelMeters + 55.)) / 80.);
        height = height * (1. - .16 * mesaMask) + (q + frac * step) * (.16 * mesaMask) -
                 canyon * 12. * heightScale * mesaMask;
    }
    else if (isArka && height > SeaLevelMeters + 40.)
    {
        // Stepped obsidian-basalt highland shelves & ancient caldera rims.
        const double plateau = Smooth((continent - .52) * 14.) * 48. * heightScale;
        const double rift = std::pow(1. - std::fabs(Fractal(warped, 14. * radiusScale, 2, 563) * 2. - 1.), 6.0);
        height += plateau - rift * 64. * heightScale;
    }
    if (homeland)
    {
        if (isNereus)
        {
            // Archipelago island anchoring landing_zone, brina, and n4_submerged along its
            // southern/eastern coastline so harbor and reef districts open directly into Nereus's ocean.
            const auto homeFrame = G::Frame(*homeland);
            const auto local = G::ToLocal(homeFrame, point, planet.radiusMeters);
            const double dIsland = std::hypot(local.x + 1350., local.y - 1050.);
            const double coast = 3420. * (.93 + Noise(point.normal, 75. * radiusScale, 291) * .14);
            const double landWeight = 1. - Smooth((dIsland / coast - .78) / .34);
            const double islandFloor =
                SeaLevelMeters +
                (38. + Fractal(point.normal, 85. * radiusScale, 3, 355) * 95.) * (std::max)(.22, heightScale);
            height += (std::max)(0., islandFloor - height) * landWeight;
            const double shelfOuter = coast * 4.5;
            if (dIsland > coast * 1.02 && dIsland < shelfOuter)
            {
                const double openIn = Smooth((dIsland - coast * 1.02) / (coast * .30));
                const double openOut = 1. - Smooth((dIsland - coast * 2.4) / (coast * 2.1));
                const double seaCeiling = SeaLevelMeters - 16. - 48. * openIn;
                height += (std::min)(0., seaCeiling - height) * openIn * openOut;
            }
        }
        else
        {
            double radius = (std::min)(22500., planet.radiusMeters * .15);
            double coast = radius * (.9 + Noise(point.normal, 38 * radiusScale, 291) * .2);
            double weight = 1 - Smooth((Distance(planet, point, *homeland) / coast - .70) / .50);
            double floor = SeaLevelMeters +
                           (180 + Fractal(point.normal, 65 * radiusScale, 3, 355) * 220) * (std::max)(.22, heightScale);
            height += (std::max)(0., floor - height) * weight;
        }
    }
    // CQ-04B: Gentle settlement terracing keeps urban blocks within buildable slope (< 1.2m / block)
    // before fixed story reservations are applied on top.
    for (const auto &pad : terraces)
    {
        if (G::Dot(point.normal, pad.center.normal) < pad.cosBound)
        {
            continue;
        }
        const double distance = Distance(planet, point, pad.center);
        if (distance >= pad.radiusMeters + pad.featherMeters)
        {
            continue;
        }
        const double weight = (1. - Smooth((distance - pad.radiusMeters) / pad.featherMeters)) * .88;
        height += (pad.elevationMeters - height) * weight;
    }
    for (const auto &pad : reservations)
    {
        double distance = Distance(planet, point, pad.center);
        if (distance >= pad.radiusMeters + pad.featherMeters)
        {
            continue;
        }
        double weight = 1 - Smooth((distance - pad.radiusMeters) / pad.featherMeters);
        height += (pad.elevationMeters - height) * weight;
    }
    for (const auto &site : districts)
    {
        if (G::Dot(point.normal, site.frame.origin.normal) <= site.cosBound) continue;
        const auto local = G::ToLocal(site.frame, point, planet.radiusMeters);
        return site.Ground(local.x, local.y, std::hypot(local.x, local.y), height);
    }
    return height;
}
TerrainSample PlanetTerrain::Sample(const SurfacePoint &point) const
{
    TerrainSample result;
    result.elevationMeters = Height(point);
    auto frame = G::Frame(point);
    const double step = std::clamp(planet.radiusMeters * .00025, 32., 250.);
    double dx = Height(G::Advance(frame, step, 0, planet.radiusMeters).origin) -
                Height(G::Advance(frame, -step, 0, planet.radiusMeters).origin);
    double dy = Height(G::Advance(frame, 0, step, planet.radiusMeters).origin) -
                Height(G::Advance(frame, 0, -step, planet.radiusMeters).origin);
    result.slope = std::hypot(dx, dy) / (2 * step);
    return Environment(point, result.elevationMeters, result.slope);
}
TerrainSample PlanetTerrain::Environment(const SurfacePoint &point, double elevation, double slope) const
{
    G::Validate(point);
    Require(std::isfinite(elevation) && std::isfinite(slope) && slope >= 0,
            "Invalid terrain contact environment");
    const double heightScale = std::clamp(std::pow(planet.radiusMeters / 1200000., .78), .10, 1.5);
    const bool isSeira = planet.id == "seira";
    const bool isOrren = planet.id == "orren";
    const bool isNereus = planet.id == "nereus";
    const bool isArka = planet.id == "arka";
    TerrainSample result;
    result.elevationMeters = elevation;
    result.slope = slope;
    const double rawMoisture = Fractal(point.normal, 7, 4, 611);
    const double rawTemp =
        .9 - std::fabs(point.normal.z) * .8 + (Noise(point.normal, 5, 701) - .5) * .25 -
        (std::max)(0., result.elevationMeters) / (7000. * heightScale);
    const double rawMinerals = Fractal(point.normal, 37, 3, 823) * .8 + result.slope * 2;
    if (isSeira)
    {
        // Arid red-mesa & ochre canyon satellite: dry basins, warm sun, mineral-rich regolith.
        result.moisture = std::clamp(rawMoisture * .54 - .04, 0., 1.);
        result.temperature = std::clamp(rawTemp + .18, 0., 1.);
        result.minerals = std::clamp(rawMinerals + .15, 0., 1.);
    }
    else if (isOrren)
    {
        // High-gravity cryo-alpine & equatorial dry-rift world: freezing poles/highlands, dry interior.
        result.moisture = std::clamp(rawMoisture * .70, 0., 1.);
        result.temperature = std::clamp(rawTemp - .18, 0., 1.);
        result.minerals = std::clamp(rawMinerals + .06, 0., 1.);
    }
    else if (isNereus)
    {
        // Warm pelagic ocean archipelago: high humidity, mild maritime temperatures.
        result.moisture = std::clamp(rawMoisture * .62 + .36, 0., 1.);
        result.temperature = std::clamp(rawTemp + .14, 0., 1.);
        result.minerals = std::clamp(rawMinerals, 0., 1.);
    }
    else if (isArka)
    {
        // Cool crystalline basalt-highland world: thin cool air, high mineral veins.
        result.moisture = std::clamp(rawMoisture * .74, 0., 1.);
        result.temperature = std::clamp(rawTemp - .07, 0., 1.);
        result.minerals = std::clamp(rawMinerals + .22, 0., 1.);
    }
    else
    {
        result.moisture = rawMoisture;
        result.temperature = std::clamp(rawTemp, 0., 1.);
        result.minerals = std::clamp(rawMinerals, 0., 1.);
    }
    result.land = result.elevationMeters >= SeaLevelMeters;
    if (!result.land)
    {
        result.biome = Biome::Ocean;
    }
    else if (isSeira)
    {
        result.biome = result.elevationMeters < SeaLevelMeters + 50. * (std::max)(.30, heightScale) ? Biome::Coast
                       : result.temperature < .06                                                   ? Biome::Ice
                       : result.elevationMeters > 2100. * heightScale                               ? Biome::Alpine
                       : result.slope > .034                                                        ? Biome::Rocky
                       : result.moisture > .43                                                      ? Biome::Grassland
                                                                                                    : Biome::Desert;
    }
    else if (isOrren)
    {
        result.biome = result.elevationMeters < SeaLevelMeters + 65. * (std::max)(.30, heightScale) ? Biome::Coast
                       : result.temperature < .31                                                   ? Biome::Ice
                       : result.elevationMeters > 1150. * heightScale                               ? Biome::Alpine
                       : result.slope > .044                                                        ? Biome::Rocky
                       : result.moisture < .42                                                      ? Biome::Desert
                       : result.moisture > .66                                                      ? Biome::Forest
                                                                                                    : Biome::Grassland;
    }
    else if (isNereus)
    {
        result.biome = result.elevationMeters < SeaLevelMeters + 110. * (std::max)(.30, heightScale) ? Biome::Coast
                       : result.temperature < .10                                                    ? Biome::Ice
                       : result.elevationMeters > 1600. * heightScale                                ? Biome::Alpine
                       : result.slope > .058                                                         ? Biome::Rocky
                       : result.moisture > .52                                                       ? Biome::Forest
                                                                                                     : Biome::Grassland;
    }
    else if (isArka)
    {
        result.biome = result.elevationMeters < SeaLevelMeters + 60. * (std::max)(.30, heightScale) ? Biome::Coast
                       : result.temperature < .20                                                   ? Biome::Ice
                       : result.elevationMeters > 1280. * heightScale                               ? Biome::Alpine
                       : result.slope > .036                                                        ? Biome::Rocky
                       : result.moisture < .36                                                      ? Biome::Desert
                       : result.moisture > .62                                                      ? Biome::Forest
                                                                                                    : Biome::Grassland;
    }
    else
    {
        result.biome = result.elevationMeters < SeaLevelMeters + 80. * (std::max)(.30, heightScale) ? Biome::Coast
                       : result.temperature < .16                                                   ? Biome::Ice
                       : result.elevationMeters > 1700. * heightScale                               ? Biome::Alpine
                       : result.slope > .055                                                        ? Biome::Rocky
                       : result.moisture < .40                                                      ? Biome::Desert
                       : result.moisture > .59                                                      ? Biome::Forest
                                                                                                    : Biome::Grassland;
    }
    return result;
}
void GenerationSettings::Validate() const
{
    Require(extraRegions <= 512 && clusters >= 2 && clusters <= 64 && placementAttempts >= 16 &&
                placementAttempts <= 4096,
            "Generation counts exceed bounded manifest budgets");
    for (double value :
         {regionGapMeters, clusterRadiusMeters, roadLimitMeters, maximumRoadGrade, relayCoverageMeters})
    {
        Require(std::isfinite(value) && value > 0, "Invalid generation metric");
    }
    Require(maximumRoadGrade <= .25 && relayCoverageMeters >= 500,
            "Invalid road grade/relay coverage budget");
}

// ============================================================================
// GeneratedPlanet — stable queries never generate or activate actors
// ============================================================================
GeneratedPlanet::GeneratedPlanet(PlanetTerrain t) : terrain(std::move(t))
{
}
void GeneratedPlanet::RebuildRegionIndex()
{
    regionIndex.clear();
    regionIndex.reserve(regions.size() * 2);
    for (std::size_t i = 0; i < regions.size(); ++i)
    {
        regionIndex[regions[i].definition.id] = i;
    }
}
const GeneratedRegion &GeneratedPlanet::Region(std::string_view id) const
{
    if (regionIndex.size() == regions.size() && !regionIndex.empty())
    {
        // Avoid heap allocation on short IDs; falls back cleanly for arbitrary views.
        auto it = regionIndex.find(std::string(id));
        if (it != regionIndex.end() && it->second < regions.size() &&
            regions[it->second].definition.id == id)
        {
            return regions[it->second];
        }
    }
    for (const auto &region : regions)
    {
        if (region.definition.id == id)
        {
            return region;
        }
    }
    throw std::out_of_range("Unknown generated region");
}
std::vector<std::size_t> GeneratedPlanet::RegionsInChunk(const ChunkKey &key) const
{
    key.Validate();
    const auto &p = terrain.Planet();
    Require(key.planetId == p.id && key.planetSeed == p.seed && key.generatorVersion == p.generatorVersion,
            "Chunk query belongs to another world");
    auto center = CubeSphere::Center(key);
    double radius = 0;
    for (unsigned i = 0; i < 4; ++i)
    {
        radius = (std::max)(radius, Distance(p, center, CubeSphere::Corner(key, i % 2, i / 2)));
    }
    radius = radius * 1.01 + 1;
    std::vector<std::size_t> result;
    for (std::size_t i = 0; i < regions.size(); ++i)
    {
        const auto &r = regions[i];
        if ((r.center.layer == key.layer &&
             Distance(p, center, r.center.position) <= radius + r.boundingRadiusMeters) ||
            (key.layer == 0 && Distance(p, center, r.access.position) <= radius))
        {
            result.push_back(i);
        }
    }
    return result;
}
bool GeneratedPlanet::Connected(bool roadsOnly) const
{
    if (nodes.empty())
    {
        return regions.empty();
    }
    std::vector<bool> seen(nodes.size(), false);
    std::vector<unsigned> pending = {0};
    seen[0] = true;
    while (!pending.empty())
    {
        unsigned node = pending.back();
        pending.pop_back();
        for (const auto &edge : connections)
        {
            if (roadsOnly && edge.mode != RouteMode::Road)
            {
                continue;
            }
            if (edge.from >= nodes.size() || edge.to >= nodes.size())
            {
                return false;
            }
            unsigned next = edge.from == node ? edge.to
                            : edge.to == node ? edge.from
                                              : unsigned(nodes.size());
            if (next < nodes.size() && !seen[next])
            {
                seen[next] = true;
                pending.push_back(next);
            }
        }
    }
    return std::all_of(seen.begin(), seen.end(), [](bool value) { return value; });
}

namespace
{
SurfacePoint RandomSurface(Random &rng)
{
    double z = rng.Unit() * 2 - 1, angle = rng.Unit() * 2 * G::Pi,
           scale = std::sqrt((std::max)(0., 1 - z * z));
    return {G::Unit({std::cos(angle) * scale, std::sin(angle) * scale, z}), 0};
}
bool Suitable(const PlanetTerrain &terrain, const GeneratedRegion &r, double citySlope = .045)
{
    for (auto v : CoverageSamples(r))
    {
        auto point = G::FromLocal(r.frame, v, terrain.Planet().radiusMeters);
        auto sample = terrain.Sample(point);
        if (!sample.land || sample.elevationMeters < PlanetTerrain::SeaLevelMeters + 12 ||
            sample.slope > (r.definition.kind == RegionKind::Settlement ? citySlope : .08))
        {
            return false;
        }
    }
    return true;
}
double Suitability(const TerrainSample &s, RegionKind kind)
{
    switch (kind)
    {
    case RegionKind::Settlement:
        return s.slope * 30 + std::fabs(s.moisture - .52) + std::fabs(s.temperature - .55);
    case RegionKind::Mine:
        return 1 - s.minerals + s.slope * 2;
    case RegionKind::AncientRuins:
        return std::fabs(s.moisture - .3) + s.slope;
    case RegionKind::Outlaw:
        return std::fabs(s.moisture - .38) + s.slope * 2;
    default:
        return s.slope * 10 + std::fabs(s.moisture - .48);
    }
}
std::string ProceduralName(unsigned index, Random &rng, RegionKind kind)
{
    static const char *prefix[] = {"아르", "벨",   "카르", "시오", "헤르", "네오", "오르", "라스",
                                   "탈",   "이르", "세르", "노르", "루아", "키르", "에스", "드라"};
    static const char *middle[] = {"카", "디", "루", "베", "테", "나", "리", "오",
                                   "세", "마", "티", "르", "소", "하", "라", "케"};
    static const char *suffix[] = {"온", "덴", "스",   "움", "라", "넬", "크", "사",
                                   "린", "드", "시아", "론", "바", "딘", "렐", "테"};
    // Stable syllable selection; the manifest resolves rare collisions by stable ID.
    unsigned word = (index * 37 + unsigned(rng.Next() % 4096)) % 4096;
    const char *type = kind == RegionKind::Mine           ? " 광구"
                       : kind == RegionKind::Outlaw       ? " 황야"
                       : kind == RegionKind::AncientRuins ? " 잔해지"
                       : kind == RegionKind::Outpost      ? " 전초"
                                                          : "";
    return std::string(prefix[word % 16]) + middle[(word / 16) % 16] + suffix[word / 256] + type;
}
void AddRelays(GeneratedPlanet &result, const GenerationSettings &settings, const std::atomic_bool *cancel)
{
    const auto &planet = result.terrain.Planet();
    auto pads = result.terrain.Reservations();
    auto place = [&](const GeneratedRegion &region, SurfacePoint target) {
        auto frame = G::Frame(target);
        const bool avoidRev5Grid =
            region.definition.kind == RegionKind::Settlement && region.center.space == SpaceKind::Surface;
        for (int pass = 0; pass < (avoidRev5Grid ? 2 : 1); ++pass)
        {
            for (unsigned ring = 0; ring <= 16; ++ring)
            {
                for (unsigned step = 0; step < (ring ? 16u : 1u); ++step)
                {
                    double distance = (std::min)(96., settings.relayCoverageMeters * .045) * ring / 16;
                    auto point = G::Advance(frame, distance * std::cos(step * G::Pi / 8),
                                            distance * std::sin(step * G::Pi / 8), planet.radiusMeters)
                                     .origin;
                    double height = result.terrain.Height(point);
                    if (height < PlanetTerrain::SeaLevelMeters + 4)
                    {
                        continue;
                    }
                    if (result.terrain.Sample(point).slope > .25)
                    {
                        continue;
                    }
                    bool clear = true;
                    for (const auto &anchor : result.anchors)
                    {
                        if (anchor.location.space == SpaceKind::Surface &&
                            Distance(planet, point, anchor.location.position) < 22)
                        {
                            clear = false;
                        }
                    }
                    if (auto core = result.cityCores ? result.cityCores->Find(region.definition.id) : nullptr)
                    {
                        auto local = G::ToLocal(region.frame, point, planet.radiusMeters);
                        for (const auto &lot : core->lots)
                        {
                            if (!lot.solid)
                            {
                                continue;
                            }
                            double dx = local.x - lot.positionMeters.x, dy = local.y - lot.positionMeters.y;
                            if (std::fabs(dx * std::cos(lot.yaw) + dy * std::sin(lot.yaw)) <
                                    lot.sizeMeters.x * .5 + 4 &&
                                std::fabs(-dx * std::sin(lot.yaw) + dy * std::cos(lot.yaw)) <
                                    lot.sizeMeters.y * .5 + 4)
                            {
                                clear = false;
                            }
                        }
                        for (const auto &road : core->roads)
                        {
                            auto d = Add(road.end, Mul(road.start, -1));
                            double t =
                                std::clamp(((local.x - road.start.x) * d.x + (local.y - road.start.y) * d.y) /
                                               (d.x * d.x + d.y * d.y),
                                           0., 1.);
                            if (std::hypot(local.x - road.start.x - d.x * t, local.y - road.start.y - d.y * t) <
                                road.lanes * 1.5 + 3)
                            {
                                clear = false;
                            }
                        }
                    }
                    // Pass 0 keeps Settlement relays out of Rev 5 procedural street centerlines & grid intersections;
                    // Pass 1 falls back cleanly on narrow coastal/steep settlements where no grid-clear pad exists.
                    if (clear && avoidRev5Grid && pass == 0)
                    {
                        const auto local = G::ToLocal(region.frame, point, planet.radiusMeters);
                        if (std::hypot(local.x, local.y) < 26.0)
                        {
                            clear = false;
                        }
                        else
                        {
                            const double stepGrid = 76.0;
                            const double gx =
                                std::fabs(std::fmod(std::fabs(local.x) + stepGrid * 0.5, stepGrid) - stepGrid * 0.5);
                            const double gy =
                                std::fabs(std::fmod(std::fabs(local.y) + stepGrid * 0.5, stepGrid) - stepGrid * 0.5);
                            if (gx < 13.5 || gy < 13.5)
                            {
                                clear = false;
                            }
                        }
                    }
                    if (clear)
                    {
                        point.altitudeMeters = height;
                        return point;
                    }
                }
            }
        }
        throw std::invalid_argument("No accessible relay pad: " + region.definition.id);
    };
    for (const auto &region : result.regions)
    {
        if (cancel && cancel->load(std::memory_order_relaxed))
        {
            throw std::runtime_error("Relay preparation cancelled");
        }
        std::vector<SurfacePoint> samples;
        for (auto v : CoverageSamples(region, settings.relayCoverageMeters))
        {
            auto point = G::FromLocal(region.frame, v, planet.radiusMeters);
            point.altitudeMeters = result.terrain.Height(point);
            samples.push_back(point);
        }
        std::vector<SurfacePoint> points = {region.access.position};
        for (unsigned step = 0; step < 64; ++step)
        {
            double largest = 0;
            std::size_t farthest = 0;
            for (std::size_t i = 0; i < samples.size(); ++i)
            {
                double nearest = std::numeric_limits<double>::infinity();
                for (auto point : points)
                {
                    nearest = (std::min)(nearest, Distance(planet, point, samples[i]));
                }
                if (nearest > largest)
                {
                    largest = nearest;
                    farthest = i;
                }
            }
            if (largest <= settings.relayCoverageMeters * (planet.generatorVersion >= 2 ? .65 : .7))
            {
                break;
            }
            points.push_back(samples[farthest]);
        }
        for (std::size_t i = 0; i < points.size(); ++i)
        {
            std::string id = "relay_" + region.definition.id + "_" + std::to_string(i);
            if (planet.generatorVersion >= 2)
            {
                points[i] = place(region, points[i]);
                pads.push_back({"pad_" + id, points[i], 12, 8, points[i].altitudeMeters, 2});
            }
            result.relays.push_back(
                {id, region.definition.id, Location(planet, region.definition.id, points[i])});
        }
    }
    if (planet.generatorVersion >= 2)
    {
        auto savedTerraces = result.terrain.Terraces();
        result.terrain = PlanetTerrain(planet, std::move(pads), result.terrain.Homeland());
        result.terrain.SetTerraces(std::move(savedTerraces));
    }
}
// Keep the canonical graph nodes and saved relay IDs. Foot access uses a separate clear station pad.
void ResolveRelayStations(GeneratedPlanet &result, const std::atomic_bool *cancel)
{
    const auto &planet = result.terrain.Planet();
    constexpr double clearance = 4.8;
    ContentCollision collision;
    for (auto &relay : result.relays)
    {
        if (cancel && cancel->load(std::memory_order_relaxed))
            return;
        const auto &region = result.Region(relay.regionId);
        const auto frame = G::Frame(relay.location.position);
        struct Edge { Vector3d a, b; double width; };
        std::vector<Edge> edges;
        auto append = [&](SurfacePoint a, SurfacePoint b, double width) {
            const auto da = G::ToLocal(frame, a, planet.radiusMeters);
            const auto db = G::ToLocal(frame, b, planet.radiusMeters);
            if ((std::min)(std::hypot(da.x, da.y), std::hypot(db.x, db.y)) <=
                85. + std::hypot(db.x - da.x, db.y - da.y))
                edges.push_back({da, db, width});
        };
        std::vector<SurfaceIntersection> junctions;
        for (const auto &street : ContentLayout::NearbyStreets(result, relay.location.position, 75., junctions))
            for (size_t i = 1; i < street.points.size(); ++i)
                append(street.points[i-1], street.points[i],
                       (std::max)(street.startWidthMeters, street.widthMeters) * .5 + street.sidewalkMeters);
        for (const auto &junction : junctions)
            append(junction.center, junction.center, junction.radiusMeters);
        if (result.cityCores)
            if (const auto *core = result.cityCores->Find(relay.regionId))
                for (const auto &road : core->roads)
                    append(G::FromLocal(region.frame, road.start, planet.radiusMeters),
                           G::FromLocal(region.frame, road.end, planet.radiusMeters), road.lanes * 1.5 + 1.5);
        for (const auto &connection : result.SurfaceRoutes())
        {
            if (connection.mode != RouteMode::Road)
                continue;
            for (size_t i = 1; i < connection.points.size(); ++i)
            {
                const auto &a = connection.points[i-1];
                const auto &b = connection.points[i];
                if (Distance(planet, relay.location.position, a) <= 85. + Distance(planet, a, b))
                    append(a, b, 4.5);
            }
        }
        auto onRoad = [&](double x, double y) {
            return std::any_of(edges.begin(), edges.end(), [&](const auto &edge) {
                const double dx = edge.b.x - edge.a.x, dy = edge.b.y - edge.a.y;
                const double lensq = dx * dx + dy * dy;
                const double t = lensq > .0001 ? std::clamp(((x-edge.a.x)*dx+(y-edge.a.y)*dy)/lensq,0.,1.) : 0.;
                return std::hypot(x-edge.a.x-t*dx,y-edge.a.y-t*dy) < edge.width + clearance;
            });
        };
        if (!onRoad(0, 0))
            continue;
        for (unsigned ring = 1; ring <= 22 && !relay.station; ++ring)
        {
            for (unsigned step = 0; step < 16; ++step)
            {
                const double angle = step * G::Pi / 8;
                const double x = ring * 3.5 * std::cos(angle), y = ring * 3.5 * std::sin(angle);
                if (onRoad(x, y))
                    continue;
                auto point = G::Advance(frame, x, y, planet.radiusMeters).origin;
                const auto ground = result.terrain.Sample(point);
                if (!ground.land || ground.slope > .18 || collision.Blocked(result, point, clearance))
                    continue;
                point.altitudeMeters = ground.elevationMeters;
                relay.station = point;
                break;
            }
        }
    }
}
} // namespace

// ============================================================================
// RouteSpatialIndex — broad phase only; exact projection/clipping remains the caller's responsibility
// ============================================================================
RouteSpatialIndex::RouteSpatialIndex(const GeneratedPlanet &planet)
    : planetRadius(planet.terrain.Planet().radiusMeters)
{
    planet.terrain.Planet().Validate();
    const auto &routes = planet.SurfaceRoutes();
    bounds.reserve(routes.size());
    std::size_t totalSegments = 0;
    for (const auto &route : routes)
    {
        if (route.points.size() >= 2)
        {
            totalSegments += route.points.size() - 1;
        }
    }
    segmentLengths.reserve(totalSegments);
    for (const auto &route : routes)
    {
        Bound bound;
        bound.angle = -1;
        bound.lengthOffset = segmentLengths.size();
        bound.segmentCount = route.points.size() >= 2 ? route.points.size() - 1 : 0;
        if (route.points.size() >= 2)
        {
            Vector3d sum = {};
            for (const auto &point : route.points)
            {
                G::Validate(point);
                sum = Add(sum, point.normal);
            }
            bound.center = G::Dot(sum, sum) > 1.e-16 ? G::Unit(sum) : route.points.front().normal;
            SurfacePoint center{bound.center, 0};
            double endpointAngle = 0, halfSegmentAngle = 0;
            for (size_t i = 0; i < route.points.size(); ++i)
            {
                endpointAngle = (std::max)(endpointAngle,
                                           G::Distance(planetRadius, center, route.points[i]) / planetRadius);
                if (i)
                {
                    const double segLen = G::Distance(planetRadius, route.points[i - 1], route.points[i]);
                    segmentLengths.push_back(segLen);
                    halfSegmentAngle = (std::max)(halfSegmentAngle, segLen / (2 * planetRadius));
                }
            }
            // Every point on a segment lies within half its length of at least one endpoint.
            bound.angle = (std::min)(G::Pi, endpointAngle + halfSegmentAngle + 1.e-9);
            // A smaller hemisphere is geodesically convex, including coarse map shortcuts.
            // For a wider cap, retain the connection everywhere rather than risk an atlas false negative.
            if (bound.angle >= G::Pi * .5)
            {
                bound.angle = G::Pi;
            }
        }
        bounds.push_back(bound);
    }
}
double RouteSpatialIndex::SegmentLength(std::size_t route, std::size_t segment) const
{
    if (route >= bounds.size() || segment >= bounds[route].segmentCount)
    {
        return 0;
    }
    return segmentLengths[bounds[route].lengthOffset + segment];
}
void RouteSpatialIndex::QueryInto(const SurfacePoint &focus, double radiusMeters,
                                  std::vector<std::size_t> &result) const
{
    G::Validate(focus);
    Require(std::isfinite(radiusMeters) && radiusMeters >= 0, "Invalid route query radius");
    result.clear();
    const double angle = (std::min)(G::Pi, radiusMeters / planetRadius);
    for (size_t i = 0; i < bounds.size(); ++i)
    {
        const auto &bound = bounds[i];
        if (bound.angle < 0)
        {
            continue;
        }
        const double reach = (std::min)(G::Pi, bound.angle + angle);
        if (reach >= G::Pi || G::Dot(bound.center, focus.normal) >= std::cos(reach) - 1.e-12)
        {
            result.push_back(i);
        }
    }
}
std::vector<std::size_t> RouteSpatialIndex::Query(const SurfacePoint &focus, double radiusMeters) const
{
    std::vector<std::size_t> result;
    QueryInto(focus, radiusMeters, result);
    return result;
}

// ============================================================================
// RelayNetwork — discoveries remain physical facts, not quest or equipment unlocks
// ============================================================================
const RelayCandidate *RelayNetwork::Find(const GeneratedPlanet &planet, std::string_view id)
{
    auto found = std::find_if(planet.relays.begin(), planet.relays.end(),
                              [&](const auto &relay) { return relay.id == id; });
    return found == planet.relays.end() ? nullptr : &*found;
}
const RelayCandidate *RelayNetwork::Nearest(const GeneratedPlanet &planet, const SurfacePoint &position,
                                            double range)
{
    const RelayCandidate *found = nullptr;
    for (const auto &relay : planet.relays)
    {
        double distance = Distance(planet.terrain.Planet(), position, relay.Position());
        if (distance <= range)
        {
            range = distance;
            found = &relay;
        }
    }
    return found;
}
bool RelayNetwork::Discovered(std::string_view id) const
{
    return discovered.count(std::string(id)) != 0;
}
bool RelayNetwork::Registered(std::string_view id) const
{
    return registered.count(std::string(id)) != 0;
}
bool RelayNetwork::RegionVisited(std::string_view id) const
{
    return visited.count(std::string(id)) != 0;
}
void RelayNetwork::Bind(const PlanetDefinition &planet)
{
    const auto key = WorldIdentity::ContentKey(planet, "overworld", "relay_registry");
    if (key == worldKey)
    {
        return;
    }
    worldKey = key;
    discovered.clear();
    registered.clear();
    visited.clear();
}
void RelayNetwork::RegisterPublicHubs(const GeneratedPlanet &planet)
{
    Bind(planet.terrain.Planet());
    for (const auto &region : planet.regions)
    {
        const bool isPublicHub =
            region.definition.id == "halo_07" || region.definition.id == "landing_zone" ||
            (region.definition.kind == RegionKind::Settlement &&
             region.definition.tier >= SettlementTier::Town);
        if (!isPublicHub)
        {
            continue;
        }
        const std::string primaryId = "relay_" + region.definition.id + "_0";
        if (Find(planet, primaryId))
        {
            discovered.insert(primaryId);
            registered.insert(primaryId);
        }
    }
}
void RelayNetwork::Observe(const GeneratedPlanet &planet, const WorldLocation &location)
{
    const auto &p = planet.terrain.Planet();
    if (location.planetId != p.id || location.planetSeed != p.seed ||
        location.generatorVersion != p.generatorVersion || location.space != SpaceKind::Surface ||
        location.layer != 0)
    {
        return;
    }
    Bind(p);
    for (const auto &site : planet.terrain.Districts())
        if (Distance(p, location.position, site.frame.origin) < 85.) visited.insert(site.regionId);
    for (const auto &relay : planet.relays)
    {
        if (Distance(p, location.position, relay.Position()) <= DiscoverMeters)
        {
            discovered.insert(relay.id);
        }
    }
    for (const auto &region : planet.regions)
    {
        if (region.center.space != SpaceKind::Surface)
        {
            if (Distance(p, location.position, region.access.position) < DiscoverMeters)
            {
                visited.insert(region.definition.id);
            }
            continue;
        }
        if (Distance(p, location.position, region.center.position) > region.boundingRadiusMeters)
        {
            continue;
        }
        const auto local = G::ToLocal(region.frame, location.position, p.radiusMeters);
        bool positive = false, negative = false;
        for (size_t i = 0; i < region.footprint.size(); ++i)
        {
            auto a = region.footprint[i], b = region.footprint[(i + 1) % region.footprint.size()];
            double cross = (b.x - a.x) * (local.y - a.y) - (b.y - a.y) * (local.x - a.x);
            positive |= cross > 1.e-6;
            negative |= cross < -1.e-6;
        }
        if (!(positive && negative))
        {
            visited.insert(region.definition.id);
        }
    }
}
bool RelayNetwork::Register(const GeneratedPlanet &planet, std::string_view id, const WorldLocation &location)
{
    Observe(planet, location);
    const auto *relay = Find(planet, id);
    if (!relay || location.space != SpaceKind::Surface || location.layer != 0 || !Discovered(id) ||
        location.planetId != planet.terrain.Planet().id ||
        location.planetSeed != planet.terrain.Planet().seed ||
        location.generatorVersion != planet.terrain.Planet().generatorVersion ||
        Distance(planet.terrain.Planet(), location.position, relay->Position()) > UseMeters)
    {
        return false;
    }
    return registered.insert(std::string(id)).second;
}

// ============================================================================
// PlanetGenerator — sorted, independent streams and reservations precede all sites
// ============================================================================
PlanetGenerator::PlanetGenerator(PlanetDefinition p, std::vector<RegionDefinition> d,
                                 std::vector<FixedRegionPlacement> f, std::vector<StoryAnchor> a,
                                 GenerationSettings s)
    : planet(std::move(p)), definitions(std::move(d)), fixed(std::move(f)), anchors(std::move(a)), settings(s)
{
    planet.Validate();
    settings.Validate();
    std::sort(definitions.begin(), definitions.end(),
              [](const auto &x, const auto &y) { return x.id < y.id; });
    std::sort(fixed.begin(), fixed.end(),
              [](const auto &x, const auto &y) { return x.regionId < y.regionId; });
    std::sort(anchors.begin(), anchors.end(), [](const auto &x, const auto &y) { return x.id < y.id; });
    std::set<std::string> ids, fixedIds, anchorIds;
    for (const auto &definition : definitions)
    {
        definition.Validate(planet);
        Require(ids.insert(definition.id).second, "Duplicate region definition");
    }
    for (const auto &placement : fixed)
    {
        G::Validate(placement.access);
        Require(ids.count(placement.regionId) && fixedIds.insert(placement.regionId).second,
                "Invalid fixed region");
        auto definition = std::find_if(definitions.begin(), definitions.end(),
                                       [&](const auto &x) { return x.id == placement.regionId; });
        Require(definition->storyFixed && placement.space != SpaceKind::AnomalousDomain &&
                    std::isfinite(placement.depthMeters) && placement.depthMeters >= 0,
                "Invalid fixed physical region placement");
        auto candidate = Place(planet, *definition, placement.access, placement.space, placement.layer,
                               placement.depthMeters);
        candidate.center.Validate(planet);
        candidate.access.Validate(planet);
    }
    for (const auto &definition : definitions)
    {
        Require(!definition.storyFixed || fixedIds.count(definition.id),
                "Story region has no fixed placement");
    }
    for (const auto &anchor : anchors)
    {
        anchor.Validate(planet);
        Require(anchorIds.insert(anchor.id).second && fixedIds.count(anchor.location.regionId),
                "Unreserved story anchor");
    }
}
PlanetGenerator PlanetGenerator::WithCityCores(const CityCorePlan &cores) const
{
    cores.Validate();
    auto result = *this;
    result.cityCores = std::make_shared<const CityCorePlan>(cores);
    return result;
}
PlanetGenerator PlanetGenerator::WithSeed(std::uint64_t seed) const
{
    auto p = planet;
    p.seed = seed;
    auto a = anchors;
    for (auto &anchor : a)
    {
        anchor.location.planetSeed = seed;
    }
    auto result = PlanetGenerator(p, definitions, fixed, std::move(a), settings);
    result.cityCores = cityCores;
    result.layoutRevision = layoutRevision;
    return result;
}
PlanetGenerator PlanetGenerator::WithLayoutRevision(unsigned revision) const
{
    Require(ContentLayout::SupportsRevision(revision), "Unsupported world layout revision");
    auto result = *this;
    result.layoutRevision = revision;
    return result;
}
PlanetGenerator PlanetGenerator::Erma(const std::vector<StoryAnchor> &anchors, GenerationSettings settings)
{
    auto planet = WorldCatalog::Erma();
    const auto &adapter = LegacyWorldAdapter::ErmaExterior();
    auto mine =
        std::find_if(anchors.begin(), anchors.end(), [](const auto &a) { return a.id == "mine_entrance"; });
    Require(mine != anchors.end(), "Erma requires its existing mine entrance anchor");
    std::vector<FixedRegionPlacement> fixed = {
        {"halo_07", adapter.Locate("halo_07", {}).position},
        {"mq00_mine", mine->location.position, SpaceKind::Subsurface, -1, 30},
        {"frontier", adapter
                         .Locate("frontier", {22000 * WorldCatalog::ExplorationDistanceScale,
                                              15000 * WorldCatalog::ExplorationDistanceScale, 0})
                         .position},
        {"n0_outskirts", adapter
                             .Locate("n0_outskirts", {42000 * WorldCatalog::ExplorationDistanceScale,
                                                      -20000 * WorldCatalog::ExplorationDistanceScale, 0})
                             .position}};
    return PlanetGenerator(planet, WorldCatalog::ErmaRegions(), std::move(fixed), anchors, settings);
}

namespace
{
void BuildConnections(GeneratedPlanet &result, const GenerationSettings &settings,
                      const std::atomic_bool *cancel);
// Keep the generated settlement, relay and road graph intact, including on existing saves.
// Choose a free site from the finished manifest, never from the currently streamed chunks.
void PlaceFieldDistricts(GeneratedPlanet &plan)
{
    const auto &p = plan.terrain.Planet();
    const bool coast = p.id == "nereus";
    if (!coast && p.id != "arka") return;
    const double radius = coast ? 220. : 118.;
    const double clearRadius = coast ? 128. : (radius + 48.);
    const double roadCos = std::cos((coast ? 104. : (radius + 48.)) / p.radiusMeters);
    std::vector<Vector3d> roadSamples;
    auto collect = [&](const auto &routes) {
        for (const auto &road : routes)
        {
            if (road.mode != RouteMode::Road || road.points.empty()) continue;
            roadSamples.push_back(road.points.front().normal);
            for (size_t i = 1; i < road.points.size(); ++i)
            {
                const auto &a = road.points[i - 1], &b = road.points[i];
                // No point on a segment is more than 16 m from a sample.
                const int steps = int(std::ceil(Distance(p, a, b) / 32.));
                for (int j = 1; j < steps; ++j)
                    roadSamples.push_back(Arc(p, a, b, double(j) / steps).normal);
                roadSamples.push_back(b.normal);
            }
        }
    };
    collect(plan.connections);
    if (plan.HasSurfaceRoadNetwork()) collect(plan.SurfaceRoutes());
    auto clear = [&](const SurfacePoint &center) {
        for (const auto &region : plan.regions)
            if (Distance(p, center, region.access.position) < region.boundingRadiusMeters + clearRadius) return false;
        for (const auto &relay : plan.relays)
            if (Distance(p, center, relay.Position()) < clearRadius ||
                Distance(p, center, relay.location.position) < clearRadius) return false;
        for (const auto &site : plan.terrain.Districts())
            if (Distance(p, center, site.frame.origin) < (std::max)(480., site.radiusMeters + clearRadius)) return false;
        for (auto normal : roadSamples)
            if (G::Dot(normal, center.normal) > roadCos) return false;
        return true;
    };
    auto buildApproach = [&](FieldDistrict &district, double startAlong) -> bool {
        district.approach.clear();
        const double totalLen = (std::max)(40., startAlong - 32.);
        const int spans = (std::max)(4, int(std::ceil(totalLen / 10.)));
        for (int k = 0; k <= spans; ++k)
        {
            const double along = startAlong - totalLen * k / spans;
            auto pt = G::FromLocal(district.frame, {0, -along, 0}, p.radiusMeters);
            const double orig = plan.terrain.Height(pt);
            pt.altitudeMeters =
                along < district.radiusMeters ? district.Ground(0, -along, along, orig) : orig;
            if (pt.altitudeMeters <= PlanetTerrain::SeaLevelMeters + .35 ||
                (k && std::abs(pt.altitudeMeters - district.approach.back().altitudeMeters) >
                          .33 * (totalLen / spans)))
            {
                return false;
            }
            district.approach.push_back(pt);
        }
        return true;
    };
    auto place = [&](const char *id, double preferred) {
        if (!plan.regionIndex.count(id)) return;
        const auto &parent = plan.Region(id);
        if (coast)
        {
            // Search outward from parent to find the planet's actual ocean coastline and orient seaward.
            for (int i = 0; i < 72; ++i)
            {
                const double angle = preferred + (i % 2 ? -1 : 1) * ((i + 1) / 2) * G::Pi / 36.;
                const double dx = std::cos(angle), dy = std::sin(angle);
                const double minRange = parent.boundingRadiusMeters + clearRadius + 8.;
                const double maxRange = parent.boundingRadiusMeters + 3200.;
                double prevRange = parent.boundingRadiusMeters + 16.;
                double prevH = plan.terrain.Height(G::Advance(parent.frame, dx * prevRange, dy * prevRange, p.radiusMeters).origin);
                for (double scan = prevRange + 24.; scan <= maxRange; scan += 24.)
                {
                    const auto probe = G::Advance(parent.frame, dx * scan, dy * scan, p.radiusMeters).origin;
                    const double h = plan.terrain.Height(probe);
                    if (prevH >= PlanetTerrain::SeaLevelMeters + 1. && h < PlanetTerrain::SeaLevelMeters &&
                        scan >= minRange)
                    {
                        // Refine the shoreline crossing so origin sits right on the coastal bank (+2.8m ASL).
                        double lo = prevRange, hi = scan;
                        for (int step = 0; step < 12; ++step)
                        {
                            const double mid = (lo + hi) * .5;
                            const auto midPt = G::Advance(parent.frame, dx * mid, dy * mid, p.radiusMeters).origin;
                            if (plan.terrain.Height(midPt) > PlanetTerrain::SeaLevelMeters + 2.8) lo = mid;
                            else hi = mid;
                        }
                        const double shoreRange = lo;
                        auto frame = G::Advance(parent.frame, dx * shoreRange, dy * shoreRange, p.radiusMeters);
                        if (!clear(frame.origin)) break;
                        frame.origin.altitudeMeters = PlanetTerrain::SeaLevelMeters + 2.8;
                        frame.forward = Add(Mul(frame.right, dx), Mul(frame.forward, dy));
                        frame.right = G::Unit(G::Cross(frame.forward, frame.origin.normal));
                        // Verify genuine open-ocean connectivity extending kilometers out to sea.
                        bool openSea = true;
                        for (double farY : {55., 140., 320., 650., 1400., 2800.})
                        {
                            const auto seaPt = G::FromLocal(frame, {0, farY, 0}, p.radiusMeters);
                            if (plan.terrain.Height(seaPt) >= PlanetTerrain::SeaLevelMeters - .5)
                            {
                                openSea = false;
                                break;
                            }
                        }
                        if (!openSea) break;
                        for (double sideSign : {-1., 1.})
                        {
                            for (double farY : {180., 600., 1400.})
                            {
                                const auto seaPt = G::FromLocal(frame, {sideSign * farY * .38, farY, 0}, p.radiusMeters);
                                if (plan.terrain.Height(seaPt) >= PlanetTerrain::SeaLevelMeters - .5)
                                {
                                    openSea = false;
                                    break;
                                }
                            }
                            if (!openSea) break;
                        }
                        if (!openSea) break;
                        FieldDistrict district{id, frame, radius, std::cos(radius / p.radiusMeters), true, {}, {}};
                        const double approachStart = (std::max)(radius, shoreRange - parent.boundingRadiusMeters + 6.);
                        if (!buildApproach(district, approachStart)) break;
                        // Trace the real open-ocean coastline across the district for accurate map display.
                        constexpr int samples = 96;
                        for (int k = 0; k < samples; ++k)
                        {
                            const double u = -radius * .92 + (2. * radius * .92) * k / (samples - 1);
                            double yLo = -radius * .45, yHi = radius * .85;
                            auto ptLo = G::FromLocal(frame, {u, yLo, 0}, p.radiusMeters);
                            auto ptHi = G::FromLocal(frame, {u, yHi, 0}, p.radiusMeters);
                            const double hLo = district.Ground(u, yLo, std::hypot(u, yLo), plan.terrain.Height(ptLo));
                            const double hHi = district.Ground(u, yHi, std::hypot(u, yHi), plan.terrain.Height(ptHi));
                            if (hLo <= PlanetTerrain::SeaLevelMeters || hHi >= PlanetTerrain::SeaLevelMeters) continue;
                            SurfacePoint pt = ptLo;
                            for (int step = 0; step < 14; ++step)
                            {
                                const double mid = (yLo + yHi) * .5;
                                pt = G::FromLocal(frame, {u, mid, 0}, p.radiusMeters);
                                const double mh = district.Ground(u, mid, std::hypot(u, mid), plan.terrain.Height(pt));
                                if (mh > PlanetTerrain::SeaLevelMeters) yLo = mid;
                                else yHi = mid;
                            }
                            pt.altitudeMeters = PlanetTerrain::SeaLevelMeters;
                            district.waterline.push_back(pt);
                        }
                        if (district.waterline.size() < 16) break;
                        plan.terrain.AddDistrict(std::move(district));
                        return;
                    }
                    prevRange = scan;
                    prevH = h;
                }
            }
            throw std::runtime_error(std::string("No real ocean coastline for ") + id);
        }
        for (int ring = 0; ring < 60; ++ring)
        {
            const double range = parent.boundingRadiusMeters + clearRadius + 8. + ring * 38.;
            for (int i = 0; i < 48; ++i)
            {
                const double angle = preferred + (i % 2 ? -1 : 1) * ((i + 1) / 2) * G::Pi / 24.;
                const double x = std::cos(angle), y = std::sin(angle);
                auto frame = G::Advance(parent.frame, x * range, y * range, p.radiusMeters);
                if (!clear(frame.origin)) continue;
                const double h = plan.terrain.Height(frame.origin);
                if (h < PlanetTerrain::SeaLevelMeters + 8.) continue;
                frame.origin.altitudeMeters = h;
                // Parallel-transported basis, not a global east offset from a city intersection.
                frame.forward = Add(Mul(frame.right, x), Mul(frame.forward, y));
                frame.right = G::Unit(G::Cross(frame.forward, frame.origin.normal));
                FieldDistrict district{id, frame, radius, std::cos(radius / p.radiusMeters), false, {}, {}};
                const double approachStart = (std::max)(radius, range - parent.boundingRadiusMeters + 6.);
                if (!buildApproach(district, approachStart)) continue;
                plan.terrain.AddDistrict(std::move(district));
                return;
            }
        }
        throw std::runtime_error(std::string("No clear field district for ") + id);
    };
    if (coast)
    {
        place("brina", -G::Pi * .5);
        place("n4_submerged", G::Pi * .15);
    }
    else
    {
        place("solis", -G::Pi * .5);
        place("unnamed_n00", G::Pi * .25);
    }
}
}
const std::vector<PlanetDefinition> &PlanetProfiles::All()
{
    static const std::vector<PlanetDefinition> profiles = {
        WorldCatalog::Erma(),
        {"seira", "세이라", "survey_system", 0x5e17a31ull, 2,
         1737400 * WorldCatalog::ExplorationDistanceScale, false},
        {"orren", "오르엔", "survey_system", 0x077e493ull, 2,
         7000000 * WorldCatalog::ExplorationDistanceScale, false},
        {"nereus", "네레우스", "outer_gate", 0x4e3e059ull, 2,
         5600000 * WorldCatalog::ExplorationDistanceScale, false},
        {"arka", "아르카", "arka_core", 0xa7ca001ull, 2,
         6400000 * WorldCatalog::ExplorationDistanceScale, false}};
    return profiles;
}
const PlanetDefinition *PlanetProfiles::Find(std::string_view id)
{
    const auto &profiles = All();
    auto found = std::find_if(profiles.begin(), profiles.end(), [&](const auto &p) { return p.id == id; });
    return found == profiles.end() ? nullptr : &*found;
}
bool PlanetProfiles::Supported(const PlanetDefinition &p)
{
    auto profile = Find(p.id);
    return profile && p.SameWorld(*profile) && p.storyPlanet == profile->storyPlanet;
}
PlanetGenerator PlanetProfiles::Generator(const PlanetDefinition &p, const std::vector<StoryAnchor> &anchors)
{
    Require(Supported(p), "Unknown or incompatible planet profile");
    if (p.storyPlanet)
    {
        return PlanetGenerator::Erma(anchors);
    }
    if (p.id == "nereus")
    {
        std::vector<RegionDefinition> definitions = {
            {"landing_zone", "브리나 해상 착륙 부두", p.id, RegionKind::Outpost, SettlementTier::None, true},
            {"brina", "브리나 해상 철탑 도시", p.id, RegionKind::Settlement, SettlementTier::District, true, 4,
             "district-profile-v1"},
            {"n4_submerged", "수몰 관문 N-4 암초", p.id, RegionKind::AncientRuins, SettlementTier::None, true},
            {"trade_city", "네레우스 조수 항구", p.id, RegionKind::Settlement, SettlementTier::Town, false, 64,
             "town-profile-v1"},
            {"high_city", "네레우스 군도 광역시", p.id, RegionKind::Settlement, SettlementTier::Metropolis, false,
             605.25, "metropolis-profile-v1"},
            {"system_hub", "네레우스 해양 중추", p.id, RegionKind::Settlement, SettlementTier::SystemCapital, false,
             1200, "capital-profile-v1"}};
        GenerationSettings settings;
        settings.clusters = 6;
        settings.extraRegions = 31;
        return PlanetGenerator(
            p, std::move(definitions),
            {{"landing_zone", SurfaceGeometry::FromDegrees(0.0, 0.0, PlanetTerrain::SeaLevelMeters + 10.0)},
             {"brina", SurfaceGeometry::FromDegrees(0.0, 0.32, PlanetTerrain::SeaLevelMeters + 10.0)},
             {"n4_submerged", SurfaceGeometry::FromDegrees(0.36, 0.56, PlanetTerrain::SeaLevelMeters + 10.0)}},
            {}, settings);
    }
    if (p.id == "arka")
    {
        std::vector<RegionDefinition> definitions = {
            {"landing_zone", "솔리스 궤도 항만 착륙장", p.id, RegionKind::Outpost, SettlementTier::None, true},
            {"solis", "솔리스 항만 제어구", p.id, RegionKind::Settlement, SettlementTier::District, true, 4,
             "district-profile-v1"},
            {"unnamed_n00", "무명지 · 원점 관문 N-00", p.id, RegionKind::AncientRuins, SettlementTier::None, true},
            {"trade_city", "아르카 궤도 물류구", p.id, RegionKind::Settlement, SettlementTier::Town, false, 64,
             "town-profile-v1"},
            {"high_city", "솔리스 광역 관측시", p.id, RegionKind::Settlement, SettlementTier::Metropolis, false,
             605.25, "metropolis-profile-v1"},
            {"system_hub", "아르카 중앙 관측 수도", p.id, RegionKind::Settlement, SettlementTier::SystemCapital, false,
             1200, "capital-profile-v1"}};
        GenerationSettings settings;
        settings.clusters = 6;
        settings.extraRegions = 31;
        return PlanetGenerator(
            p, std::move(definitions),
            {{"landing_zone", SurfaceGeometry::FromDegrees(0.0, 0.0, 0.0)},
             {"solis", SurfaceGeometry::FromDegrees(0.0, 0.28, 0.0)},
             {"unnamed_n00", SurfaceGeometry::FromDegrees(0.34, 0.48, 0.0)}},
            {}, settings);
    }
    std::vector<RegionDefinition> definitions = {
        {"landing_zone", p.name + " 착륙 거점", p.id, RegionKind::Outpost, SettlementTier::None, true},
        {"district_hub", p.name + " 시내", p.id, RegionKind::Settlement, SettlementTier::District, false, 4,
         "district-profile-v1"},
        {"trade_city", p.name + " 물류시", p.id, RegionKind::Settlement, SettlementTier::Town, false, 64,
         "town-profile-v1"},
        {"high_city", p.name + " 광역시", p.id, RegionKind::Settlement, SettlementTier::Metropolis, false,
         605.25, "metropolis-profile-v1"},
        {"system_hub", p.name + " 수도권", p.id, RegionKind::Settlement, SettlementTier::SystemCapital, false,
         1200, "capital-profile-v1"}};
    GenerationSettings settings;
    settings.clusters = 6;
    settings.extraRegions = 32;
    return PlanetGenerator(p, std::move(definitions), {{"landing_zone", SurfaceGeometry::FromDegrees(0, 0)}},
                           {}, settings);
}
GeneratedPlanet PlanetGenerator::Generate(const std::atomic_bool *cancel) const
{
    auto cancelled = [&] {
        if (cancel && cancel->load())
        {
            throw std::runtime_error("Planet generation cancelled");
        }
    };
    cancelled();
    std::vector<GeneratedRegion> protectedRegions;
    std::vector<TerrainReservation> pads;
    std::optional<SurfacePoint> homeland;
    for (const auto &placement : fixed)
    {
        const auto &definition = *std::find_if(definitions.begin(), definitions.end(),
                                               [&](const auto &d) { return d.id == placement.regionId; });
        auto r = Place(planet, definition, placement.access, placement.space, placement.layer,
                       placement.depthMeters);
        for (const auto &other : protectedRegions)
        {
            Require(!Overlaps(planet, r, other, 0), "Fixed region footprints overlap");
        }
        const bool nereusCoast = planet.id == "nereus";
        double radius =
            r.center.space == SpaceKind::Surface ? r.boundingRadiusMeters + (nereusCoast ? 35. : 120.) : 80.;
        const double padFeather = nereusCoast ? 340. : (std::min)(4000., planet.radiusMeters * .035);
        // Smooth transitions keep protected legacy elevations reachable without flattening the whole planet.
        pads.push_back(
            {"region_" + definition.id, placement.access, radius, padFeather, placement.access.altitudeMeters});
        if (definition.id == "halo_07" || definition.id == "landing_zone")
        {
            homeland = placement.access;
        }
        protectedRegions.push_back(std::move(r));
    }
    for (const auto &anchor : anchors)
    {
        pads.push_back({"anchor_" + anchor.id, anchor.location.position, 60, 200,
                        anchor.location.position.altitudeMeters, 1});
    }
    GeneratedPlanet result(PlanetTerrain(planet, std::move(pads), homeland));
    result.layoutRevision = layoutRevision;
    result.anchors = anchors;
    result.regions = std::move(protectedRegions);
    result.relayCoverageMeters = settings.relayCoverageMeters;
    result.regionGapMeters = settings.regionGapMeters;
    result.maximumRoadGrade = settings.maximumRoadGrade;
    if (homeland)
    {
        result.clusters.push_back(*homeland);
    }
    Random clusterRng{WorldIdentity::StreamSeed(planet, "overworld", "population_clusters")};
    for (unsigned slot = unsigned(result.clusters.size()); slot < settings.clusters; ++slot)
    {
        cancelled();
        double best = -1;
        SurfacePoint selected;
        bool found = false;
        for (unsigned trial = 0; trial < 512; ++trial)
        {
            if (trial % 16 == 0)
            {
                cancelled();
            }
            auto candidate = RandomSurface(clusterRng);
            auto sample = result.terrain.Sample(candidate);
            if (!sample.land || sample.elevationMeters < PlanetTerrain::SeaLevelMeters + 120 ||
                sample.slope > .035)
            {
                continue;
            }
            double nearest = G::Pi * planet.radiusMeters;
            for (auto center : result.clusters)
            {
                nearest = (std::min)(nearest, Distance(planet, center, candidate));
            }
            if (nearest < planet.radiusMeters * .15)
            {
                continue;
            }
            double score = nearest / planet.radiusMeters + sample.moisture * .1 - sample.slope * 5;
            if (score > best)
            {
                best = score;
                selected = candidate;
                found = true;
            }
        }
        Require(found, "Could not place bounded land population clusters");
        selected.altitudeMeters = result.terrain.Height(selected);
        result.clusters.push_back(selected);
    }
    std::vector<RegionDefinition> pending;
    for (const auto &definition : definitions)
    {
        if (!definition.storyFixed && definition.id != "overworld")
        {
            pending.push_back(definition);
        }
    }
    static const RegionKind types[] = {RegionKind::Settlement,   RegionKind::Outpost,
                                       RegionKind::Mine,         RegionKind::Outlaw,
                                       RegionKind::AncientRuins, RegionKind::Wilderness};
    for (unsigned slot = 0; slot < settings.extraRegions; ++slot)
    {
        std::string id = "proc_" + std::to_string(slot);
        Random rng{WorldIdentity::StreamSeed(planet, id, "region_identity")};
        RegionDefinition definition;
        definition.id = id;
        definition.planetId = planet.id;
        definition.kind = types[rng.Next() % 6];
        definition.name = ProceduralName(slot, rng, definition.kind);
        if (definition.kind == RegionKind::Settlement)
        {
            definition.tier = rng.Next() % 5 ? SettlementTier::District : SettlementTier::Town;
            definition.referenceAreaKm2 = definition.tier == SettlementTier::District ? 4 : 64;
            definition.areaReference = "design-reference:procedural-settlement-v1";
        }
        pending.push_back(std::move(definition));
    }
    std::sort(pending.begin(), pending.end(), [](const auto &a, const auto &b) {
        double aa = a.kind == RegionKind::Settlement ? a.referenceAreaKm2 : 0;
        double bb = b.kind == RegionKind::Settlement ? b.referenceAreaKm2 : 0;
        return aa != bb ? aa > bb : a.id < b.id;
    });
    std::set<std::string> ids, names;
    for (const auto &r : result.regions)
    {
        ids.insert(r.definition.id);
        names.insert(r.definition.name);
    }
    for (auto definition : pending)
    {
        cancelled();
        Require(ids.insert(definition.id).second, "Generated region ID collision");
        if (!names.insert(definition.name).second)
        {
            definition.name += " · " + definition.id;
            Require(names.insert(definition.name).second, "Generated name collision");
        }
        Random rng{WorldIdentity::StreamSeed(planet, definition.id, "region_site")};
        bool nearby = definition.id == "cinder" || definition.id == "veil" || definition.id == "lumen" ||
                      definition.id == "echo";
        unsigned cluster = nearby && homeland ? 0 : unsigned(rng.Next() % result.clusters.size());
        std::optional<GeneratedRegion> selected, terrainFallback;
        double best = std::numeric_limits<double>::infinity();
        double fallbackScore = std::numeric_limits<double>::infinity();
        unsigned valid = 0;
        double spread = (std::min)(settings.clusterRadiusMeters, planet.radiusMeters * .085);
        for (unsigned trial = 0; trial < settings.placementAttempts; ++trial)
        {
            if (trial % 16 == 0)
            {
                cancelled();
            }
            unsigned index = nearby ? cluster : (cluster + trial / 48) % unsigned(result.clusters.size());
            double angle = rng.Unit() * 2 * G::Pi, radius = spread * (.12 + .88 * std::sqrt(rng.Unit()));
            auto point = G::Advance(G::Frame(result.clusters[index]), std::cos(angle) * radius,
                                    std::sin(angle) * radius, planet.radiusMeters)
                             .origin;
            auto sample = result.terrain.Sample(point);
            if (!sample.land || sample.slope > .045)
            {
                continue;
            }
            point.altitudeMeters = sample.elevationMeters;
            auto candidate = Place(planet, definition, point);
            bool overlap = false;
            for (const auto &other : result.regions)
            {
                if (Overlaps(planet, candidate, other, settings.regionGapMeters))
                {
                    overlap = true;
                    break;
                }
            }
            if (overlap)
            {
                continue;
            }
            const bool preferredTerrain = Suitable(result.terrain, candidate);
            // Compact survey planets can lack a city-wide 4.5% patch even with a safe entrance.
            // Only use these bounded 6% candidates if the original search has no result, so every
            // previously successful seed retains its exact placement and digest. Never relax water,
            // separation, city area, entrance slope or the configured road routing limit.
            if (!preferredTerrain &&
                (planet.storyPlanet || definition.kind != RegionKind::Settlement ||
                 !Suitable(result.terrain, candidate, (std::min)(.06, settings.maximumRoadGrade))))
            {
                continue;
            }
            double score = Suitability(sample, definition.kind);
            if (definition.kind == RegionKind::Outlaw)
            {
                for (const auto &other : result.regions)
                {
                    if (other.definition.kind == RegionKind::Settlement)
                    {
                        score +=
                            (std::max)(0., 1 - Distance(planet, point, other.center.position) / 3000) * 2;
                    }
                }
            }
            if (!preferredTerrain)
            {
                if (score < fallbackScore)
                {
                    fallbackScore = score;
                    candidate.biome = sample.biome;
                    terrainFallback = std::move(candidate);
                }
                continue;
            }
            if (score < best)
            {
                best = score;
                candidate.biome = sample.biome;
                selected = std::move(candidate);
            }
            if (++valid >= 12)
            {
                break;
            }
        }
        if (!selected)
        {
            selected = std::move(terrainFallback);
        }
        if (!selected)
        {
            throw std::invalid_argument("Bounded region placement failed: " + definition.id + " (seed " +
                                        std::to_string(planet.seed) + ")");
        }
        result.regions.push_back(std::move(*selected));
    }
    std::sort(result.regions.begin(), result.regions.end(),
              [](const auto &a, const auto &b) { return a.definition.id < b.definition.id; });
    result.RebuildRegionIndex();
    if (layoutRevision >= 5)
    {
        // CQ-04B: Apply gentle terracing inside procedural settlements so urban blocks stay flat and buildable.
        std::vector<SettlementTerrace> terraces;
        for (const auto &r : result.regions)
        {
            if (r.definition.kind != RegionKind::Settlement || r.definition.storyFixed ||
                r.center.space != SpaceKind::Surface)
            {
                continue;
            }
            const double rad = (std::max)(120., r.boundingRadiusMeters * .80);
            const double feather = (std::max)(80., r.boundingRadiusMeters * .28);
            bool overlapsFixed = false;
            for (const auto &res : result.terrain.Reservations())
            {
                if (Distance(planet, r.center.position, res.center) < rad + feather + res.radiusMeters)
                {
                    overlapsFixed = true;
                    break;
                }
            }
            if (overlapsFixed)
            {
                continue;
            }
            SettlementTerrace pad;
            pad.regionId = r.definition.id;
            pad.center = r.center.position;
            pad.radiusMeters = rad;
            pad.featherMeters = feather;
            pad.elevationMeters = r.center.position.altitudeMeters;
            terraces.push_back(std::move(pad));
        }
        result.terrain.SetTerraces(std::move(terraces));
        for (auto &r : result.regions)
        {
            if (r.center.space == SpaceKind::Surface && !r.definition.storyFixed)
            {
                r.center.position.altitudeMeters = result.terrain.Height(r.center.position);
                r.access.position.altitudeMeters = result.terrain.Height(r.access.position);
                r.frame.origin = r.center.position;
            }
        }
    }
    for (auto &r : result.regions)
    {
        r.biome = result.terrain.Sample(r.access.position).biome;
    }
    if (cityCores)
    {
        auto prepared = std::make_shared<CityCorePlan>(*cityCores);
        prepared->Prepare(result, cancel);
        result.cityCores = prepared;
        prepared->ResolveLandmarks(result);
    }
    AddRelays(result, settings, cancel);
    cancelled();
    BuildConnections(result, settings, cancel);
    if (layoutRevision >= 7)
    {
        result.BuildSurfaceRoadNetwork(cancel);
    }
    ResolveRelayStations(result, cancel);
    PlaceFieldDistricts(result);
    cancelled();
    result.Validate();
    return result;
}

namespace
{
bool GroundSegment(const PlanetTerrain &terrain, const SurfacePoint &a, const SurfacePoint &b, double grade)
{
    const auto &p = terrain.Planet();
    double distance = Distance(p, a, b);
    unsigned steps = (std::max)(1u, unsigned(std::ceil(distance / 200)));
    double previous = terrain.Height(a), step = distance / steps;
    if (previous < PlanetTerrain::SeaLevelMeters + 4)
    {
        return false;
    }
    for (unsigned i = 1; i <= steps; ++i)
    {
        double height = terrain.Height(Arc(p, a, b, double(i) / steps));
        if (height < PlanetTerrain::SeaLevelMeters + 4 ||
            (step > .01 && std::fabs(height - previous) / step > grade))
        {
            return false;
        }
        previous = height;
    }
    return true;
}
std::vector<SurfacePoint> GroundPath(const GeneratedPlanet &result, const TravelNode &from,
                                     const TravelNode &to, const GenerationSettings &settings)
{
    const auto &p = result.terrain.Planet();
    auto a = from.location.position, b = to.location.position;
    double distance = Distance(p, a, b);
    if (distance > settings.roadLimitMeters)
    {
        return {};
    }
    if (distance < .01)
    {
        return {a, b};
    }
    const bool ruralLayout = result.layoutRevision >= 6;
    const bool smoothRoads = result.layoutRevision >= 8;
    auto frame = G::Frame(a);
    auto delta = G::ToLocal(frame, b, p.radiusMeters);
    double dx = delta.x / distance, dy = delta.y / distance;
    constexpr int columns = 25, rows = 13, count = columns * rows;
    constexpr int start = rows / 2, goal = (columns - 1) * rows + rows / 2;
    double width = (std::max)(ruralLayout ? 32. : 1400., distance * .35);
    struct Cap
    {
        Vector3d normal;
        double dot, chordRadius;
    };
    std::vector<Cap> forbidden;
    auto addCap = [&](Vector3d normal, double radius) {
        double angle = radius / p.radiusMeters;
        forbidden.push_back({normal, std::cos(angle), 2 * std::sin(angle * .5)});
    };
    for (const auto &region : result.regions)
    {
        if (region.center.space != SpaceKind::Surface)
        {
            continue;
        }
        if (region.definition.id == from.regionId || region.definition.id == to.regionId)
        {
            const auto kind = region.definition.kind;
            const auto &access = region.access.position;
            constexpr double campBypass = 32.;
            if (ruralLayout &&
                (kind == RegionKind::Wilderness || kind == RegionKind::Outlaw || kind == RegionKind::AncientRuins) &&
                Distance(p, a, access) > campBypass && Distance(p, b, access) > campBypass)
            {
                addCap(access.normal, campBypass);
            }
            continue;
        }
        double radius = region.boundingRadiusMeters;
        if (Distance(p, a, region.center.position) <= radius ||
            Distance(p, b, region.center.position) <= radius)
        {
            continue;
        }
        addCap(region.center.position.normal, radius);
    }
    for (const auto &relay : result.relays)
    {
        const auto rp = relay.Position();
        if (Distance(p, a, rp) <= 22. || Distance(p, b, rp) <= 22.)
        {
            continue;
        }
        addCap(rp.normal, 18.);
    }
    if (result.cityCores)
    {
        for (const auto &core : result.cityCores->cities)
        {
            if (core.regionId != from.regionId && core.regionId != to.regionId)
            {
                continue;
            }
            for (const auto &cell : core.cells)
            {
                for (const auto &object : cell.second.structures)
                {
                    if (object.solid)
                    {
                        addCap(object.frame.origin.normal,
                               std::hypot(object.sizeMeters.x, object.sizeMeters.y) * .5 + 3.2);
                    }
                }
            }
        }
    }
    auto crosses = [&](const SurfacePoint &first, const SurfacePoint &last, const Cap &cap) {
        double reach = std::sqrt((std::max)(0., 2 - 2 * G::Dot(first.normal, last.normal))) + cap.chordRadius;
        if (2 - 2 * G::Dot(first.normal, cap.normal) > reach * reach + 1.e-15)
        {
            return false;
        }
        if (G::Dot(first.normal, cap.normal) > cap.dot || G::Dot(last.normal, cap.normal) > cap.dot)
        {
            return true;
        }
        auto normal = G::Cross(first.normal, last.normal);
        double square = G::Dot(normal, normal);
        if (square < 1.e-24)
        {
            return false;
        }
        double perpendicular = G::Dot(cap.normal, normal) / square;
        Vector3d projected{cap.normal.x - normal.x * perpendicular, cap.normal.y - normal.y * perpendicular,
                           cap.normal.z - normal.z * perpendicular};
        if (G::Dot(projected, projected) < 1.e-24)
        {
            return false;
        }
        projected = G::Unit(projected);
        return G::Dot(G::Cross(first.normal, projected), normal) >= -1.e-18 &&
               G::Dot(G::Cross(projected, last.normal), normal) >= -1.e-18 &&
               G::Dot(projected, cap.normal) > cap.dot;
    };
    const auto obstructed = [&](const SurfacePoint &first, const SurfacePoint &last) {
        return std::any_of(forbidden.begin(), forbidden.end(), [&](const auto &cap) {
            return crosses(first, last, cap);
        });
    };
    if (ruralLayout && (smoothRoads || distance < 1800.) && !obstructed(a, b) &&
        GroundSegment(result.terrain, a, b, settings.maximumRoadGrade))
    {
        return {a, b};
    }
    std::array<SurfacePoint, count> points;
    std::array<bool, count> allowed;
    for (int x = 0; x < columns; ++x)
    {
        for (int y = 0; y < rows; ++y)
        {
            int index = x * rows + y;
            double along = distance * x / (columns - 1), across = width * (y - rows / 2) / (rows / 2);
            auto point =
                G::FromLocal(frame, {dx * along - dy * across, dy * along + dx * across, 0}, p.radiusMeters);
            point.altitudeMeters = result.terrain.Height(point);
            bool valid = point.altitudeMeters >= PlanetTerrain::SeaLevelMeters + 4;
            for (const auto &cap : forbidden)
            {
                if (G::Dot(point.normal, cap.normal) > cap.dot)
                {
                    valid = false;
                    break;
                }
            }
            points[index] = point;
            allowed[index] = valid;
        }
    }
    points[start] = a;
    points[goal] = b;
    allowed[start] = allowed[goal] = true;
    std::array<double, count> costs;
    costs.fill(std::numeric_limits<double>::infinity());
    std::array<int, count> parent;
    parent.fill(-1);
    struct Item
    {
        double total, cost;
        int index;
    };
    struct Later
    {
        bool operator()(const Item &a, const Item &b) const
        {
            return std::tie(a.total, a.cost, a.index) > std::tie(b.total, b.cost, b.index);
        }
    };
    std::priority_queue<Item, std::vector<Item>, Later> queue;
    double bend = 0.;
    if (!ruralLayout)
    {
        Random rng{WorldIdentity::StreamSeed(p, from.id, to.id)};
        // Keep the saved layouts' draw order independent of compiler inlining.
        const int sign = rng.Unit() > .5 ? 1 : -1;
        bend = sign * (1 + rng.Unit() * 1.5);
    }
    costs[start] = 0;
    queue.push({distance, 0, start});
    while (!queue.empty())
    {
        auto current = queue.top();
        queue.pop();
        if (current.cost != costs[current.index])
        {
            continue;
        }
        if (current.index == goal)
        {
            break;
        }
        int x = current.index / rows, y = current.index % rows;
        for (int ox = -1; ox <= 1; ++ox)
        {
            for (int oy = -1; oy <= 1; ++oy)
            {
                int nx = x + ox, ny = y + oy, next = nx * rows + ny;
                if ((ox == 0 && oy == 0) || nx < 0 || nx >= columns || ny < 0 || ny >= rows || !allowed[next])
                {
                    continue;
                }
                double step = Distance(p, points[current.index], points[next]);
                double grade =
                    step > .01
                        ? std::fabs(points[next].altitudeMeters - points[current.index].altitudeMeters) / step
                        : 0;
                if (grade > settings.maximumRoadGrade)
                {
                    continue;
                }
                // A road segment must avoid an authored building even between distant search samples.
                if ((ruralLayout || result.cityCores) && obstructed(points[current.index], points[next]))
                {
                    continue;
                }
                auto middle = Arc(p, points[current.index], points[next], .5);
                if (result.terrain.Height(middle) < PlanetTerrain::SeaLevelMeters + 4)
                {
                    continue;
                }
                double preferred = rows / 2 + std::sin(G::Pi * nx / (columns - 1)) * bend;
                double cost = current.cost + step * (1 + grade * 8 + std::fabs(ny - preferred) * .16);
                if (smoothRoads && parent[current.index] >= 0)
                {
                    const int previous = parent[current.index];
                    const double ix = (x - previous / rows) * distance / (columns - 1);
                    const double iy = (y - previous % rows) * width / (rows / 2);
                    const double oxMeters = ox * distance / (columns - 1);
                    const double oyMeters = oy * width / (rows / 2);
                    const double turn = 1. - std::clamp((ix * oxMeters + iy * oyMeters) /
                                                           (std::hypot(ix, iy) * std::hypot(oxMeters, oyMeters)),
                                                       -1., 1.);
                    cost += (36. + step * .65) * turn * turn;
                }
                if (cost >= costs[next])
                {
                    continue;
                }
                if (!GroundSegment(result.terrain, points[current.index], points[next],
                                   settings.maximumRoadGrade))
                {
                    continue;
                }
                costs[next] = cost;
                parent[next] = current.index;
                queue.push({cost + Distance(p, points[next], b), cost, next});
            }
        }
    }
    if (parent[goal] < 0)
    {
        return {};
    }
    std::vector<SurfacePoint> path;
    for (int node = goal; node >= 0; node = parent[node])
    {
        path.push_back(points[node]);
        if (node == start)
        {
            break;
        }
    }
    std::reverse(path.begin(), path.end());
    auto usable = [&](const std::vector<SurfacePoint> &candidate) {
        for (std::size_t i = 1; i < candidate.size(); ++i)
        {
            if ((ruralLayout || result.cityCores) && obstructed(candidate[i - 1], candidate[i]))
            {
                return false;
            }
            if (!GroundSegment(result.terrain, candidate[i - 1], candidate[i], settings.maximumRoadGrade))
            {
                return false;
            }
            unsigned steps =
                (std::max)(1u, unsigned(std::ceil(Distance(p, candidate[i - 1], candidate[i]) / 500)));
            for (unsigned step = 0; step <= steps; ++step)
            {
                auto point = Arc(p, candidate[i - 1], candidate[i], double(step) / steps);
                for (const auto &cap : forbidden)
                {
                    if (G::Dot(point.normal, cap.normal) > cap.dot)
                    {
                        return false;
                    }
                }
            }
        }
        return true;
    };
    if (!usable(path))
    {
        return {};
    }
    if (smoothRoads)
    {
        // Remove grid turns whenever the terrain permits a shortcut along the same corridor.
        auto canUse = [&](const SurfacePoint &first, const SurfacePoint &last) {
            return !obstructed(first, last) && GroundSegment(result.terrain, first, last, settings.maximumRoadGrade);
        };
        std::vector<SurfacePoint> line{path.front()};
        for (size_t i = 0; i + 1 < path.size();)
        {
            size_t next = path.size() - 1;
            while (next > i + 1 && !canUse(path[i], path[next]))
                --next;
            line.push_back(path[next]);
            i = next;
        }

        std::vector<SurfacePoint> rounded{line.front()};
        for (size_t i = 1; i + 1 < line.size(); ++i)
        {
            const auto &corner = line[i];
            const auto local = G::Frame(corner);
            const auto incoming = G::ToLocal(local, line[i-1], p.radiusMeters);
            const auto outgoing = G::ToLocal(local, line[i+1], p.radiusMeters);
            const double before = std::hypot(incoming.x, incoming.y), after = std::hypot(outgoing.x, outgoing.y);
            if (before < 2. || after < 2.)
            {
                rounded.push_back(corner);
                continue;
            }
            const double change = std::acos(std::clamp(-(incoming.x * outgoing.x + incoming.y * outgoing.y) /
                                                          (before * after), -1., 1.));
            const double tangent = std::tan(change * .5);
            const double cut = (std::min)({before * .45, after * .45, 85., 24. * tangent});
            bool accepted = false;
            for (double fraction : {1., .7, .45, .25, .15})
            {
                const double setback = cut * fraction;
                if (setback < 1. || change > G::Pi - .001 || (fraction == .15 && setback / tangent < 3.5)) break;
                const double cx = incoming.x / before + outgoing.x / after;
                const double cy = incoming.y / before + outgoing.y / after;
                const double centerScale = setback / (1. - std::cos(change));
                const double centerX = cx * centerScale, centerY = cy * centerScale;
                const double ax = setback * incoming.x / before - centerX;
                const double ay = setback * incoming.y / before - centerY;
                const double bx = setback * outgoing.x / after - centerX;
                const double by = setback * outgoing.y / after - centerY;
                const double sweep = std::atan2(ax * by - ay * bx, ax * bx + ay * by);
                std::vector<SurfacePoint> curve{rounded.back()};
                const unsigned steps = (std::max)(4u, unsigned(std::ceil(std::abs(sweep) * setback / tangent / 2.)));
                for (unsigned j = 0; j <= steps; ++j)
                {
                    const double angle = sweep * j / steps;
                    auto point = G::FromLocal(local, {centerX + ax * std::cos(angle) - ay * std::sin(angle),
                                                     centerY + ax * std::sin(angle) + ay * std::cos(angle), 0.},
                                              p.radiusMeters);
                    point.altitudeMeters = result.terrain.Height(point);
                    curve.push_back(point);
                }
                if (usable(curve) && canUse(curve.back(), line[i+1]))
                {
                    rounded.insert(rounded.end(), std::next(curve.begin()), curve.end());
                    accepted = true;
                    break;
                }
            }
            if (!accepted)
                rounded.push_back(corner);
        }
        rounded.push_back(line.back());
        return usable(rounded) ? rounded : line;
    }
    for (unsigned pass = 0; pass < 2; ++pass)
    {
        std::vector<SurfacePoint> smooth = {path.front()};
        for (std::size_t i = 1; i < path.size(); ++i)
        {
            for (double t : {.25, .75})
            {
                auto point = Arc(p, path[i - 1], path[i], t);
                point.altitudeMeters = result.terrain.Height(point);
                smooth.push_back(point);
            }
        }
        smooth.push_back(path.back());
        if (!usable(smooth))
        {
            break;
        }
        path = std::move(smooth);
    }
    return path;
}
TravelConnection Connect(const GeneratedPlanet &result, unsigned from, unsigned to,
                         const GenerationSettings &settings)
{
    TravelConnection edge;
    edge.from = from;
    edge.to = to;
    edge.points = GroundPath(result, result.nodes[from], result.nodes[to], settings);
    const auto &p = result.terrain.Planet();
    if (edge.points.empty())
    {
        edge.mode = RouteMode::Air;
        const auto &a = result.nodes[from].location.position, &b = result.nodes[to].location.position;
        unsigned steps = (std::max)(4u, unsigned(std::ceil(Distance(p, a, b) / 15000)));
        for (unsigned i = 0; i <= steps; ++i)
        {
            auto point = Arc(p, a, b, double(i) / steps);
            if (i > 0 && i < steps)
            {
                point.altitudeMeters = (std::max)(point.altitudeMeters, result.terrain.Height(point) + 300);
            }
            edge.points.push_back(point);
        }
        edge.points.front() = a;
        edge.points.back() = b;
    }
    for (std::size_t i = 1; i < edge.points.size(); ++i)
    {
        edge.lengthMeters += Distance(p, edge.points[i - 1], edge.points[i]);
    }
    return edge;
}
void BuildConnections(GeneratedPlanet &result, const GenerationSettings &settings,
                      const std::atomic_bool *cancel)
{
    const auto &p = result.terrain.Planet();
    for (const auto &region : result.regions)
    {
        auto access = region.access;
        if (result.cityCores)
        {
            if (auto core = result.cityCores->Find(region.definition.id); core && !core->approaches.empty())
            {
                access.position = G::FromLocal(region.frame, core->approaches.front().join, p.radiusMeters);
                access.position.altitudeMeters = result.terrain.Height(access.position);
            }
        }
        result.nodes.push_back({"site_" + region.definition.id, region.definition.id, access, false});
    }
    const unsigned sites = unsigned(result.nodes.size());
    if (sites == 0)
    {
        return;
    }
    // CQ-04B (Rev 5+): Create directional perimeter portals on every surface settlement AND distributed
    // perimeter trailhead turnouts on non-city surface regions (outposts/mines/outlaws/ruins/wilderness)
    // so incoming regional roads never spike into a single central point!
    std::vector<std::vector<unsigned>> regionPortals(sites);
    const bool multiPortal = result.layoutRevision >= 5;
    if (multiPortal)
    {
        for (unsigned rIdx = 0; rIdx < sites; ++rIdx)
        {
            const auto &region = result.regions[rIdx];
            if (region.center.space != SpaceKind::Surface)
            {
                continue;
            }
            if (region.definition.kind != RegionKind::Settlement)
            {
                // Place 2 opposite roadside turnout nodes along a single passing country road outside the site
                // (never a 3-roundabout triangle!), with one access driveway spur branching into region.access.
                const double bypassR = std::clamp(region.boundingRadiusMeters * .56, 48., 105.);
                const std::uint64_t seed = WorldIdentity::StreamSeed(p, region.definition.id, "trailhead_rot");
                const double baseAngle = double(seed % 180u) * (G::Pi / 180.);
                for (unsigned k = 0; k < 2u; ++k)
                {
                    const double ang = baseAngle + double(k) * G::Pi;
                    Vector3d local{std::cos(ang) * bypassR, std::sin(ang) * bypassR, 0.};
                    if (result.layoutRevision >= 6)
                    {
                        // Put both ends on the same side of the site so the access spur joins a through road.
                        const double offset = bypassR * .55 + 14.;
                        local.x -= std::sin(baseAngle) * offset;
                        local.y += std::cos(baseAngle) * offset;
                    }
                    auto pt = G::FromLocal(region.frame, local, p.radiusMeters);
                    pt.altitudeMeters = result.terrain.Height(pt);
                    if (pt.altitudeMeters < PlanetTerrain::SeaLevelMeters + 10.)
                    {
                        local = Mul(local, .68);
                        pt = G::FromLocal(region.frame, local, p.radiusMeters);
                        pt.altitudeMeters = result.terrain.Height(pt);
                    }
                    if (pt.altitudeMeters < PlanetTerrain::SeaLevelMeters + 10. ||
                        Distance(p, pt, result.nodes[rIdx].location.position) < 38.)
                    {
                        continue;
                    }
                    const unsigned nodeIdx = unsigned(result.nodes.size());
                    result.nodes.push_back({"portal_" + region.definition.id + "_" + std::to_string(k),
                                            region.definition.id, Location(p, region.definition.id, pt), false});
                    regionPortals[rIdx].push_back(nodeIdx);
                }
                continue;
            }
            const auto *core = result.cityCores ? result.cityCores->Find(region.definition.id) : nullptr;
            const auto gridInfo = ContentLayout::SettlementGrid(result, region);
            const unsigned count = (region.definition.tier >= SettlementTier::Town || core) ? 4u : 2u;
            for (unsigned k = 0; k < count; ++k)
            {
                const unsigned portalIdx = (count == 4u) ? k : (k * 2u);
                Vector3d local = gridInfo.cardinalPortals[portalIdx];
                if (std::hypot(local.x, local.y) < 60.)
                {
                    const double angle = k * (2. * G::Pi / double(count));
                    const double ringRadius = (std::max)(180., region.boundingRadiusMeters * .68);
                    local = {std::cos(angle) * ringRadius, std::sin(angle) * ringRadius, 0};
                }
                auto pt = G::FromLocal(region.frame, local, p.radiusMeters);
                pt.altitudeMeters = result.terrain.Height(pt);
                if (pt.altitudeMeters < PlanetTerrain::SeaLevelMeters + 10)
                {
                    local = Mul(local, .65);
                    pt = G::FromLocal(region.frame, local, p.radiusMeters);
                    pt.altitudeMeters = result.terrain.Height(pt);
                }
                if (pt.altitudeMeters < PlanetTerrain::SeaLevelMeters + 10 ||
                    Distance(p, pt, result.nodes[rIdx].location.position) < 60.)
                {
                    continue;
                }
                if (core && std::hypot(local.x, local.y) < core->radiusMeters + 35.)
                {
                    continue;
                }
                const unsigned nodeIdx = unsigned(result.nodes.size());
                result.nodes.push_back({"portal_" + region.definition.id + "_" + std::to_string(k),
                                        region.definition.id, Location(p, region.definition.id, pt), false});
                regionPortals[rIdx].push_back(nodeIdx);
            }
        }
    }
    const unsigned baseNodes = unsigned(result.nodes.size());
    struct Pair
    {
        double cost;
        unsigned a, b;
    };
    std::vector<Pair> pairs;
    for (unsigned a = 0; a < sites; ++a)
    {
        for (unsigned b = a + 1; b < sites; ++b)
        {
            double distance =
                Distance(p, result.nodes[a].location.position, result.nodes[b].location.position);
            bool land = result.terrain.Height(Arc(p, result.nodes[a].location.position,
                                                  result.nodes[b].location.position, .5)) >
                        PlanetTerrain::SeaLevelMeters;
            pairs.push_back({distance * (land && distance < settings.roadLimitMeters ? 1. : 1.4), a, b});
        }
    }
    std::sort(pairs.begin(), pairs.end(),
              [](auto a, auto b) { return std::tie(a.cost, a.a, a.b) < std::tie(b.cost, b.a, b.b); });
    std::vector<unsigned> group(sites);
    std::iota(group.begin(), group.end(), 0u);
    auto root = [&](unsigned node) {
        while (group[node] != node)
        {
            group[node] = group[group[node]];
            node = group[node];
        }
        return node;
    };
    std::set<std::pair<unsigned, unsigned>> used;
    std::set<std::pair<unsigned, unsigned>> usedRegionPairs;
    std::vector<std::vector<unsigned>> regionNeighbors(sites);
    const bool distributed = result.layoutRevision >= 4;
    std::vector<unsigned> degree(baseNodes, 0);
    auto authored = [&](unsigned node) {
        return result.cityCores && result.cityCores->Find(result.nodes[node].regionId);
    };
    // Keep one slot for local relay access, plus the authored city's physical approach.
    auto regionalLimit = [&](unsigned node) { return authored(node) ? 2u : 3u; };
    std::vector<unsigned> junction(baseNodes), ports(baseNodes, 0), portLimit;
    std::iota(junction.begin(), junction.end(), 0u);
    for (unsigned i = 0; i < baseNodes; ++i)
    {
        portLimit.push_back(authored(i) ? 3u : 4u);
    }
    auto connect = [&](unsigned a, unsigned b) {
        if (cancel && cancel->load())
        {
            throw std::runtime_error("Planet routes cancelled");
        }
        if (a > b)
        {
            std::swap(a, b);
        }
        if (!used.insert({a, b}).second)
        {
            return;
        }
        result.connections.push_back(Connect(result, a, b, settings));
        ++degree[a];
        ++degree[b];
        if (junction[a] != junction[b])
        {
            ++ports[junction[a]];
            ++ports[junction[b]];
        }
    };
    // Stitch each settlement's perimeter portals in a clean chain (site -> p0 -> p1 -> ...) so every
    // cardinal portal stays at degree <= 2 before intercity highways attach, and never exceeds degree 3.
    if (multiPortal)
    {
        for (unsigned rIdx = 0; rIdx < sites; ++rIdx)
        {
            const auto &ps = regionPortals[rIdx];
            if (ps.empty())
            {
                continue;
            }
            connect(rIdx, ps.front());
            for (std::size_t k = 1; k < ps.size(); ++k)
            {
                connect(ps[k - 1], ps[k]);
            }
        }
    }
    auto pickEndpoint = [&](unsigned regionIdx, const SurfacePoint &toward, unsigned &outNode) -> bool {
        double bestDist = std::numeric_limits<double>::infinity();
        bool found = false;
        for (unsigned portal : regionPortals[regionIdx])
        {
            if (degree[portal] >= 3u)
            {
                continue;
            }
            const double d = Distance(p, result.nodes[portal].location.position, toward);
            if (d < bestDist)
            {
                bestDist = d;
                outNode = portal;
                found = true;
            }
        }
        if (found)
        {
            return true;
        }
        unsigned fallbackLimit = regionalLimit(regionIdx);
        if (result.layoutRevision >= 6 && !regionPortals[regionIdx].empty() &&
            result.regions[regionIdx].definition.kind != RegionKind::Settlement)
        {
            fallbackLimit = (std::min)(fallbackLimit, 2u);
        }
        if (!distributed || degree[regionIdx] < fallbackLimit)
        {
            outNode = regionIdx;
            return true;
        }
        return false;
    };
    for (auto pair : pairs)
    {
        unsigned a = root(pair.a), b = root(pair.b);
        if (a == b)
        {
            continue;
        }
        unsigned nodeA = pair.a, nodeB = pair.b;
        if (multiPortal)
        {
            if (!pickEndpoint(pair.a, result.nodes[pair.b].location.position, nodeA) ||
                !pickEndpoint(pair.b, result.nodes[pair.a].location.position, nodeB))
            {
                continue;
            }
        }
        else if (distributed &&
                 (degree[pair.a] >= regionalLimit(pair.a) || degree[pair.b] >= regionalLimit(pair.b)))
        {
            continue;
        }
        connect(nodeA, nodeB);
        const unsigned rLo = (std::min)(pair.a, pair.b), rHi = (std::max)(pair.a, pair.b);
        usedRegionPairs.insert({rLo, rHi});
        if (pair.a < sites && pair.b < sites)
        {
            regionNeighbors[pair.a].push_back(pair.b);
            regionNeighbors[pair.b].push_back(pair.a);
        }
        group[a] = b;
    }
    for (unsigned node = 0; node < sites; ++node)
    {
        unsigned added = 0;
        for (auto pair : pairs)
        {
            if (pair.cost > settings.roadLimitMeters * .65)
            {
                break;
            }
            if (pair.a != node && pair.b != node)
            {
                continue;
            }
            const unsigned rLo = (std::min)(pair.a, pair.b), rHi = (std::max)(pair.a, pair.b);
            // Never connect two portals of the same region pair twice (eliminates triangle loops at non-city sites).
            if (usedRegionPairs.count({rLo, rHi}))
            {
                continue;
            }
            // Avoid acute V-shaped duplicate roads nearly parallel to an existing route from either endpoint.
            if (pair.a < sites && pair.b < sites)
            {
                auto acuteConflict = [&](unsigned src, unsigned dst) {
                    const auto &pSrc = result.nodes[src].location.position;
                    const auto f = G::Frame(pSrc);
                    const auto vDst = G::ToLocal(f, result.nodes[dst].location.position, p.radiusMeters);
                    const double lDst = std::hypot(vDst.x, vDst.y);
                    if (lDst < 1.) return false;
                    for (unsigned nb : regionNeighbors[src])
                    {
                        const auto vNb = G::ToLocal(f, result.nodes[nb].location.position, p.radiusMeters);
                        const double lNb = std::hypot(vNb.x, vNb.y);
                        if (lNb < 1.) continue;
                        if ((vDst.x * vNb.x + vDst.y * vNb.y) / (lDst * lNb) > .84)
                        {
                            return true;
                        }
                    }
                    return false;
                };
                if (acuteConflict(pair.a, pair.b) || acuteConflict(pair.b, pair.a))
                {
                    continue;
                }
            }
            unsigned nodeA = pair.a, nodeB = pair.b;
            if (multiPortal)
            {
                if (!pickEndpoint(pair.a, result.nodes[pair.b].location.position, nodeA) ||
                    !pickEndpoint(pair.b, result.nodes[pair.a].location.position, nodeB))
                {
                    continue;
                }
            }
            else if (distributed &&
                     (degree[pair.a] >= regionalLimit(pair.a) || degree[pair.b] >= regionalLimit(pair.b)))
            {
                continue;
            }
            const unsigned lo = (std::min)(nodeA, nodeB), hi = (std::max)(nodeA, nodeB);
            if (!used.count({lo, hi}))
            {
                connect(nodeA, nodeB);
                usedRegionPairs.insert({rLo, rHi});
                if (pair.a < sites && pair.b < sites)
                {
                    regionNeighbors[pair.a].push_back(pair.b);
                    regionNeighbors[pair.b].push_back(pair.a);
                }
                if (++added == 1)
                {
                    break;
                }
            }
        }
    }
    for (const auto &relay : result.relays)
    {
        unsigned sharedJunction = unsigned(result.nodes.size());
        if (distributed)
        {
            for (unsigned i = 0; i < result.nodes.size(); ++i)
            {
                if (result.nodes[i].regionId == relay.regionId &&
                    Distance(p, result.nodes[i].location.position, relay.location.position) < .5 &&
                    std::abs(result.nodes[i].location.position.altitudeMeters -
                             relay.location.position.altitudeMeters) < .5)
                {
                    sharedJunction = junction[i];
                    break;
                }
            }
        }
        unsigned nearest = 0;
        double distance = std::numeric_limits<double>::infinity();
        for (unsigned i = 0; i < (distributed ? result.nodes.size() : sites); ++i)
        {
            if (result.nodes[i].regionId != relay.regionId)
            {
                continue;
            }
            if (distributed)
            {
                const auto physical = junction[i];
                const bool samePad = physical == sharedJunction;
                const bool newPadHasRoom = sharedJunction == result.nodes.size() ||
                                           ports[sharedJunction] < portLimit[sharedJunction];
                if (degree[i] >= (!result.nodes[i].relay && authored(i) ? 3u : 4u) ||
                    (!samePad && (ports[physical] >= portLimit[physical] || !newPadHasRoom)))
                {
                    continue;
                }
            }
            double candidate = Distance(p, result.nodes[i].location.position, relay.location.position);
            if (candidate < distance)
            {
                distance = candidate;
                nearest = i;
            }
        }
        Require(std::isfinite(distance), "Relay has no available regional road junction");
        unsigned index = unsigned(result.nodes.size());
        result.nodes.push_back({relay.id, relay.regionId, relay.location, true});
        degree.push_back(0);
        junction.push_back(sharedJunction);
        ports.push_back(0);
        portLimit.push_back(4);
        connect(nearest, index);
    }
}
} // namespace

void GeneratedPlanet::Validate() const
{
    Require(ContentLayout::SupportsRevision(layoutRevision), "Unsupported generated layout revision");
    const auto &p = terrain.Planet();
    p.Validate();
    Require(std::isfinite(relayCoverageMeters) && relayCoverageMeters >= 500 &&
                std::isfinite(regionGapMeters) && regionGapMeters > 0 && std::isfinite(maximumRoadGrade) &&
                maximumRoadGrade > 0 && maximumRoadGrade <= .25,
            "Invalid generated manifest budgets");
    std::set<std::string> ids, names, nodeIds, relayIds;
    for (const auto &r : regions)
    {
        r.definition.Validate(p);
        r.center.Validate(p);
        r.access.Validate(p);
        G::Validate(r.frame);
        Require(r.center.regionId == r.definition.id && r.access.regionId == r.definition.id &&
                    Distance(p, r.frame.origin, r.center.position) < .01 &&
                    std::fabs(r.frame.origin.altitudeMeters - r.center.position.altitudeMeters) < .01,
                "Region geometry and ownership disagree");
        Require(ids.insert(r.definition.id).second && names.insert(r.definition.name).second,
                "Duplicate generated identity");
        Require(r.footprint.size() >= 3 && r.areaMeters2 > 0 && std::isfinite(r.areaMeters2),
                "Invalid region footprint");
        Require(std::isfinite(r.boundingRadiusMeters) && r.boundingRadiusMeters > 0, "Invalid region bound");
        if (r.definition.kind == RegionKind::Settlement)
        {
            Require(std::fabs(r.areaMeters2 - r.definition.TargetAreaKm2() * 1.e6) < .01,
                    "City target area mismatch");
        }
        Require(std::fabs(PolygonArea(p, r.frame, r.footprint) / r.areaMeters2 - 1) < 1.e-5,
                "Spherical footprint area mismatch");
        Require(terrain.Sample(r.access.position).land, "Region entrance is under water");
        for (auto v : r.footprint)
        {
            Require(std::hypot(v.x, v.y) <= r.boundingRadiusMeters + .01, "Invalid footprint bounds");
        }
        for (const auto &other : regions)
        {
            if (r.definition.id < other.definition.id)
            {
                Require(
                    !Overlaps(p, r, other,
                              r.definition.storyFixed && other.definition.storyFixed ? 0 : regionGapMeters),
                    "Generated physical regions overlap or lose their reserved gap");
            }
        }
        std::vector<SurfacePoint> candidates;
        for (const auto &relay : relays)
        {
            if (relay.regionId == r.definition.id)
            {
                candidates.push_back(relay.location.position);
            }
        }
        Require(!candidates.empty(), "Region has no relay candidate");
        for (auto local : CoverageSamples(r, relayCoverageMeters))
        {
            auto point = G::FromLocal(r.frame, local, p.radiusMeters);
            double nearest = std::numeric_limits<double>::infinity();
            for (auto candidate : candidates)
            {
                nearest = (std::min)(nearest, Distance(p, point, candidate));
            }
            Require(nearest <= relayCoverageMeters * .7 + .01,
                    "Relay candidates do not cover the regional footprint samples");
        }
    }
    for (const auto &anchor : anchors)
    {
        anchor.Validate(p);
        const auto &r = Region(anchor.location.regionId);
        Require(r.definition.storyFixed, "Story anchor has no fixed reservation");
        Require(std::fabs(terrain.Height(anchor.location.position) -
                          anchor.location.position.altitudeMeters) < .001,
                "Terrain moved a fixed story anchor");
    }
    for (const auto &node : nodes)
    {
        node.location.Validate(p);
        Require(WorldIdentity::ValidId(node.id) && nodeIds.insert(node.id).second &&
                    ids.count(node.regionId) && node.regionId == node.location.regionId,
                "Invalid travel node identity");
    }
    for (const auto &relay : relays)
    {
        relay.location.Validate(p);
        Require(relayIds.insert(relay.id).second && nodeIds.count(relay.id),
                "Relay not attached to the travel graph");
        Require(ids.count(relay.regionId) && relay.location.regionId == relay.regionId,
                "Invalid relay ownership");
        const auto &node =
            *std::find_if(nodes.begin(), nodes.end(), [&](const auto &n) { return n.id == relay.id; });
        Require(node.relay && node.regionId == relay.regionId &&
                    Distance(p, node.location.position, relay.location.position) < .01,
                "Detached relay node");
        Require(terrain.Sample(relay.location.position).land, "Relay candidate under water");
    }
    for (const auto &edge : connections)
    {
        Require(edge.from < nodes.size() && edge.to < nodes.size() && edge.from != edge.to &&
                    edge.points.size() >= 2,
                "Invalid travel connection");
        Require(Distance(p, edge.points.front(), nodes[edge.from].location.position) < .01 &&
                    Distance(p, edge.points.back(), nodes[edge.to].location.position) < .01 &&
                    std::fabs(edge.points.front().altitudeMeters -
                              nodes[edge.from].location.position.altitudeMeters) < .01 &&
                    std::fabs(edge.points.back().altitudeMeters -
                              nodes[edge.to].location.position.altitudeMeters) < .01,
                "Detached travel endpoints");
        Require(std::isfinite(edge.lengthMeters) && edge.lengthMeters >= 0, "Invalid travel length");
        for (const auto &point : edge.points)
        {
            G::Validate(point);
        }
        Require(edge.mode == RouteMode::Road || edge.mode == RouteMode::Air, "Unknown route mode");
        double length = 0;
        for (std::size_t i = 1; i < edge.points.size(); ++i)
        {
            length += Distance(p, edge.points[i - 1], edge.points[i]);
            if (edge.mode == RouteMode::Road)
            {
                Require(GroundSegment(terrain, edge.points[i - 1], edge.points[i], maximumRoadGrade),
                        "Road crosses water or an excessive grade");
            }
        }
        Require(std::fabs(length - edge.lengthMeters) < .01, "Travel length does not match its path");
    }
    if (HasSurfaceRoadNetwork())
    {
        Require(roadJunctions.size() >= nodes.size(), "Surface roads are missing their original endpoints");
        for (const auto &edge : surfaceRoutes)
        {
            if (edge.mode != RouteMode::Road) continue;
            Require(edge.from < roadJunctions.size() && edge.to < roadJunctions.size() && edge.from != edge.to &&
                        edge.points.size() >= 2 && std::isfinite(edge.lengthMeters) && edge.lengthMeters > 0.,
                    "Invalid physical road edge");
            Require(Distance(p, edge.points.front(), roadJunctions[edge.from].position) < .01 &&
                        Distance(p, edge.points.back(), roadJunctions[edge.to].position) < .01,
                    "Physical road is detached from its junction");
        }
    }
    if (layoutRevision >= 4)
    {
        std::vector<unsigned> degree(nodes.size(), 0);
        for (const auto &edge : connections)
        {
            ++degree[edge.from];
            ++degree[edge.to];
        }
        for (size_t i = 0; i < nodes.size(); ++i)
        {
            const bool physicalApproach = !nodes[i].relay && cityCores && cityCores->Find(nodes[i].regionId);
            Require(degree[i] <= (physicalApproach ? 3u : 4u), "Too many roads share one junction");
        }
        // A site and its first relay may occupy the same pad; their virtual edge is not a road arm.
        std::vector<unsigned> junction(nodes.size()), ports(nodes.size(), 0), limits(nodes.size(), 4);
        for (unsigned i = 0; i < nodes.size(); ++i)
        {
            junction[i] = i;
            for (unsigned j = 0; j < i; ++j)
            {
                if (nodes[i].regionId == nodes[j].regionId &&
                    Distance(p, nodes[i].location.position, nodes[j].location.position) < .5 &&
                    std::abs(nodes[i].location.position.altitudeMeters -
                             nodes[j].location.position.altitudeMeters) < .5)
                {
                    junction[i] = junction[j];
                    break;
                }
            }
            if (!nodes[i].relay && cityCores && cityCores->Find(nodes[i].regionId))
            {
                limits[junction[i]] = 3;
            }
        }
        for (const auto &edge : connections)
        {
            if (junction[edge.from] != junction[edge.to])
            {
                ++ports[junction[edge.from]];
                ++ports[junction[edge.to]];
            }
        }
        for (size_t i = 0; i < ports.size(); ++i)
        {
            Require(ports[i] <= limits[i], "Coincident road nodes exceed physical junction capacity");
        }
    }
    Require(Connected(), "Generated travel graph is disconnected");
}
std::uint64_t GeneratedPlanet::Digest() const
{
    std::uint64_t hash = 14695981039346656037ull;
    auto number = [&](std::uint64_t value) {
        for (unsigned i = 0; i < 8; ++i)
        {
            hash ^= (value >> (i * 8)) & 255;
            hash *= 1099511628211ull;
        }
    };
    auto scalar = [&](double value) {
        std::uint64_t bits;
        std::memcpy(&bits, &value, 8);
        number(bits);
    };
    auto text = [&](std::string_view value) {
        number(value.size());
        for (unsigned char c : value)
        {
            hash ^= c;
            hash *= 1099511628211ull;
        }
    };
    auto point = [&](SurfacePoint p) {
        scalar(p.normal.x);
        scalar(p.normal.y);
        scalar(p.normal.z);
        scalar(p.altitudeMeters);
    };
    const auto &p = terrain.Planet();
    text(p.id);
    // Revision 3 keeps its original byte-for-byte digest for existing checkpoints.
    if (layoutRevision != LegacyLayoutRevision)
    {
        number(layoutRevision);
    }
    number(p.seed);
    number(p.generatorVersion);
    scalar(p.radiusMeters);
    scalar(regionGapMeters);
    scalar(maximumRoadGrade);
    scalar(relayCoverageMeters);
    number(terrain.Homeland().has_value());
    if (terrain.Homeland())
    {
        point(*terrain.Homeland());
    }
    number(terrain.Reservations().size());
    for (const auto &pad : terrain.Reservations())
    {
        text(pad.id);
        point(pad.center);
        scalar(pad.radiusMeters);
        scalar(pad.featherMeters);
        scalar(pad.elevationMeters);
        number(pad.priority);
    }
    if (!terrain.Terraces().empty())
    {
        number(terrain.Terraces().size());
        for (const auto &pad : terrain.Terraces())
        {
            text(pad.regionId);
            point(pad.center);
            scalar(pad.radiusMeters);
            scalar(pad.featherMeters);
            scalar(pad.elevationMeters);
        }
    }
    number(anchors.size());
    for (const auto &anchor : anchors)
    {
        text(anchor.id);
        text(anchor.location.regionId);
        point(anchor.location.position);
    }
    number(clusters.size());
    for (const auto &center : clusters)
    {
        point(center);
    }
    number(regions.size());
    for (const auto &r : regions)
    {
        text(r.definition.id);
        text(r.definition.name);
        number(unsigned(r.definition.kind));
        number(unsigned(r.definition.tier));
        number(unsigned(r.center.space));
        number(std::uint64_t(r.center.layer));
        point(r.center.position);
        point(r.access.position);
        scalar(r.areaMeters2);
        number(unsigned(r.biome));
        number(r.footprint.size());
        for (auto v : r.footprint)
        {
            scalar(v.x);
            scalar(v.y);
        }
    }
    number(relays.size());
    for (const auto &relay : relays)
    {
        text(relay.id);
        text(relay.regionId);
        point(relay.location.position);
    }
    number(nodes.size());
    for (const auto &node : nodes)
    {
        text(node.id);
        text(node.regionId);
        number(node.relay);
        point(node.location.position);
    }
    number(connections.size());
    for (const auto &edge : connections)
    {
        number(edge.from);
        number(edge.to);
        number(unsigned(edge.mode));
        scalar(edge.lengthMeters);
        number(edge.points.size());
        for (auto position : edge.points)
        {
            point(position);
        }
    }
    if (HasSurfaceRoadNetwork())
    {
        number(roadJunctions.size());
        for (const auto &junction : roadJunctions)
        {
            point(junction.position);
            number(junction.joinsSettlement);
        }
        number(surfaceRoutes.size());
        for (const auto &edge : surfaceRoutes)
        {
            number(edge.from);
            number(edge.to);
            number(unsigned(edge.mode));
            number(unsigned(edge.surface));
            number(edge.serviceRoad);
            scalar(edge.lengthMeters);
            number(edge.points.size());
            for (const auto &position : edge.points)
            {
                point(position);
            }
        }
    }
    if (cityCores)
    {
        number(cityCores->Digest());
    }
    return hash;
}
} // namespace world
