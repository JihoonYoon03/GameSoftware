#pragma once
#include "Game.h"
#include "Weapon.h"
#include "WorldContent.h"
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

namespace game
{

// ============================================================================
// MineQuest — ordered prologue state
// ============================================================================
enum class MineQuestStage
{
    ShowRecord,
    CheckCityRelay,
    TravelToMine,
    BypassPower,
    InvestigateSignal,
    InvestigateGlyph,
    CollectCoordinates,
    ReturnToHalo,
    Complete
};

class MineQuest
{
    friend class tutorial::SaveArchive;

  public:
    MineQuestStage GetStage() const;
    std::optional<tutorial::Vector2> InvestigationTarget() const;
    bool Advance(MineQuestStage expected);
    bool BeginJourney();
    bool IsRiaJoined() const;
    bool IsPowerBypassed() const;
    bool AreCoordinatesFound() const;
    const char *GetObjective() const;
    const char *GetRiaDialogue() const;

  private:
    MineQuestStage stage = MineQuestStage::ShowRecord;
    bool riaJoined = false;
};
// ============================================================================
// Mine data
// ============================================================================
constexpr int kMapSize = 128;
constexpr int kEnemyPopulation = 120;
constexpr float kSafeAreaRadius = 4.f;
constexpr float kEnemySpawnRadius = 7.f;
constexpr int kEnemyMaxHealth = 48;
constexpr int kExperiencePerKill = 20;
constexpr tutorial::Vector2 kMineEntry = {8.5f, 9.5f};
constexpr tutorial::Vector2 kPowerBypass = {51.5f, 49.5f};
constexpr tutorial::Vector2 kRuinSignal = {95.5f, 93.5f};
constexpr tutorial::Vector2 kObserverGlyph = {103.5f, 93.5f};
constexpr tutorial::Vector2 kCoordinateTerminal = {105.5f, 103.5f};
constexpr int kMineGateX = kMapSize / 2;
constexpr int kMineGateY = 58;
constexpr float kScannerRange = 42.f;
constexpr float kScannerDuration = 2.8f;
constexpr float kScannerSpeed = kScannerRange / kScannerDuration;
constexpr float kScannerContactSeconds = 5.f;

enum class Tile
{
    Wall,
    Floor,
    Water
};
enum class ItemKind
{
    RecoveryKit,
    Salvage
};
struct PlayerStats
{
    static constexpr int kMaximumCredits = 9999999;
    int experience = 0;
    int level = 1;
    int maxHealth = 100;
    int health = 100;
    int attack = 18;
    int defense = 2;
    int recoveryKits = 3;
    int salvage = 0;
    int credits = 500;
};
enum class MineEnemyKind
{
    Crawler,
    Spitter,
    ArmoredBrute,
    RuinElite,
    RuinBoss
};

enum class MineAttackPhase { Idle, ChargeWindup, Charge, EnergyWindup, EnergyBurst, Volley, Absorb, Recovery };
constexpr int kRuinEliteHealth = 288;
constexpr int kRuinBossHealth = kRuinEliteHealth * 5;
constexpr int kSalvageDropAmount = 2;
enum class MineNodeKind
{
    IronVein,
    PrismCrystal,
    SupplyCrate
};
struct MineResourceNode
{
    tutorial::Vector2 position = {};
    MineNodeKind kind = MineNodeKind::IronVein;
    bool harvested = false;
    int richYield = 2;
    unsigned seed = 0;
    int failures = 0;
    float failedAt = -10.f;
};
struct MineResourcePing
{
    tutorial::Vector2 position = {};
    MineNodeKind kind = MineNodeKind::IronVein;
    bool isElite = false;
    float secondsRemaining = 0;
};
struct Enemy
{
    tutorial::Vector2 position;
    int health = kEnemyMaxHealth;
    float attackCooldown = 0;
    float respawnSeconds = 0;
    tutorial::MovementFacing facing;
    tutorial::Vector2 target = {};
    ai::ThreatMemory threat;
    ai::TeamState teamwork;
    ai::Decision decision = ai::Decision::Routine;
    std::vector<tutorial::Vector2> searchRoute;
    size_t searchWaypoint = 0;
    float searchCooldown = 0;
    MineEnemyKind kind = MineEnemyKind::Crawler;
    int maxHealth = kEnemyMaxHealth;
    float fireCooldown = 0;
    int sector = 0;
    // Transient pattern state. Save/load restarts a warned attack from a safe recovery.
    MineAttackPhase phase = MineAttackPhase::Idle;
    float patternSeconds = 0, patternCooldown = 3.f;
    tutorial::Vector2 patternOrigin = {}, patternTarget = {};
    std::array<tutorial::Vector2, 3> safeZones{};
    int patternCycle = 0, comboRemaining = 0, absorbedEnergy = 0;
    bool enraged = false;
    MineAttackPhase previousVisualPhase = MineAttackPhase::Idle;
    float phaseAge = 0, previousPhaseAge = 0;
    float awakenedAt = -10.f, enragedAt = -10.f, defeatedAt = -10.f, firedAt = -10.f;
};
struct Drop
{
    tutorial::Vector2 position;
    ItemKind kind;
    std::uint64_t actorId = 0;
};
struct Bullet
{
    tutorial::Vector2 position;
    tutorial::Vector2 direction;
    float speed;
    float remaining;
    int damage;
    bool playerOwned = true;
    bool companionOwned = false;
    float elevation =
        0; // Surface civic projectiles only; local mine/frontier adapters keep their own height.
    bool enemyOwned = false;
    bool guardianVolley = false;
};
struct Tracer
{
    tutorial::Vector2 start;
    tutorial::Vector2 end;
    float remaining = .12f;
    bool npcOwned = false;
    float elevation = 0;
    bool guardianVolley = false, impact = false;
};
struct MineLight
{
    tutorial::Vector2 position;
    float radius;
    bool needsPower = false;
};
struct RescueGroup
{
    tutorial::Vector2 position;
    bool combatants = false;
    bool rescued = false;
};
using NpcCombatState = combat::NpcCombatState;
struct MineCompanion
{
    tutorial::Vector2 position = kMineEntry;
    std::vector<tutorial::Vector2> route;
    size_t routeIndex = 0;
    float navigationCooldown = 0;
    tutorial::MovementFacing facing;
    NpcCombatState combat;
};
struct RescueNpc
{
    std::uint64_t id;
    size_t group;
    tutorial::Vector2 position;
    bool evacuating = false;
    float walkedDistance = 0;
    float outsideSeconds = 0;
    size_t routeIndex = 0;
    std::vector<tutorial::Vector2> route;
    tutorial::MovementFacing facing;
    models::Gender gender = models::Gender::Male;
    models::HairStyle hair = models::HairStyle::SidePart;
    NpcCombatState combat;
    float navigationRetrySeconds = 0; // Transient retry budget for an interrupted evacuation route.
};
struct ScannerContact
{
    float angle;
    float distance;
    size_t group;
    tutorial::Vector2 position = {};
    float secondsRemaining = 0;
};
struct MineState
{
    bool active = false;
    bool generated = false;
    bool powerBypassed = false, signalRecorded = false, glyphRecorded = false, coordinatesRecorded = false;
    std::uint64_t mapRevision = 0;
    std::uint32_t seed = 0;
    MineQuest quest;
    PlayerStats player;
    combat::PlayerLoadout loadout;
    combat::Pistol pistol;
    combat::PulseCarbine carbine;
    std::vector<Tile> tiles;
    std::vector<std::uint8_t> explored;
    std::vector<int> reachableCells;
    std::vector<int> navigationDistances;
    std::vector<Enemy> enemies;
    std::vector<Drop> drops;
    std::vector<Bullet> bullets;
    std::vector<Tracer> tracers;
    std::vector<MineLight> lights;
    std::vector<RescueGroup> rescueGroups;
    std::vector<RescueNpc> survivors;
    std::vector<ScannerContact> scannerContacts;
    tutorial::Vector2 entry = kMineEntry;
    tutorial::Vector2 riaPosition = {9.5f, 10.5f};
    std::vector<tutorial::Vector2> riaRoute;
    size_t riaRouteIndex = 0;
    float riaNavigationCooldown = 0;
    float riaMovement = 0;
    tutorial::MovementFacing riaFacing;
    NpcCombatState riaCombat;
    MineCompanion kain; // Projection of PlanetParty; not a second persistent actor.
    float invulnerability = 0;
    float navigationCooldown = 0;
    float scannerSeconds = 0;
    float scannerCooldown = 0;
    tutorial::Vector2 scannerOrigin = {};
    float scannerRadius = 0;
    float muzzleFlash = 0;
    float meleeSeconds = 0;
    int kills = 0;
    int rescuedPeople = 0;
    int returnedPeople = 0;
    unsigned int totalEnemyDeaths = 0;
    std::uint64_t nextDropActorId = 1;
    std::vector<MineResourceNode> resourceNodes;
    std::vector<MineResourcePing> resourcePings;
    int huntStreak = 0;
    float huntStreakTimer = 0;
    int elitesDefeated = 0;
    int veinsHarvested = 0;
    bool bossAwakened = false, bossDefeated = false;
};

// ============================================================================
// Level — shared lifecycle
// ============================================================================

class Level
{
  public:
    Level() = default;
    Level(const Level &) = delete;
    Level &operator=(const Level &) = delete;
    virtual ~Level() = default;
    virtual void Enter(bool debugEntry = false) = 0;
    virtual void Reset() = 0;
    virtual void Update(float deltaSeconds) = 0;
    virtual bool IsActive() const = 0;
    virtual bool UsesWalkingControls() const
    {
        return true;
    }
};
class MineLevel;

// ============================================================================
// MineMap
// ============================================================================
class MineMap
{
  public:
    explicit MineMap(MineLevel &level);
    bool IsGateCell(int x, int y);
    bool IsWalkable(int x, int y);
    bool IsBlocked(tutorial::Vector2 position);
    bool HasLineOfSight(tutorial::Vector2 from, tutorial::Vector2 to);
    std::vector<tutorial::Vector2> FindRoute(tutorial::Vector2 from, tutorial::Vector2 to);
    void UpdateNavigation();
    void Generate(std::uint32_t seed);
    void Reveal(tutorial::Vector2 position);
    bool IsExplored(tutorial::Vector2 position) const;

