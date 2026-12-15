#pragma once
#include "Drawing.h"
#include "Game.h"
#include "ModelLibrary.h"
#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace tutorial
{
class SaveArchive;
}

namespace story
{
using tutorial::ColorRGBA;
using tutorial::Vector2;

enum class CityPhase : int
{
    Normal = 0,
    Uneasy,
    Evacuation,
    Recovery,
    Count
};

enum class RiaStatus : int
{
    Available = 0,
    Injured,
    Missing,
    Count
};

enum class KainChoice : int
{
    None = 0,
    Understand,
    Criticize,
    FocusPresent,
    Count
};

enum class EvacuationPriority : int
{
    None = 0,
    ShelterPower,
    SignalRecords,
    Count
};

enum class SurvivorStatus : int
{
    Inside = 0,
    Crossing,
    Received,
    Count
};

enum class NereusChannelChoice : int
{
    None = 0,
    CloseChannel,
    KeepEcho,
    Count
};

enum class SagaEnding : int
{
    None = 0,
    SilentRoutes,   // END-01 (S95) 침묵의 항로
    OpenRecord,     // END-02 (S96) 열린 기록
    NamelessAnchor, // END-03 (S97) 이름 없는 기준점
    BeyondBoundary, // END-04 (S98) 경계 너머
    Count
};

enum class OperationZone : int
{
    None = 0,
    Waterway,        // Part 1 Act 2 (S20-S23)
    CutoffFacility,  // Part 1 Act 3 (S30)
    HaloEvacuation,  // Part 1 Act 3 (S31-S33)
    OuterControl,    // Part 1 Act 3 (S34)
    GateInterior,    // Part 1 Act 3-4 (S35-S41) [Standalone Interior]
    GateCore,        // Part 1 Act 4 (S42-S43) [Standalone Interior]
    BrinaHarbor,     // Part 2 Ch 2-1 (S60-S63) on Nereus
    N4HaloReef,      // Part 2 Ch 2-2 (S64-S67) on Nereus
    N4SubmergedCore, // Part 2 Ch 2-3..4 (S68-S74) [Standalone Interior]
    SolisPort,       // Part 3 Ch 3-1 (S80-S83) on Arka
    UnnamedN00,      // Part 3 Ch 3-2 (S84-S87) on Arka
    N00OriginDome,   // Part 3 Ch 3-3..4 (S88-S98) [Standalone Interior]
    Count
};

enum class OpEnemyKind : int
{
    ObservatoryDrone = 0,
    ObservatoryGuard,
    RuinStalker,
    VoidSentinel,
    CoreCoupling, // Environmental gate core structural coupling (NOT a cosmic entity)
    Count
};

enum class OpNodeKind : int
{
    ReturnGate = 0,
    // Act 2: Waterway & Companion Side Quests
    WaterwayBeacon,
    DistortionPylon,
    SurveySensorArray,
    SurveyTerminal,
    OldCampRollCall,
    RelaySwitch,
    VeilVaultTerminal,
    SideEmergencyGrid,
    SideMissingBelongings,
    // Act 3: Cutoff Facility
    CutoffActuator,
    MainPowerBreaker,
    // Act 3: Halo Evacuation
    EvacDebrisBarricade,
    ClosedHouseSideAlley,
    BackupWarehouseClue,
    BackupPowerConsole,
    // Act 3: Outer Control
    OuterControlPrep,
    GateThresholdPortal,
    // Act 3-4: Gate Interior
    ProofMarker,
    ProofRadio,
    ProofScanner,
    BoundaryTestConsole,
    SurvivorExtract,
    AdvanceToCore,
    // Act 4: Gate Core
    CoreControlPoint,
    CoreReturnLine,
    // Epilogue interactive recovery
    EpilogueRecoveryNode,
    // Part 2 (Chapter 2: Nereus, S60-S74)
    BrinaArrival,
    TidalBuoyRepair,
    SubseaCableScan,
    HaloReefInspect,
    DuplicateLampCheck,
    OrinMeet,
    N4BulkheadPortal,
    N4VoiceTerminal,
    N4SyncOverride,
    N4OrinLockdown,
    // Part 3 (Chapter 3: Arka, S80-S98)
    SolisPortInspect,
    VeraControlMeet,
    ArkaDescentShuttle,
    UnnamedArchive,
    N00AnchorTerminal,
    N00DomePortal,
    N00OrinConfront,
    N00EndingConsole,
    // Companion Personal Quests (§11.3)
    PersonalKainRollCall,
    PersonalSeraLighthouse,
    PersonalOrinFootnotes,
    PersonalVera47Ships,
    Count
};

struct OpEnemy
{
    int id = 0;
    OpEnemyKind kind = OpEnemyKind::ObservatoryDrone;
    Vector2 position = {};
    Vector2 home = {};
    float yaw = 0.f;
    float radius = .46f;
    int health = 65;
    int maxHealth = 65;
    float fireCooldown = .8f;
    float alertSeconds = 0.f;
    float hitFlash = 0.f;
    float attackedAt = -10.f;
    float damagedAt = -10.f;
    int couplingIndex = -1;
    bool active = true;
    bool walking = false;
    float disruptedSeconds = 0.f;
    tutorial::BodyImpact impact;
};

struct OpNpc
{
    std::string id;
    std::string name;
    models::CharacterType type = models::CharacterType::Civilian;
    models::Gender gender = models::Gender::Female;
    models::HairStyle hair = models::HairStyle::Bob;
    ColorRGBA coat = {.42f, .52f, .58f, 1.f};
    Vector2 position = {};
    Vector2 target = {};
    float yaw = 0.f;
    float fireCooldown = 0.f;
    int survivorIndex = -1; // 0..2 for fixed expedition survivors
    bool isCompanion = false;
    bool escorting = false;
    bool visible = true;
    bool walking = false;
    std::vector<Vector2> exitRoute;
    size_t nextWaypoint = 0;
    bool routePlanned = false;
};

struct OpNode
{
    OpNodeKind kind = OpNodeKind::ReturnGate;
    int index = 0;
    Vector2 position = {};
    float radius = 1.65f;
    std::string label;
    ColorRGBA glow = {.32f, .92f, .96f, 1.f};
    bool completed = false;
    bool visible = true;
};

struct OpObstacle
{
    Vector2 min = {};
    Vector2 max = {};
    float height = 2.6f;
    ColorRGBA color = {.26f, .31f, .36f, 1.f};
    ColorRGBA accent = {.22f, .64f, .72f, 1.f};
    bool blocksSight = true;
    models::SceneryType scenery = models::SceneryType::Count;
};

struct OpAnomaly
{
    Vector2 position = {};
    float radius = 3.2f;
    float yaw = 0.f;
    bool monolith = false; // Observer monolith turns only when outside player view cone
    bool stabilized = false;
};

struct OpBullet
{
    Vector2 position = {};
    Vector2 velocity = {};
    float life = 0.f;
    int damage = 14;
    bool playerOwned = true;
};

struct OpTracer
{
    Vector2 from = {};
    Vector2 to = {};
    ColorRGBA color = {1.f, .86f, .54f, 1.f};
    float life = 0.f;
};

// Persistent story progression across Acts 2, 3, 4 & Epilogue (serialized in Save Schema 15).
// Chapter 2/3 checkpoints travel with the party. Clock, detection and partial holds
// are local to a visit and never grant credit for an unfinished action.
enum class SagaTask { None, Drift, Bearings, Pumps, Manifests, Constellation, Escort };

struct SagaProgress
{
    unsigned floats = 0;
    unsigned bearings = 0;
    Vector2 firstBearing{};
    unsigned pumps = 0;
    unsigned manifests = 0;
    bool detected = false;
    bool HasManifestPair() const { return manifests && (manifests & (manifests - 1u)); }
    unsigned glyphs = 0;
    unsigned legs = 0;
    std::array<unsigned, 6> defeated{}; // Per-zone authored enemy IDs, starting at 1.
};

struct SagaRuntime
{
    float clock = 0.f, hold = 0.f, exposure = 0.f, quiet = 0.f, hint = 0.f;
    float travel = 0.f, lost = 0.f;
    int focus = -1, lastGlyph = -1;
    bool alert = false, surgeHit = false;
};

struct FieldSite
{
    Vector2 point;
    const char *name;
    float radius;
    bool complete = false;
};

struct StoryArcState
{
    SagaProgress saga;
    SagaRuntime field;
    CityPhase cityPhase = CityPhase::Normal;
    RiaStatus riaStatus = RiaStatus::Available;
    KainChoice kainChoice = KainChoice::None;
    EvacuationPriority evacPriority = EvacuationPriority::None;

