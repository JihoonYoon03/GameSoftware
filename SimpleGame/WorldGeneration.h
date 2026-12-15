#pragma once
#include "World.h"
#include <atomic>
#include <memory>
#include <set>
#include <unordered_map>
namespace tutorial
{
class SaveArchive;
}

namespace world
{
class CityCorePlan;
enum class Biome : std::uint8_t
{
    Ocean,
    Coast,
    Grassland,
    Forest,
    Desert,
    Rocky,
    Alpine,
    Ice
};
enum class RouteMode : std::uint8_t
{
    Road,
    Air
};
enum class RoadSurface : std::uint8_t
{
    Paved,
    Gravel,
    Dirt
};
struct TerrainSample
{
    double elevationMeters = 0, slope = 0, moisture = 0, temperature = 0, minerals = 0;
    Biome biome = Biome::Ocean;
    bool land = false;
};
struct TerrainReservation
{
    std::string id;
    SurfacePoint center;
    double radiusMeters = 0, featherMeters = 0, elevationMeters = 0;
    std::uint8_t priority = 0;
};
// CQ-04B: Gentle settlement terracing pad applied below story reservations so urban blocks stay buildable.
struct SettlementTerrace
{
    std::string regionId;
    SurfacePoint center;
    double radiusMeters = 0, featherMeters = 0, elevationMeters = 0;
    double cosBound = -1.;
};
// ============================================================================
// PlanetTerrain — stateless spherical noise and protected story land/anchor pads
// ============================================================================
// A permanent district attached to a region, with its own basis and pedestrian approach.
// The forward axis runs from the parent region towards the waterfront / outer perimeter.
struct FieldDistrict
{
    std::string regionId;
    TangentFrame frame;
    double radiusMeters = 0;
    double cosBound = 1;
    bool coastal = false;
    std::vector<SurfacePoint> waterline;
    std::vector<SurfacePoint> approach; // From the landward edge down to the pedestrian entrance.
    const char *Name() const;
    double Ground(double x, double y, double distance, double original) const;
};
class PlanetTerrain
{
  public:
    static constexpr double SeaLevelMeters = -120;
    PlanetTerrain(PlanetDefinition planet, std::vector<TerrainReservation> reservations = {},
                  std::optional<SurfacePoint> homeland = std::nullopt);
    void SetTerraces(std::vector<SettlementTerrace> pads);
    const std::vector<FieldDistrict> &Districts() const { return districts; }
    const FieldDistrict *District(std::string_view regionId) const;
    bool FieldReserved(const SurfacePoint &point, double margin = 0.) const;
    void AddDistrict(FieldDistrict district) { districts.push_back(std::move(district)); }
    const std::vector<SettlementTerrace> &Terraces() const
    {
        return terraces;
    }
    double Height(const SurfacePoint &point) const;
    TerrainSample Sample(const SurfacePoint &point) const;
    // Reuse a contact grid's height/slope without resampling the height field.
    TerrainSample Environment(const SurfacePoint &point, double elevationMeters, double slope) const;
    const PlanetDefinition &Planet() const
    {
        return planet;
    }
    const std::vector<TerrainReservation> &Reservations() const
    {
        return reservations;
    }

    const std::optional<SurfacePoint> &Homeland() const
    {
        return homeland;
    }

  private:
    double Noise(Vector3d point, double frequency, std::uint64_t channel) const;
    double Fractal(Vector3d point, double frequency, unsigned octaves, std::uint64_t channel) const;
    PlanetDefinition planet;
    std::vector<FieldDistrict> districts;
    std::vector<TerrainReservation> reservations;
    std::vector<SettlementTerrace> terraces;
    std::optional<SurfacePoint> homeland;
    std::uint64_t terrainSeed = 0;
};
struct GenerationSettings
{
    unsigned extraRegions = 64, clusters = 12, placementAttempts = 256;
    double regionGapMeters = 100, clusterRadiusMeters = 4500;
    double roadLimitMeters = 52000, maximumRoadGrade = .09, relayCoverageMeters = 1200;
    void Validate() const;
};
struct FixedRegionPlacement
{
    std::string regionId;
    SurfacePoint access;
    SpaceKind space = SpaceKind::Surface;
    std::int32_t layer = 0;
    double depthMeters = 0;
};
struct GeneratedRegion
{
    RegionDefinition definition;
    // Display labels can change without invalidating the serialized regional manifest.
    std::string DisplayName() const;
    WorldLocation center, access;
    // Convex, irregular local metre polygon. Its spherical area equals areaMeters2.
    TangentFrame frame;
    std::vector<Vector3d> footprint;
    double areaMeters2 = 0, boundingRadiusMeters = 0;
    Biome biome = Biome::Grassland;
};
struct RelayCandidate
{
    std::string id, regionId;
    WorldLocation location;
    std::optional<SurfacePoint> station;
    const SurfacePoint &Position() const { return station ? *station : location.position; }
};
struct TravelNode
{
    std::string id, regionId;
    WorldLocation location;
    bool relay = false;
};
struct TravelConnection
{
    unsigned from = 0, to = 0;
    RouteMode mode = RouteMode::Road;
    std::vector<SurfacePoint> points;
    double lengthMeters = 0;
    RoadSurface surface = RoadSurface::Dirt;
    bool serviceRoad = false;
};
struct RuralRoadJunction
{
    SurfacePoint position;
    bool joinsSettlement = false;
};
// ============================================================================
// GeneratedPlanet — immutable-by-convention manifest for streaming and later systems
// ============================================================================
class GeneratedPlanet
{
  public:
    static constexpr unsigned CurrentLayoutRevision = 8, LegacyLayoutRevision = 3;
    unsigned layoutRevision = CurrentLayoutRevision;
    explicit GeneratedPlanet(PlanetTerrain terrain);
    PlanetTerrain terrain;
    std::vector<StoryAnchor> anchors;
    std::vector<GeneratedRegion> regions;
    std::vector<RelayCandidate> relays;
    std::vector<TravelNode> nodes;
    std::vector<TravelConnection> connections;
    std::vector<RuralRoadJunction> roadJunctions;
    std::vector<TravelConnection> surfaceRoutes;
    std::vector<SurfacePoint> clusters;
    std::shared_ptr<const CityCorePlan> cityCores;
    double relayCoverageMeters = 1200;
    double regionGapMeters = 100, maximumRoadGrade = .09;
    const GeneratedRegion &Region(std::string_view id) const;
    bool HasSurfaceRoadNetwork() const { return layoutRevision >= 7 && !surfaceRoutes.empty(); }
    const std::vector<TravelConnection> &SurfaceRoutes() const
    {
        return HasSurfaceRoadNetwork() ? surfaceRoutes : connections;
    }
    void BuildSurfaceRoadNetwork(const std::atomic_bool *cancel = nullptr);
    // Conservative geometry query, independent of visit/load order. Includes surface entrances.
    std::vector<std::size_t> RegionsInChunk(const ChunkKey &key) const;
    bool Connected(bool roadsOnly = false) const;
    std::uint64_t Digest() const;
    void Validate() const;
    // Built once before publishing immutable planet plans; O(1) lookup by region ID.
    std::unordered_map<std::string, std::size_t> regionIndex;
    void RebuildRegionIndex();
};
// ============================================================================
// RouteSpatialIndex — conservative spherical caps for immutable connections, without render state
// ============================================================================
class RouteSpatialIndex
{
  public:
    explicit RouteSpatialIndex(const GeneratedPlanet &planet);
    std::vector<std::size_t> Query(const SurfacePoint &focus, double radiusMeters) const;
    void QueryInto(const SurfacePoint &focus, double radiusMeters, std::vector<std::size_t> &result) const;
    // Precomputed per-segment geodesic lengths (index i corresponds to points[i] -> points[i+1]).
    double SegmentLength(std::size_t route, std::size_t segment) const;