  private:
    MineLevel &level;
    MineState &state;
    void Carve(int x, int y);
    void Room(int left, int top, int right, int bottom);
    std::vector<int> Distances(tutorial::Vector2 destination, bool ignoreGate = false);
};

// ============================================================================
// MineCombat
// ============================================================================
class MineCombat
{
  public:
    explicit MineCombat(MineLevel &level);
    void UpdateEnemies(float deltaSeconds);
    void Attack();
    void Melee();
    void Reload();
    bool DamageEnemy(size_t index, int damage, bool playerCredit = true);
    void UpdateNpcs(float deltaSeconds);
    void Update(float deltaSeconds);

  private:
    MineLevel &level;
    MineState &state;
    void MoveEnemy(Enemy &enemy, float deltaSeconds, tutorial::Vector2 target, bool playerTarget);
    void UpdateBullets(float deltaSeconds);
    void AdvanceBullet(Bullet &bullet, float movement);
    void ShareThreats();
    bool UpdatePattern(Enemy &enemy, float deltaSeconds);
    void PatternDamage(tutorial::Vector2 from, tutorial::Vector2 to, float radius, int damage,
                       const Enemy *safeZones = nullptr);
    bool FriendlyFireBlocked(tutorial::Vector2 from, tutorial::Vector2 target,
                             const NpcCombatState &shooter) const;
};

// ============================================================================
// MineRescue
// ============================================================================
class MineRescue
{
  public:
    explicit MineRescue(MineLevel &level);
    void Update(float deltaSeconds);
    void Scan();
    bool TryInteract();

