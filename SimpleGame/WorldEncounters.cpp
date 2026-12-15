#include "stdafx.h"
#include "WorldEncounters.h"
#include "Civic.h"
#include "FieldMinigame.h"
#include "Level.h"
#include "Overworld.h"
#include "StoryArc.h"
#include "WorldContent.h"
#include "WorldGeneration.h"
#include "WorldStreaming.h"
#include <algorithm>
#include <cmath>
#include <set>

namespace encounters
{
namespace
{
using namespace tutorial;

constexpr float kPi = 3.14159265f;

// SmugglerStandoff layout: informant at index 0, dialogue-only boss at index 1.
// Combat uses a separate EncounterEnemy, so the dialogue representation must not coexist with it.
void HideSmugglerDialogueBoss(EncounterInstance &enc)
{
    if (enc.archetype == Archetype::SmugglerStandoff && enc.npcs.size() > 1)
    {
        enc.npcs[1].visible = false;
    }
}

std::uint64_t HashString(const std::string &s)
{
    std::uint64_t h = 14695981039346656037ull;
    for (unsigned char c : s)
    {
        h ^= c;
        h *= 1099511628211ull;
    }
    return h;
}

// Existing schema 17 records used only node indices 1..3. Keep the low 16 bits
// compatible. Other bits record cleared opponents, antenna discovery and relay state.
constexpr std::uint64_t kNodeMask = 0xffff;
constexpr int kEnemyShift = 16;
constexpr int kHealthShift = 32;
constexpr int kTimerShift = 40;
constexpr std::uint64_t kScanned = 1ull << 56;
constexpr std::uint64_t kQuiet = 1ull << 57;
constexpr std::uint64_t kFieldProgress = 1ull << 63;

bool HasEscort(Archetype a)
{
    return a == Archetype::ConvoyAmbush || a == Archetype::MineCollapseRescue || a == Archetype::MissingPatrol;
}

void SetEscort(EncounterInstance &enc, bool arrived)
{
    for (size_t i = enc.archetype == Archetype::ConvoyAmbush ? 0 : 1; i < enc.npcs.size(); ++i)
    {
        auto &npc = enc.npcs[i];
        npc.escorting = !arrived;
        npc.rescued = npc.arrived = arrived;
        if (arrived)
            npc.offset = npc.escortTarget;
    }
    // The captain moves with the convoy. Keep the legacy terminal at the old rendezvous.
    if (arrived && enc.surfaceSpace && enc.archetype == Archetype::ConvoyAmbush && !enc.nodes.empty())
        enc.nodes.front().offset = enc.npcs.front().offset;
}

bool GuardedObjectives(Archetype a)
{
    return a == Archetype::OutlawBountyRaid || a == Archetype::RogueDroneSwarm ||
           a == Archetype::RelayDefenseHold || a == Archetype::BanditRoadblock || a == Archetype::FieldCampTrade;
}

std::optional<FieldMinigameKind> FieldChallenge(Archetype a)
{
    switch (a)
    {
    case Archetype::StrandedTraveler: return FieldMinigameKind::CircuitBalance;
    case Archetype::AncientMonolithPuzzle: return FieldMinigameKind::GlyphCipher;
    case Archetype::SignalRelayRepair:
    case Archetype::MeteoriteCrash: return FieldMinigameKind::SignalTuner;
    default: return std::nullopt;
    }
}

const char *FieldMessage(Archetype a)
{
    switch (a)
    {
    case Archetype::ConvoyAmbush: return "차가 두 대나 멈췄습니다. 정비원이 차를 살리면 함께 동쪽 집결지로 빠지죠.";
    case Archetype::OutlawBountyRaid: return "구조 신호를 보냈더니 놈들이 왔어요. F로 가짜 안테나 둘을 찾아 주세요.";
    case Archetype::RuinsResonance: return "세 비석이 같은 음을 내면 지하에서 대답이 와요. 마지막 비석을 울리기 전에 준비하세요.";
    case Archetype::MineCollapseRescue: return "벽 너머에서 세 번, 또 세 번. 우리 조의 구조 신호입니다. 잔해를 치우면 제가 여기서 받을게요.";
    case Archetype::RogueDroneSwarm: return "드론들이 주민 태그를 못 읽어요. 세 제어 노드를 되찾으면 지휘기가 모습을 드러낼 겁니다.";
    case Archetype::CrashedFreighter: return "항법 기록이 있어야 추락 이유를 밝힐 수 있어요. 약탈단이 오기 전에 세 구역을 뒤져 주세요.";
    case Archetype::WildernessAnomaly: return "이곳의 진동은 일정한 간격으로 움직입니다. 표본을 다 채취하면 진동의 주인이 따라올 거예요.";
    case Archetype::MissingPatrol: return "마지막 교신에선 다친 대원이 있다고 했습니다. 흔적을 따라가 둘 다 전초로 데려와 주세요.";
    case Archetype::SmugglerStandoff: return "같은 화물이 두 번 출항했어요. 적하 목록과 발주 암호가 있으면 조직장도 발뺌 못 할 겁니다.";
    case Archetype::RelayDefenseHold: return "26초만 버텨 주세요. 내구도 60% 이상으로 마치면 추가 보급이 옵니다. 보고 후 탐색 반경은 2 km입니다.";
    case Archetype::DroneSalvage: return "폐쇄 명령 수신 실패. 방어 설비 정지 후 축전지 세 개를 분리하십시오.";
    case Archetype::NestContainment: return "지표 아래에서 부화 신호 감지. 첫 둥지가 깨지는 순간 나머지 개체가 깨어납니다.";
    case Archetype::StrandedTraveler: return "시동 소리가 나면 약탈자들이 돌아올 거예요. 마지막 회로의 전력을 맞추면 조용히 빠져나갈 수 있어요.";
    case Archetype::MeteoriteCrash: return "위성의 구조 주파수가 경비대를 호출하고 있습니다. 잔해 두 곳을 조사하고 마지막 신호를 맞춰 호출을 해제하세요.";
    case Archetype::FieldCampTrade: return "야영지를 지켜 주면 이 길을 지날 때마다 보급해 드리죠. 회복 키트는 30 Cr, 고철도 받습니다.";
    case Archetype::AncientMonolithPuzzle: return "돌에 새긴 경고가 보인다. 세 비석을 잇고 마지막 문양을 맞춰라. 봉인을 억지로 열면 파수꾼이 깨어난다.";
    case Archetype::BanditRoadblock: return "도로 통제 명령의 서명이 위조되었습니다. 양쪽 교란기를 끄고 불법 검문소를 해체하세요.";
    case Archetype::SignalRelayRepair: return "발전기와 안테나를 연결한 뒤 주파수를 맞추면 드론을 재울 수 있어요. 보고하면 탐색 범위가 2 km로 늘어납니다.";
    default: return "현장 신호를 확인합니다.";
    }
}

const EncounterNode *NearestObjective(const EncounterInstance &enc, Vector2 player)
{
    const EncounterNode *nearest = nullptr;
    float best = 1e9f;
    for (const auto &n : enc.nodes)
    {
        if (!n.revealed || n.completed ||
            (n.requiredStage != int(enc.phase) && !(n.requiredStage == 0 && enc.phase == Phase::Stage4)))
            continue;
        const float d = Game::Distance(player, n.offset);
        if (d < best)
        {
            best = d;
            nearest = &n;
        }
    }
    return nearest;
}

const EncounterNode *InteractionNode(const EncounterInstance &enc, Vector2 player)
{
    const auto *n = NearestObjective(enc, player);
    if (!n || Game::Distance(player, n->offset) > n->radius + (enc.surfaceSpace ? 1.8f : .9f))
        return nullptr;
    return n;
}

float WrapAngle(float a)
{
    while (a > kPi)
    {
        a -= 2.f * kPi;
    }
    while (a < -kPi)
    {
        a += 2.f * kPi;
    }
    return a;
}

Archetype ArchetypeForRegion(world::RegionKind kind, std::uint64_t seed)
{
    switch (kind)
    {
    case world::RegionKind::Outlaw:
        return (seed % 3 == 0)   ? Archetype::OutlawBountyRaid
               : (seed % 3 == 1) ? Archetype::BanditRoadblock
                                 : Archetype::SmugglerStandoff;
    case world::RegionKind::AncientRuins:
        return (seed % 3 == 0)   ? Archetype::RuinsResonance
               : (seed % 3 == 1) ? Archetype::AncientMonolithPuzzle
                                 : Archetype::RelayDefenseHold;
    case world::RegionKind::Mine:
        return (seed % 3 == 0)   ? Archetype::MineCollapseRescue
               : (seed % 3 == 1) ? Archetype::MeteoriteCrash
                                 : Archetype::CrashedFreighter;
    case world::RegionKind::Outpost:
        return (seed % 4 == 0)   ? Archetype::MissingPatrol
               : (seed % 4 == 1) ? Archetype::ConvoyAmbush
               : (seed % 4 == 2) ? Archetype::SignalRelayRepair
                                 : Archetype::FieldCampTrade;
    case world::RegionKind::Wilderness:
        return (seed % 5 == 0)   ? Archetype::WildernessAnomaly
               : (seed % 5 == 1) ? Archetype::StrandedTraveler
               : (seed % 5 == 2) ? Archetype::MeteoriteCrash
               : (seed % 5 == 3) ? Archetype::FieldCampTrade
                                 : Archetype::CrashedFreighter;
    case world::RegionKind::Settlement:
    default:
        return (seed % 2 == 0) ? Archetype::RogueDroneSwarm : Archetype::SmugglerStandoff;
    }
}
} // namespace

WorldEncounters &WorldEncounters::Get()
{
    static WorldEncounters instance;
    return instance;
}

void WorldEncounters::Reset()
{
    state = {};
    scannerCooldown = 0.f;
    scannerPulseRadius = 0.f;
}

const char *WorldEncounters::ArchetypeName(Archetype a)
{
    switch (a)
    {
    case Archetype::ConvoyAmbush:
        return "조난 호송대 방어 및 구출";
    case Archetype::OutlawBountyRaid:
        return "불법 중계기 삼각측량 · 기지 소탕";
    case Archetype::RuinsResonance:
        return "고대 석비 3중 공명 · 수호체 각성";
    case Archetype::MineCollapseRescue:
        return "노천 광맥 붕괴 생존자 구조";
    case Archetype::RogueDroneSwarm:
        return "폭주 드론 제어 노드 해킹";
    case Archetype::CrashedFreighter:
        return "추락 화물선 블랙박스 인양";
    case Archetype::WildernessAnomaly:
        return "야생 지질 이상 · 포식자 소탕";
    case Archetype::MissingPatrol:
        return "실종 순찰대 추적 및 탈출";
    case Archetype::SmugglerStandoff:
        return "밀수 거래 현장 급습 · 분기";
    case Archetype::RelayDefenseHold:
        return "임시 중계 비컨 웨이브 방어전";
    case Archetype::AncientFauna: return "고대 잔해 · 공명 포식자 서식지";
    case Archetype::DroneSalvage: return "폐쇄 관측소 · 방어 드론 무력화와 인양";
    case Archetype::NestContainment: return "야생 공명 둥지 · 확산 억제";
    case Archetype::StrandedTraveler: return "외곽 고장 차량 · 고립 여행자 구조";
    case Archetype::MeteoriteCrash: return "추락 위성 · 운석 잔해 조사";
    case Archetype::FieldCampTrade: return "유랑 상인 · 야외 탐사 야영지";
    case Archetype::AncientMonolithPuzzle: return "고대 비석 3중 공명 정렬";
    case Archetype::BanditRoadblock: return "외곽 도로 불법 검문 돌파";
    case Archetype::SignalRelayRepair: return "무인 기상·통신 중계탑 수리";
    default:
        return "현장 인카운터";
    }
}

const char *WorldEncounters::ArchetypeKey(Archetype a)
{
    switch (a)
    {
    case Archetype::ConvoyAmbush:
        return "convoy_ambush";
    case Archetype::OutlawBountyRaid:
        return "outlaw_bounty_raid";
    case Archetype::RuinsResonance:
        return "ruins_resonance";
    case Archetype::MineCollapseRescue:
        return "mine_collapse_rescue";
    case Archetype::RogueDroneSwarm:
        return "rogue_drone_swarm";
    case Archetype::CrashedFreighter:
        return "crashed_freighter";
    case Archetype::WildernessAnomaly:
        return "wilderness_anomaly";
    case Archetype::MissingPatrol:
        return "missing_patrol";
    case Archetype::SmugglerStandoff:
        return "smuggler_standoff";
    case Archetype::RelayDefenseHold:
        return "relay_defense_hold";
    case Archetype::AncientFauna: return "ancient_fauna";
    case Archetype::DroneSalvage: return "drone_salvage";
    case Archetype::NestContainment: return "nest_containment";
    case Archetype::StrandedTraveler: return "stranded_traveler";
    case Archetype::MeteoriteCrash: return "meteorite_crash";
    case Archetype::FieldCampTrade: return "field_camp_trade";
    case Archetype::AncientMonolithPuzzle: return "ancient_monolith_puzzle";
    case Archetype::BanditRoadblock: return "bandit_roadblock";
    case Archetype::SignalRelayRepair: return "signal_relay_repair";
    default:
        return "unknown";
    }
}

const char *WorldEncounters::PhaseKey(Phase p)
{
    switch (p)
    {
    case Phase::Dormant:
        return "dormant";
    case Phase::Stage1:
        return "stage1";
    case Phase::Stage2:
        return "stage2";
    case Phase::Stage3:
        return "stage3";
    case Phase::Stage4:
        return "stage4";
    case Phase::Completed:
        return "completed";
    default:
        return "dormant";
    }
}

int WorldEncounters::StageNumber(Phase p)
{
    switch (p)
    {
    case Phase::Stage1:
        return 1;
    case Phase::Stage2:
        return 2;
    case Phase::Stage3:
        return 3;
    case Phase::Stage4:
    case Phase::Completed:
        return 4;
    default:
        return 0;
    }
}

int WorldEncounters::AliveEnemies(const EncounterInstance &enc, int waveFilter) const
{
    int count = 0;
    for (const auto &e : enc.enemies)
    {
        if (!e.active || e.health <= 0)
        {
            continue;
        }
        if (waveFilter > 0 && e.wave != waveFilter)
        {
            continue;
        }
        ++count;
    }
    return count;
}

EncounterInstance *WorldEncounters::FindLive(const std::string &id)
{
    for (auto &enc : state.live)
    {
        if (enc.id == id)
        {
            return &enc;
        }
    }
    return nullptr;
}

Vector2 WorldEncounters::ToLegacyWorld(const EncounterInstance &enc, Vector2 offset) const
{
    return {enc.legacyAnchor.x + offset.x, enc.legacyAnchor.y + offset.y};
}

world::SurfacePoint WorldEncounters::ToSurfaceWorld(const EncounterInstance &enc, Vector2 offsetMeters) const
{
    const auto *session = Game::Get().Surface();
    if (!session || !session->Ready())
    {
        return enc.surfaceAnchor;
    }
    const auto frame = world::SurfaceGeometry::Frame(enc.surfaceAnchor);
    auto pt = world::SurfaceGeometry::FromLocal(frame, {double(offsetMeters.x), double(offsetMeters.y), 0.0},
                                                session->Planet().radiusMeters);
    pt.altitudeMeters = session->Stream().Contact(pt).heightMeters;
    return pt;
}

std::optional<Vector2> WorldEncounters::PlayerOffsetIn(const EncounterInstance &enc) const
{
    const auto &w = Game::Get().GetState();
    if (enc.surfaceSpace)
    {
        const auto *session = Game::Get().Surface();
        if (!w.surfaceExploration || !session || !session->Ready())
        {
            return std::nullopt;
        }
        const double dist =
            world::SurfaceGeometry::Distance(session->Planet().radiusMeters, session->Pose().origin, enc.surfaceAnchor);
        if (dist > 420.0)
        {
            return std::nullopt;
        }
        const auto frame = world::SurfaceGeometry::Frame(enc.surfaceAnchor);
        const auto rel = world::SurfaceAtlas::Project(frame, session->Pose().origin, session->Planet().radiusMeters);
        return Vector2{float(rel.x), float(rel.y)};
    }
    if (w.surfaceExploration)
    {
        return std::nullopt;
    }
    return Vector2{w.playerPosition.x - enc.legacyAnchor.x, w.playerPosition.y - enc.legacyAnchor.y};
}

void WorldEncounters::BuildArchetypeLayout(EncounterInstance &enc, std::uint64_t seed)
{
    enc.nodes.clear();
    enc.enemies.clear();
    enc.npcs.clear();
    enc.bullets.clear();
    enc.tracers.clear();
    const float sc = enc.surfaceSpace ? 2.0f : 1.0f; // meters on surface vs legacy world units
    enc.title = ArchetypeName(enc.archetype);
    enc.stageObjectivesDone = 0;
    enc.quietResolution = false;
    enc.wave2Spawned = false;
    enc.defenseHoldSeconds = 0.f;
    enc.beaconHealth = enc.beaconMaxHealth = 100;

    auto addEnemy = [&](int id, const char *label, Vector2 off, int hp, int wave, bool boss, bool melee) {
        EncounterEnemy e;
        e.id = id;
        e.label = label;
        e.offset = {off.x * sc, off.y * sc};
        e.home = e.offset;
        e.radius = boss ? .62f : .48f;
        e.health = e.maxHealth = hp;
        e.wave = wave;
        e.isBoss = boss;
        e.meleeOnly = melee;
        e.active = false;
        if (enc.archetype == Archetype::AncientFauna || enc.archetype == Archetype::NestContainment ||
            enc.archetype == Archetype::WildernessAnomaly || (enc.archetype == Archetype::MineCollapseRescue && melee))
            e.kind = EncounterEnemyKind::Alien;
        else if (enc.archetype == Archetype::RogueDroneSwarm || enc.archetype == Archetype::DroneSalvage ||
                 std::string(label).find("드론") != std::string::npos)
            e.kind = EncounterEnemyKind::Drone;
        enc.enemies.push_back(std::move(e));
    };
    auto addNode = [&](int idx, int reqStage, Vector2 off, const char *label, ColorRGBA glow, bool hidden = false) {
        EncounterNode n;
        n.index = idx;
        n.requiredStage = reqStage;
        n.offset = {off.x * sc, off.y * sc};
        n.radius = 2.6f * sc;
        n.label = label;
        n.glow = glow;
        n.hiddenUntilScanned = hidden;
        n.revealed = !hidden;
        enc.nodes.push_back(std::move(n));
    };

    int eid = 1;
    switch (enc.archetype)
    {
    case Archetype::ConvoyAmbush:
        enc.subtitle = "1차 매복 격퇴 → 호송 차량 2곳 수리 · 증원 방어 → 안전 지점 호위";
        enc.stageObjectivesTotal = 2;
        enc.npcs.push_back({"호송대장", models::CharacterType::Guard, models::Gender::Male,
                            models::HairStyle::SidePart, {.72f, .52f, .28f, 1.f}, {0.f, 0.f}, {16.f * sc, -4.f * sc}});
        enc.npcs.push_back({"운송 정비원", models::CharacterType::Engineer, models::Gender::Female,
                            models::HairStyle::Ponytail, {.36f, .64f, .72f, 1.f}, {-1.4f * sc, 1.2f * sc},
                            {15.f * sc, -5.f * sc}});
        addNode(0, 0, {0.f, 0.f}, "호송대장 / 조난 브리핑 · 정산", {1.f, .82f, .36f, 1.f});
        addNode(1, 2, {4.5f, -3.5f}, "호송 차량 구동계 수리", {.36f, .92f, .96f, 1.f});
        addNode(2, 2, {-4.5f, 3.8f}, "호송 차량 차폐기 수리", {.36f, .92f, .96f, 1.f});
        addEnemy(eid++, "약탈자 척후", {9.f, -5.f}, 60, 1, false, false);
        addEnemy(eid++, "약탈자 돌격수", {10.f, 4.f}, 68, 1, false, false);
        addEnemy(eid++, "약탈자 산탄병", {-8.f, -6.f}, 65, 1, false, false);
        addEnemy(eid++, "증원 약탈자 A", {12.f, -8.f}, 75, 2, false, false);
        addEnemy(eid++, "약탈자 습격대장", {13.f, 6.f}, 115, 2, true, false);
        break;

    case Archetype::OutlawBountyRaid:
        enc.subtitle = "위장 안테나 2곳 스캔·파괴 → 무법자 두목 및 호위 소탕 → 암호 단말 해독";
        enc.stageObjectivesTotal = 2;
        enc.npcs.push_back({"피습 상인", models::CharacterType::Civilian, models::Gender::Male,
                            models::HairStyle::Buzz, {.64f, .48f, .36f, 1.f}, {0.f, 0.f}, {0.f, 0.f}});
        addNode(0, 0, {0.f, 0.f}, "현장 제보자 / 교란 추적 · 현상금 정산", {1.f, .66f, .28f, 1.f});
        addNode(1, 2, {11.f, -7.f}, "위장 교란 안테나 북부 파괴", {1.f, .42f, .32f, 1.f}, true);
        addNode(2, 2, {10.f, 8.f}, "위장 교란 안테나 남부 파괴", {1.f, .42f, .32f, 1.f}, true);
        addNode(3, 4, {16.f, 0.f}, "무법자 본거지 암호 단말 해독", {.38f, .96f, .74f, 1.f});
        addEnemy(eid++, "무법자 경비 A", {10.f, -5.f}, 65, 1, false, false);
        addEnemy(eid++, "무법자 경비 B", {9.f, 6.f}, 65, 1, false, false);
        addEnemy(eid++, "무법자 호위 A", {15.f, -4.f}, 78, 2, false, false);
        addEnemy(eid++, "무법자 호위 B", {15.f, 4.f}, 78, 2, false, false);
        addEnemy(eid++, "무법자 중장갑 두목", {17.5f, 0.f}, 145, 2, true, false);
        break;

    case Archetype::RuinsResonance:
        enc.subtitle = "고대 석비 3곳 공명 동기화 → 각성 수호체 5기 격퇴 → 공명 코어 회수";
        enc.stageObjectivesTotal = 3;
        enc.npcs.push_back({"유적 학자", models::CharacterType::Researcher, models::Gender::Female,
                            models::HairStyle::Bun, {.44f, .52f, .86f, 1.f}, {0.f, 0.f}, {0.f, 0.f}});
        addNode(0, 0, {0.f, 0.f}, "유적 탐사 학자 / 공명 의뢰 · 보고", {.56f, .72f, 1.f, 1.f});
        addNode(1, 2, {0.f, -11.f}, "북부 고대 석비 공명 동기화", {.42f, .88f, 1.f, 1.f});
        addNode(2, 2, {11.f, 4.f}, "동부 고대 석비 공명 동기화", {.42f, .88f, 1.f, 1.f});
        addNode(3, 2, {-10.f, 5.f}, "서부 고대 석비 공명 동기화", {.42f, .88f, 1.f, 1.f});
        addEnemy(eid++, "유적 수호 드론 A", {6.f, -8.f}, 65, 2, false, false);
        addEnemy(eid++, "유적 수호 드론 B", {8.f, 6.f}, 65, 2, false, false);
        addEnemy(eid++, "유적 수호 드론 C", {-7.f, 6.f}, 65, 2, false, false);
        addEnemy(eid++, "유적 파수꾼", {-6.f, -6.f}, 85, 2, false, true);
        addEnemy(eid++, "고대 핵심 수호체", {2.f, -3.f}, 140, 2, true, false);
        break;

    case Archetype::MineCollapseRescue:
        enc.subtitle = "붕괴 잔해 2곳 해체 → 광산 포식자 4기 소탕 → 고립 작업자 3명 인계";
        enc.stageObjectivesTotal = 2;
        enc.npcs.push_back({"채굴 작업반장", models::CharacterType::Engineer, models::Gender::Male,
                            models::HairStyle::Buzz, {.76f, .56f, .28f, 1.f}, {0.f, 0.f}, {0.f, 0.f}});
        for (int i = 0; i < 3; ++i)
        {
            enc.npcs.push_back({"고립 작업자 " + std::to_string(i + 1), models::CharacterType::Civilian,
                                i == 1 ? models::Gender::Female : models::Gender::Male, models::HairStyle::Bob,
                                {.52f, .60f, .56f, 1.f}, {(11.f + i * 1.4f) * sc, (-2.f + i * 2.f) * sc},
                                {1.5f * sc, (float(i) - 1.f) * 1.4f * sc}});
        }
        addNode(0, 0, {0.f, 0.f}, "작업반장 / 구조 브리핑 · 완료 보고", {1.f, .76f, .32f, 1.f});
        addNode(1, 2, {6.5f, -3.f}, "북쪽 붕괴 잔해 해체", {1.f, .64f, .28f, 1.f});
        addNode(2, 2, {7.5f, 4.f}, "남쪽 붕괴 잔해 해체", {1.f, .64f, .28f, 1.f});
        addEnemy(eid++, "광산 포식자 A", {9.f, -5.f}, 68, 2, false, true);
        addEnemy(eid++, "광산 포식자 B", {11.f, 5.f}, 68, 2, false, true);
        addEnemy(eid++, "변이 굴착체 A", {14.f, -2.f}, 80, 2, false, true);
        addEnemy(eid++, "변이 우두머리", {15.f, 2.f}, 120, 2, true, true);
        break;

    case Archetype::RogueDroneSwarm:
        enc.subtitle = "제어 노드 3곳 해킹 · 폭주 드론 방어 → 지휘 중계 드론 격추";
        enc.stageObjectivesTotal = 3;
        enc.npcs.push_back({"도시 제어 기술자", models::CharacterType::Engineer, models::Gender::Female,
                            models::HairStyle::SidePart, {.32f, .74f, .86f, 1.f}, {0.f, 0.f}, {0.f, 0.f}});
        addNode(0, 0, {0.f, 0.f}, "제어 기술자 / 드론 폭주 대응 · 정산", {.34f, .92f, 1.f, 1.f});
        addNode(1, 2, {8.f, -6.f}, "외곽 제어 노드 A 해킹", {.34f, .96f, .74f, 1.f});
        addNode(2, 2, {11.f, 4.f}, "외곽 제어 노드 B 해킹", {.34f, .96f, .74f, 1.f});
        addNode(3, 2, {-6.f, 7.f}, "외곽 제어 노드 C 해킹", {.34f, .96f, .74f, 1.f});
        addEnemy(eid++, "폭주 순찰 드론 A", {7.f, -4.f}, 55, 1, false, false);
        addEnemy(eid++, "폭주 순찰 드론 B", {9.f, 5.f}, 55, 1, false, false);
        addEnemy(eid++, "폭주 순찰 드론 C", {-5.f, 5.f}, 55, 1, false, false);
        addEnemy(eid++, "지휘 호위 드론", {5.f, 8.f}, 72, 2, false, false);
        addEnemy(eid++, "지휘 중계 드론 (엘리트)", {12.f, -1.f}, 135, 2, true, false);
        break;

    case Archetype::CrashedFreighter:
        enc.subtitle = "잔해 3구역 블랙박스·항법칩·물자 인양 → 난입 약탈단 격퇴";
        enc.stageObjectivesTotal = 3;
        enc.npcs.push_back({"생존 항법사", models::CharacterType::Explorer, models::Gender::Female,
                            models::HairStyle::Ponytail, {.76f, .44f, .34f, 1.f}, {0.f, 0.f}, {0.f, 0.f}});
        addNode(0, 0, {0.f, 0.f}, "생존 항법사 / 추락 인양 · 분배", {1.f, .74f, .38f, 1.f});
        addNode(1, 2, {9.f, -6.f}, "기수 잔해 · 블랙박스 회수", {1.f, .86f, .38f, 1.f});
        addNode(2, 2, {13.f, 1.f}, "화물칸 잔해 · 항법 칩 회수", {1.f, .86f, .38f, 1.f});
        addNode(3, 2, {7.f, 8.f}, "엔진실 잔해 · 비상 물자 회수", {1.f, .86f, .38f, 1.f});
        addEnemy(eid++, "고철 약탈자 A", {12.f, -8.f}, 65, 2, false, false);
        addEnemy(eid++, "고철 약탈자 B", {15.f, 4.f}, 65, 2, false, false);
        addEnemy(eid++, "고철 약탈자 C", {6.f, 10.f}, 70, 2, false, false);
        addEnemy(eid++, "약탈단 현장 지휘관", {14.f, -2.f}, 130, 2, true, false);
        break;

    case Archetype::WildernessAnomaly:
        enc.subtitle = "지질 이상 3지점 표본 채취 → 진동원 변이 포식자 5기 소탕";
        enc.stageObjectivesTotal = 3;
        enc.npcs.push_back({"생태 연구원", models::CharacterType::Researcher, models::Gender::Male,
                            models::HairStyle::SidePart, {.34f, .72f, .52f, 1.f}, {0.f, 0.f}, {0.f, 0.f}});
        addNode(0, 0, {0.f, 0.f}, "생태 연구원 / 지질 이상 조사 · 정산", {.38f, .96f, .64f, 1.f});
        addNode(1, 2, {-8.f, -7.f}, "서북 지질 이상 표본 채취", {.44f, .94f, .76f, 1.f});
        addNode(2, 2, {9.f, -6.f}, "동북 지질 이상 표본 채취", {.44f, .94f, .76f, 1.f});
        addNode(3, 2, {5.f, 9.f}, "남부 진동원 표본 채취", {.44f, .94f, .76f, 1.f});
        addEnemy(eid++, "야생 변이 포식자 A", {6.f, 11.f}, 64, 2, false, true);
        addEnemy(eid++, "야생 변이 포식자 B", {9.f, 8.f}, 64, 2, false, true);
        addEnemy(eid++, "야생 변이 포식자 C", {2.f, 12.f}, 64, 2, false, true);
        addEnemy(eid++, "야생 변이 포식자 D", {11.f, 5.f}, 72, 2, false, true);
        addEnemy(eid++, "둥지 알파 변이체", {7.f, 10.f}, 135, 2, true, true);
        break;

    case Archetype::MissingPatrol:
        enc.subtitle = "순찰대 흔적 3곳 추적 → 포위 무법자 5명 격파 → 순찰대원 2명 귀환 호위";
        enc.stageObjectivesTotal = 3;
        enc.npcs.push_back({"전초 지휘관", models::CharacterType::Guard, models::Gender::Male,
                            models::HairStyle::Buzz, {.34f, .46f, .62f, 1.f}, {0.f, 0.f}, {0.f, 0.f}});
        enc.npcs.push_back({"실종 순찰대원 A", models::CharacterType::Guard, models::Gender::Female,
                            models::HairStyle::Ponytail, {.38f, .54f, .70f, 1.f}, {16.f * sc, 2.f * sc},
                            {1.5f * sc, -1.f * sc}});
        enc.npcs.push_back({"실종 순찰대원 B", models::CharacterType::Guard, models::Gender::Male,
                            models::HairStyle::SidePart, {.38f, .54f, .70f, 1.f}, {17.f * sc, 3.5f * sc},
                            {1.5f * sc, 1.f * sc}});
        addNode(0, 0, {0.f, 0.f}, "전초 지휘관 / 실종 순찰대 수색 · 보고", {.42f, .86f, 1.f, 1.f});
        addNode(1, 2, {5.f, -3.f}, "버려진 순찰 바이크 조사", {1.f, .82f, .38f, 1.f});
        addNode(2, 2, {10.f, -1.f}, "교전 탄피 흔적 조사", {1.f, .82f, .38f, 1.f});
        addNode(3, 2, {13.f, 2.f}, "응급 키트 및 포위 지점 확인", {1.f, .82f, .38f, 1.f});
        addEnemy(eid++, "포위 무법자 A", {14.f, -2.f}, 68, 2, false, false);
        addEnemy(eid++, "포위 무법자 B", {19.f, 1.f}, 68, 2, false, false);
        addEnemy(eid++, "포위 무법자 C", {18.f, 6.f}, 68, 2, false, false);
        addEnemy(eid++, "포위 무법자 D", {14.f, 6.f}, 72, 2, false, false);
        addEnemy(eid++, "매복 지휘자", {20.f, 3.5f}, 125, 2, true, false);
        break;

    case Archetype::SmugglerStandoff:
        enc.subtitle = "밀수 화물 단서 2곳 확보 → 밀수 조직장 대면(강경 압수 / 협상 / 정보 거래)";
        enc.stageObjectivesTotal = 2;
        enc.npcs.push_back({"익명 제보자", models::CharacterType::Civilian, models::Gender::Female,
                            models::HairStyle::Bob, {.54f, .44f, .64f, 1.f}, {0.f, 0.f}, {0.f, 0.f}});
        enc.npcs.push_back({"밀수 조직장", models::CharacterType::HeavyCombat, models::Gender::Male,
                            models::HairStyle::SidePart, {.52f, .30f, .28f, 1.f}, {13.f * sc, 0.f}, {13.f * sc, 0.f}});
        addNode(0, 0, {0.f, 0.f}, "제보자 / 밀수 현장 정보 · 사후 정산", {.86f, .62f, 1.f, 1.f});
        addNode(1, 2, {6.5f, -5.f}, "밀수 화물 적하 목록 확보", {1.f, .78f, .36f, 1.f});
        addNode(2, 2, {7.5f, 5.f}, "발주 암호 단서 확보", {1.f, .78f, .36f, 1.f});
        addNode(3, 3, {12.f, 0.f}, "밀수 조직장 대면 · 압수 / 협상 / 거래 선택", {.98f, .52f, .36f, 1.f});
        addEnemy(eid++, "밀수 경호원 A", {11.f, -3.f}, 70, 2, false, false);
        addEnemy(eid++, "밀수 경호원 B", {11.f, 3.f}, 70, 2, false, false);
        addEnemy(eid++, "밀수 경호원 C", {15.f, -2.f}, 75, 2, false, false);
        addEnemy(eid++, "밀수 조직장 (전투)", {14.f, 1.f}, 135, 2, true, false);
        break;

    case Archetype::AncientFauna:
        enc.subtitle = "공명에 반응하는 토착 생명체 서식지 · 교전은 선택 · 격퇴 후 잔류 표본 회수";
        enc.stageObjectivesTotal = 0;
        addNode(0, 0, {0,0}, "생태 기록 단말 / 공명 포식자 잔류 표본 회수", {.4f,.94f,.7f,1});
        addEnemy(eid++, "잔해 포식자", {6,-4}, 100, 2, false, true);
        addEnemy(eid++, "잔해 포식자", {-5,4}, 100, 2, false, true);
        addEnemy(eid++, "공명 껍질 개체", {2,7}, 200, 2, true, true);
        break;
    case Archetype::DroneSalvage:
        enc.subtitle = "방어 드론 제압 → 축전지 3곳 분리 → 지휘 드론 격추 후 인양";
        enc.stageObjectivesTotal = 3;
        addNode(0,0,{0,0}, "인양 요청 단말 / 방어 설비 상태 확인·정산", {.5f,.85f,1,1});
        addNode(1,2,{-8,-5}, "서측 축전지 분리", {.4f,.85f,1,1});
        addNode(2,2,{9,-3}, "동측 축전지 분리", {.4f,.85f,1,1});
        addNode(3,2,{0,9}, "후방 축전지 분리", {.4f,.85f,1,1});
        addEnemy(eid++, "관측소 방어 드론", {6,-5}, 75,1,false,false);
        addEnemy(eid++, "관측소 방어 드론", {-6,6}, 75,1,false,false);
        addEnemy(eid++, "관측소 지휘 드론", {10,8}, 240,2,true,false);
        break;
    case Archetype::NestContainment:
        enc.subtitle = "변이 개체 제압 → 무기로 공명 둥지 3개 파괴 → 부화 개체 격퇴·확산 억제 보고";
        enc.stageObjectivesTotal = 3;
        addNode(0,0,{0,0}, "생태 경계 단말 / 둥지 확산 억제·보고", {.4f,1,.7f,1});
        addNode(1,2,{-7,-5}, "공명 둥지 A · 무기로 파괴", {.5f,.95f,.3f,1});
        addNode(2,2,{8,-4}, "공명 둥지 B · 무기로 파괴", {.5f,.95f,.3f,1});
        addNode(3,2,{0,8}, "공명 둥지 C · 무기로 파괴", {.5f,.95f,.3f,1});
        addEnemy(eid++, "둥지 파수 개체", {4,-4}, 85,1,false,true);
        addEnemy(eid++, "둥지 파수 개체", {-4,4}, 85,1,false,true);
        addEnemy(eid++, "부화 포식자", {-8,-6}, 100,2,false,true);
        addEnemy(eid++, "부화 포식자", {9,-5}, 100,2,false,true);
        addEnemy(eid++, "공명 모체", {1,9}, 220,2,true,true);
        break;
    case Archetype::StrandedTraveler:
        enc.subtitle = "구동 셀과 냉각 코일 수리 → 전력 조정으로 조용히 출발 또는 추격대 격퇴";
        enc.stageObjectivesTotal = 2;
        enc.npcs.push_back({"외곽 여행자", models::CharacterType::Explorer, models::Gender::Female,
                            models::HairStyle::Ponytail, {.38f, .64f, .76f, 1.f}, {0.f, 0.f}, {0.f, 0.f}});
        addNode(0, 0, {0.f, 0.f}, "고립된 여행자 / 차량 구조 · 감사 정산", {.38f, .92f, 1.f, 1.f});
        addNode(1, 2, {6.5f, -4.5f}, "고장 구동 셀 교체", {.96f, .82f, .34f, 1.f});
        addNode(2, 2, {-6.5f, 5.f}, "예비 냉각 코일 연결", {.96f, .82f, .34f, 1.f});
        addEnemy(eid++, "야생 약탈자 A", {9.f, -5.f}, 62, 1, false, false);
        addEnemy(eid++, "야생 약탈자 B", {-9.f, 6.f}, 62, 1, false, false);
        addEnemy(eid++, "추격 정찰병", {10.f, 7.f}, 96, 2, true, false);
        break;
    case Archetype::MeteoriteCrash:
        enc.subtitle = "잔해 2곳 조사 → 주파수 동조 또는 경비 드론 격퇴 → 위성 코어 인양";
        enc.stageObjectivesTotal = 2;
        addNode(0, 0, {0.f, 0.f}, "추락 위성 코어 / 조사 시작 · 인양 정산", {.46f, .96f, 1.f, 1.f});
        addNode(1, 2, {7.5f, -5.f}, "운석 외피 파편 스캔", {.72f, .86f, 1.f, 1.f});
        addNode(2, 2, {-7.5f, 5.5f}, "궤도 블랙박스 회수", {.72f, .86f, 1.f, 1.f});
        addEnemy(eid++, "추락 위성 자동 드론 A", {8.f, 5.f}, 68, 1, false, false);
        addEnemy(eid++, "추락 위성 자동 드론 B", {-8.f, -5.f}, 68, 1, false, false);
        addEnemy(eid++, "회수 방해 드론 지휘체", {10.f, -7.f}, 125, 2, true, false);
        break;
    case Archetype::FieldCampTrade:
        enc.subtitle = "야외 유랑 야영지 화물 2곳 점검 → 접근하는 무법 정찰대 격퇴 → 보급 정산";
        enc.stageObjectivesTotal = 2;
        enc.npcs.push_back({"유랑 상인", models::CharacterType::Civilian, models::Gender::Male,
                            models::HairStyle::SidePart, {.72f, .54f, .30f, 1.f}, {0.f, 0.f}, {0.f, 0.f}});
        addNode(0, 0, {0.f, 0.f}, "유랑 상인 / 야영지 호위 · 보급 교환", {1.f, .84f, .38f, 1.f});
        addNode(1, 2, {6.f, 5.f}, "외곽 보급 상자 봉인 확인", {.98f, .80f, .36f, 1.f});
        addNode(2, 2, {-6.f, -5.f}, "야영지 경계 조명 점등", {.98f, .80f, .36f, 1.f});
        addEnemy(eid++, "약탈 정찰병 A", {9.5f, 6.f}, 66, 1, false, false);
        addEnemy(eid++, "약탈 정찰병 B", {-9.5f, -6.f}, 66, 1, false, false);
        addEnemy(eid++, "약탈 분대장", {10.f, -6.f}, 115, 2, true, false);
        break;
    case Archetype::AncientMonolithPuzzle:
        enc.subtitle = "비석 3곳 정렬 → 문양 해독 또는 수호체 격퇴 → 고대 코어 회수";
        enc.stageObjectivesTotal = 3;
        addNode(0, 0, {0.f, 0.f}, "중앙 고대 제단 / 공명 개시 · 코어 회수", {.68f, .76f, 1.f, 1.f});
        addNode(1, 2, {-8.f, -5.f}, "서측 고대 비석 정렬", {.58f, .84f, 1.f, 1.f});
        addNode(2, 2, {8.f, -5.f}, "동측 고대 비석 정렬", {.58f, .84f, 1.f, 1.f});
        addNode(3, 2, {0.f, 8.5f}, "남측 고대 비석 정렬", {.58f, .84f, 1.f, 1.f});
        addEnemy(eid++, "유적 파수체 A", {6.f, 5.f}, 76, 1, false, true);
        addEnemy(eid++, "유적 파수체 B", {-6.f, 5.f}, 76, 1, false, true);
        addEnemy(eid++, "고대 공명 수호자", {0.f, 10.f}, 150, 2, true, true);
        break;
    case Archetype::BanditRoadblock:
        enc.subtitle = "불법 도로 검문소 경비 제압 → 통신 교란기 2곳 해제 → 도로 통행 복구";
        enc.stageObjectivesTotal = 2;
        addNode(0, 0, {0.f, 0.f}, "검문 바리케이드 단말 / 통행 복구 정산", {1.f, .52f, .34f, 1.f});
        addNode(1, 2, {7.f, -4.f}, "도로변 교란기 A 해제", {1.f, .64f, .34f, 1.f});
        addNode(2, 2, {-7.f, 4.f}, "도로변 교란기 B 해제", {1.f, .64f, .34f, 1.f});
        addEnemy(eid++, "불법 검문 보초 A", {7.f, 4.f}, 70, 1, false, false);
        addEnemy(eid++, "불법 검문 보초 B", {-7.f, -4.f}, 70, 1, false, false);
        addEnemy(eid++, "검문소 강도 두목", {10.f, 0.f}, 135, 2, true, false);
        break;
    case Archetype::SignalRelayRepair:
        enc.subtitle = "중계탑 전원 2곳 복구 → 신호 조율 또는 드론 격퇴 → 관측 데이터 제출";
        enc.stageObjectivesTotal = 2;
        enc.npcs.push_back({"외곽 통신 기사", models::CharacterType::Engineer, models::Gender::Female,
                            models::HairStyle::Bob, {.30f, .72f, .76f, 1.f}, {0.f, 0.f}, {0.f, 0.f}});
        addNode(0, 0, {0.f, 0.f}, "외곽 중계탑 제어반 / 수리 개시 · 정산", {.34f, .94f, .92f, 1.f});
        addNode(1, 2, {7.5f, 4.5f}, "풍력 보조 발전기 연결", {.38f, .96f, .82f, 1.f});
        addNode(2, 2, {-7.5f, -4.5f}, "안테나 지향각 보정", {.38f, .96f, .82f, 1.f});
        addEnemy(eid++, "오작동 경비 드론 A", {9.f, -4.f}, 64, 1, false, false);
        addEnemy(eid++, "오작동 경비 드론 B", {-9.f, 4.f}, 64, 1, false, false);
        addEnemy(eid++, "고출력 간섭 드론", {0.f, -10.f}, 120, 2, true, false);
        break;
    case Archetype::RelayDefenseHold:
    default:
        enc.subtitle = "냉각 밸브 2곳 조작 · 1파 저지 → 임시 비컨 26초 2웨이브 실시간 방어";
        enc.stageObjectivesTotal = 2;
        enc.defenseHoldTarget = 26.f;
        enc.npcs.push_back({"통신 엔지니어", models::CharacterType::Engineer, models::Gender::Male,
                            models::HairStyle::SidePart, {.34f, .78f, .68f, 1.f}, {0.f, 0.f}, {0.f, 0.f}});
        addNode(0, 0, {0.f, 0.f}, "통신 엔지니어 / 임시 비컨 가동 · 정산", {.32f, .96f, .86f, 1.f});
        addNode(1, 2, {6.f, -5.5f}, "과열 냉각 밸브 A 개방", {.36f, .92f, 1.f, 1.f});
        addNode(2, 2, {-6.f, 5.5f}, "과열 냉각 밸브 B 개방", {.36f, .92f, 1.f, 1.f});
        addEnemy(eid++, "교란 습격 드론 A", {10.f, -6.f}, 60, 1, false, false);
        addEnemy(eid++, "교란 습격 드론 B", {-10.f, 6.f}, 60, 1, false, false);
        addEnemy(eid++, "교란 습격 드론 C", {11.f, 5.f}, 60, 1, false, false);
        addEnemy(eid++, "2파 강습병 A", {12.f, -8.f}, 75, 2, false, false);
        addEnemy(eid++, "2파 강습병 B", {-12.f, -6.f}, 75, 2, false, false);
        addEnemy(eid++, "2파 강습병 C", {12.f, 8.f}, 75, 2, false, false);
        addEnemy(eid++, "비컨 파괴자 (엘리트)", {-12.f, 8.f}, 130, 2, true, false);
        break;
    }
    (void)seed;
}

void WorldEncounters::SpawnWaveEnemies(EncounterInstance &enc, int wave)
{
    for (auto &e : enc.enemies)
    {
        if (e.wave == wave && e.health > 0)
        {
            e.active = true;
            e.alertSeconds = 12.f;
        }
    }
    if (wave == 2)
    {
        enc.wave2Spawned = true;
        HideSmugglerDialogueBoss(enc);
    }
}

void WorldEncounters::BuildLegacyOutskirtsEncounters()
{
    state.worldKey = "legacy_halo";
    state.live.clear();
    struct SeedSpec
    {
        const char *id;
        Archetype type;
        Vector2 anchor;
    };
    const SeedSpec specs[] = {
        {"legacy_convoy_east", Archetype::ConvoyAmbush, {68.f, -14.f}},
        {"legacy_drones_north", Archetype::RogueDroneSwarm, {-44.f, -62.f}},
        {"legacy_smuggler_south", Archetype::SmugglerStandoff, {32.f, 68.f}},
        {"legacy_relay_west", Archetype::RelayDefenseHold, {-78.f, 18.f}},
    };
    for (const auto &sp : specs)
    {
        EncounterInstance enc;
        enc.id = sp.id;
        enc.regionId = "halo_07";
        enc.archetype = sp.type;
        enc.surfaceSpace = false;
        enc.legacyAnchor = sp.anchor;
        BuildArchetypeLayout(enc, HashString(enc.id));
        state.live.push_back(std::move(enc));
    }
    ApplySavedRecords();
}

void WorldEncounters::BuildPlanetSurfaceEncounters()
{
    const auto *session = Game::Get().Surface();
    if (!session || !session->Ready() || !session->Stream().Snapshot() || !session->Stream().Snapshot()->planet)
    {
        return;
    }
    const auto &planet = *session->Stream().Snapshot()->planet;
    world::RelayNetwork keyMaker;
    keyMaker.Bind(planet.terrain.Planet());
    const std::string key = keyMaker.WorldKey();
    if (state.worldKey == key && !state.live.empty())
    {
        return;
    }
    state.worldKey = key;
    state.live.clear();

    std::set<Archetype> usedTypes;
    const double R = planet.terrain.Planet().radiusMeters;
    world::ContentCollision contentCollision;
    world::RouteSpatialIndex routeIndex(planet);
    const auto &surfaceRoutes = planet.SurfaceRoutes();
    std::vector<std::size_t> nearbyRoutes;
    std::map<world::ContentCellKey, world::ContentCell> cellCache;
    auto isAnchorClear = [&](const world::SurfacePoint &pt) -> bool {
        const auto contact = session->Stream().Contact(pt);
        if (!contact.land || contact.heightMeters < world::PlanetTerrain::SeaLevelMeters + 4.0 ||
            contact.slope > 0.24)
        {
            return false;
        }
        if (planet.terrain.FieldReserved(pt, 55.)) return false;
        // Keep clear of all region anchors, relays, city cores, and already-placed encounters.
        for (const auto &a : planet.anchors)
        {
            if (a.location.space == world::SpaceKind::Surface &&
                world::SurfaceGeometry::Distance(R, pt, a.location.position) < 55.0)
            {
                return false;
            }
        }
        for (const auto &rel : planet.relays)
        {
            if (world::SurfaceGeometry::Distance(R, pt, rel.Position()) < 55.0)
            {
                return false;
            }
        }
        for (const auto &other : state.live)
        {
            if (other.surfaceSpace && world::SurfaceGeometry::Distance(R, pt, other.surfaceAnchor) < 90.0)
            {
                return false;
            }
        }
        if (planet.cityCores)
        {
            for (const auto &r : planet.regions)
            {
                if (r.center.space != world::SpaceKind::Surface)
                {
                    continue;
                }
                const auto *core = planet.cityCores->Find(r.definition.id);
                if (!core)
                {
                    continue;
                }
                if (world::SurfaceGeometry::Distance(R, pt, r.center.position) < core->radiusMeters + 48.0)
                {
                    return false;
                }
                if (world::SurfaceGeometry::Distance(R, pt, r.center.position) < r.boundingRadiusMeters + 60.0)
                {
                    const auto loc = world::SurfaceGeometry::ToLocal(r.frame, pt, R);
                    if (planet.cityCores->Reserved(planet, r, loc, 36.0))
                    {
                        return false;
                    }
                }
            }
        }
        // Check procedural buildings/structures across the full ~36m encounter arena footprint.
        if (contentCollision.Blocked(planet, pt, 14.0))
        {
            return false;
        }
        const auto localFrame = world::SurfaceGeometry::Frame(pt);
        for (double ringR : {20.0, 34.0})
        {
            for (int k = 0; k < 8; ++k)
            {
                const double a = double(k) * (kPi * 0.25);
                const auto probe =
                    world::SurfaceGeometry::FromLocal(localFrame, {std::cos(a) * ringR, std::sin(a) * ringR, 0.0}, R);
                if (contentCollision.Blocked(planet, probe, 8.0))
                {
                    return false;
                }
            }
        }
        // Reject procedural urban streets and intersections.
        for (const auto &ck : world::ContentLayout::Near(planet, pt, 42.0))
        {
            auto it = cellCache.find(ck);
            if (it == cellCache.end())
            {
                it = cellCache.emplace(ck, world::ContentLayout::Generate(planet, ck)).first;
            }
            const auto &cell = it->second;
            for (const auto &inter : cell.intersections)
            {
                if (world::SurfaceGeometry::Distance(R, pt, inter.center) < inter.radiusMeters + 22.0)
                {
                    return false;
                }
            }
            const auto ptFrame = world::SurfaceGeometry::Frame(pt);
            for (const auto &st : cell.streets)
            {
                const double clearDist = (std::max)(st.widthMeters, st.startWidthMeters) * 0.5 + st.sidewalkMeters + 20.0;
                for (size_t si = 1; si < st.points.size(); ++si)
                {
                    const auto a = world::SurfaceGeometry::ToLocal(ptFrame, st.points[si - 1], R);
                    const auto b = world::SurfaceGeometry::ToLocal(ptFrame, st.points[si], R);
                    const double dx = b.x - a.x, dy = b.y - a.y, len2 = dx * dx + dy * dy;
                    const double t = len2 > 1e-4 ? std::clamp(-(a.x * dx + a.y * dy) / len2, 0., 1.) : 0.;
                    if (std::hypot(a.x + dx * t, a.y + dy * t) < clearDist)
                    {
                        return false;
                    }
                }
            }
        }
        // Reject intercity highways using true point-to-segment distance (not sparse vertices).
        routeIndex.QueryInto(pt, 56.0, nearbyRoutes);
        const auto hwyFrame = world::SurfaceGeometry::Frame(pt);
        for (const auto idx : nearbyRoutes)
        {
            const auto &edge = surfaceRoutes[idx];
            if (edge.mode != world::RouteMode::Road)
            {
                continue;
            }
            for (size_t ei = 1; ei < edge.points.size(); ++ei)
            {
                const auto a = world::SurfaceGeometry::ToLocal(hwyFrame, edge.points[ei - 1], R);
                const auto b = world::SurfaceGeometry::ToLocal(hwyFrame, edge.points[ei], R);
                const double dx = b.x - a.x, dy = b.y - a.y, len2 = dx * dx + dy * dy;
                const double t = len2 > 1e-4 ? std::clamp(-(a.x * dx + a.y * dy) / len2, 0., 1.) : 0.;
                if (std::hypot(a.x + dx * t, a.y + dy * t) < 26.0)
                {
                    return false;
                }
            }
        }
        return true;
    };
    auto findClearAnchor = [&](const world::SurfacePoint &originPt, double minDist, double maxDist,
                               std::uint64_t seed) -> std::optional<world::SurfacePoint> {
        const auto frame = world::SurfaceGeometry::Frame(originPt);
        constexpr int kRings = 6;
        constexpr int kAngles = 16;
        for (int ring = 0; ring < kRings; ++ring)
        {
            const double dist = minDist + (maxDist - minDist) * (double(ring) / double(kRings - 1));
            for (int step = 0; step < kAngles; ++step)
            {
                const int idx = int((seed + std::uint64_t(step) + std::uint64_t(ring * 3)) % kAngles);
                const double ang = double(idx) * (2.0 * kPi / double(kAngles));
                auto cand =
                    world::SurfaceGeometry::FromLocal(frame, {std::cos(ang) * dist, std::sin(ang) * dist, 0.0}, R);
                if (isAnchorClear(cand))
                {
                    cand.altitudeMeters = session->Stream().Contact(cand).heightMeters;
                    return cand;
                }
            }
        }
        return std::nullopt;
    };
    // 1) Region-anchored rich 4-stage encounters across every non-story & outer region
    for (const auto &reg : planet.regions)
    {
        if (reg.center.space != world::SpaceKind::Surface || reg.definition.id == "frontier" ||
            reg.definition.id == "mq00_mine" || reg.definition.id == "n0_outskirts")
        {
            continue;
        }
        if (state.live.size() >= 48)
        {
            break;
        }
        const std::uint64_t h = HashString(reg.definition.id + ":" + key);
        const bool isCity = reg.definition.kind == world::RegionKind::Settlement;
        const double minDist = isCity ? (std::max)(reg.boundingRadiusMeters + 52.0, 260.0) : 48.0;
        const double maxDist = isCity ? minDist + 220.0 : 185.0;
        const auto clearPt = findClearAnchor(reg.access.position, minDist, maxDist, h);
        if (!clearPt)
        {
            continue;
        }
        Archetype type = ArchetypeForRegion(reg.definition.kind, h);
        // Ensure ALL non-special archetypes (0..9 and 13..18) are strongly represented across the planet!
        if (usedTypes.count(type) && reg.definition.kind != world::RegionKind::AncientRuins)
        {
            for (int a = 0; a < int(Archetype::Count); ++a)
            {
                const auto cand = Archetype(a);
                if (cand == Archetype::AncientFauna || cand == Archetype::DroneSalvage ||
                    cand == Archetype::NestContainment)
                {
                    continue;
                }
                if (!usedTypes.count(cand))
                {
                    type = cand;
                    break;
                }
            }
        }
        usedTypes.insert(type);
        EncounterInstance enc;
        enc.id = "enc_" + reg.definition.id;
        enc.regionId = reg.definition.id;
        enc.archetype = type;
        enc.surfaceSpace = true;
        enc.surfaceAnchor = *clearPt;
        BuildArchetypeLayout(enc, h);
        state.live.push_back(std::move(enc));
    }

    int droneSites = 0, nestSites = 0;
    for (const auto &reg : planet.regions)
    {
        if (reg.center.space != world::SpaceKind::Surface || reg.definition.id == "n0_outskirts") continue;
        if (state.live.size() >= 70) break;
        const bool ruins = reg.definition.kind == world::RegionKind::AncientRuins;
        const bool drone = droneSites < 4 && (reg.definition.kind == world::RegionKind::Outpost ||
                                              reg.definition.kind == world::RegionKind::Mine);
        const bool nest = nestSites < 4 && reg.definition.kind == world::RegionKind::Wilderness;
        if (!ruins && !drone && !nest) continue;
        const auto seed = HashString(reg.definition.id+":field_v2:"+key);
        auto point = findClearAnchor(reg.access.position, 82., 240., seed);
        if (!point) continue;
        EncounterInstance enc;
        enc.id = "field_v2_"+reg.definition.id;
        enc.regionId = reg.definition.id;
        enc.archetype = ruins ? Archetype::AncientFauna : drone ? Archetype::DroneSalvage : Archetype::NestContainment;
        enc.surfaceSpace = true;
        enc.surfaceAnchor = *point;
        BuildArchetypeLayout(enc, seed);
        state.live.push_back(std::move(enc));
        if (drone) ++droneSites;
        if (nest) ++nestSites;
    }
    // 2) Roaming roadside & wilderness dynamic encounter pockets safely outside Halo urban perimeter
    const auto *halo = planet.regions.empty() ? nullptr : &planet.regions.front();
    if (halo)
    {
        const double haloOuter = (std::max)(halo->boundingRadiusMeters + 58.0, 290.0);
        const Archetype roamTypes[] = {Archetype::ConvoyAmbush,     Archetype::RogueDroneSwarm,
                                       Archetype::SmugglerStandoff, Archetype::RelayDefenseHold,
                                       Archetype::CrashedFreighter, Archetype::MissingPatrol};
        for (size_t i = 0; i < 6; ++i)
        {
            const std::uint64_t seed = HashString("roam_" + std::to_string(i) + ":" + key) + i * 3;
            const auto clearPt =
                findClearAnchor(halo->access.position, haloOuter + double(i % 2) * 55.0, haloOuter + 260.0, seed);
            if (!clearPt)
            {
                continue;
            }
            EncounterInstance enc;
            enc.id = "roam_" + std::to_string(i);
            enc.regionId = halo->definition.id;
            enc.archetype = roamTypes[i];
            enc.surfaceSpace = true;
            enc.surfaceAnchor = *clearPt;
            BuildArchetypeLayout(enc, HashString(enc.id + key));
            state.live.push_back(std::move(enc));
        }
    }
    // 3) Inter-regional highway & open-wilderness corridor encounters so traveling between regions feels alive!
    {
        const Archetype corridorTypes[] = {Archetype::StrandedTraveler,      Archetype::BanditRoadblock,
                                           Archetype::FieldCampTrade,        Archetype::MeteoriteCrash,
                                           Archetype::SignalRelayRepair,     Archetype::AncientMonolithPuzzle};
        size_t corridorIdx = 0;
        const size_t stride = (std::max)(size_t(1), surfaceRoutes.size() / 24u);
        for (size_t ci = 0; ci < surfaceRoutes.size() && state.live.size() < 92; ci += stride)
        {
            const auto &conn = surfaceRoutes[ci];
            if (conn.mode != world::RouteMode::Road || conn.points.size() < 2 ||
                (planet.HasSurfaceRoadNetwork() && (conn.serviceRoad || conn.lengthMeters < 140.)))
            {
                continue;
            }
            const auto &mid = conn.points[conn.points.size() / 2];
            const std::uint64_t seed = HashString("corridor_" + std::to_string(ci) + ":" + key);
            const auto clearPt = findClearAnchor(mid, 42.0, 175.0, seed);
            if (!clearPt)
            {
                continue;
            }
            Archetype chosen = corridorTypes[corridorIdx % std::size(corridorTypes)];
            for (const auto cand : corridorTypes)
            {
                if (!usedTypes.count(cand))
                {
                    chosen = cand;
                    break;
                }
            }
            usedTypes.insert(chosen);
            EncounterInstance enc;
            enc.id = "corridor_" + std::to_string(corridorIdx++);
            enc.regionId = "wilderness";
            enc.archetype = chosen;
            enc.surfaceSpace = true;
            enc.surfaceAnchor = *clearPt;
            BuildArchetypeLayout(enc, seed);
            state.live.push_back(std::move(enc));
        }
    }
    ApplySavedRecords();
    Game::Get().RefreshSurfaceCollision();
}

bool WorldEncounters::OverlapsQuestSite(const world::GeneratedPlanet &planet, const world::SurfacePoint &point,
                                        double marginMeters) const
{
    if (state.live.empty())
    {
        return false;
    }
    const double R = planet.terrain.Planet().radiusMeters;
    const double quickLimit = marginMeters + 24.0;
    for (const auto &enc : state.live)
    {
        if (!enc.surfaceSpace)
        {
            continue;
        }
        if (world::SurfaceGeometry::Distance(R, point, enc.surfaceAnchor) > quickLimit)
        {
            continue;
        }
        if (world::SurfaceGeometry::Distance(R, point, enc.surfaceAnchor) < marginMeters)
        {
            return true;
        }
        const auto frame = world::SurfaceGeometry::Frame(enc.surfaceAnchor);
        const auto loc = world::SurfaceGeometry::ToLocal(frame, point, R);
        for (const auto &node : enc.nodes)
        {
            if (std::hypot(loc.x - double(node.offset.x), loc.y - double(node.offset.y)) < marginMeters)
            {
                return true;
            }
        }
        for (const auto &npc : enc.npcs)
        {
            if (std::hypot(loc.x - double(npc.offset.x), loc.y - double(npc.offset.y)) < marginMeters)
            {
                return true;
            }
        }
    }
    return false;
}

void WorldEncounters::PopulateForCurrentWorld()
{
    const auto &w = Game::Get().GetState();
    if (w.surfaceExploration)
    {
        BuildPlanetSurfaceEncounters();
    }
    else if (state.worldKey != "legacy_halo" || state.live.empty())
    {
        BuildLegacyOutskirtsEncounters();
    }
}

void WorldEncounters::SyncSaveRecords()
{
    // A load may be followed by another save before the surface is populated.
    if (state.live.empty())
        return;
    state.saved.clear();
    for (const auto &enc : state.live)
    {
        if (enc.phase == Phase::Dormant && !enc.discoveredNotified && enc.stageObjectivesDone == 0 && !enc.rewardClaimed)
        {
            continue;
        }
        state.saved.push_back({enc.id, enc.archetype, enc.phase, enc.choice, enc.stageObjectivesDone, enc.rewardClaimed});
        auto &bits = state.saved.back().completedNodeMask;
        bits = kFieldProgress | (enc.quietResolution ? kQuiet : 0ull);
        for (const auto &node : enc.nodes)
        {
            if (node.hiddenUntilScanned && node.revealed)
                bits |= kScanned;
            if ((node.requiredStage == 2 || (enc.archetype == Archetype::SmugglerStandoff && node.requiredStage == 3)) &&
                node.completed && node.index >= 0 && node.index < 16)
                bits |= 1ull << node.index;
        }
        for (const auto &enemy : enc.enemies)
            if (enemy.id >= 1 && enemy.id <= 16 && enemy.health <= 0)
                bits |= 1ull << (kEnemyShift + enemy.id - 1);
        if (enc.archetype == Archetype::RelayDefenseHold)
        {
            bits |= std::uint64_t(std::clamp(enc.beaconHealth, 0, 100)) << kHealthShift;
            bits |= std::uint64_t(std::lround(enc.defenseHoldSeconds * 100.f)) << kTimerShift;
        }
    }
}

void WorldEncounters::ApplySavedRecords()
{
    for (const auto &rec : state.saved)
    {
        auto *enc = FindLive(rec.id);
        if (!enc || rec.archetype != enc->archetype)
            continue;
        enc->discoveredNotified = true;
        enc->phase = rec.phase;
        enc->choice = rec.choice;
        enc->stageObjectivesDone = rec.stageObjectivesDone;
        enc->rewardClaimed = rec.rewardClaimed;
        const auto bits = rec.completedNodeMask;
        const bool extended = (bits & kFieldProgress) != 0;
        enc->quietResolution = extended && (bits & kQuiet) != 0;
        const bool smuggler = enc->archetype == Archetype::SmugglerStandoff;
        const bool relay = enc->archetype == Archetype::RelayDefenseHold;
        if (extended && relay)
        {
            enc->beaconHealth = std::clamp(int((bits >> kHealthShift) & 255), 10, 100);
            enc->defenseHoldSeconds = (std::min)(enc->defenseHoldTarget, float((bits >> kTimerShift) & 65535) * .01f);
        }
        int marked = 0;
        bool raidChosen = false;
        for (auto &node : enc->nodes)
        {
            if (node.hiddenUntilScanned && (bits & kScanned))
                node.revealed = true;
            const bool done = node.index >= 0 && node.index < 16 && (bits & (1ull << node.index));
            if (node.requiredStage == 2 && enc->phase == Phase::Stage2)
            {
                node.completed = (bits & kNodeMask) ? done : marked < rec.stageObjectivesDone;
                if (node.completed) ++marked;
            }
            if (smuggler && node.requiredStage == 3 && done)
                raidChosen = node.completed = true;
            // Keep stage zero available for reporting, including restored raids.
            if (enc->phase == Phase::Completed || (node.requiredStage > 0 && node.requiredStage < int(enc->phase)))
                node.completed = true;
        }
        for (auto &enemy : enc->enemies)
        {
            if (enc->phase >= Phase::Stage4 ||
                (extended && enemy.id >= 1 && enemy.id <= 16 && (bits & (1ull << (kEnemyShift + enemy.id - 1)))))
            {
                enemy.health = 0;
                enemy.active = false;
            }
        }
        if (enc->phase == Phase::Stage1 ||
            (extended && ((GuardedObjectives(enc->archetype) && (enc->phase == Phase::Stage2 || enc->phase == Phase::Stage3)) ||
                          (FieldChallenge(enc->archetype) && enc->phase == Phase::Stage3))))
            SpawnWaveEnemies(*enc, 1);
        if (enc->archetype == Archetype::NestContainment && enc->phase == Phase::Stage2 && rec.stageObjectivesDone > 0)
            SpawnWaveEnemies(*enc, 2);
        if (enc->phase == Phase::Stage3)
        {
            if ((!smuggler || raidChosen) && (!relay || enc->defenseHoldSeconds >= 10.f))
                SpawnWaveEnemies(*enc, 2);
            if (HasEscort(enc->archetype) && AliveEnemies(*enc) == 0)
                SetEscort(*enc, false);
        }
        if (enc->phase == Phase::Stage4)
        {
            if (HasEscort(enc->archetype))
                SetEscort(*enc, true);
            if (smuggler)
            {
                enc->wave2Spawned = true;
                HideSmugglerDialogueBoss(*enc);
            }
        }
    }
}

void WorldEncounters::Update(float dt)
{
    scannerCooldown = (std::max)(0.f, scannerCooldown - dt);
    if (scannerPulseRadius > 0.f)
    {
        scannerPulseRadius += dt * 42.f;
        if (scannerPulseRadius > 140.f)
        {
            scannerPulseRadius = 0.f;
        }
    }
    const auto &w = Game::Get().GetState();
    if (HospitalRecovery::Active())
    {
        return;
    }
    const auto &arc = story::StoryArc::Get();
    if (w.IsInsideAny() || game::GameLevels::Mine().IsActive() || game::GameLevels::Chapter().IsActive() ||
        arc.IsStandaloneInteriorActive())
    {
        // Keep the selected field lead while the interior owns guidance.
        return;
    }
    PopulateForCurrentWorld();

    for (auto &enc : state.live)
    {
        if (enc.surfaceSpace && arc.IsOutdoorSurfaceActive())
        {
            const auto local = arc.SurfaceLocalFrom(enc.surfaceAnchor, arc.State().activeZone);
            if (local && Game::Distance(*local, {22.f, 22.f}) < 50.f)
            {
                enc.activeInRange = false;
                continue;
            }
        }
        const auto playerOffOpt = PlayerOffsetIn(enc);
        if (!playerOffOpt)
        {
            enc.activeInRange = false;
            continue;
        }
        const Vector2 pOff = *playerOffOpt;
        const float distToCenter = std::hypot(pOff.x, pOff.y);
        const float wakeRange = enc.surfaceSpace ? 190.f : 42.f;
        enc.activeInRange = distToCenter <= wakeRange;
        if (!enc.activeInRange)
        {
            continue;
        }
        if (!enc.discoveredNotified && enc.phase == Phase::Dormant && distToCenter <= (enc.surfaceSpace ? 130.f : 26.f))
        {
            enc.discoveredNotified = true;
            const std::string hint = enc.archetype == Archetype::AncientFauna ? "65 m 안쪽은 위험합니다"
                                   : enc.surfaceSpace ? "J 현장 신호에서 추적" : "근처에서 E 확인";
            Game::Get().ShowNotice(enc.title + " · " + std::to_string(int(distToCenter * (enc.surfaceSpace ? 1.f : 2.f))) +
                                   " m · " + hint);
        }
        if (enc.phase == Phase::Completed)
        {
            continue;
        }

        // Native wildlife is a geographic hazard, independent of accepting a quest.
        if (enc.archetype == Archetype::AncientFauna && enc.phase == Phase::Dormant && distToCenter < 65.f)
        {
            enc.phase = Phase::Stage3;
            SpawnWaveEnemies(enc, 2);
            SyncSaveRecords();
        }
        // RelayDefenseHold 26-second live wave defense timer!
        if (enc.archetype == Archetype::RelayDefenseHold && enc.phase == Phase::Stage3)
        {
            enc.defenseHoldSeconds = (std::min)(enc.defenseHoldTarget, enc.defenseHoldSeconds + dt);
            if (!enc.wave2Spawned && enc.defenseHoldSeconds >= 10.f)
            {
                SpawnWaveEnemies(enc, 2);
                Game::Get().ShowNotice("임시 중계 비컨 방어: 2파 강습 부대 출현! 비컨을 지켜내세요!");
            }
            if (enc.defenseHoldSeconds >= enc.defenseHoldTarget && AliveEnemies(enc) == 0)
            {
                enc.phase = Phase::Stage4;
                Game::Get().ShowNotice("중계 비컨 동기화 100% 완료! 통신 엔지니어에게 보상을 수령하세요.");
                SyncSaveRecords();
            }
        }

        // Enemy AI (combat against player, and against beacon during RelayDefenseHold)
        const bool playerInAircraft = w.aircraft.mounted;
        const float unitScale = enc.surfaceSpace ? 2.f : 1.f;
        for (auto &e : enc.enemies)
        {
            if (e.health <= 0 && e.impact.ragdoll && e.impact.seconds > 0.f)
            {
                const float hSpd = std::hypot(e.impact.velocity.x, e.impact.velocity.y);
                if (hSpd > .02f)
                {
                    e.offset.x += e.impact.velocity.x * unitScale * dt;
                    e.offset.y += e.impact.velocity.y * unitScale * dt;
                }
                e.impact.StepRagdollVertical(dt);
                continue;
            }
            if (!e.active || e.health <= 0)
            {
                continue;
            }
            e.hitFlash = (std::max)(0.f, e.hitFlash - dt * 4.f);
            const float dPlayer = Game::Distance(e.offset, pOff);
            if (!playerInAircraft && dPlayer < 20.f * unitScale)
            {
                e.alertSeconds = 8.f;
            }
            else
            {
                e.alertSeconds = (std::max)(0.f, e.alertSeconds - dt);
            }
            const bool beaconHoldActive = enc.archetype == Archetype::RelayDefenseHold && enc.phase == Phase::Stage3;
            if (e.alertSeconds <= 0.f && !beaconHoldActive)
            {
                e.moving = false;
                continue;
            }
            if (playerInAircraft && !beaconHoldActive)
            {
                // Ground encounter enemies cannot target, chase, or strike a pilot inside an aircraft.
                e.moving = false;
                continue;
            }
            const bool attackBeacon = beaconHoldActive &&
                                      (playerInAircraft || std::hypot(e.offset.x, e.offset.y) < dPlayer);
            const Vector2 targetPos = attackBeacon ? Vector2{0.f, 0.f} : pOff;
            const float dist = Game::Distance(e.offset, targetPos);
            const float aim = std::atan2(targetPos.y - e.offset.y, targetPos.x - e.offset.x);
            e.yaw = aim;
            const float desired = (e.meleeOnly ? 1.1f : 6.2f) * unitScale;
            const float speed = (e.meleeOnly ? 3.1f : 2.3f) * unitScale;
            e.moving = dist > desired;
            if (e.moving)
            {
                e.offset.x += std::cos(aim) * speed * dt;
                e.offset.y += std::sin(aim) * speed * dt;
            }
            e.fireCooldown -= dt;
            if (e.meleeOnly)
            {
                if (dist <= 1.45f * unitScale && e.fireCooldown <= 0.f)
                {
                    e.fireCooldown = 1.1f;
                    e.attackedAt = Game::Get().GetState().animationTimeSeconds;
                    if (attackBeacon)
                    {
                        enc.beaconHealth = (std::max)(10, enc.beaconHealth - 6);
                    }
                    else
                    {
                        DamagePlayer(e.isBoss ? 14 : 10);
                        if (HospitalRecovery::Active()) return; // The fight layout was rebuilt.
                    }
                }
            }
            else if (dist <= 15.f * unitScale && e.fireCooldown <= 0.f)
            {
                e.fireCooldown = e.isBoss ? 0.95f : 1.35f;
                e.attackedAt = Game::Get().GetState().animationTimeSeconds;
                if (attackBeacon)
                {
                    enc.beaconHealth = (std::max)(10, enc.beaconHealth - 4);
                    enc.tracers.push_back({e.offset, {0.f, 0.f}, {1.f, .44f, .32f, .9f}, .14f});
                }
                else
                {
                    const float bSpd = 14.f * unitScale;
                    enc.bullets.push_back(
                        {e.offset, {std::cos(aim) * bSpd, std::sin(aim) * bSpd}, 1.2f, e.isBoss ? 12 : 8, false});
                    enc.tracers.push_back({e.offset,
                                           {e.offset.x + std::cos(aim) * 2.4f * unitScale,
                                            e.offset.y + std::sin(aim) * 2.4f * unitScale},
                                           {1.f, .44f, .34f, .9f},
                                           .12f});
                }
            }
        }

        // Escort NPCs moving toward safety point during Stage 3
        bool anyEscortPending = false;
        for (auto &npc : enc.npcs)
        {
            if (!npc.escorting || npc.arrived)
            {
                continue;
            }
            if (enc.surfaceSpace && (playerInAircraft || Game::Distance(pOff, npc.offset) > 14.f))
            {
                anyEscortPending = true;
                continue;
            }
            const float d = Game::Distance(npc.offset, npc.escortTarget);
            if (d > .9f * unitScale)
            {
                const float ang = std::atan2(npc.escortTarget.y - npc.offset.y, npc.escortTarget.x - npc.offset.x);
                npc.yaw = ang;
                npc.offset.x += std::cos(ang) * 2.8f * unitScale * dt;
                npc.offset.y += std::sin(ang) * 2.8f * unitScale * dt;
                anyEscortPending = true;
            }
            else
            {
                npc.arrived = true;
                npc.rescued = true;
                npc.escorting = false;
            }
        }
        if (enc.phase == Phase::Stage3 && !anyEscortPending && AliveEnemies(enc) == 0 && HasEscort(enc.archetype))
        {
            SetEscort(enc, true);
            enc.phase = Phase::Stage4;
            Game::Get().ShowNotice(enc.title + " · 전원 도착! " + enc.npcs.front().name + "에게 보고하세요 [E]");
            SyncSaveRecords();
        }

        // Bullets & tracers
        for (auto &b : enc.bullets)
        {
            if (b.life <= 0.f)
            {
                continue;
            }
            b.life -= dt;
            b.offset.x += b.velocity.x * dt;
            b.offset.y += b.velocity.y * dt;
            if (!b.playerOwned && !playerInAircraft && Game::Distance(b.offset, pOff) <= .55f * unitScale &&
                !w.playerMotion.mobility.Dodging())
            {
                b.life = 0.f;
                DamagePlayer(b.damage);
                if (HospitalRecovery::Active()) return;
            }
        }
        enc.bullets.erase(std::remove_if(enc.bullets.begin(), enc.bullets.end(),
                                         [](const EncounterBullet &b) { return b.life <= 0.f; }),
                          enc.bullets.end());
        for (auto &tr : enc.tracers)
        {
            tr.life -= dt;
        }
        enc.tracers.erase(std::remove_if(enc.tracers.begin(), enc.tracers.end(),
                                         [](const EncounterTracer &t) { return t.life <= 0.f; }),
                          enc.tracers.end());
    }
}

void WorldEncounters::DamagePlayer(int amount)
{
    auto &w = Game::Get().GetState();
    if (HospitalRecovery::Active() || w.aircraft.mounted || w.playerMotion.mobility.Invulnerable())
    {
        return;
    }
    if (w.car.mounted && w.car.health > 0)
    {
        w.car.health = (std::max)(0, w.car.health - (std::max)(1, amount / 2));
        if (w.car.health == 0)
        {
            w.car.mounted = false;
            w.car.velocity = {};
            w.car.speed = 0;
            w.car.wreckSeconds = (std::max)(w.car.wreckSeconds, .01f);
        }
        return;
    }
    auto &player = Game::Get().Player();
    const int reduced = (std::max)(1, amount - player.defense / 3);
    player.health = (std::max)(0, player.health - reduced);
    w.InterruptDodge();
    if (player.health <= 0)
    {
        HospitalRecovery::Begin();
    }
}

void WorldEncounters::DamageEnemy(EncounterInstance &enc, EncounterEnemy &enemy, int damage, bool playerOwned)
{
    if (!enemy.active || enemy.health <= 0 || !playerOwned)
    {
        return;
    }
    enemy.health = (std::max)(0, enemy.health - damage);
    enemy.hitFlash = 1.f;
    enemy.damagedAt = Game::Get().GetState().animationTimeSeconds;
    enemy.alertSeconds = 12.f;
    if (enemy.health <= 0)
    {
        enemy.active = false;
        if (enemy.kind == EncounterEnemyKind::Human)
        {
            const float yaw = enemy.yaw;
            enemy.impact.StartRagdoll({-std::cos(yaw) * 2.8f, -std::sin(yaw) * 2.8f}, yaw, float(enemy.id));
        }
        auto &player = Game::Get().Player();
        game::GameLevels::Mine().AddExperience(enemy.isBoss ? 55 : 22);
        player.credits = (std::min)(game::PlayerStats::kMaximumCredits, player.credits + (enemy.isBoss ? 40 : 12));
        if (enemy.isBoss)
        {
            player.salvage = (std::min)(9999, player.salvage + 1);
            Game::Get().ShowNotice(enemy.label + " 격파! (+55 XP · +40 Cr · 고철 +1)");
        }
        AdvanceStageIfReady(enc);
    }
}

void WorldEncounters::AdvanceStageIfReady(EncounterInstance &enc)
{
    if (enc.phase == Phase::Stage1 && AliveEnemies(enc, 1) == 0)
    {
        enc.phase = Phase::Stage2;
        Game::Get().ShowNotice(enc.title + " · " + ActionFor(enc));
        SyncSaveRecords();
        return;
    }
    if (enc.phase == Phase::Stage3 && AliveEnemies(enc) == 0)
    {
        if (HasEscort(enc.archetype))
        {
            SetEscort(enc, false);
            Game::Get().ShowNotice(enc.title + (enc.surfaceSpace ? " · 14 m 안에서 일행과 함께 이동하세요 [V]"
                                                               : " · 일행이 안전 지점으로 이동합니다."));
            SyncSaveRecords();
            return;
        }
        if (enc.archetype == Archetype::RelayDefenseHold && enc.defenseHoldSeconds < enc.defenseHoldTarget)
        {
            return;
        }
        enc.phase = Phase::Stage4;
        Game::Get().ShowNotice(enc.title + " · " + ActionFor(enc));
        SyncSaveRecords();
    }
}

bool WorldEncounters::DamageNode(EncounterInstance &enc, Vector2 point, int damage)
{
    if (enc.archetype != Archetype::NestContainment || enc.phase != Phase::Stage2 || damage <= 0) return false;
    for (auto &node : enc.nodes)
    {
        if (node.requiredStage != 2 || node.completed || Game::Distance(point, node.offset) > (enc.surfaceSpace ? 2.2f : 1.1f)) continue;
        node.integrity = (std::max)(0, node.integrity-damage);
        node.damagedAt = Game::Get().GetState().animationTimeSeconds;
        if (node.integrity == 0)
        {
            node.completed = true;
            ++enc.stageObjectivesDone;
            SpawnWaveEnemies(enc, 2);
            if (enc.stageObjectivesDone >= enc.stageObjectivesTotal)
            {
                enc.phase = Phase::Stage3;
                AdvanceStageIfReady(enc);
            }
            if (enc.phase != Phase::Stage4)
                Game::Get().ShowNotice("공명 둥지 파괴 (" + std::to_string(enc.stageObjectivesDone) + "/3) · " + ActionFor(enc));
            SyncSaveRecords();
        }
        return true;
    }
    return false;
}

bool WorldEncounters::HitAtWorldPoint(const world::SurfacePoint &point, int damage, bool playerOwned)
{
    if (!playerOwned)
    {
        return false;
    }
    const auto *session = Game::Get().Surface();
    if (!session || !session->Ready())
    {
        return false;
    }
    for (auto &enc : state.live)
    {
        if (!enc.surfaceSpace || !enc.activeInRange || enc.phase == Phase::Completed)
        {
            continue;
        }
        const auto frame = world::SurfaceGeometry::Frame(enc.surfaceAnchor);
        const auto rel = world::SurfaceAtlas::Project(frame, point, session->Planet().radiusMeters);
        const double groundAlt = session->Stream().Contact(point).heightMeters;
        if (std::abs(point.altitudeMeters - (groundAlt + 1.0)) > 2.6)
        {
            continue;
        }
        const Vector2 hitOff{float(rel.x), float(rel.y)};
        if (DamageNode(enc, hitOff, damage)) return true;
        for (auto &e : enc.enemies)
        {
            if (e.active && e.health > 0 && Game::Distance(hitOff, e.offset) <= e.radius * 2.f + .8f)
            {
                DamageEnemy(enc, e, damage, true);
                return true;
            }
        }
    }
    return false;
}

bool WorldEncounters::HitAtLegacyPoint(Vector2 pos, int damage, bool playerOwned)
{
    if (!playerOwned)
    {
        return false;
    }
    for (auto &enc : state.live)
    {
        if (enc.surfaceSpace || !enc.activeInRange || enc.phase == Phase::Completed)
        {
            continue;
        }
        const Vector2 hitOff{pos.x - enc.legacyAnchor.x, pos.y - enc.legacyAnchor.y};
        if (DamageNode(enc, hitOff, damage)) return true;
        for (auto &e : enc.enemies)
        {
            if (e.active && e.health > 0 && Game::Distance(hitOff, e.offset) <= e.radius + .45f)
            {
                DamageEnemy(enc, e, damage, true);
                return true;
            }
        }
    }
    return false;
}

bool WorldEncounters::TryMelee(Vector2 playerPos, float yaw, bool surfaceMode)
{
    bool hit = false;
    const auto *session = surfaceMode ? Game::Get().Surface() : nullptr;
    const int attackBonus = (std::max)(0, Game::Get().Player().attack - 18);
    const int meleeDmg = 36 + attackBonus;
    for (auto &enc : state.live)
    {
        if (enc.surfaceSpace != surfaceMode || !enc.activeInRange || enc.phase == Phase::Completed)
        {
            continue;
        }
        const auto pOffOpt = PlayerOffsetIn(enc);
        if (!pOffOpt)
        {
            continue;
        }
        float localYaw = yaw;
        if (surfaceMode && session && session->Ready())
        {
            const auto encFrame = world::SurfaceGeometry::Frame(enc.surfaceAnchor);
            const auto dir = world::SurfaceGeometry::TransformDirection(
                {std::cos(yaw), std::sin(yaw), 0.}, session->Origin(), encFrame);
            localYaw = float(std::atan2(dir.y, dir.x));
            const double groundAlt = session->Stream().Contact(session->Pose().origin).heightMeters;
            if (std::abs(session->Pose().origin.altitudeMeters - groundAlt) > 2.2)
            {
                continue;
            }
        }
        if (enc.archetype == Archetype::NestContainment && enc.phase == Phase::Stage2)
            for (auto &node : enc.nodes)
                if (!node.completed && node.requiredStage == 2 && Game::Distance(*pOffOpt,node.offset) < (surfaceMode ? 3.8f : 1.9f) &&
                    std::fabs(WrapAngle(std::atan2(node.offset.y-pOffOpt->y,node.offset.x-pOffOpt->x)-localYaw)) < 1.35f)
                    hit |= DamageNode(enc,node.offset,meleeDmg);
        const float reach = surfaceMode ? 3.8f : 1.9f;
        for (auto &e : enc.enemies)
        {
            if (!e.active || e.health <= 0)
            {
                continue;
            }
            const float d = Game::Distance(*pOffOpt, e.offset);
            if (d <= reach + e.radius)
            {
                const float ang = std::atan2(e.offset.y - pOffOpt->y, e.offset.x - pOffOpt->x);
                if (std::fabs(WrapAngle(ang - localYaw)) <= 1.35f)
                {
                    DamageEnemy(enc, e, meleeDmg, true);
                    hit = true;
                }
            }
        }
    }
    (void)playerPos;
    return hit;
}

bool WorldEncounters::TriggerScannerPing()
{
    if (scannerCooldown > 0.f)
    {
        Game::Get().ShowNotice("스캐너 재충전 · " + std::to_string(int(std::ceil(scannerCooldown))) + "초");
        return false;
    }
    PopulateForCurrentWorld();
    const auto &w = Game::Get().GetState();
    if (w.surfaceExploration && (!Game::Get().Surface() || !Game::Get().Surface()->Ready())) return false;
    scannerCooldown = 4.f;
    scannerPulseRadius = 1.f;
    scannerSurfaceSpace = w.surfaceExploration;
    if (w.surfaceExploration && Game::Get().Surface() && Game::Get().Surface()->Ready())
    {
        scannerOriginSurface = Game::Get().Surface()->Pose().origin;
    }
    else
    {
        scannerOriginLegacy = w.playerPosition;
    }

    const auto *session = Game::Get().Surface();
    const bool extended = RelayOnline();
    const float radius = w.surfaceExploration ? (extended ? 2000.f : 750.f) : 40.f;
    int revealed = 0, found = 0;
    const EncounterInstance *nearest = nullptr;
    float best = radius + 1.f;
    for (auto &enc : state.live)
    {
        if (enc.surfaceSpace != w.surfaceExploration || enc.phase == Phase::Completed)
            continue;
        if (enc.surfaceSpace && (!session || !session->Ready()))
            continue;
        const float d = enc.surfaceSpace
            ? float(world::SurfaceGeometry::Distance(session->Planet().radiusMeters, session->Pose().origin, enc.surfaceAnchor))
            : Game::Distance(w.playerPosition, enc.legacyAnchor);
        if (d > radius) continue;
        if (enc.phase == Phase::Dormant && !enc.discoveredNotified)
        {
            enc.discoveredNotified = true;
            ++found;
        }
        if (d < best)
        {
            best = d;
            nearest = &enc;
        }
        if (d <= (enc.surfaceSpace ? 180.f : 40.f))
            for (auto &node : enc.nodes)
                if (node.hiddenUntilScanned && !node.revealed && !node.completed)
                {
                    node.revealed = true;
                    ++revealed;
                }
    }
    if (found || revealed) SyncSaveRecords();
    if (revealed)
        Game::Get().ShowNotice("은폐된 목표 " + std::to_string(revealed) + "곳 확인 · 가까운 목표부터 조사하세요");
    else if (found && w.surfaceExploration)
        Game::Get().ShowNotice("새 현장 신호 " + std::to_string(found) + "건 · J → 현장 신호에서 위치 확인");
    else if (nearest)
    {
        Vector2 delta{};
        if (nearest->surfaceSpace)
        {
            const auto local = world::SurfaceGeometry::ToLocal(world::SurfaceGeometry::Frame(session->Pose().origin),
                                                               nearest->surfaceAnchor, session->Planet().radiusMeters);
            delta = {float(local.x), float(local.y)};
        }
        else
            delta = {nearest->legacyAnchor.x - w.playerPosition.x, w.playerPosition.y - nearest->legacyAnchor.y};
        static constexpr const char *directions[] = {"동", "북동", "북", "북서", "서", "남서", "남", "남동"};
        const int sector = (int(std::round(std::atan2(delta.y, delta.x) * 4.f / kPi)) + 8) % 8;
        const std::string bearing = best > 3.f ? std::string(directions[sector]) + "쪽 " : "현장 ";
        Game::Get().ShowNotice(nearest->title + " · " + bearing +
                               std::to_string(int(best * (nearest->surfaceSpace ? 1.f : 2.f))) +
                               " m" + (w.surfaceExploration ? " · J 현장 신호" : ""));
    }
    else if (w.surfaceExploration && !story::StoryArc::Get().IsOutdoorSurfaceActive())
        Game::Get().ShowNotice(extended ? "반경 2 km 안에 미해결 신호가 없습니다." : "반경 750 m 안에 미해결 신호가 없습니다.");
    return nearest != nullptr;
}

bool WorldEncounters::HasNearbyInteraction() const
{
    return !NearbyInteractionLabel().empty();
}

std::string WorldEncounters::NearbyInteractionLabel() const
{
    const auto &w = Game::Get().GetState();
    for (const auto &enc : state.live)
    {
        if (enc.surfaceSpace != w.surfaceExploration || !enc.activeInRange ||
            (enc.phase == Phase::Completed && !enc.IsTradingPost()))
        {
            continue;
        }
        const auto pOffOpt = PlayerOffsetIn(enc);
        if (!pOffOpt)
        {
            continue;
        }
        if (enc.IsTradingPost() && Game::Distance(*pOffOpt, {}) <= 6.f)
            return "유랑 상인 · 회복 키트 교환";
        if (const auto *node = InteractionNode(enc, *pOffOpt))
            return node->label;
    }
    return "";
}

void WorldEncounters::OpenBriefingDialogue(EncounterInstance &enc)
{
    const std::string encId = enc.id;
    Dialogue::Start(
        "enc/brief/" + enc.id,
        {{"b1", enc.npcs.empty() ? "현장 단말" : enc.npcs.front().name, "현장 요청 · 1/4단계",
          std::string(FieldMessage(enc.archetype)) + "\n" + enc.subtitle,
          {{"accept", "의뢰를 수락하고 즉시 투입한다"}, {"later", "잠시 정비한 뒤 다시 온다"}}}},
        [this, encId](const std::string &choice) {
            auto *live = FindLive(encId);
            if (!live || live->phase != Phase::Dormant || choice != "accept")
            {
                return;
            }
            live->discoveredNotified = true;
            Track(live->id);
            if (live->archetype == Archetype::ConvoyAmbush || live->archetype == Archetype::DroneSalvage ||
                live->archetype == Archetype::NestContainment)
            {
                live->phase = Phase::Stage1;
                SpawnWaveEnemies(*live, 1);
                Game::Get().ShowNotice(live->title + " [1/4단계] 현장 경계 개체부터 제압하세요!");
            }
            else
            {
                live->phase = Phase::Stage2;
                if (GuardedObjectives(live->archetype))
                    SpawnWaveEnemies(*live, 1);
                Game::Get().ShowNotice(live->title + " · " + ActionFor(*live));
            }
            SyncSaveRecords();
        },
        true);
}

void WorldEncounters::OpenStage4ResolutionDialogue(EncounterInstance &enc)
{
    const std::string encId = enc.id;
    std::string prompt = "모든 현장 단계를 마쳤습니다. 최종 처리 방식을 선택하세요.";
    std::vector<DialogueChoice> choices = {{"a", "공식 보고 · 260 Cr / 130 XP / 고철 2 / 키트 1"},
                                           {"b", "부품 분배 · 185 Cr / 110 XP / 고철 5 / 키트 1"}};
    if (enc.archetype == Archetype::RelayDefenseHold)
    {
        const bool perfect = enc.beaconHealth >= 60;
        prompt = "비컨 내구도 " + std::to_string(enc.beaconHealth) + "% · 중계망에 연결했습니다. F 탐색 반경 2 km";
        if (perfect) choices[0] = {"a", "추가 보급 · 360 Cr / 170 XP / 고철 4 / 키트 2"};
    }
    else if (enc.archetype == Archetype::FieldCampTrade)
        prompt = "길이 다시 열렸군요. 정산하고 나면 언제든 여기서 회복 키트를 교환해 드리죠.";
    else if (enc.archetype == Archetype::SignalRelayRepair)
        prompt = "바람 소리만 들리던 채널에 목소리가 돌아왔어요. 이제 F로 반경 2 km를 탐색할 수 있습니다.";
    else if (HasEscort(enc.archetype))
        prompt = "인원 확인 끝났습니다. 한 명도 빠짐없이 돌아왔어요. 보급품을 어떻게 나눌까요?";
    else if (enc.archetype == Archetype::RuinsResonance)
        prompt = "코어를 학계에 보내거나 여기서 분해할 수 있어요. 분해하면 남은 에너지로 체력을 모두 회복합니다.";
    if (enc.quietResolution)
    {
        prompt = "경보 없이 작업을 마쳤습니다. 어느 쪽을 선택해도 기술 보너스 80 XP를 받습니다.";
        if (enc.archetype == Archetype::SignalRelayRepair) prompt += " 중계망 연결 후 F 탐색 반경 2 km";
    }
    Dialogue::Start(
        "enc/resolve/" + enc.id,
        {{"r1", enc.npcs.empty() ? "현장 단말" : enc.npcs.front().name, "현장 보고 · 4/4단계", prompt,
          std::move(choices)}},
        [this, encId](const std::string &c) {
            if (auto *live = FindLive(encId); live && (c == "a" || c == "b"))
            {
                GrantReward(*live, c == "b" ? ResolutionChoice::OptionB : ResolutionChoice::OptionA);
            }
        },
        true);
}

void WorldEncounters::GrantReward(EncounterInstance &enc, ResolutionChoice choice)
{
    if (enc.rewardClaimed || enc.phase != Phase::Stage4)
    {
        return;
    }
    enc.rewardClaimed = true;
    enc.choice = choice;
    enc.phase = Phase::Completed;
    ++state.totalCompleted;
    if (state.activeEncounterId == enc.id)
    {
        state.activeEncounterId.clear();
    }
    for (auto &n : enc.nodes)
    {
        n.completed = true;
    }
    for (auto &e : enc.enemies)
    {
        e.active = false;
        e.health = 0;
    }

    auto &player = Game::Get().Player();
    int cr = 260, xp = 130, salvage = 2, kits = 1;
    if (choice == ResolutionChoice::OptionB)
    {
        cr = 185;
        xp = 110;
        salvage = 5;
        kits = 1;
    }
    else if (choice == ResolutionChoice::OptionC)
    {
        cr = 350;
        xp = 95;
        salvage = 4;
        kits = 0;
    }
    else if (enc.archetype == Archetype::RelayDefenseHold && enc.beaconHealth >= 60)
    {
        cr = 360;
        xp = 170;
        salvage = 4;
        kits = 2;
    }
    if (enc.quietResolution) xp += 80;
    cr = (std::min)(cr, game::PlayerStats::kMaximumCredits - player.credits);
    salvage = (std::min)(salvage, 9999 - player.salvage);
    kits = (std::min)(kits, 999 - player.recoveryKits);
    player.credits += cr;
    game::GameLevels::Mine().AddExperience(xp);
    player.salvage += salvage;
    player.recoveryKits += kits;
    if (choice == ResolutionChoice::OptionA &&
        (enc.archetype == Archetype::OutlawBountyRaid || enc.archetype == Archetype::RogueDroneSwarm ||
         enc.archetype == Archetype::SmugglerStandoff))
    {
        CivicJustice::State().infamy = (std::max)(0.f, CivicJustice::State().infamy - 2.5f);
    }
    if (choice == ResolutionChoice::OptionB && enc.archetype == Archetype::RuinsResonance)
    {
        player.health = player.maxHealth;
    }
    const std::string result = enc.IsTradingPost() ? "보급소 개방" :
        (enc.archetype == Archetype::SignalRelayRepair || enc.archetype == Archetype::RelayDefenseHold)
            ? "중계망 연결 · F 2 km" : "현장 완료";
    Game::Get().ShowNotice(result + " · +" + std::to_string(cr) + " Cr · +" + std::to_string(xp) +
                           " XP · 고철 +" + std::to_string(salvage) + " · 키트 +" + std::to_string(kits) + RevealLead(enc));
    SyncSaveRecords();
}

std::string WorldEncounters::RevealLead(const EncounterInstance &source)
{
    const auto *session = Game::Get().Surface();
    if (!source.surfaceSpace || !session || !session->Ready()) return {};
    EncounterInstance *next = nullptr;
    double nearest = 5000.;
    for (auto &other : state.live)
    {
        if (!other.surfaceSpace || other.discoveredNotified || other.phase != Phase::Dormant ||
            other.archetype == source.archetype)
            continue;
        const double distance = world::SurfaceGeometry::Distance(session->Planet().radiusMeters,
                                                                 source.surfaceAnchor, other.surfaceAnchor);
        if (distance < nearest)
        {
            nearest = distance;
            next = &other;
        }
    }
    if (!next) return {};
    next->discoveredNotified = true;
    return std::string("\n") + (source.npcs.empty() ? "단말에 남은 좌표" : source.npcs.front().name + "의 제보") +
           " · " + next->title + " (" + DistanceLabel(*next) + ") [J]";
}

void WorldEncounters::OpenTrade(EncounterInstance &enc)
{
    const auto &p = Game::Get().Player();
    const std::string stock = "보유 " + std::to_string(p.credits) + " Cr · 고철 " + std::to_string(p.salvage) +
                              "개 · 회복 키트 " + std::to_string(p.recoveryKits) + "개";
    Dialogue::Start("enc/trade/" + enc.id,
        {{"supply", "유랑 상인", "야영지 보급", "다시 왔군요. 길에서 쓸 물건을 챙겨 가세요.\n" + stock,
          {{"buy", "회복 키트 1개 구매 · 30 Cr"}, {"swap", "고철 1개로 회복 키트 1개 교환"}, {"leave", "다음에 들른다"}}}},
        [this, id = enc.id](const std::string &choice) {
            const auto *camp = FindLive(id);
            if (!camp || !camp->IsTradingPost() || (choice != "buy" && choice != "swap")) return;
            const auto pos = PlayerOffsetIn(*camp);
            if (!pos || Game::Distance(*pos, {}) > 6.f) return;
            auto &g = Game::Get();
            auto &player = g.Player();
            const bool cash = choice == "buy";
            if (player.recoveryKits >= 999)
                g.ShowNotice("회복 키트를 더 소지할 수 없습니다.");
            else if (cash ? player.credits < 30 : player.salvage < 1)
                g.ShowNotice(cash ? "30 Cr가 필요합니다." : "고철이 1개 필요합니다.");
            else
            {
                if (cash) player.credits -= 30;
                else --player.salvage;
                ++player.recoveryKits;
                g.ShowNotice("회복 키트 +1 · 보유 " + std::to_string(player.recoveryKits) + "개");
            }
        }, true);
}

void WorldEncounters::CompleteObjective(EncounterInstance &enc, EncounterNode &node, bool quiet)
{
    if (node.completed || enc.phase != Phase::Stage2 || node.requiredStage != 2)
        return;
    node.completed = true;
    ++enc.stageObjectivesDone;
    if (enc.stageObjectivesDone < enc.stageObjectivesTotal)
    {
        const bool last = FieldChallenge(enc.archetype) && enc.stageObjectivesDone + 1 == enc.stageObjectivesTotal;
        Game::Get().ShowNotice(node.label + (last ? " · 마지막 장치에서 정밀 작업 가능" : " 완료 · " + ActionFor(enc)));
    }
    else if (quiet)
    {
        enc.phase = Phase::Stage4;
        enc.quietResolution = true;
        Game::Get().ShowNotice("경보 해제 · 교전 없이 해결했습니다. " + ActionFor(enc));
    }
    else
    {
        enc.phase = Phase::Stage3;
        if (enc.archetype == Archetype::SmugglerStandoff)
            Game::Get().ShowNotice("증거 확보 완료 · 밀수 조직장과 대면하세요 [E]");
        else if (enc.archetype == Archetype::RelayDefenseHold)
            Game::Get().ShowNotice("비컨 동기화 26초 · 내구도 60% 이상 유지 시 추가 보급");
        else
        {
            if (FieldChallenge(enc.archetype))
                SpawnWaveEnemies(enc, 1);
            SpawnWaveEnemies(enc, 2);
            Game::Get().ShowNotice(enc.title + " · " + ActionFor(enc));
        }
    }
    SyncSaveRecords();
}

bool WorldEncounters::Interact()
{
    const auto &w = Game::Get().GetState();
    for (auto &enc : state.live)
    {
        if (enc.surfaceSpace != w.surfaceExploration || !enc.activeInRange ||
            (enc.phase == Phase::Completed && !enc.IsTradingPost()))
        {
            continue;
        }
        const auto pOffOpt = PlayerOffsetIn(enc);
        if (!pOffOpt)
        {
            continue;
        }
        if (enc.IsTradingPost() && Game::Distance(*pOffOpt, {}) <= 6.f)
        {
            OpenTrade(enc);
            return true;
        }
        if (const auto *target = InteractionNode(enc, *pOffOpt))
        {
            auto &n = enc.nodes[size_t(target - enc.nodes.data())];
            if (n.requiredStage == 0)
            {
                if (enc.phase == Phase::Dormant)
                {
                    if (enc.archetype == Archetype::AncientFauna)
                    {
                        enc.phase = Phase::Stage3;
                        SpawnWaveEnemies(enc, 2);
                        SyncSaveRecords();
                        Game::Get().ShowNotice("토착 생명체 경계 구역 / 접근하면 공명 포식자가 반응합니다. 우회해서 탐사할 수도 있습니다.");
                        return true;
                    }
                    OpenBriefingDialogue(enc);
                    return true;
                }
                if (enc.phase == Phase::Stage4)
                {
                    OpenStage4ResolutionDialogue(enc);
                    return true;
                }
                continue;
            }
            if (n.requiredStage == 2 && enc.phase == Phase::Stage2)
            {
                if (enc.archetype == Archetype::NestContainment)
                {
                    Game::Get().ShowNotice("공명 둥지 / 총기나 근접 공격으로 핵을 파괴하세요. 첫 둥지가 깨지면 부화 개체가 몰려듭니다.");
                    return true;
                }
                const auto challenge = FieldChallenge(enc.archetype);
                if (challenge && enc.stageObjectivesDone + 1 == enc.stageObjectivesTotal)
                {
                    const std::string id = enc.id;
                    const int index = n.index;
                    FieldMinigame::Begin(*challenge, enc.title, "성공하면 교전 없이 해결 · Tab 강제 가동 시 적 출현",
                        unsigned(HashString(state.worldKey + id)),
                        [this, id, index](const FieldMinigameOutcome &outcome) {
                            auto *live = FindLive(id);
                            if (!live || live->phase != Phase::Stage2 || !outcome.succeeded) return;
                            for (auto &node : live->nodes)
                                if (node.index == index && !node.completed)
                                {
                                    CompleteObjective(*live, node, !outcome.bypassed);
                                    break;
                                }
                        });
                }
                else
                    CompleteObjective(enc, n);
                return true;
            }
            if (n.requiredStage == 3 && enc.phase == Phase::Stage3 && enc.archetype == Archetype::SmugglerStandoff)
            {
                const std::string encId = enc.id;
                const int nodeIdx = n.index;
                Dialogue::Start(
                    "enc/smuggler/" + enc.id,
                    {{"sm1", "밀수 조직장", "현장 대면 · 3/4단계",
                      "우리 적하 목록까지 뒤졌군. 여기서 어떻게 끝낼 셈이지?",
                      {{"raid", "강경 압수 — 밀수단을 무력으로 제압한다"},
                       {"negotiate", "무혈 협상 · 185 Cr / 110 XP / 고철 5 / 키트 1"},
                       {"deal", "정보 거래 · 350 Cr / 95 XP / 고철 4"}}}},
                    [this, encId, nodeIdx](const std::string &choice) {
                        auto *live = FindLive(encId);
                        if (!live || live->phase != Phase::Stage3 || live->wave2Spawned ||
                            (choice != "raid" && choice != "negotiate" && choice != "deal"))
                            return;
                        for (auto &node : live->nodes)
                        {
                            if (node.requiredStage == 3 && node.index == nodeIdx)
                            {
                                node.completed = true;
                            }
                        }
                        if (choice == "raid")
                        {
                            SpawnWaveEnemies(*live, 2);
                            SyncSaveRecords();
                            Game::Get().ShowNotice("밀수단 교전 돌입! 밀수 조직장과 경호원을 제압하세요!");
                        }
                        else if (choice == "negotiate")
                        {
                            live->phase = Phase::Stage4;
                            live->choice = ResolutionChoice::OptionB;
                            GrantReward(*live, ResolutionChoice::OptionB);
                        }
                        else if (choice == "deal")
                        {
                            live->phase = Phase::Stage4;
                            live->choice = ResolutionChoice::OptionC;
                            GrantReward(*live, ResolutionChoice::OptionC);
                        }
                    },
                    true);
                return true;
            }
            if (n.requiredStage == 4 && enc.phase == Phase::Stage4)
            {
                OpenStage4ResolutionDialogue(enc);
                return true;
            }
        }
    }
    return false;
}

void WorldEncounters::FailActiveEncounter(bool nearbyOnly)
{
    // A medical evacuation may happen inside a mine or on another side of the planet.
    // Only restart the closest live fight, never pending reports or unrelated investigations.
    EncounterInstance *failed = nullptr;
    float nearest = 1e9f;
    for (auto &enc : state.live)
    {
        if (enc.phase == Phase::Dormant || enc.phase >= Phase::Stage4)
            continue;
        if (!nearbyOnly)
        {
            if (enc.id == state.activeEncounterId)
                failed = &enc;
            continue;
        }
        const auto mode = Game::Get().Mode();
        if ((mode != WorldMode::SurfaceExterior && mode != WorldMode::LegacyCity) || !enc.activeInRange ||
            AliveEnemies(enc) == 0)
            continue;
        if (const auto p = PlayerOffsetIn(enc))
        {
            const float distance = std::hypot(p->x, p->y) * (enc.surfaceSpace ? 1.f : 2.f);
            if (distance < nearest && distance < 65.f)
            {
                nearest = distance;
                failed = &enc;
            }
        }
    }
    if (!failed)
        return;
    failed->phase = Phase::Dormant;
    failed->choice = ResolutionChoice::None;
    failed->activeInRange = false;
    BuildArchetypeLayout(*failed, HashString(failed->id + state.worldKey));
    failed->discoveredNotified = true;
    if (state.activeEncounterId == failed->id)
        Untrack();
    SyncSaveRecords();
}

bool WorldEncounters::RelayOnline() const
{
    return std::any_of(state.live.begin(), state.live.end(), [](const auto &e) {
        return e.rewardClaimed && (e.archetype == Archetype::SignalRelayRepair || e.archetype == Archetype::RelayDefenseHold);
    });
}

std::vector<size_t> WorldEncounters::JournalEntries() const
{
    const auto *session = Game::Get().Surface();
    if (!session || !session->Ready())
        return {};
    std::vector<size_t> entries;
    std::vector<double> distances(state.live.size());
    for (size_t i = 0; i < state.live.size(); ++i)
    {
        const auto &enc = state.live[i];
        if (!enc.surfaceSpace || (!enc.discoveredNotified && enc.phase == Phase::Dormant))
            continue;
        entries.push_back(i);
        distances[i] = world::SurfaceGeometry::Distance(session->Planet().radiusMeters, session->Pose().origin,
                                                        enc.surfaceAnchor);
    }
    auto rank = [&](size_t i) {
        const auto &e = state.live[i];
        if (e.phase == Phase::Completed) return e.IsTradingPost() ? 2 : 3;
        return e.phase == Phase::Dormant ? 1 : 0;
    };
    std::stable_sort(entries.begin(), entries.end(), [&](size_t a, size_t b) {
        return rank(a) == rank(b) ? distances[a] < distances[b] : rank(a) < rank(b);
    });
    return entries;
}

std::string WorldEncounters::DistanceLabel(const EncounterInstance &enc) const
{
    const auto *session = Game::Get().Surface();
    if (!enc.surfaceSpace || !session || !session->Ready())
        return {};
    const double d = world::SurfaceGeometry::Distance(session->Planet().radiusMeters, session->Pose().origin,
                                                       enc.surfaceAnchor);
    if (d < 1000.) return std::to_string(int(std::round(d))) + " m";
    const auto tenths = int(std::round(d / 100.));
    return std::to_string(tenths / 10) + "." + std::to_string(tenths % 10) + " km";
}

bool WorldEncounters::Track(const std::string &id)
{
    const auto *enc = FindLive(id);
    if (!enc || (enc->phase == Phase::Dormant && !enc->discoveredNotified) ||
        (enc->phase == Phase::Completed && !enc->IsTradingPost()))
        return false;
    state.activeEncounterId = id;
    auto &w = Game::Get().GetState();
    w.guidanceOverrideTarget.reset();
    w.guidanceLabel.clear();
    return true;
}

const EncounterInstance *WorldEncounters::TrackedEncounter() const
{
    if (state.activeEncounterId.empty()) return nullptr;
    for (const auto &enc : state.live)
        if (enc.id == state.activeEncounterId && enc.surfaceSpace == Game::Get().GetState().surfaceExploration &&
            (enc.phase != Phase::Completed || enc.IsTradingPost()))
            return &enc;
    return nullptr;
}

std::optional<ActivityObjective> WorldEncounters::TrackedObjective() const
{
    const auto *enc = TrackedEncounter();
    if (!enc || !enc->surfaceSpace || Game::Get().Mode() != WorldMode::SurfaceExterior ||
        story::StoryArc::Get().IsStandaloneInteriorActive() || game::GameLevels::Chapter().IsActive())
        return std::nullopt;
    ActivityObjective goal;
    goal.title = CurrentObjectiveTitle();
    goal.action = ActionFor(*enc);
    goal.location = "현장까지 " + DistanceLabel(*enc);
    goal.surfaceTarget = enc->surfaceAnchor;
    const auto player = PlayerOffsetIn(*enc);
    if (!player) return goal;

    float best = 1e9f;
    Vector2 offset{};
    auto consider = [&](Vector2 candidate) {
        const float distance = Game::Distance(*player, candidate);
        if (distance < best)
        {
            best = distance;
            offset = candidate;
        }
    };
    if (const auto *node = NearestObjective(*enc, *player))
        consider(node->offset);
    if (enc->phase == Phase::Stage3 && enc->archetype != Archetype::RelayDefenseHold)
    {
        const EncounterNpc *waiting = nullptr;
        for (const auto &npc : enc->npcs)
            if (npc.escorting && Game::Distance(*player, npc.offset) > 14.f &&
                (!waiting || Game::Distance(*player, npc.offset) > Game::Distance(*player, waiting->offset)))
                waiting = &npc;
        if (waiting)
            consider(waiting->offset);
        else
            for (const auto &npc : enc->npcs)
                if (npc.escorting)
                    consider(npc.escortTarget);
    }
    if (best == 1e9f && (enc->phase == Phase::Stage1 ||
        (enc->phase == Phase::Stage3 && enc->archetype != Archetype::RelayDefenseHold)))
        for (const auto &enemy : enc->enemies)
            if (enemy.active && enemy.health > 0)
                consider(enemy.offset);
    if (best != 1e9f)
    {
        goal.surfaceTarget = ToSurfaceWorld(*enc, offset);
        goal.location = "다음 목표 " + std::to_string(int(std::round(best))) + " m";
    }
    return goal;
}

void WorldEncounters::Untrack()
{
    state.activeEncounterId.clear();
}

bool WorldEncounters::IsMainStoryFocused() const
{
    const auto mode = Game::Get().Mode();
    if (mode != WorldMode::SurfaceExterior && mode != WorldMode::LegacyCity)
    {
        return true;
    }
    if (game::GameLevels::Mine().IsActive() || game::GameLevels::Chapter().IsActive() ||
        story::StoryArc::Get().IsActive())
    {
        return true;
    }
    const auto &g = Game::Get();
    if (g.IsStoryWorld())
    {
        const auto focused = g.FocusedMission();
        const bool mainStoryLive =
            focused == MissionId::Signal || focused == MissionId::Mine || focused == MissionId::Frontier ||
            (story::StoryArc::Get().IsActTwoUnlocked() && !story::StoryArc::Get().State().chapter4Complete &&
             !ActivityJournal::TrackedCommunity());
        // Only yield main-story HUD focus to an encounter when the player explicitly tracked/accepted it,
        // or when no main story quest is currently active (never let unaccepted ambient encounters overwrite main quest).
        for (const auto &enc : state.live)
        {
            if (enc.activeInRange && enc.phase != Phase::Dormant && enc.phase != Phase::Completed)
            {
                if (!mainStoryLive || (!state.activeEncounterId.empty() && state.activeEncounterId == enc.id))
                {
                    return false;
                }
            }
        }
        if (mainStoryLive)
        {
            return true;
        }
    }
    return false;
}

const EncounterInstance *WorldEncounters::ActiveEncounter() const
{
    const auto mode = Game::Get().Mode();
    if (mode != WorldMode::SurfaceExterior && mode != WorldMode::LegacyCity)
    {
        return nullptr;
    }
    const auto &w = Game::Get().GetState();
    if (const auto *tracked = TrackedEncounter())
        return tracked;
    for (const auto &enc : state.live)
    {
        if (enc.surfaceSpace == w.surfaceExploration && enc.activeInRange && enc.phase != Phase::Dormant &&
            enc.phase != Phase::Completed)
        {
            return &enc;
        }
    }
    return nullptr;
}

const EncounterInstance *WorldEncounters::NearestEncounter(float maxMeters) const
{
    const auto &w = Game::Get().GetState();
    const EncounterInstance *best = nullptr;
    float bestDist = maxMeters;
    for (const auto &enc : state.live)
    {
        if (enc.surfaceSpace != w.surfaceExploration || enc.phase == Phase::Completed)
        {
            continue;
        }
        const auto pOff = PlayerOffsetIn(enc);
        if (!pOff)
        {
            continue;
        }
        const float d = std::hypot(pOff->x, pOff->y);
        if (d < bestDist)
        {
            bestDist = d;
            best = &enc;
        }
    }
    return best;
}

std::string WorldEncounters::CurrentObjectiveTitle() const
{
    const auto *enc = ActiveEncounter();
    if (!enc)
    {
        return "";
    }
    if (enc->IsTradingPost()) return "야영지 · 보급 교환";
    if (enc->phase == Phase::Dormant) return "[신호] " + enc->title;
    return "[현장 " + std::to_string(StageNumber(enc->phase)) + "/4] " + enc->title;
}

std::string WorldEncounters::CurrentObjectiveAction() const
{
    const auto *enc = ActiveEncounter();
    if (!enc)
    {
        return "";
    }
    return ActionFor(*enc);
}

std::string WorldEncounters::ActionFor(const EncounterInstance &entry) const
{
    const auto *enc = &entry;
    if (enc->IsTradingPost()) return "유랑 상인에게 보급품 교환 [E]";
    if (enc->phase == Phase::Dormant)
    {
        if (enc->archetype == Archetype::AncientFauna) return "포식자 서식지 · 65 m 안쪽 접근 주의";
        return enc->npcs.empty() ? "현장 단말 조사 [E]" : enc->npcs.front().name + "에게 상황 확인 [E]";
    }
    if (enc->phase == Phase::Stage1)
    {
        return "1차 위협 격퇴 (잔여 " + std::to_string(AliveEnemies(*enc, 1)) + "명)";
    }
    if (enc->phase == Phase::Stage2)
    {
        const auto p = PlayerOffsetIn(*enc).value_or(Vector2{});
        const auto *next = NearestObjective(*enc, p);
        const std::string action = next ? next->label : "은폐된 좌표 탐색 [F]";
        return action + " · " + std::to_string(enc->stageObjectivesDone) + "/" + std::to_string(enc->stageObjectivesTotal);
    }
    if (enc->phase == Phase::Stage3)
    {
        if (enc->archetype == Archetype::RelayDefenseHold)
        {
            const int rem = (std::max)(0, int(std::ceil(enc->defenseHoldTarget - enc->defenseHoldSeconds)));
            return "임시 비컨 방어 (남은 " + std::to_string(rem) + "초 · 내구도 " + std::to_string(enc->beaconHealth) +
                   "% · 적 " + std::to_string(AliveEnemies(*enc)) + ")";
        }
        if (enc->archetype == Archetype::SmugglerStandoff && !enc->wave2Spawned)
        {
            return "밀수 조직장 대면 · 압수 / 협상 / 거래 선택 [E]";
        }
        const int alive = AliveEnemies(*enc);
        if (alive > 0)
        {
            return "현장 위협 제거 · " + std::to_string(alive) + " 남음";
        }
        if (const auto player = PlayerOffsetIn(*enc); enc->surfaceSpace && player)
            for (const auto &npc : enc->npcs)
                if (npc.escorting && Game::Distance(*player, npc.offset) > 14.f)
                    return npc.name + " 대기 중 · 14 m 안으로 접근 [V]";
        return enc->surfaceSpace ? "일행 곁에서 안전 지점까지 동행 [V]" : "일행이 안전 지점으로 이동 중";
    }
    if (enc->phase == Phase::Stage4)
    {
        if (enc->archetype == Archetype::OutlawBountyRaid) return "제보자 또는 암호 단말에 보고 [E]";
        return enc->npcs.empty() ? "현장 단말에서 회수 방식 선택 [E]" : enc->npcs.front().name + "에게 결과 보고 [E]";
    }
    return enc->subtitle;
}

std::string WorldEncounters::FieldReport(const EncounterInstance &enc) const
{
    std::string text = enc.subtitle + "\n\n";
    if (enc.phase != Phase::Completed)
        text += "다음 행동 · " + ActionFor(enc) + "\n";
    else
    {
        text += enc.choice == ResolutionChoice::OptionC ? "암시장에 정보를 넘겼습니다.\n"
              : enc.choice == ResolutionChoice::OptionB ? "현장에 물자를 나누고 부품을 챙겼습니다.\n"
                                                        : "공식 보고를 마쳤습니다.\n";
    }
    if (enc.quietResolution)
        text += "경보를 울리지 않고 작업을 마쳤습니다. 기술 보너스 80 XP.\n";
    if (enc.archetype == Archetype::FieldCampTrade)
        text += "야영지를 지키면 언제든 돌아와 회복 키트를 구하거나 고철을 교환할 수 있습니다.";
    else if (enc.archetype == Archetype::SignalRelayRepair || enc.archetype == Archetype::RelayDefenseHold)
        text += "중계망 한 곳을 복구하고 보고하면 이 행성에서 F 탐색 범위가 750 m에서 2 km로 늘어납니다.";
    else if (enc.phase == Phase::Dormant && enc.archetype != Archetype::AncientFauna)
        text += "위치만 기록했습니다. 현장에서 상황을 듣고 참여를 결정하세요.";
    if (enc.phase == Phase::Stage2)
        for (const auto &n : enc.nodes)
            if (n.requiredStage == 2)
                text += std::string(n.completed ? "\n[완료] " : "\n[  ] ") + (n.revealed ? n.label : "미확인 신호 [F]");
    return text;
}

std::vector<std::string> WorldEncounters::JournalLines() const
{
    std::vector<std::string> lines;
    lines.push_back("완료한 현장 인카운터: " + std::to_string(state.totalCompleted) + "건");
    for (const auto &enc : state.live)
    {
        if (enc.phase == Phase::Dormant)
        {
            continue;
        }
        lines.push_back(enc.title + " — " +
                        (enc.phase == Phase::Completed ? "완료"
                                                       : ("진행 " + std::to_string(StageNumber(enc.phase)) + "/4단계")));
    }
    return lines;
}
} // namespace encounters