  private:
    struct Bound
    {
        Vector3d center;
        double angle = 0;
        std::size_t lengthOffset = 0;
        std::size_t segmentCount = 0;
    };
    double planetRadius = 0;
    std::vector<Bound> bounds;
    std::vector<double> segmentLengths;
};

// ============================================================================
// RelayNetwork — per-world discoveries/registrations, independent of mission participation
// ============================================================================
class RelayNetwork
{
    friend class tutorial::SaveArchive;

  public:
    static constexpr double DiscoverMeters = 100, UseMeters = 12;
    void Bind(const PlanetDefinition &planet);
    void RegisterPublicHubs(const GeneratedPlanet &planet);
    const std::string &WorldKey() const
    {
        return worldKey;
    }
    void Observe(const GeneratedPlanet &planet, const WorldLocation &location);
    bool Register(const GeneratedPlanet &planet, std::string_view id, const WorldLocation &location);
    bool Discovered(std::string_view id) const;
    bool Registered(std::string_view id) const;
    bool RegionVisited(std::string_view id) const;
    const std::set<std::string> &Discoveries() const
    {
        return discovered;
    }
    const std::set<std::string> &Registrations() const
    {
        return registered;
    }
    const std::set<std::string> &VisitedRegions() const
    {
        return visited;
    }
    static const RelayCandidate *Find(const GeneratedPlanet &planet, std::string_view id);
    static const RelayCandidate *Nearest(const GeneratedPlanet &planet, const SurfacePoint &position,
                                         double rangeMeters = UseMeters);

  private:
    std::string worldKey;
    std::set<std::string> discovered, registered, visited;
};
// ============================================================================
// PlanetGenerator — fixed reservations first, then seeded sites, relays and routes
// ============================================================================
class PlanetGenerator
{
  public:
    PlanetGenerator(PlanetDefinition planet, std::vector<RegionDefinition> definitions,
                    std::vector<FixedRegionPlacement> fixed, std::vector<StoryAnchor> anchors,
                    GenerationSettings settings = {});
    // Cancellation does not alter generated values or the generator version.
    GeneratedPlanet Generate(const std::atomic_bool *cancel = nullptr) const;
    const PlanetDefinition &Planet() const
    {
        return planet;
    }
    PlanetGenerator WithSeed(std::uint64_t seed) const;
    PlanetGenerator WithCityCores(const CityCorePlan &cores) const;
    PlanetGenerator WithLayoutRevision(unsigned revision) const;
    static PlanetGenerator Erma(const std::vector<StoryAnchor> &anchors, GenerationSettings settings = {});

  private:
    PlanetDefinition planet;
    std::vector<RegionDefinition> definitions;
    std::vector<FixedRegionPlacement> fixed;
    std::vector<StoryAnchor> anchors;
    GenerationSettings settings;
    std::shared_ptr<const CityCorePlan> cityCores;
    unsigned layoutRevision = GeneratedPlanet::CurrentLayoutRevision;
};
// ============================================================================
// PlanetProfiles — reproducible presets; only Erma owns the existing story actors
// ============================================================================
class PlanetProfiles
{
  public:
    static const std::vector<PlanetDefinition> &All();
    static const PlanetDefinition *Find(std::string_view id);
    static bool Supported(const PlanetDefinition &planet);
    static PlanetGenerator Generator(const PlanetDefinition &planet,
                                     const std::vector<StoryAnchor> &ermaAnchors = {});
};
} // namespace world