  private:
    MineLevel &level;
    MineState &state;
    void UpdateScanner(float deltaSeconds);
    std::array<bool, 2> UpdateSupport(float deltaSeconds);
    float WalkRoute(tutorial::Vector2 &position, const std::vector<tutorial::Vector2> &route, size_t &index,
                    float amount, tutorial::MovementFacing &facing, float deltaSeconds);
};

// ============================================================================
// MineLighting
// ============================================================================
class MineLighting
{
  public:
    explicit MineLighting(MineLevel &level);
    float FlashlightAngle() const;
    float At(tutorial::Vector2 position);

  private:
    MineLevel &level;
    MineState &state;
    bool LightPath(tutorial::Vector2 from, tutorial::Vector2 to);
    float RadialLight(tutorial::Vector2 from, tutorial::Vector2 to, float radius);
};

// ============================================================================
// MineLevel : Level — investigation and feature orchestration
// ============================================================================
class MineLevel final : public Level
{
  public:
    MineLevel();
    MineState &GetState();
    MineMap &Map();
    MineCombat &Combat();
    MineRescue &Rescue();
    MineLighting &Lighting();
    void Update(float deltaSeconds) override;
    bool IsNear(tutorial::Vector2 position);
    bool IsActive() const override;
    static int ExperienceForLevel(int level);
    void AddExperience(int amount);
    void Enter(bool debugEntry = false) override;
    void Leave();
    void Reset() override;
    void Restart();
    float GetAimAngle();
    static tutorial::Vector2 GetAimDirection(float angle);
    void Interact();
    void InteractInteractive();
    bool HarvestResourceNode(size_t index, bool perfect);
    void AlertNearbyEnemies(tutorial::Vector2 origin, float radius);
    void ResourceFailure(size_t index);
    void AwakenRuinBoss();
    void RuinDialogue(const std::string &event, std::vector<tutorial::DialogueLine> lines);
    std::string NearbyResourceLabel() const;
    bool PowerAvailable() const;
    bool CanBypassPower() const;
    void SyncInvestigation();
    void UseRecoveryKit();