    // Act 2 (MQ02A-D, S20-S25) + Companion Side Quests
    bool returnBeaconPlaced = false;
    int stabilizedPylons = 0;
    unsigned stabilizedPylonMask = 0;
    bool surveySensorsInspected = false;
    bool surveyStationInvestigated = false;
    bool oldCampInvestigated = false;
    bool kainRetreatRevealed = false;
    int relaySwitchesRestored = 0;
    unsigned restoredRelayMask = 0;
    bool veilHypothesisFound = false;
    bool observatoryDocsFound = false;
    bool sideEmergencyGridReady = false;
    bool sideMissingBelongingsDelivered = false;
    bool chapter2Reported = false;
    bool chapter3Committed = false;

    // Act 3 (MQ03A-D, S30-S36)
    int cutoffRelaysDisabled = 0;
    unsigned disabledCutoffMask = 0;
    bool cutoffEchoTriggered = false;
    bool evacRouteSecured = false;
    bool evacSideRescueDone = false;
    bool evacCommsConnected = false;
    bool haloEvacuationComplete = false;
    bool outerControlChecked = false;
    bool gateEntryReached = false;
    bool proofMarkerRead = false;
    bool proofLiveQuestion = false;
    bool proofInstrumentGap = false;
    bool missingExpeditionConfirmedAlive = false;
    bool boundaryTestDone = false;
    bool chapter3Complete = false;

