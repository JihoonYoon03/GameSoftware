#pragma once
#include "WorldGeneration.h"
#include <functional>
#include <map>
#include <unordered_map>

namespace world
{
// Resource-independent forms. Only the renderer resolves these to shared imported models.
enum class ContentForm : std::uint8_t
{
    Habitat,
    Terrace,
    Workshop,
    Dome,
    Spire,
    TwinBridge,
    Arcology,
    Transit,
    Courtyard,
    Shelter,
    Cargo,
    Relay,
    Solar,
    WaterTank,
    Conveyor,
    Monolith,
    Arch,
    Building,
    Scenery,
    Console,
    Breaker,
    Beacon,
    TransitMesh,
    Aircraft,
    Generator,
    Table,
    Lantern,
    Salvage,
    Reeds,
    Rock,
    Vehicle,
    MeasuredBuilding
};
enum class ContentUse : std::uint8_t
{
    Housing,
    Industry,
    Services,
    Administration,
    Expedition,
    Mining,
    Salvage,
    Archaeology
};
struct SurfaceStructure
{
    std::string id, regionId;
    std::string assetName;
    ContentForm form = ContentForm::Habitat;
    ContentUse use = ContentUse::Housing;
    TangentFrame frame;
    Vector3d sizeMeters;
    double yaw = 0, foundationMeters = 0;
    std::uint64_t appearance = 0;
    bool solid = true;
    std::uint16_t variant = 0;
    struct Palette
    {
        std::array<float, 4> body, accent, emission;
    };
    std::optional<Palette> palette;
    double BaseClearanceMeters() const;
    double FoundationTopMeters() const;
    bool Contains(const SurfacePoint &point, double planetRadius, double clearance = 0) const;
};
enum class StreetKind : std::uint8_t
{
    Surface,
    RingRoad,
    Taper,
    Bridge,
    Elevated,
    ElevatedRamp,
    Underpass,
    UnderpassRamp,
    PedestrianPlaza
};
enum class IntersectionControl : std::uint8_t
{
    Unsignalized,
    Yield,
    Roundabout,
    Signalized,
    GradeSeparated
};
enum class DistrictZone : std::uint8_t
{
    CivicCore,
    CommercialTransit,
    ResidentialHigh,
    ResidentialLow,
    IndustrialLogistics,
    Spaceport
};
struct SurfaceStreet
{
    std::vector<SurfacePoint> points;
    double widthMeters = 6, sidewalkMeters = 0;
    unsigned lanes = 2;
    StreetKind kind = StreetKind::Surface;
    double startWidthMeters = 0; // Nonzero on Taper segments: smoothly tapers startWidth -> widthMeters.
    double elevationOffsetMeters = 0; // +8.4 elevated viaduct, -5.4 underpass, 0 surface.
    bool hasMedian = false;
    bool hasLeftPocket = false;
};
struct SurfaceIntersection
{
    std::string id, regionId;
    SurfacePoint center;
    TangentFrame frame;
    IntersectionControl control = IntersectionControl::Unsignalized;
    double radiusMeters = 8.;
    double islandRadiusMeters = 0.; // > 0 on Roundabout (central traffic island)
    unsigned maxLanes = 2;
    unsigned lanesX = 2; // Carriageway lanes along local X (mainAxisYaw).
    unsigned lanesY = 2; // Carriageway lanes along local Y (mainAxisYaw + pi/2).
    unsigned arms = 2;
    double mainAxisYaw = 0.;
    int missingArm = -1;
    std::array<double, 4> approachWidths{}; // Full carriageway widths in crossing-frame arm order.
    std::array<double, 4> approachPortMeters{}; // Distance from the junction centre to the connected road end.
    std::array<double, 4> approachSidewalkMeters{};
    std::array<double, 4> approachSegmentMeters{}; // Adjacent segment length for consistent straight-road paint spacing.
    std::array<double, 4> approachDeckAltitudes{}; // Connected road deck height in world metres.
    double cycleSeconds = 56.;
    double greenWaveOffsetSeconds = 0.;
    bool hasAllWalk = false;
    bool elevatedOverhead = false;
    bool underpassBelow = false;
};
struct ContentCellKey
{
    std::size_t region = 0;
    std::int64_t x = 0, y = 0;
    bool operator<(const ContentCellKey &other) const;
    bool operator==(const ContentCellKey &other) const;
};
struct ContentCell
{
    ContentCellKey key;
    std::vector<SurfaceStructure> structures;
    std::vector<SurfaceStreet> streets;
    std::vector<SurfaceIntersection> intersections;
};
struct SurfaceContentPatch
{
    std::vector<SurfaceStructure> structures;
    std::vector<SurfaceStreet> streets;
    std::vector<SurfaceIntersection> intersections;
};
struct CoreLot
{
    std::string id;
    std::string assetName;
    ContentForm form = ContentForm::Building;
    ContentUse use = ContentUse::Housing;
    Vector3d positionMeters, sizeMeters;
    double yaw = 0;
    std::uint16_t variant = 0;
    bool solid = true;
    std::optional<SurfaceStructure::Palette> palette;
};
struct CoreRoad
{
    std::uint32_t from = 0, to = 0;
    Vector3d start, end;
    unsigned lanes = 2;
};
struct CoreApproach
{
    std::uint32_t from = 0;
    std::int64_t cellX = 0, cellY = 0;
    Vector3d join;
    std::vector<Vector3d> points;
};
struct CoreAccess
{
    Vector3d authored, resolved;
    std::string lot;
};
struct CityCore
{
    std::string regionId;
    double radiusMeters = 260;
    double elevationMeters = 0;
    std::vector<CoreLot> lots;
    std::vector<CoreRoad> roads;
    std::vector<CoreAccess> access;
    std::map<std::string, Vector3d, std::less<>> resolvedLots;
    // Prepared on the world worker, then published immutable with its terrain/region plan.
    std::vector<CoreApproach> approaches;
    std::map<std::pair<std::int64_t, std::int64_t>, ContentCell> cells;
};
// ============================================================================
// CityCorePlan — authored city/field blocks placed in generated region frames, with real street joins
// ============================================================================
class CityCorePlan
{
  public:
    std::vector<CityCore> cities;
    const CityCore *Find(std::string_view region) const;
    void Validate() const;
    void Prepare(GeneratedPlanet &planet, const std::atomic_bool *cancel = nullptr);
    void ResolveLandmarks(const GeneratedPlanet &planet);
    bool Reserved(const GeneratedPlanet &planet, const GeneratedRegion &region, Vector3d position,
                  double clearance) const;
    std::uint64_t Digest() const;
};
struct UrbanTrafficRoute
{
    std::string suffix;
    unsigned fromNode = 0, toNode = 0;
    std::vector<SurfacePoint> points;
    unsigned lanes = 4;
    double roundaboutFrom = 0, roundaboutTo = 0;
};
struct SettlementGridInfo
{
    std::int64_t ringCell = 0;
    double halfX = 0., halfY = 0.;
    std::array<Vector3d, 4> cardinalPortals{};
};
// ============================================================================
// ContentLayout — seeded, bounded neighbourhoods; no GL, assets, quests or visit state
// ============================================================================
class ContentLayout
{
  public:
    static constexpr unsigned Revision = GeneratedPlanet::CurrentLayoutRevision;
    static bool SupportsRevision(unsigned revision)
    {
        return revision >= GeneratedPlanet::LegacyLayoutRevision &&
               revision <= GeneratedPlanet::CurrentLayoutRevision;
    }
    static SettlementGridInfo SettlementGrid(const GeneratedPlanet &planet, const GeneratedRegion &region);
    static bool InsideSettlementGrid(const GeneratedPlanet &planet, const GeneratedRegion &region,
                                     const SurfacePoint &point, double marginMeters = 0.);
    static std::vector<ContentCellKey> Near(const GeneratedPlanet &planet, const SurfacePoint &point,
                                            double radiusMeters);
    static ContentCell Generate(const GeneratedPlanet &planet, ContentCellKey key,
                                const std::atomic_bool *cancel = nullptr);
    // Canonical centre ownership for objects; street fragments own their midpoint's chunk.
    static SurfaceContentPatch Publish(const GeneratedPlanet &planet, const ChunkKey &key,
                                       double radiusMeters, const std::atomic_bool &cancel);
    // CQ-04B (Rev 5+): Paved Ring Road and major arterial routes matching ContentLayout::Generate.
    static std::vector<UrbanTrafficRoute> TrafficRoutes(const GeneratedPlanet &planet, std::size_t regionIndex);
    static std::vector<SurfaceStreet> NearbyStreets(const GeneratedPlanet &planet, const SurfacePoint &point,
                                                     double radius, std::vector<SurfaceIntersection> &junctions);
    static const char *UseName(ContentUse use);
};
// ============================================================================
// ContentCollision — bounded local cache; collision never depends on a render chunk arriving
// ============================================================================
struct ContentCellKeyHash
{
    std::size_t operator()(const ContentCellKey &key) const noexcept
    {
        std::size_t h = key.region * 11400714819323198485ULL;
        h ^= std::size_t(key.x) + 0x9e3779b97f4a7c15ULL + (h << 6) + (h >> 2);
        h ^= std::size_t(key.y) + 0x9e3779b97f4a7c15ULL + (h << 6) + (h >> 2);
        return h;
    }
};
class ContentCollision
{
  public:
    static constexpr std::size_t MaximumCells = 64;
    using StructureFilter = std::function<bool(const GeneratedPlanet &, const SurfaceStructure &)>;
    void SetStructureFilter(StructureFilter filter)
    {
        structureFilter = std::move(filter);
        Clear();
    }
    bool Blocked(const GeneratedPlanet &planet, const SurfacePoint &point, double clearance,
                 bool heightAware = false, double verticalClearance = -1);
    void Clear();
    std::size_t CachedCells() const
    {
        return cells.size();
    }
    // Main-thread views, valid until the next collision query/cache clear.
    std::vector<const SurfaceStructure *> Structures() const;