  private:
    friend class MineMap;
    friend class MineCombat;
    friend class MineRescue;
    MineState state;
    MineMap map;
    MineCombat combat;
    MineRescue rescue;
    MineLighting lighting;
    std::uint64_t generationRevision = 0;
    static tutorial::Vector2 Project(tutorial::Vector2 position, float height = 0);
    static void ClearInput();
};

// ============================================================================
// ChapterOneLevel : Level — Light of the Frontier, three freely ordered sites
// ============================================================================
constexpr int kFrontierWidth = 48, kFrontierHeight = 44;
constexpr tutorial::Vector2 kFrontierEntry = {5.5f, 5.5f};
enum class FrontierTile
{
    Grass,
    Sand,
    Road,
    Canal,
    Foundation
};
enum class ChapterAction
{
    Exit,
    Generator,
    IsolateLine,
    PortableLight,
    Kain,
    Receiver,
    SurveyOne,
    SurveyTwo,
    SurveyThree,
    Escort,
    Vehicle,
    TradeProof,
    Scrappers,
    Ledger,
    DetailLedger,
    ConvoySupply,
    Mission,
    RiaTalk,
    KainTalk,
    CompareRecords
};
struct ChapterInteraction
{
    ChapterAction action;
    tutorial::Vector2 position;
    const char *label;
};
struct FrontierPerson
{
    tutorial::Vector2 position = {};
    tutorial::MovementFacing facing;
    NpcCombatState combat;
    std::vector<tutorial::Vector2> route;
    size_t waypoint = 0;
    bool arrived = false;
    float departureDelay = 0;
    tutorial::BodyImpact impact;
};
enum class ChapterTeam
{
    Player,
    Companion,
    Scrapper
};
struct ChapterProjectile
{
    Bullet shot;
    ChapterTeam team;
};
enum class FrontierThreatKind
{
    RogueDrone,
    ConvoyRaider,
    EscortAmbusher
};
struct FrontierThreat
{
    tutorial::Vector2 position = {};
    tutorial::Vector2 anchor = {};
    int health = 40;
    int maxHealth = 40;
    FrontierThreatKind kind = FrontierThreatKind::RogueDrone;
    float fireCooldown = 0;
    float patrolPhase = 0;
    bool active = false;
    float yaw = 0;
    bool walking = false;
    float muzzleFlash = 0;
    float attackedAt = -10.f, damagedAt = -10.f;
};
struct RaiderTransport
{
    tutorial::Vector2 position = {};
    tutorial::Vector2 stopPosition = {};
    std::vector<tutorial::Vector2> waypoints;
    size_t waypointIndex = 0;
    float yaw = 0;
    float speed = 0;
    float throttle = 1.f;
    models::VehicleType vehicleType = models::VehicleType::Hauler;
    bool active = false;
    bool dismounted = false;
    std::vector<FrontierThreat> passengers;
};
struct ChapterOneState
{
    bool unlocked = false, active = false, generated = false;
    unsigned observedRecords = 0;
    bool convoyEvacuated = false, convoyRewardClaimed = false;
    bool generatorInspected = false, generatorRestored = false, portableLightRepaired = false;
    bool convoyBriefed = false, receiverInspected = false, escortStarted = false, convoyRescued = false;
    int surveyMarkers = 0;
    bool kainJoined = false, vehicleRepaired = false, tradeProofFound = false;
    bool hostile = false, negotiated = false, ledgerFound = false, detailLedgerFound = false;
    bool comparisonStarted = false, recordsCompared = false, waterwayUnlocked = false;
    float comparisonSeconds = 0, invulnerability = 0, muzzleFlash = 0, meleeSeconds = 0;
    bool mapVisible = true;
    std::vector<FrontierTile> tiles;
    std::vector<std::uint8_t> surfaceObstacles; // NPC navigation only; player uses actual mesh bounds.
    std::vector<tutorial::Building> structures;
    std::vector<FrontierPerson> survivors, scrappers;
    FrontierPerson ria, kain;
    std::vector<ChapterProjectile> bullets;
    std::vector<Tracer> tracers;
    std::vector<FrontierThreat> frontierThreats;
    std::vector<RaiderTransport> raiderTransports;
    bool convoyAmbushTriggered = false;
    bool convoyWave2Spawned = false;
    bool convoyAmbushCleared = false;
    bool surveyScoutsSpawned = false;
    bool escortAmbushSpawned = false;
    bool escortAmbush2Spawned = false;
    bool distressFlareNoticed = false;
    float generatorArcPhase = 0;
    float hazardShockCooldown = 0;
};
class ChapterOneLevel;
// ============================================================================
// FrontierSurface — one authored outdoor site in the planet frame; CPU gameplay observes local metres
// ============================================================================
class FrontierSurface
{
  public:
    explicit FrontierSurface(ChapterOneLevel &owner);
    world::CityCore Describe();
    void Refresh();
    void Update(float dt);
    void Observe(const std::function<void()> &operation);
    bool Observing() const
    {
        return observing;
    }
    bool Blocked(tutorial::Vector2 surfacePosition, bool driving = false) const;
    tutorial::Vector2 Local(tutorial::Vector2 surfacePosition) const;
    world::SurfacePoint Point(tutorial::Vector2 authored) const;
    std::optional<tutorial::Vector2> Project(tutorial::Vector2 authored, double distance = 140) const;
    float Yaw(float authoredYaw) const;