    // Act 4 (MQ04A-C, S40-S44)
    std::array<SurvivorStatus, 3> survivors = {SurvivorStatus::Inside, SurvivorStatus::Inside,
                                               SurvivorStatus::Inside};
    bool allSurvivorsReceived = false;
    std::array<bool, 2> controlPointsDisabled = {false, false};
    int couplingsDestroyed = 0;
    bool coreStopped = false;
    bool returnConfirmed = false;
    bool sectorLossTriggered = false;
    bool safetyLineChecked = false;
    bool supportLogsRecovered = false;
    bool missingFiled = false;
    bool chapter4Complete = false;

    // Epilogue (MQE01-02, S50-S52)
    bool epilogueShelterVisited = false;
    bool epilogueClinicVisited = false;
    bool epilogueWorkshopVisited = false;
    bool epilogueRecoveryTaskDone = false;
    bool shelterLampOn = true;
    bool epilogueDaySkipped = false;
    bool nereusSignalReceived = false;

    // Part 2 — Chapter 2 《물 위의 메아리》 (Nereus, S60-S74)
    bool ch2BrinaArrived = false;
    bool ch2BuoyRepaired = false;
    bool ch2CableScanned = false;
    bool ch2SeraJoined = false;
    bool ch2HaloReefFound = false;
    bool ch2LampSerialChecked = false;
    bool ch2OrinJoined = false;
    bool ch2N4VoiceVerified = false;
    bool ch2HardlinersDefeated = false;
    NereusChannelChoice ch2ChannelChoice = NereusChannelChoice::None;
    bool ch2OrinDefected = false;
    bool chapter2NereusComplete = false;

