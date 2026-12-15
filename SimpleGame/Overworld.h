#pragma once
#include "Game.h"
#include "WorldGeneration.h"
#include <array>
#include <cstdint>
#include <map>
#include <functional>
#include <memory>
#include <string_view>
#include <vector>

namespace tutorial
{
// ============================================================================
// PlanetParty — one physical actor per companion; levels only borrow a local projection
// ============================================================================
enum class CompanionId : std::uint8_t
{
    Ria,
    Kain
};
enum class CompanionPlace : std::uint8_t
{
    Surface,
    Mine,
    Frontier
};
struct PlanetCompanion
{
    bool joined = false;
    CompanionPlace place = CompanionPlace::Surface;
    world::SurfacePoint position;
    world::Vector3d heading = {0, 1, 0};
    combat::NpcCombatState combat;
    std::optional<world::SurfacePoint> threatPosition;
    bool walking = false;
    MovementFacing motion;
};
struct PlanetPartyState
{
    std::string worldKey;
    std::array<PlanetCompanion, 2> members;
};
class PlanetParty
{
  public:
    explicit PlanetParty(PlanetPartyState state = {});
    void Bind(std::shared_ptr<const world::GeneratedPlanet> planet);
    const PlanetPartyState &State() const
    {
        return state;
    }
    bool Joined(CompanionId id) const;
    bool Owns(CompanionId id, CompanionPlace place) const;
    bool Damage(CompanionId id, int amount, bool playerOwned);
    void RecoverAll();
    void Defend(CompanionId id, float yaw, std::uint64_t targetId = 0, bool blocked = false);
    // Capture before changing scene ownership; publish only to the current owner's adapter.
    void Capture();
    void Publish();
    void Update(float seconds);
    InteractionTarget Nearby(float *distance = nullptr) const;
    bool Blocked(const world::SurfacePoint &point, double clearance, int except = -1) const;
    std::array<bool, 2> NearbyTravelers() const;
    void Arrive(const std::array<bool, 2> &travelers);
    static void Validate(const PlanetPartyState &state, const world::PlanetDefinition &planet);

  private:
    void Join();
    world::SurfacePoint MinePoint(Vector2 local) const;
    Vector2 MineLocal(const world::SurfacePoint &point) const;
    world::TangentFrame Frame(CompanionPlace place) const;
    void ChangeOwner(size_t index, CompanionPlace place, const world::SurfacePoint &position);
    bool Clear(const world::SurfacePoint &point, int except, bool leavingAircraft = false) const;
    PlanetPartyState state;
    std::shared_ptr<const world::GeneratedPlanet> planet;
    std::array<float, 2> routeCooldown = {};
};

struct CityInfo
{
    const char *id;
    const char *name;
    Vector2 center;
    const char *mood;
    const char *rumor;
    world::SettlementTier tier = world::SettlementTier::District;
};

// ============================================================================
// RoadNetwork — shared geometry for road surfaces, lanes, clearance and the map
// ============================================================================
struct RoadJunction
{
    Vector2 position;
    float radius = 3;
    std::vector<int> outgoing;
    float altitude = 0;
};
struct RoadSegment
{
    int from, to, lanes; // Total lanes in both directions: 2, 4 or 6.
    float speedLimit;
};
struct TrafficLane
{
    int road, from, to, slot;
    Vector2 start, end, direction;
    float length, speedLimit;
};
struct AirCorridor
{
    Vector2 start, control, end;
    float altitude; // World units, independent of the ground road graph.
};
enum class TrafficTurn
{
    Straight,
    Left,
    Right
};
class RoadNetwork
{
  public:
    static constexpr float kLaneWidth = 1.5f; // Transit kit: 3 m per lane, never stretched.
    static const RoadNetwork &Get();
    std::vector<RoadJunction> junctions;
    std::vector<RoadSegment> roads;
    std::vector<TrafficLane> lanes;
    std::vector<AirCorridor> airCorridors;
    bool Contains(Vector2 position, float margin = 0) const;
    bool ContainsFootprint(Vector2 position, float margin = 0) const;
    bool ContainsSurface(Vector2 position, float height, float margin = 0) const;
    Vector2 LanePosition(int lane, float distance) const;
    float RoadElevation(int road, float fraction) const;
    float DriveElevation(Vector2 position, float previousHeight) const;
    bool CanTurn(int lane, TrafficTurn turn) const;
    static Vector2 RightOf(Vector2 direction);
    bool IsSignalized(int junction) const;
    int SignalAxis(int lane, int junction = -1) const;