  private:
    struct RegionMeta
    {
        SurfacePoint center;
        TangentFrame frame;
        double reach = 100;
        std::uint64_t seed = 0;
        double width = 96, depth = 96, yaw = 0;
        double offsetX = 0, offsetY = 0;
        double warpA = 0, warpB = 0, warpScale = .13, cellDiag = 0;
        bool surface = true;
    };
    struct SpatialItem
    {
        std::size_t index = 0;
        double cx = 0, cy = 0, bound = 0;
    };
    struct Entry
    {
        ContentCell cell;
        std::uint64_t touched = 0;
        bool hasGrid = false;
        double minX = 0, minY = 0, invBucket = 1. / 16.;
        int gridW = 0, gridH = 0;
        std::vector<SpatialItem> items;
        std::vector<std::uint32_t> bucketOffsets;
        std::vector<std::uint32_t> bucketItems;
    };
    struct CandidateKey
    {
        ContentCellKey key;
        double localX = 0, localY = 0;
    };
    void BuildRegionCache(const GeneratedPlanet &planet);
    void BuildCellGrid(const GeneratedPlanet &planet, Entry &entry) const;
    std::unordered_map<ContentCellKey, Entry, ContentCellKeyHash> cells;
    std::vector<RegionMeta> regionMeta;
    std::vector<CandidateKey> scratchKeys;
    std::vector<std::uint32_t> visitMarks;
    std::uint32_t visitStamp = 0;
    std::optional<PlanetDefinition> owner;
    const GeneratedPlanet *ownerPlan = nullptr;
    std::uint64_t clock = 0;
    StructureFilter structureFilter;
};
} // namespace world