    // Part 3 — Chapter 3 《관측되지 않는 자리》 (Arka / Solis / The Unnamed / N-00, S80-S98, END-01..04)
    bool ch3SolisArrived = false;
    bool ch3PortInfiltrated = false;
    bool ch3VeraJoined = false;
    bool ch3UnnamedDescended = false;
    bool ch3ArchiveDecoded = false;
    bool ch3AnchorVoiceTriggered = false;
    bool ch3OrinConfronted = false;
    bool ch3SkyClimaxSeen = false;
    SagaEnding sagaEnding = SagaEnding::None;
    bool chapter3ArkaComplete = false;

    // Companion Personal Quests (§11.3)
    bool personalKainRollCallDone = false;
    bool personalSeraLighthouseDone = false;
    bool personalOrinFootnotesDone = false;
    bool personalVera47ShipsDone = false;

    // Active zone & live tactical runtime (not required in base archive; zone rebuilt on load)
    OperationZone activeZone = OperationZone::None;
    OperationZone resumeZone = OperationZone::None;
    Vector2 worldSize = {52.f, 44.f};
    Vector2 playerStart = {6.f, 22.f};
    float invulnerability = 0.f;
    float muzzleFlash = 0.f;
    float meleeSeconds = 0.f;
    float scannerCooldown = 0.f;
    float scannerPulseRadius = 0.f;
    Vector2 scannerOrigin = {};
    static constexpr float kPulsePeriod = 4.8f;
    bool PulseActive() const;
    Vector2 PulseCenter() const
    {
        return activeZone == OperationZone::GateCore ? Vector2{34.f, 22.f} : Vector2{27.f, 21.f};
    }
    float PulseWarning() const
    {
        return evacPriority == EvacuationPriority::SignalRecords ? 2.6f : 1.2f;
    }
    bool CanCounterPulse() const
    {
        return PulseActive() && scannerCooldown <= 0.f && kPulsePeriod - pulseWaveTimer <= 1.2f;
    }
    float pulseWaveTimer = 0.f;
    float pulseWaveRadius = 0.f;
    bool backupWarehouseRevealed = false;
    int warehouseCluesFound = 0;
    float epilogueTransitionSeconds = 0.f;

    std::vector<OpObstacle> obstacles;
    std::vector<OpNode> nodes;
    std::vector<OpEnemy> enemies;
    std::vector<OpNpc> npcs;
    std::vector<OpAnomaly> anomalies;
    std::vector<OpBullet> bullets;
    std::vector<OpTracer> tracers;

    bool IsDefaultClean() const;
};

// ============================================================================
// StoryArc — Chapter 1 full arc (Acts 2, 3, 4 & Epilogue) gameplay & narrative controller
// ============================================================================
class StoryArc
{
    friend class tutorial::SaveArchive;

  public:
    static StoryArc &Get();

    StoryArcState &State()
    {
        return state;
    }
    const StoryArcState &State() const
    {
        return state;
    }

    void Reset();
    bool IsActive() const
    {
        return state.activeZone != OperationZone::None;
    }
    static bool IsOutdoorZone(OperationZone zone)
    {
        return zone == OperationZone::Waterway || zone == OperationZone::CutoffFacility ||
               zone == OperationZone::HaloEvacuation || zone == OperationZone::OuterControl ||
               zone == OperationZone::BrinaHarbor || zone == OperationZone::N4HaloReef ||
               zone == OperationZone::SolisPort || zone == OperationZone::UnnamedN00;
    }
    bool IsStandaloneInteriorActive() const;
    bool IsOutdoorSurfaceActive() const;
    OperationZone ExpectedOutdoorZone() const;
    bool IsRiaAvailable() const
    {
        return state.riaStatus == RiaStatus::Available;
    }
    bool IsRiaMissing() const
    {
        return state.riaStatus == RiaStatus::Missing;
    }
    bool IsActTwoUnlocked() const;
    bool IsPostActOneArcActive() const;
    bool IsChapterTwoUnlocked() const
    {
        return state.nereusSignalReceived || state.ch2BrinaArrived || state.chapter2NereusComplete;
    }
    bool IsChapterThreeUnlocked() const
    {
        return state.chapter2NereusComplete || state.ch3SolisArrived || state.chapter3ArkaComplete;
    }