  private:
    RoadNetwork();
    struct Cell
    {
        std::vector<int> roads, junctions;
    };
    std::map<std::pair<int, int>, Cell> cells;
};

// ============================================================================
// TrafficSystem — local population, protected turns, crossings and collisions
// ============================================================================
enum class TrafficLight
{
    Red,
    Amber,
    Green
};
enum class SignalPhase
{
    MainThrough,
    MainAmber,
    MainClear,
    MainLeft,
    MainLeftAmber,
    MainLeftClear,
    SideThrough,
    SideAmber,
    SideClear,
    SideLeft,
    SideLeftAmber,
    SideLeftClear,
    Walk,
    WalkClear
};
struct JunctionSignal
{
    SignalPhase phase = SignalPhase::MainThrough;
    float elapsed = 0;
    unsigned int walkCycle = 0;
};
// Wreck state is derived from the existing health, altitude and age fields.
class VehicleWreck
{
  public:
    static constexpr float CityCleanupSeconds = 12, WorldCleanupSeconds = 20;
    static constexpr float FadeStartSeconds = 57, RetireSeconds = 60;
    static bool ShouldRetire(float age, bool hidden, bool grounded, float hiddenSeconds);
    static float Opacity(float age, bool grounded);
    static const char *Phase(int health, float age, bool grounded);
    static models::Palette Appearance(float opacity);
    static double Fall(double altitude, float &fallSpeed, double floorHeight, double gravity, float dt);
};
struct TrafficVehicle
{
    std::uint64_t id = 0;
    int lane = 0, nextLane = -1;
    float distance = 0, speed = 0, turnDistance = -1, turnLength = 1;
    TrafficTurn turn = TrafficTurn::Straight;
    Vector2 position = {}, previousPosition = {};
    float yaw = 0, previousYaw = 0;
    float pitch = 0, roll = 0, previousSpeed = 0;
    Vector2 knockVelocity = {};
    float knockYawSpeed = 0.f;
    float stoppedSeconds = 0;
    bool yieldingRight = false;
    int reservedFrom = -1, reservedTo = -1;
    int health = 140;
    bool occupied = true;
    float wreckSeconds = 0, impactCooldown = 0, hitFlash = 0;
    std::uint64_t globalId = 0; // Nonzero only while borrowing a PlanetTraffic actor.
    bool departed = false;      // A same-frame ownership transfer, never saved as a second car.
};
class TrafficSystem
{
    friend class SaveArchive;
    friend class PlanetTraffic;

  public:
    static constexpr size_t kVehicleLimit = 112;
    static constexpr float kDespawnDistance = 155;
    void Reset();
    void SetCityFilter(int city);
    static bool CoreLane(int lane, int city);
    void Update(GameState &world, float deltaSeconds);
    // A hidden city retains routes/reservations; only temporary states and wreck lifetime advance.
    size_t AdvanceDormant(float deltaSeconds);
    const std::vector<TrafficVehicle> &Vehicles() const
    {
        return vehicles;
    }
    const std::vector<JunctionSignal> &Signals() const
    {
        return signals;
    }
    Vector2 RenderPosition(size_t index) const;
    float RenderYaw(size_t index) const;
    float RenderElevation(size_t index) const;
    static float VehicleMass(std::uint64_t id)
    {
        return (id % 4) == 3 ? 2400.f : 1450.f;
    }
    bool DamageVehicle(std::uint64_t id, int damage, bool playerOwned = true);
    void StopForImpact(std::uint64_t id);
    void ApplyImpulse(std::uint64_t id, Vector2 impulseVel, float yawImpulse = 0.f, float pitchKick = 0.f,
                      float rollKick = 0.f);
    TrafficLight Light(int lane, TrafficTurn turn) const;
    bool PedestrianGreen(int junction, int road = -1) const;
    bool PedestrianFlashing(int junction, int road = -1) const;
    unsigned int PedestrianGroups(int junction) const;
    int CrossingRoad(int junction, Vector2 position) const;
    bool HasRightTurnSignal(int lane) const;
    bool CanStartCrossing(int junction, float travelSeconds, int road = -1) const;
    float PhaseDuration(int junction) const;
    bool CrossingOccupied(const GameState &world, int junction) const;
    int NearbyCrossing(Vector2 position) const;
    static bool OutsideView(Vector2 position, Vector2 camera, float padding = 180, float altitude = 0);
    static bool SweptHit(Vector2 from, Vector2 to, float yaw, Vector2 pedestrian, float padding = .25f);

