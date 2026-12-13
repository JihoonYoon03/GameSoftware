#include "stdafx.h"
#include "WorldContent.h"
#include <algorithm>
#include <cmath>
#include <map>
#include <numeric>

namespace world
{
namespace
{
using G = SurfaceGeometry;
constexpr double JunctionSnap = .45;
constexpr double CorridorWidth = 3.;
constexpr double MinSharedLength = 10.;

SurfacePoint Interpolate(const SurfacePoint &a, const SurfacePoint &b, double fraction)
{
    if (fraction <= 0.) return a;
    if (fraction >= 1.) return b;
    const auto axis = G::Cross(a.normal, b.normal);
    const double angle = std::atan2(std::sqrt(G::Dot(axis, axis)), G::Dot(a.normal, b.normal));
    const double left = angle > 1.e-8 ? std::sin(angle * (1. - fraction)) : 1. - fraction;
    const double right = angle > 1.e-8 ? std::sin(angle * fraction) : fraction;
    return {G::Unit({a.normal.x * left + b.normal.x * right, a.normal.y * left + b.normal.y * right,
                     a.normal.z * left + b.normal.z * right}),
            a.altitudeMeters + (b.altitudeMeters - a.altitudeMeters) * fraction};
}

struct RoadMask
{
    const GeneratedRegion *settlement = nullptr;
    SurfacePoint center;
    double radius = 0.;
};

struct RoadCut
{
    double distance = 0.;
    unsigned node = 0;
};

struct WorkingRoad
{
    TravelConnection edge;
    std::vector<double> chain;
    std::vector<RoadCut> cuts;
};

struct RoadSegment
{
    size_t road, start;
    double length;
    Vector3d center;
};

struct SharedCorridor
{
    size_t first, second;
    double a0, a1, b0, b1;
};

double Cross2(Vector3d a, Vector3d b)
{
    return a.x * b.y - a.y * b.x;
}

Vector3d Subtract2(Vector3d a, Vector3d b)
{
    return {a.x - b.x, a.y - b.y, 0.};
}

bool SameCorridor(const TravelConnection &first, const TravelConnection &second, double radius)
{
    if (std::abs(first.lengthMeters - second.lengthMeters) > CorridorWidth * 2)
        return false;

    auto inside = [&](const TravelConnection &a, const TravelConnection &b) {
        const auto frame = G::Frame(a.points.front());
        std::vector<Vector3d> reference;
        reference.reserve(b.points.size());
        for (const auto &p : b.points)
            reference.push_back(G::ToLocal(frame, p, radius));
        for (size_t j = 0; j < a.points.size(); ++j)
        {
            const auto point = G::ToLocal(frame, a.points[j], radius);
            bool near = false;
            for (size_t i = 1; i < reference.size() && !near; ++i)
            {
                const auto axis = Subtract2(reference[i], reference[i - 1]);
                const auto delta = Subtract2(point, reference[i - 1]);
                const double length2 = G::Dot(axis, axis);
                const double t = length2 > 0. ? std::clamp(G::Dot(delta, axis) / length2, 0., 1.) : 0.;
                near = std::hypot(delta.x - axis.x * t, delta.y - axis.y * t) <= CorridorWidth + .25;
            }
            if (!near) return false;
        }
        return true;
    };
    return inside(first, second) && inside(second, first);
}
WorkingRoad MeasureRoad(TravelConnection edge, double radius)
{
    WorkingRoad road;
    road.edge = std::move(edge);
    road.chain.push_back(0.);
    for (size_t i = 1; i < road.edge.points.size(); ++i)
    {
        road.chain.push_back(road.chain.back() + G::Distance(radius, road.edge.points[i-1], road.edge.points[i]));
    }
    road.cuts = {{0., road.edge.from}, {road.chain.back(), road.edge.to}};
    return road;
}

void NormalizeRoads(std::vector<WorkingRoad> &working, const PlanetTerrain &terrain,
                    std::vector<RuralRoadJunction> &roadJunctions, std::vector<TravelConnection> &surfaceRoutes,
                    const std::atomic_bool *cancel, bool curved)
{
    const double radius = terrain.Planet().radiusMeters;
    const auto distance = [&](const SurfacePoint &a, const SurfacePoint &b) {
        return G::Distance(radius, a, b);
    };
    std::vector<unsigned> parents(roadJunctions.size());
    std::iota(parents.begin(), parents.end(), 0u);
    auto root = [&](unsigned node) {
        while (parents[node] != node)
        {
            parents[node] = parents[parents[node]];
            node = parents[node];
        }
        return node;
    };
    auto join = [&](unsigned a, unsigned b) {
        a = root(a);
        b = root(b);
        if (a > b) std::swap(a, b);
        parents[b] = a;
        roadJunctions[a].joinsSettlement |= roadJunctions[b].joinsSettlement;
    };
    auto cutAt = [&](size_t road, double d, unsigned node) {
        auto &cuts = working[road].cuts;
        for (auto &cut : cuts)
        {
            if (std::abs(cut.distance - d) <= JunctionSnap)
            {
                join(cut.node, node);
                return;
            }
        }
        cuts.push_back({d, node});
    };
    auto share = [&](size_t a, double da, size_t b, double db, SurfacePoint point) {
        unsigned node = unsigned(roadJunctions.size());
        point.altitudeMeters = terrain.Height(point);
        roadJunctions.push_back({point, false});
        parents.push_back(node);
        cutAt(a, da, node);
        cutAt(b, db, node);
    };

    std::vector<RoadSegment> segments;
    for (size_t i = 0; i < working.size(); ++i)
    {
        const auto &w = working[i];
        for (size_t j = 1; j < w.chain.size(); ++j)
            segments.push_back({i, j - 1, w.chain[j] - w.chain[j-1],
                                Interpolate(w.edge.points[j-1], w.edge.points[j], .5).normal});
    }
    std::vector<SharedCorridor> overlaps;
    for (size_t i = 0; i < segments.size(); ++i)
    {
        if (cancel && cancel->load()) return;
        const auto &a = segments[i];
        const auto &first = working[a.road];
        const auto &a0 = first.edge.points[a.start], &a1 = first.edge.points[a.start+1];
        const auto frame = G::Frame(a0);
        const auto project = [&](const SurfacePoint &p) {
            const double scale = radius / G::Dot(p.normal, frame.origin.normal);
            return Vector3d{G::Dot(p.normal, frame.right) * scale, G::Dot(p.normal, frame.forward) * scale, 0.};
        };
        const auto u = project(a1);
        const double uLen = std::hypot(u.x, u.y);
        auto unproject = [&](double x, double y) -> SurfacePoint {
            const auto &n = frame.origin.normal, &e = frame.right, &f = frame.forward;
            return {G::Unit({n.x + (x * e.x + y * f.x) / radius, n.y + (x * e.y + y * f.y) / radius,
                             n.z + (x * e.z + y * f.z) / radius}), 0.};
        };
        auto at = [&](const WorkingRoad &road, const RoadSegment &segment, double fraction,
                      const SurfacePoint &point) {
            return road.chain[segment.start] +
                   (fraction <= 0. ? 0. : fraction >= 1. ? segment.length
                                                        : distance(road.edge.points[segment.start], point));
        };
        for (size_t j = i + 1; j < segments.size(); ++j)
        {
            const auto &b = segments[j];
            if (a.road == b.road && b.start <= a.start + 1) continue;
            const double reach = ((a.length + b.length) * .5 + CorridorWidth + 1.) / radius;
            if (2. - 2. * G::Dot(a.center, b.center) > reach * reach)
                continue;
            const auto &second = working[b.road];
            const auto &b0 = second.edge.points[b.start], &b1 = second.edge.points[b.start+1];
            const auto c = project(b0), d = project(b1), v = Subtract2(d, c);
            const double vLen = std::hypot(v.x, v.y);
            const double det = Cross2(u, v);
            if (std::abs(det) > uLen * vLen * .259)
            {
                const double s = Cross2(c, v) / det, t = Cross2(c, u) / det;
                const double aMargin = JunctionSnap / uLen, bMargin = JunctionSnap / vLen;
                if (s >= -aMargin && s <= 1. + aMargin && t >= -bMargin && t <= 1. + bMargin)
                {
                    const auto point = unproject(u.x * s, u.y * s);
                    share(a.road, at(first, a, s, point), b.road, at(second, b, t, point), point);
                }
                continue;
            }
            if (a.road == b.road) continue;
            const double x0 = G::Dot(u, c) / uLen, vx = G::Dot(u, v) / uLen;
            if (std::abs(vx) <= .001) continue;
            double begin = (std::max)(0., (std::min)(x0, x0 + vx));
            double end = (std::min)(uLen, (std::max)(x0, x0 + vx));
            const double offset = Cross2(u, c) / uLen, rise = det / uLen;
            if (std::abs(rise) > 1.e-8)
            {
                const double l = x0 + (-CorridorWidth - offset) * vx / rise;
                const double r = x0 + (CorridorWidth - offset) * vx / rise;
                begin = (std::max)(begin, (std::min)(l, r));
                end = (std::min)(end, (std::max)(l, r));
            }
            else if (std::abs(offset) > CorridorWidth)
            {
                continue;
            }
            if (end - begin < (curved ? .05 : MinSharedLength)) continue;
            const double fa0 = begin / uLen, fa1 = end / uLen;
            const double fb0 = (begin - x0) / vx, fb1 = (end - x0) / vx;
            const auto p0 = unproject(u.x * fa0, u.y * fa0), p1 = unproject(u.x * fa1, u.y * fa1);
            const auto q0 = unproject(c.x + v.x * fb0, c.y + v.y * fb0);
            const auto q1 = unproject(c.x + v.x * fb1, c.y + v.y * fb1);
            const SharedCorridor common{a.road, b.road, at(first, a, fa0, p0), at(first, a, fa1, p1),
                                        at(second, b, fb0, q0), at(second, b, fb1, q1)};
            overlaps.push_back(common);
            if (!curved)
            {
                share(common.first, common.a0, common.second, common.b0, p0);
                share(common.first, common.a1, common.second, common.b1, p1);
            }
        }
    }

    if (curved)
    {
        // The sampled chords of a curved road are shorter than a shared corridor.
        // Join consecutive matching spans before deciding whether they describe one road.
        std::sort(overlaps.begin(), overlaps.end(), [](const auto &a, const auto &b) {
            return std::tie(a.first, a.second, a.a0, a.b0) < std::tie(b.first, b.second, b.a0, b.b0);
        });
        size_t merged = 0;
        for (const auto &span : overlaps)
        {
            if (merged > 0)
            {
                auto &last = overlaps[merged - 1];
                const double direction = last.b1 > last.b0 ? 1. : -1.;
                if (span.first == last.first && span.second == last.second &&
                    (span.b1 - span.b0) * direction > 0. && span.a0 <= last.a1 + .75 &&
                    std::abs((span.b0 - last.b1) * direction - (span.a0 - last.a1)) < 1.5)
                {
                    if (span.a1 > last.a1)
                    {
                        last.a1 = span.a1;
                        last.b1 = span.b1;
                    }
                    continue;
                }
            }
            overlaps[merged++] = span;
        }
        overlaps.resize(merged);
        overlaps.erase(std::remove_if(overlaps.begin(), overlaps.end(), [](const auto &o) {
                           return o.a1 - o.a0 < MinSharedLength;
                       }), overlaps.end());
        auto position = [&](const WorkingRoad &road, double d) {
            auto it = std::upper_bound(road.chain.begin(), road.chain.end(), d);
            const size_t i = std::clamp(size_t(it - road.chain.begin()), size_t(1), road.chain.size() - 1);
            return Interpolate(road.edge.points[i - 1], road.edge.points[i],
                               (d - road.chain[i - 1]) / (road.chain[i] - road.chain[i - 1]));
        };
        for (const auto &o : overlaps)
        {
            share(o.first, o.a0, o.second, o.b0, position(working[o.first], o.a0));
            share(o.first, o.a1, o.second, o.b1, position(working[o.first], o.a1));
        }
    }

    // A third road joining a shared corridor must split both copies at the same junction before folding them.
    for (const auto &o : overlaps)
    {
        auto transfer = [&](size_t from, double start, double end, size_t to, double targetStart, double targetEnd) {
            const auto cuts = working[from].cuts;
            for (const auto &cut : cuts)
            {
                const double t = (cut.distance - start) / (end - start);
                if (t > 0. && t < 1.)
                    cutAt(to, targetStart + t * (targetEnd - targetStart), cut.node);
            }
        };
        transfer(o.first, o.a0, o.a1, o.second, o.b0, o.b1);
        transfer(o.second, o.b0, o.b1, o.first, o.a0, o.a1);
    }

    std::map<std::pair<unsigned, unsigned>, std::vector<size_t>> candidates;
    for (auto &w : working)
    {
        std::sort(w.cuts.begin(), w.cuts.end(), [](auto a, auto b) { return a.distance < b.distance; });
        size_t nextPoint = 1;
        for (size_t i = 1; i < w.cuts.size(); ++i)
        {
            const auto &a = w.cuts[i-1], &b = w.cuts[i];
            const auto from = root(a.node), to = root(b.node);
            if (from == to || b.distance - a.distance <= .01) continue;
            TravelConnection edge{from, to, RouteMode::Road, {roadJunctions[from].position}};
            edge.surface = w.edge.surface;
            edge.serviceRoad = w.edge.serviceRoad;
            while (nextPoint < w.chain.size() && w.chain[nextPoint] <= a.distance + .01) ++nextPoint;
            while (nextPoint < w.chain.size() && w.chain[nextPoint] < b.distance - .01)
                edge.points.push_back(w.edge.points[nextPoint++]);
            edge.points.push_back(roadJunctions[to].position);
            for (size_t j = 1; j < edge.points.size(); ++j)
                edge.lengthMeters += distance(edge.points[j-1], edge.points[j]);
            if (edge.lengthMeters <= .05) continue;

            auto &existing = candidates[std::minmax(from, to)];
            const auto match = std::find_if(existing.begin(), existing.end(), [&](size_t index) {
                return SameCorridor(surfaceRoutes[index], edge, radius);
            });
            if (match != existing.end())
            {
                auto &shared = surfaceRoutes[*match];
                if (edge.surface == RoadSurface::Gravel) shared.surface = edge.surface;
                shared.serviceRoad &= edge.serviceRoad;
            }
            else
            {
                existing.push_back(surfaceRoutes.size());
                surfaceRoutes.push_back(std::move(edge));
            }
        }
    }
}

} // namespace

void GeneratedPlanet::BuildSurfaceRoadNetwork(const std::atomic_bool *cancel)
{
    surfaceRoutes.clear();
    roadJunctions.clear();
    const auto &planet = terrain.Planet();
    const double radius = planet.radiusMeters;
    const auto distance = [&](const SurfacePoint &a, const SurfacePoint &b) {
        return G::Distance(radius, a, b);
    };
    for (const auto &node : nodes)
    {
        const auto &region = Region(node.regionId);
        const bool cityEndpoint = !node.relay && region.definition.kind == RegionKind::Settlement &&
                                  region.center.space == SpaceKind::Surface;
        roadJunctions.push_back({node.location.position, cityEndpoint});
    }

    std::vector<RoadMask> masks;
    for (const auto &region : regions)
    {
        if (region.center.space != SpaceKind::Surface) continue;
        switch (region.definition.kind)
        {
        case RegionKind::Settlement:
            masks.push_back({&region, region.center.position,
                             (std::max)(200., region.boundingRadiusMeters) * 1.15 + 5.});
            break;
        case RegionKind::AncientRuins:
        case RegionKind::Outlaw:
        case RegionKind::Wilderness:
            masks.push_back({nullptr, region.access.position, 18.});
            break;
        default:
            break;
        }
    }

    std::vector<WorkingRoad> working;
    for (const auto &edge : connections)
    {
        if (cancel && cancel->load()) return;
        if (edge.mode != RouteMode::Road || edge.lengthMeters <= .25) continue;
        const auto &start = nodes[edge.from], &end = nodes[edge.to];
        const auto &from = Region(start.regionId), &to = Region(end.regionId);
        if (&from == &to && from.definition.kind == RegionKind::Settlement && from.center.space == SpaceKind::Surface)
            continue;

        const bool gravel = from.definition.kind == RegionKind::Settlement &&
                            to.definition.kind == RegionKind::Settlement;
        const bool service = start.relay || end.relay;
        std::vector<SurfacePoint> part;
        unsigned begin = edge.from;
        auto append = [&](const SurfacePoint &point) {
            if (part.empty() || distance(part.back(), point) > .01)
                part.push_back(point);
        };
        auto makeNode = [&](const SurfacePoint &point, const RoadMask &mask) {
            const unsigned index = unsigned(roadJunctions.size());
            roadJunctions.push_back({point, mask.settlement != nullptr});
            return index;
        };
        auto flush = [&](unsigned finish) {
            if (part.size() > 1)
            {
                TravelConnection clipped{begin, finish, RouteMode::Road, std::move(part)};
                clipped.surface = gravel ? RoadSurface::Gravel : RoadSurface::Dirt;
                clipped.serviceRoad = service;
                auto road = MeasureRoad(std::move(clipped), radius);
                if (road.chain.back() > .25)
                    working.push_back(std::move(road));
            }
            part.clear();
        };
        for (size_t i = 1; i < edge.points.size(); ++i)
        {
            const auto &a = edge.points[i-1], &b = edge.points[i];
            const double len = distance(a, b);
            if (len <= .01) continue;
            const auto middle = Interpolate(a, b, .5);
            std::vector<const RoadMask *> nearby;
            for (const auto &mask : masks)
            {
                if (G::Dot(middle.normal, mask.center.normal) >= std::cos((len * .5 + mask.radius) / radius))
                    nearby.push_back(&mask);
            }
            auto blocked = [&](const SurfacePoint &point) -> const RoadMask * {
                for (const auto *mask : nearby)
                {
                    if (G::Dot(point.normal, mask->center.normal) < std::cos(mask->radius / radius)) continue;
                    if (!mask->settlement || ContentLayout::InsideSettlementGrid(*this, *mask->settlement, point, 4.5))
                        return mask;
                }
                return nullptr;
            };
            const auto *previous = blocked(a);
            if (!previous) append(a);
            const unsigned steps = nearby.empty() ? 1u : unsigned(std::ceil(len / 4.));
            for (unsigned step = 1; step <= steps; ++step)
            {
                const double fraction = double(step) / steps;
                const auto sample = Interpolate(a, b, fraction);
                const auto *next = blocked(sample);
                if (bool(previous) != bool(next))
                {
                    double lo = double(step - 1) / steps, hi = fraction;
                    for (int refine = 0; refine < 7; ++refine)
                    {
                        const double mid = (lo + hi) * .5;
                        if (bool(blocked(Interpolate(a, b, mid))) == bool(previous))
                            lo = mid;
                        else
                            hi = mid;
                    }
                    auto boundary = Interpolate(a, b, previous ? hi : lo);
                    boundary.altitudeMeters = terrain.Height(boundary);
                    const unsigned node = makeNode(boundary, *(previous ? previous : next));
                    if (previous)
                    {
                        begin = node;
                        append(boundary);
                    }
                    else
                    {
                        append(boundary);
                        flush(node);
                    }
                }
                previous = next;
            }
            if (!previous) append(b);
        }
        flush(edge.to);
    }

    const bool curved = layoutRevision >= 8;
    NormalizeRoads(working, terrain, roadJunctions, surfaceRoutes, cancel, curved);
    if (cancel && cancel->load()) return;

    // Junction snapping can bring previously separate shoulders into the same corridor.
    const unsigned cleanupPasses = curved ? 2 : 1;
    for (unsigned pass = 0; pass < cleanupPasses; ++pass)
    {
        working.clear();
        for (auto &edge : surfaceRoutes)
            working.push_back(MeasureRoad(std::move(edge), radius));
        surfaceRoutes.clear();
        NormalizeRoads(working, terrain, roadJunctions, surfaceRoutes, cancel, curved);
        if (cancel && cancel->load()) return;
    }

    // Keep original endpoint IDs and compact unused results from the junction merge.
    std::vector<bool> used(roadJunctions.size(), false);
    std::fill_n(used.begin(), nodes.size(), true);
    for (const auto &edge : surfaceRoutes)
    {
        used[edge.from] = true;
        used[edge.to] = true;
    }
    std::vector<unsigned> remap(roadJunctions.size());
    size_t size = 0;
    for (size_t i = 0; i < roadJunctions.size(); ++i)
    {
        if (!used[i]) continue;
        remap[i] = unsigned(size);
        roadJunctions[size++] = roadJunctions[i];
    }
    roadJunctions.resize(size);
    for (auto &edge : surfaceRoutes)
    {
        edge.from = remap[edge.from];
        edge.to = remap[edge.to];
    }
    for (const auto &edge : connections)
    {
        if (edge.mode == RouteMode::Air)
            surfaceRoutes.push_back(edge);
    }
}
} // namespace world