    // Open-world surface mounting for outdoor Acts 2-3 (Waterway, CutoffFacility, HaloEvacuation, OuterControl)
    std::optional<world::SurfacePoint> SurfacePointFor(Vector2 zonePos, OperationZone zone = OperationZone::None) const;
    std::optional<Vector2> SurfaceLocalFrom(const world::SurfacePoint &pt, OperationZone zone = OperationZone::None) const;
    std::optional<world::SurfacePoint> NextOutdoorObjectivePoint() const;
    const OpNode *MainNode(Vector2 from) const;
    std::optional<Vector2> InteriorTarget(Vector2 from) const;
    std::vector<Vector2> InteriorRoute(Vector2 from, Vector2 target) const;
    SagaTask ActiveTask() const;
    std::vector<FieldSite> FieldSites() const;
    Vector2 DriftPosition(int index, float offsetSeconds) const;
    static Vector2 FloatPosition(Vector2 hook);
    bool PatrolAvailable() const;
    std::optional<Vector2> FieldTarget(Vector2 from) const;
    std::string FieldAction() const;
    std::string FieldMeter(float &fill, bool &warning) const;
    Vector2 WatchOrigin(int index) const;
    float WatchAngle(int index) const;
    float SurgeX() const;
    bool WatchSees(Vector2 position) const;
    static constexpr float kWatchHalfAngle = .43f, kWatchRange = 13.f;
    const OpNode *NearbyCompanionTask() const;
    std::string ProgressReport() const;
    void RefreshSurfaceOperation();
    void UpdateSurface(float dt);
    bool InteractSurface();
    bool TriggerSurfaceScanner();
    bool SurfaceBlocked(Vector2 surfaceLocalPos, bool hovering = false) const;
    bool SurfaceBlocked(const world::GeneratedPlanet &planet, const world::SurfacePoint &point,
                        double radiusMeters) const;
    static const std::array<OpObstacle, 9> &CutoffStructures();
    static const std::array<OpObstacle, 13> &WaterwayStructures();
    static const std::vector<OpObstacle> &DistrictStructures(OperationZone zone);
    static OperationZone DistrictZone(std::string_view region);
    bool TrySurfaceHit(models::Point surfaceLocalPos, int damage, bool playerOwned);
    const OpNode *SurfaceNearbyNode(float maxDistance = 2.8f) const;
    std::string SurfaceNearbyLabel() const;

    // Post-Act-4 Void Loss Zone ("소실 구역") authoritative spatial queries (Halo East & N-0 Outskirts)
    bool HasActiveLossZone() const
    {
        return state.sectorLossTriggered;
    }
    bool PointInLossZone(const world::GeneratedPlanet &plan, const world::SurfacePoint &pt,
                         double paddingMeters = 0.0) const;
    bool LegacyHaloPointInLossZone(Vector2 legacyPos, float paddingUnits = 0.f) const;
    std::optional<world::SurfacePoint> SafePerimeterPoint(const world::GeneratedPlanet &plan,
                                                          const world::SurfacePoint &pt) const;

    // Operation zone lifecycle (allowOutdoorTeleport is true only for dev stage-jump & medevac recovery).
    bool EnterZone(OperationZone zone, bool allowOutdoorTeleport = false);
    void LeaveZoneToHalo(bool preserveResume = true);
    void RebuildActiveZone();