  private:
    void Step(GameState &world, float deltaSeconds);
    void Populate(const GameState &world);
    void ChooseExit(TrafficVehicle &vehicle);
    bool Allows(int lane, TrafficTurn turn) const;
    unsigned int Random();
    std::vector<TrafficVehicle> vehicles;
    std::vector<JunctionSignal> signals;
    unsigned int randomState = 0x71b39a5u;
    std::uint64_t nextId = 0;
    float accumulator = 0, spawnTimer = 0, impactCooldown = 0;
    int cityFilter = -1;
};

// ============================================================================
// AirTraffic — independent, continuous routes; model animation does not move Actors
// ============================================================================
struct AircraftActor
{
    std::uint64_t id = 0;
    int route = 0, direction = 1;
    models::AircraftType type = models::AircraftType::Courier;
    bool alternate = false;
    float parameter = 0, speed = 20, altitude = 12, yaw = 0, bank = 0;
    Vector2 position = {};
    int health = 180;
    bool occupied = true;
    float wreckSeconds = 0, fallSpeed = 0;
};
class AirTraffic
{
    friend class SaveArchive;

  public:
    static constexpr size_t kAircraftLimit = 24;
    void Reset();
    void Update(const GameState &world, float deltaSeconds);
    const std::vector<AircraftActor> &Aircraft() const
    {
        return aircraft;
    }
    bool DamageAircraft(std::uint64_t id, int damage, bool playerOwned = true);
    static bool Contains(const AircraftActor &craft, models::Point point);
    static Vector2 Position(int route, float parameter);
    static Vector2 Tangent(int route, float parameter);
    // Includes both the banked hull and the renderer's projected, blurred ground shadow.
    static bool OutsideVisibleFootprint(const AircraftActor &craft, Vector2 camera, float padding = 40,
                                        float groundElevation = 0);