  private:
    ChapterOneLevel &level;
    bool observing = false;
};
// ============================================================================
// FrontierMap — connected outdoor terrain and route planning
// ============================================================================
class FrontierMap
{
  public:
    explicit FrontierMap(ChapterOneLevel &owner);
    void Generate();
    bool IsBlocked(tutorial::Vector2 position) const;
    bool HasLineOfSight(tutorial::Vector2 from, tutorial::Vector2 to) const;
    std::vector<tutorial::Vector2> FindRoute(tutorial::Vector2 from, tutorial::Vector2 to) const;

  private:
    ChapterOneState &state;
    bool IsWalkable(int x, int y) const;
};
// ============================================================================
// FrontierCombat — firearms, faction hits and combat recovery
// ============================================================================
class FrontierCombat
{
  public:
    explicit FrontierCombat(ChapterOneLevel &owner);
    void Attack();
    void Melee();
    void Update(float deltaSeconds);

  private:
    ChapterOneLevel &level;
    ChapterOneState &state;
    void Advance(ChapterProjectile &projectile, float distance);
    void Fire(FrontierPerson &person, tutorial::Vector2 target, ChapterTeam team);
    bool FriendlyFireBlocked(const FrontierPerson &shooter, tutorial::Vector2 target, ChapterTeam team) const;
};
// ============================================================================
// FrontierParty — companions, escorted survivors and departing scrappers
// ============================================================================
class FrontierParty
{
  public:
    explicit FrontierParty(ChapterOneLevel &owner);
    void Update(float deltaSeconds);