    // Real-time tactical update, collision, combat & scanner
    void Update(float dt);
    bool IsPositionBlocked(Vector2 position, float radius = .35f) const;
    Vector2 ResolveMovement(Vector2 from, Vector2 to, float radius = .35f) const;
    bool HasLineOfSight(Vector2 a, Vector2 b) const;
    bool TryAttack(Vector2 origin, Vector2 target);
    bool TryMelee(Vector2 origin, float yaw);
    bool TriggerScanner();
    bool Interact(bool fromScanner = false);
    const OpNode *NearbyNode(Vector2 position, float maxDistance = 2.6f) const;
    std::string NearbyInteractionLabel(Vector2 position) const;

    // Halo city & hub hooks (S24-S25, S44, S50-S52)
    bool InteractHaloReceiver();
    bool InteractHaloMara();
    bool InteractHaloKain();
    bool InteractHaloSafetyLine();
    bool InteractHaloShelterLamp();
    bool InteractHaloEpilogueClinic();
    bool InteractHaloEpilogueWorkshop();

    // Medevac safe-base clinic & ops resume (never reverts received survivors, core shutdown, or missing status)
    bool HandleMedevacRecovery();

    // Stage-select / test entry helpers (deterministic jump into Acts 2-4, Epilogue, Saga Ch2 Nereus & Ch3 Arka)
    void PrepareActTwoEntry();
    void PrepareActThreeEntry();
    void PrepareActFourEntry();
    void PrepareEpilogueEntry();
    void PrepareChapterTwoNereusEntry();
    void PrepareChapterThreeArkaEntry();
    void OpenS25CommitChoice();
    void OpenS73ChannelChoice();
    void OpenS92EndingChoice();
    void TriggerSagaEnding(SagaEnding ending);

    // HUD & Journal read-only projections
    std::string CurrentObjectiveTitle() const;
    std::string CurrentObjectiveAction() const;
    std::string CurrentObjectiveLocation() const;
    std::string ActiveZoneTitle() const;
    static const char *CityPhaseKey(CityPhase phase);
    static const char *RiaStatusKey(RiaStatus status);
    static const char *KainChoiceKey(KainChoice choice);
    static const char *EvacPriorityKey(EvacuationPriority priority);
    static const char *ZoneKey(OperationZone zone);
    static const char *SurvivorStatusKey(SurvivorStatus status);
    static const char *EndingTitle(SagaEnding ending);

    // Check if an enemy is alive within range (blocks non-safe dialogue choices)
    bool HasNearbyHostiles(Vector2 position, float range = 11.f) const;
    int RemainingHostiles(OpEnemyKind filter = OpEnemyKind::Count) const;
    int ReceivedSurvivorCount() const;

  private:
    StoryArcState state;

    std::vector<Vector2> WalkRoute(Vector2 from, Vector2 target, float arrival) const;
    void BuildWaterwayZone();
    void BuildCutoffFacilityZone();
    void BuildHaloEvacuationZone();
    void BuildOuterControlZone();
    void BuildGateInteriorZone();
    void BuildGateCoreZone();
    void BuildBrinaHarborZone();
    void BuildN4HaloReefZone();
    void BuildN4SubmergedCoreZone();
    void BuildSolisPortZone();
    void BuildUnnamedN00Zone();
    void BuildN00OriginDomeZone();
    void ResetFieldVisit();
    void UpdateField(float dt);
    bool ScanField(Vector2 player);
    void RestoreFieldEnemies();
    void RecordFieldDefeat(int id);
    void UpdateEnemies(float dt);
    void UpdateNpcs(float dt);
    void UpdateBullets(float dt);
    void UpdateAnomalies(float dt);
    void RefreshNodeStates();
    void DamagePlayer(int amount);
    void DamageEnemy(OpEnemy &enemy, int damage, Vector2 from);
    void CheckCouplingShutdown();
    void TriggerSectorLossSequence();
    void OpenS22KainConfession();
    void OpenS23VeilComparison();
    void FinishEvacuationTask(OpNodeKind kind);
    void FinishProof(OpNodeKind kind);
    void OpenS33BackupPowerChoice();
    void OpenS52NereusChoice();
};
} // namespace story