  private:
    std::vector<AircraftActor> aircraft;
    unsigned int randomState = 0x85ab32u;
    std::uint64_t nextId = 0;
    float spawnTimer = 0;
};

// ============================================================================
// IntersectionSignalController — CQ-04B procedural city 4-phase signal controller
// (concurrent walk, actuated left-turn, Green Wave offset, flashing walk, preemption)
// ============================================================================
struct ProceduralSignalState
{
    TrafficLight mainThrough = TrafficLight::Green;
    TrafficLight mainLeft = TrafficLight::Red;
    TrafficLight sideThrough = TrafficLight::Red;
    TrafficLight sideLeft = TrafficLight::Red;
    bool mainWalkGreen = false;
    bool mainWalkFlashing = false;
    bool sideWalkGreen = false;
    bool sideWalkFlashing = false;
    bool rightTurnBlockedMain = false;
    bool rightTurnBlockedSide = false;
    bool emergencyPreempted = false;
    double cycleSeconds = 54.;
};
class IntersectionSignalController
{
  public:
    static ProceduralSignalState Evaluate(const world::SurfaceIntersection &intersection,
                                          double worldTimeSeconds, bool mainLeftDemand = true,
                                          bool sideLeftDemand = true, bool pedestrianDemand = true,
                                          int emergencyAxis = -1);
    static TrafficLight ApproachLight(const world::SurfaceIntersection &intersection, double approachYaw,
                                      TrafficTurn turn, double worldTimeSeconds, int emergencyAxis = -1);
};
// ============================================================================
// PlanetTraffic — bounded spherical traffic, independent of city-local coordinates and render chunks
// ============================================================================
struct PlanetTrafficActor
{
    std::uint64_t id = 0;
    std::string routeId;
    bool airborne = false, occupied = true, collisionReady = true;
    int direction = 1, health = 140;
    double distanceMeters = 0, speedMeters = 0, altitudeMeters = 0;
    world::SurfacePoint position;
    world::Vector3d heading = {0, 1, 0};
    float bank = 0, pitch = 0, wreckSeconds = 0, fallSpeed = 0, farSeconds = 0;
    double previousSpeedMeters = 0;
    Vector2 knockVelocity = {};
    float knockYawSpeed = 0.f;
    int city = -1;
    std::uint64_t cityVehicle = 0;
    // Junction paths are transient. A save captures the actor on its assigned lane.
    std::string incomingRoute;
    int incomingDirection = 1;
    std::string bypassRoute;
    double bypassOffset = 0., incomingOffset = 0., stalledSeconds = 0.;
};
struct PlanetTrafficLink
{
    std::uint64_t actor = 0, vehicle = 0;
    int city = -1;
};
struct PlanetTrafficState
{
    std::string worldKey;
    std::uint64_t manifestDigest = 0, nextId = 1;
    unsigned randomState = 1;
    float spawnSeconds = 0;
    std::vector<PlanetTrafficActor> actors;
};
struct PlanetTrafficRoute
{
    std::string id;
    unsigned from = 0, to = 0;
    bool airborne = false;
    std::vector<world::SurfacePoint> points;
    std::vector<double> distances, capDots;
    std::vector<world::Vector3d> caps;
    double lengthMeters = 0;
    int portalCity = -1, lane = -1;
    bool entry = false; // City portals are directed; regional roads remain bidirectional.
    double roundaboutFrom = 0, roundaboutTo = 0;
};
class PlanetTraffic
{
  public:
    static constexpr size_t GroundLimit = 64, AirLimit = 24;
    static constexpr double DetailedMeters = 240, RetireMeters = 4000;
    static constexpr unsigned Revision = 1;
    static constexpr size_t CityLimit = 8;
    explicit PlanetTraffic(PlanetTrafficState state = {});
    void Bind(std::shared_ptr<const world::GeneratedPlanet> planet);
    static void MigrateLanes(PlanetTrafficState &state, std::shared_ptr<const world::GeneratedPlanet> planet);
    void Update(GameState &state, const world::SurfaceSession &session, float deltaSeconds, bool exterior);
    const PlanetTrafficState &State() const
    {
        return state;
    }
    PlanetTrafficState CaptureState() const;
    const std::vector<PlanetTrafficRoute> &Routes() const
    {
        return *routes;
    }
    const PlanetTrafficRoute *Find(std::string_view id) const;
    static void Validate(const PlanetTrafficState &state, const world::PlanetDefinition &planet,
                         std::uint64_t digest);
    world::SurfacePoint Position(const PlanetTrafficRoute &route, double distance, int direction) const;
    bool Blocked(const world::SurfacePoint &point, double clearanceMeters) const;
    std::optional<double> NearestGroundDistance(const world::SurfacePoint &origin, double rangeMeters) const;
    bool CommandeerNearest(const world::SurfacePoint &origin, double rangeMeters,
                           world::SurfacePoint &outPos, world::Vector3d &outHeading, int &outHealth,
                           bool &outOccupied, std::uint64_t *outActorId = nullptr,
                           const std::function<bool(const PlanetTrafficActor &)> &canBoard = {});
    static float VehicleMass(std::uint64_t id, bool airborne)
    {
        return airborne ? 3600.f : ((id % 4) == 3 ? 2400.f : 1450.f);
    }
    bool Damage(std::uint64_t id, int amount, bool playerOwned = false);
    void ApplyImpulse(std::uint64_t id, Vector2 localImpulseMetersPerSec, float yawImpulse, float pitchKick,
                      float rollKick, const world::SurfaceSession &session);
    bool PushByPlayerVehicle(const world::SurfaceSession &session, Vector2 playerLocalPos, Vector2 &playerVelocity,
                             float playerMassKg, float playerRadiusUnits, float dt);
    bool Contains(const PlanetTrafficActor &actor, const world::SurfacePoint &point,
                  double padding = 0) const;
    bool Outside(const PlanetTrafficActor &actor, const GameState &world,
                 const world::SurfaceSession &session, float padding = 240) const;
    bool Depart(int city, TrafficVehicle &vehicle);
    void SyncCity(int city, const TrafficSystem &traffic, const world::SurfaceSession &session);
    void SyncDamage(const TrafficVehicle &vehicle);
    std::vector<PlanetTrafficLink> Links() const;