  private:
    ChapterOneLevel &level;
    ChapterOneState &state;
    bool Move(FrontierPerson &person, float amount, float deltaSeconds);
    std::array<bool, 2> UpdateSupport(float deltaSeconds);
};
// ============================================================================
// ChapterOneLevel : Level — quest progression and field/hub lifecycle
// ============================================================================
class ChapterOneLevel final : public Level
{
  public:
    ChapterOneLevel();
    ChapterOneState &GetState();
    const ChapterOneState &GetState() const
    {
        return state;
    }
    FrontierSurface &Surface()
    {
        return surface;
    }
    const FrontierSurface &Surface() const
    {
        return surface;
    }
    void PrepareSurface();
    void SyncEvidence();
    void CommitConvoy();
    bool IsAvailable() const;
    bool IsActive() const override;
    bool Unlock();
    void Enter(bool debugEntry = false) override;
    void Leave();
    void Reset() override;
    void Update(float deltaSeconds) override;
    void Interact();
    void InteractInteractive();
    void InteractHub();
    int ActiveThreatsNear(tutorial::Vector2 center, float radius) const;
    bool IsBlocked(tutorial::Vector2 position) const;
    bool HasLineOfSight(tutorial::Vector2 from, tutorial::Vector2 to) const;
    std::vector<tutorial::Vector2> FindRoute(tutorial::Vector2 from, tutorial::Vector2 to) const;
    std::vector<ChapterInteraction> Interactions() const;
    static bool IsOptionalConversation(ChapterAction action);
    bool CompanionAvailable(tutorial::CompanionId companion) const;
    bool NearestInteraction(ChapterInteraction &result) const;
    int CompletedSites() const;
    const char *Objective() const;
    float GetAimAngle() const;
    void Attack();
    void Melee();

  private:
    ChapterOneState state;
    FrontierMap map;
    FrontierCombat combat;
    FrontierParty party;
    FrontierSurface surface;
    bool RelayClear() const;
};

// ============================================================================
// GameLevels — lifetime and polymorphic active-level access
// ============================================================================
class GameLevels
{
  public:
    static MineLevel &Mine();
    static ChapterOneLevel &Chapter();
    static bool IsCombatActive();
    static float AimAngle();
    static float FireAngle();
    static float MuzzleFlash();
    static Level *Active();
    static void Reset();
    static void PrepareTestEntry(tutorial::TestStage stage);

  private:
    static GameLevels &Get();
    MineLevel mine;
    ChapterOneLevel chapter;
};

} // namespace game