  private:
    struct JunctionPath
    {
        world::TangentFrame frame;
        std::array<world::Vector3d, 4> control, exitControl;
        double ringRadius = 0., ringStart = 0., ringSweep = 0., ringHeight = 0.;
        double entering = 0., leaving = 0.;
        world::Vector3d shoulderOffset{};
        TrafficTurn turn = TrafficTurn::Straight;
        world::Vector3d Sample(double t) const;
        bool Conflicts(const JunctionPath &other, double radius) const;
    };
    const PlanetTrafficRoute *NextRoad(const PlanetTrafficRoute &route, int direction, std::uint64_t actor) const;
    JunctionPath Connect(const PlanetTrafficRoute &from, int forward, const PlanetTrafficRoute &to, int onward,
                         double offset = 0.) const;
    bool BypassClear(const PlanetTrafficActor &actor, const PlanetTrafficRoute &from,
                     const PlanetTrafficRoute &exit, int onward, const JunctionPath &path,
                     const GameState &world, const world::SurfaceSession &session) const;
    void BindLayout(std::shared_ptr<const world::GeneratedPlanet> planet, bool leftTraffic);
    bool leftTraffic = false;
    unsigned Random();
    void Advance(PlanetTrafficActor &actor, float seconds, const GameState &world,
                 const world::SurfaceSession &session, bool exterior);
    void Populate(const GameState &world, const world::SurfaceSession &session);
    bool InsideCore(const world::SurfacePoint &point) const;
    bool Arrive(PlanetTrafficActor &actor, const PlanetTrafficRoute &route,
                const world::SurfaceSession &session);
    PlanetTrafficState state;
    std::shared_ptr<const world::GeneratedPlanet> planet;
    std::shared_ptr<const std::vector<PlanetTrafficRoute>> routes =
        std::make_shared<const std::vector<PlanetTrafficRoute>>();
    std::map<std::string, size_t, std::less<>> routeIndex;
    std::map<unsigned, std::vector<size_t>> groundConnections;
    std::array<std::string, 5> exits;
    world::ContentCollision populateCollision;
};

// ============================================================================
// PlanetCommunity — persistent procedural settlement hubs, residents and optional local work
// ============================================================================
struct CommunityResident
{
    std::string id;
    std::uint64_t appearance = 0;
    std::array<world::SurfacePoint, 2> path;
    std::array<world::SurfacePoint, 2> homePath{}; // Immutable sidewalk segment for safe routing (transient).
    bool hasHomePath = false;
    world::SurfacePoint position;
    world::Vector3d heading = {0, 1, 0};
    double distanceMeters = 0;
    float speed = 0, fearSeconds = 0, hitFlash = 0, corpseSeconds = 0, stuckSeconds = 0;
    int direction = 1, health = 100;
    MovementFacing motion;
    ai::ThreatMemory threat;
    std::optional<world::SurfacePoint> lastThreat;
    float perceptionCooldown = 0;
    bool hostile = false;
    float attackCooldown = 0;
    // Transient individual daily-life state machine (never alters save layout).
    enum class Mood : std::uint8_t
    {
        Stroll = 0,
        Commute,
        Jog,
        Inspect,
        Rest,
        PeerChat,
        Observe
    };
    Mood mood = Mood::Stroll;
    float moodTimer = 6.f;
    float speechTimer = 0.f;
    float socialCooldown = 5.f;
    int chatPartner = -1;
    std::string ambientLine;
    BodyImpact impact;
};
struct CommunitySite
{
    std::string regionId;
    world::SurfacePoint contact, target;
    unsigned task = 0; // 0 offered, 1 accepted, 2 measured, 3 paid. Never advances the main story.
    std::vector<CommunityResident> residents;
    // Transient cached sidewalk graph for multi-block corner turning & crosswalk routing (unserialized).
    std::vector<std::array<world::SurfacePoint, 2>> sidewalkLegs;
};
// ============================================================================
// CommunityTaskProgress — validated local activity transitions; paid state owns one-time rewards
// ============================================================================
class CommunityTaskProgress
{
  public:
    static constexpr unsigned Offered = 0, Accepted = 1, Measured = 2, Paid = 3;
    static constexpr int RewardCredits = 100;
    enum class SubmitResult
    {
        Granted,
        NotReady,
        AlreadyPaid,
        WalletFull
    };
    static bool IsActive(const CommunitySite &site);
    static bool Accept(CommunitySite &site);
    static bool Cancel(CommunitySite &site);
    static bool Measure(CommunitySite &site);
    static SubmitResult Submit(CommunitySite &site, int &credits);

  private:
    static bool Change(CommunitySite &site, unsigned expected, unsigned next);
};

struct EjectedDriver
{
    enum class Reaction
    {
        Flee,
        MeleeRetaliate,
        ArmedRetaliate
    };
    std::uint64_t id = 0;
    std::uint64_t appearance = 0;
    Reaction reaction = Reaction::Flee;
    bool armedOutfit = false;
    world::SurfacePoint position;
    world::Vector3d heading = {0, 1, 0};
    float speed = 0, hitFlash = 0, corpseSeconds = 0, lifetimeSeconds = 0;
    float attackCooldown = 0, meleeSeconds = 0, muzzleFlash = 0;
    int health = 80;
    MovementFacing motion;
    BodyImpact impact;
};
struct PlanetCommunityState
{
    std::string worldKey;
    std::vector<CommunitySite> sites;
};
class PlanetCommunity
{
  public:
    static constexpr size_t SiteLimit = 512, ResidentsPerSite = 54, ActiveLimit = 216;
    static constexpr double WakeMeters = 350, DetailedMeters = 180;
    static size_t TargetResidents(const world::GeneratedRegion &region);
    explicit PlanetCommunity(PlanetCommunityState state = {});
    void Bind(std::shared_ptr<const world::GeneratedPlanet> planet);
    static void Validate(const PlanetCommunityState &state, const world::PlanetDefinition &planet);
    void Update(float deltaSeconds, bool exterior);
    const PlanetCommunityState &State() const
    {
        return state;
    }
    void SpawnEjectedDriver(const world::SurfacePoint &position, const world::Vector3d &heading,
                            std::uint64_t seed, EjectedDriver::Reaction reaction);
    const std::vector<EjectedDriver> &TransientDrivers() const
    {
        return transientDrivers;
    }
    bool DamageDriver(std::uint64_t id, int damage, bool playerOwned, Vector2 impulse = {});
    bool Blocked(const world::SurfacePoint &point, double clearance, bool includePeople = true) const;
    bool Damage(const std::string &id, int damage, bool playerOwned, Vector2 impulse = {});
    bool Hit(const world::SurfacePoint &point, int damage, bool playerOwned, bool companionOwned = false,
             Vector2 impulse = {});
    InteractionTarget Nearby(float *legacyDistance = nullptr) const;
    const char *Label() const;
    void Interact();
    std::vector<std::string> Journal() const;
    static const char *TaskName(const CommunitySite &site);
    static const char *ZoneTaskName(const CommunitySite &site, const world::GeneratedPlanet *planet);

  private:
    bool Populate(const world::GeneratedRegion &region);
    CommunityResident *Find(const std::string &id);
    struct Contact
    {
        size_t site = 0, resident = 0;
        int kind = 0;
        double distance = 0;
    };
    std::optional<Contact> Nearest() const;
    PlanetCommunityState state;
    std::shared_ptr<const world::GeneratedPlanet> planet;
    std::set<std::string> saturatedRegions;
    std::vector<EjectedDriver> transientDrivers;
    std::uint64_t nextDriverId = 1;
    float prepareSeconds = 0;
};

// ============================================================================
// WorldScenery — imported props and their rotated physical footprints
// ============================================================================
struct SceneryProp
{
    const models::Model *model = nullptr;
    models::SceneryType type = models::SceneryType::Count; // Count identifies a parked aircraft.
    Vector2 position = {}, minimum = {}, maximum = {};
    float yaw = 0, elevation = 0;
    bool solid = true;
};
class WorldScenery
{
  public:
    void Generate(const GameState &world);
    std::uint64_t Revision() const;
    const std::vector<SceneryProp> &Props() const
    {
        return props;
    }
    bool IsBlocked(Vector2 position, float clearance = .2f) const;

  private:
    bool Place(const GameState &world, const models::Model &model, models::SceneryType type, Vector2 position,
               float yaw = 0, bool solid = true);
    std::vector<SceneryProp> props;
    std::map<std::pair<int, int>, std::vector<size_t>> solidCells;
    std::uint64_t revision = 0;
};

// Connected outdoor world. Bike travel never changes the active scene or map.
class Overworld
{
  public:
    static constexpr int kCityCount = 5;
    static constexpr int kPopulationPerCity = 20;
    static constexpr int ResidentPopulation(int city)
    {
        return kPopulationPerCity - (city == 0 ? 2 : 0); // Ria and Mara are separate landmarks.
    }
    static constexpr int ResidentPopulation()
    {
        int count = 0;
        for (int city = 0; city < kCityCount; ++city)
        {
            count += ResidentPopulation(city);
        }
        return count;
    }
    static constexpr int kKainResidentSlot = kPopulationPerCity - 3;
    static constexpr float kBikeCruiseSpeed = 7.5f;
    static constexpr float kBikeBoostSpeed = 12.8f;
    static constexpr float kBikeReverseSpeed = .65f;
    static constexpr Vector2 kMineEntrance = {128, 18};
    static const std::array<CityInfo, kCityCount> &Cities();
    static const std::vector<world::StoryAnchor> &StoryAnchors();
    // Lazy read-only plan. Streaming activates this in CQ-01C; legacy gameplay stays unchanged.
    static const world::GeneratedPlanet &PlanetPlan();
    static int CityAt(Vector2 position);
    static bool IsRoad(int x, int y);
    static TrafficSystem &Traffic();
    static AirTraffic &Flights();
    static WorldScenery &Scenery();
    static void Populate(GameState &state);
    static void UpdateBike(GameState &state, float deltaSeconds);
    static void ToggleBike(GameState &state);
    static models::Palette BikePalette();
};
// ============================================================================
// CitySimulation — distance policy shared by update, culling and monitoring; no catch-up debt
// ============================================================================
enum class CitySimulationBand
{
    Dormant,
    Retained,
    Detailed
};
struct CitySimulationStatus
{
    CitySimulationBand band = CitySimulationBand::Dormant;
    double distanceMeters = 0;
    std::uint64_t detailedTicks = 0;
    double passiveSeconds = 0;
};
class CitySimulation
{
  public:
    static constexpr double EnterMeters = 420, LeaveMeters = 500, RetainMeters = 900;
    static constexpr int PathBudget = 2;
    static CitySimulationBand Select(double distanceMeters, CitySimulationBand previous, bool exterior);
    static const char *Name(CitySimulationBand band);
    static void AdvanceDormant(Resident &resident, float deltaSeconds);
};
// ============================================================================
// PlanetCities — main-thread city actors in persistent local frames, with bounded distance tiers
// ============================================================================
class PlanetCities
{
    friend class SaveArchive;

  public:
    PlanetCities();
    static world::CityCorePlan Describe(const GameState &state);
    void Update(GameState &state, const world::SurfaceSession &session, float dt);
    int ActiveCity() const
    {
        return activeCity;
    }
    TrafficSystem *ActiveTraffic();
    int ObservedCity() const
    {
        return observedCity;
    }
    bool Observing() const
    {
        return observedCity >= 0;
    }
    bool PlayerObserved() const
    {
        return Observing() && observedCity == activeCity;
    }
    const CitySimulationStatus &Status(int city) const
    {
        return simulation.at(size_t(city));
    }
    int RemainingPathBudget() const
    {
        return remainingPathBudget;
    }
    // Only observation coordinates rotate; a completed player contact correction is mapped back.
    void Observe(GameState &state, const world::SurfaceSession &session, int city,
                 const std::function<void()> &operation);
    const TrafficSystem &Traffic(int city) const
    {
        return traffic.at(size_t(city));
    }
    TrafficSystem &Traffic(int city)
    {
        return traffic.at(size_t(city));
    }
    std::optional<world::SurfacePoint> Point(const world::SurfaceSession &session, int city,
                                             Vector2 legacy) const;
    std::optional<Vector2> Local(const world::SurfaceSession &session, int city, Vector2 legacy) const;
    float Yaw(const world::SurfaceSession &session, int city, float legacyYaw) const;
    InteractionTarget Nearby(const GameState &state, const world::SurfaceSession &session,
                             float *nearestDistance = nullptr) const;
    bool Occupied(const GameState &state, const world::SurfaceSession &session, Vector2 local,
                  int cityOverride = -1, bool includePeople = true) const;
    bool OccupiedAt(const GameState &state, const world::SurfaceSession &session,
                    const world::SurfacePoint &point, int cityOverride = -1, bool includePeople = true,
                    const world::SurfacePoint *escapeFrom = nullptr) const;

  private:
    int activeCity = -1;
    int observedCity = -1, remainingPathBudget = CitySimulation::PathBudget;
    std::array<CitySimulationStatus, Overworld::kCityCount> simulation;
    std::array<TrafficSystem, Overworld::kCityCount> traffic;
};
} // namespace tutorial
