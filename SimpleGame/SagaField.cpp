#include "stdafx.h"
#include "StoryArc.h"
#include "Civic.h"
#include <algorithm>
#include <cmath>

namespace story
{
namespace
{
using tutorial::Game;
using Z = OperationZone;
using T = SagaTask;
constexpr Vector2 kLamp{22.f, 15.f};
constexpr float kFloodPeriod = 7.f;
constexpr float kSweepSeconds = 4.8f;
constexpr float kEscortRange = 4.8f;
constexpr Vector2 kCourse[] = {{8, 21}, {10, 10}, {24, 10}, {24, 32}, {39, 32}, {39, 21}, {27, 21}};
constexpr int kStops[] = {0, 2, 3, 6};

unsigned CountBits(unsigned mask)
{
    unsigned count = 0;
    for (; mask; mask >>= 1) count += mask & 1u;
    return count;
}

Vector2 Along(Vector2 a, Vector2 b, float t)
{
    return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t};
}

Vector2 StarPosition(unsigned leg, float travel, int &next)
{
    next = kStops[leg] + 1;
    for (; next <= kStops[leg + 1]; ++next)
    {
        const auto a = kCourse[next - 1], b = kCourse[next];
        const float length = Game::Distance(a, b);
        if (travel < length) return Along(a, b, travel / length);
        travel -= length;
    }
    return kCourse[kStops[leg + 1]];
}

bool GoodBearing(Vector2 a, Vector2 b)
{
    const float cross = (a.x - kLamp.x) * (b.y - kLamp.y) - (a.y - kLamp.y) * (b.x - kLamp.x);
    return std::fabs(cross) >= .62f * Game::Distance(a, kLamp) * Game::Distance(b, kLamp);
}

// Each glyph has a permanent site. The channel decision reverses the reading direction.
constexpr const char *kNames[] = {"파도", "등대", "관문", "별"};
constexpr int kOrder[] = {1, 0, 3, 2};
int Glyph(const StoryArcState &s, unsigned step)
{
    return kOrder[s.ch2ChannelChoice == NereusChannelChoice::KeepEcho ? 3 - step : step];
}

bool HasGuards(const StoryArcState &s)
{
    return std::any_of(s.enemies.begin(), s.enemies.end(), [](const OpEnemy &e) { return e.active && e.health > 0; });
}
}

OperationZone StoryArc::DistrictZone(std::string_view region)
{
    if (region == "brina") return Z::BrinaHarbor;
    if (region == "n4_submerged") return Z::N4HaloReef;
    if (region == "solis") return Z::SolisPort;
    if (region == "unnamed_n00") return Z::UnnamedN00;
    return Z::None;
}

// These footprints feed rendering, surface collision, combat sight, and local navigation.
// Interactions stand on the open side of each installation, outside the solid foundation.
const std::vector<OpObstacle> &StoryArc::DistrictStructures(OperationZone zone)
{
    using S = models::SceneryType;
    const auto prop = [](S model, float x, float y, float w, float d, float h) {
        OpObstacle o;
        o.min = {x, y};
        o.max = {x + w, y + d};
        o.height = h;
        o.scenery = model;
        o.blocksSight = h > 1.4f && model != S::AirfieldBeacon;
        return o;
    };
    static const std::vector<OpObstacle> harbor{
        prop(S::FieldShelter, 12, 8, 6, 3, 3),
        prop(S::WaterTank, 29, 9, 3, 3, 4),
        prop(S::PipeRack, 31, 16, 6, 2, 2.2f),
        prop(S::CargoContainer, 5, 17, 5, 2, 2),
        prop(S::AirfieldBeacon, 11, 31, 1.5f, 1.5f, 2.2f),
        prop(S::CommRelay, 36, 31, 2, 2, 3),
        prop(S::AirfieldBeacon, 28, 22, 1, 1, 3),
        prop(S::Bollard, 6, 27, 1, 1, 1), prop(S::Bollard, 41, 27, 1, 1, 1)};
    static const std::vector<OpObstacle> reef{
        prop(S::TransitShelter, 10, 23, 6, 2, 2.8f),
        prop(S::Streetlight, 21.5f, 16, 1, 1, 3),
        prop(S::CrashBarrier, 18, 26, 5, 1, 1),
        prop(S::FieldShelter, 6, 10, 5, 3, 2.5f),
        prop(S::CommRelay, 27, 9, 2, 2, 2.6f),
        prop(S::FracturedArch, 35, 29, 7, 2, 5),
        prop(S::Transformer, 33, 18, 3, 2, 2.4f)};
    static const std::vector<OpObstacle> port{
        prop(S::Wayfinding, 9, 6, 2, 1, 2.4f),
        prop(S::LandingPad, 35, 26, 9, 6, 2.8f),
        prop(S::CargoContainer, 15, 11, 6, 3, 3.2f),
        prop(S::CargoContainer, 28, 12, 6, 3, 3.2f),
        prop(S::CargoContainer, 17, 25, 6, 3, 2.8f),
        prop(S::CommRelay, 30, 31, 4, 3, 7),
        prop(S::FieldShelter, 7, 29, 6, 3, 3),
        prop(S::Transformer, 39, 23, 3, 2, 2.8f),
        prop(S::AirfieldBeacon, 17, 19, 1, 1, 3.5f),
        prop(S::AirfieldBeacon, 32, 19, 1, 1, 3.5f),
        prop(S::CargoContainer, 8, 14, 5, 2, 2),
        prop(S::CargoContainer, 24, 31, 5, 2, 2),
        prop(S::CargoContainer, 37, 8, 5, 2, 2)};
    static const std::vector<OpObstacle> ruins{
        prop(S::ObserverMonolith, 15, 11, 3, 4, 4.2f),
        prop(S::ObserverMonolith, 15, 25, 3, 4, 4.2f),
        prop(S::ObserverMonolith, 28, 11, 3, 4, 4.4f),
        prop(S::ObserverMonolith, 28, 25, 3, 4, 4.4f),
        prop(S::ObserverMonolith, 8, 8, 4, 2, 3),
        prop(S::ObserverMonolith, 23, 20, 2, 2, 2.7f),
        prop(S::FracturedArch, 37, 31, 7, 2, 6)};
    static const std::vector<OpObstacle> empty;
    switch (zone)
    {
    case Z::BrinaHarbor: return harbor;
    case Z::N4HaloReef: return reef;
    case Z::SolisPort: return port;
    case Z::UnnamedN00: return ruins;
    default: return empty;
    }
}

SagaTask StoryArc::ActiveTask() const
{
    const auto &p = state.saga;
    switch (state.activeZone)
    {
    case Z::BrinaHarbor:
        if (state.ch2BrinaArrived && !state.ch2BuoyRepaired && p.floats != 3) return T::Drift;
        break;
    case Z::N4HaloReef:
        if (state.ch2HaloReefFound && !state.ch2LampSerialChecked && p.bearings < 2) return T::Bearings;
        break;
    case Z::N4SubmergedCore:
        if (state.ch2N4VoiceVerified && state.ch2ChannelChoice == NereusChannelChoice::None && p.pumps != 3)
            return T::Pumps;
        break;
    case Z::SolisPort:
        if (state.ch3PortInfiltrated && !state.ch3VeraJoined &&
            (!p.HasManifestPair() || state.field.alert)) return T::Manifests;
        break;
    case Z::UnnamedN00:
        if (state.ch3ArchiveDecoded && !state.ch3AnchorVoiceTriggered && p.glyphs < 4) return T::Constellation;
        break;
    case Z::N00OriginDome:
        if (!state.ch3SkyClimaxSeen && !state.chapter3ArkaComplete && p.legs < 3) return T::Escort;
        break;
    default: break;
    }
    return T::None;
}

Vector2 StoryArc::FloatPosition(Vector2 hook)
{
    return {hook.x, hook.y + 13.f};
}

Vector2 StoryArc::DriftPosition(int index, float offsetSeconds) const
{
    // Hook positions on the two accessible jetties. The canisters follow offshore.
    const float angle = (state.field.clock + offsetSeconds) * (index ? .65f : .51f);
    return index ? Vector2{36.f + 3.3f * std::cos(angle), 28.f + 1.6f * std::sin(angle)}
                 : Vector2{12.f + 3.4f * std::cos(angle), 28.f + 1.8f * std::sin(angle)};
}

std::vector<FieldSite> StoryArc::FieldSites() const
{
    const auto &p = state.saga;
    const auto &f = state.field;
    switch (ActiveTask())
    {
    case T::Drift:
        return {{DriftPosition(0, 0), "1번 잔교 부력통", 2.65f, bool(p.floats & 1)},
                {DriftPosition(1, 0), "2번 잔교 부력통", 2.65f, bool(p.floats & 2)}};
    case T::Bearings:
        return {{{12, 15}, "폐정류장 관측점", 2.f}, {{22, 23}, "방파제 관측점", 2.f},
                {{31, 11}, "암초 관측점", 2.f}};
    case T::Pumps:
        return {{{11, 28}, "해수 차단", 2.65f, bool(p.pumps & 1)},
                {{36, 8}, "무인기 전원", 2.65f, bool(p.pumps & 2)}};
    case T::Manifests:
        return {{{11, 12}, "07번 적하함", 2.1f, bool(p.manifests & 1)},
                {{25, 29}, "19번 적하함", 2.1f, bool(p.manifests & 2)},
                {{38, 12}, "47번 적하함", 2.1f, bool(p.manifests & 4)}};
    case T::Constellation: {
        std::vector<FieldSite> sites{{{10, 17}, kNames[0], 2.1f}, {{23, 10}, kNames[1], 2.1f},
                                     {{36, 22}, kNames[2], 2.1f}, {{23, 30}, kNames[3], 2.1f}};
        for (unsigned i = 0; i < p.glyphs; ++i) sites[Glyph(state, i)].complete = true;
        return sites;
    }
    case T::Escort: {
        int next;
        const auto star = StarPosition(p.legs, f.travel, next);
        std::vector<FieldSite> sites{{star, "이동 기준점", kEscortRange}};
        for (; next <= kStops[p.legs + 1]; ++next)
            sites.push_back({kCourse[next], next == kStops[p.legs + 1] ? "고정점" : "", 1.f});
        return sites;
    }
    default: return {};
    }
}

std::optional<Vector2> StoryArc::FieldTarget(Vector2 from) const
{
    const auto task = ActiveTask();
    if (task == T::None) return {};
    const auto sites = FieldSites();
    if (task == T::Escort) return sites.front().point;
    if (task == T::Constellation) return sites[Glyph(state, state.saga.glyphs)].point;
    if (task == T::Manifests && state.field.alert)
        return from.x < 24.f ? Vector2{4, 33} : Vector2{46, 30};
    std::optional<Vector2> best;
    for (const auto &site : sites)
    {
        if (site.complete) continue;
        if (task == T::Bearings && state.saga.bearings && !GoodBearing(state.saga.firstBearing, site.point)) continue;
        if (!best || Game::Distance(from, site.point) < Game::Distance(from, *best)) best = site.point;
    }
    return best;
}

bool StoryArc::PatrolAvailable() const
{
    return std::any_of(state.enemies.begin(), state.enemies.end(), [](const OpEnemy &e) { return e.health > 0; });
}

Vector2 StoryArc::WatchOrigin(int i) const
{
    return i ? Vector2{32.5f, 19.5f} : Vector2{17.5f, 19.5f};
}
float StoryArc::WatchAngle(int i) const
{
    return i ? 1.9f - state.field.clock * .85f : state.field.clock * .68f - 1.f;
}
bool StoryArc::WatchSees(Vector2 player) const
{
    for (int i = 0; i < 2; ++i)
    {
        const auto eye = WatchOrigin(i);
        const float d = Game::Distance(eye, player);
        const float a = WatchAngle(i);
        if (d <= kWatchRange && (player.x - eye.x) * std::cos(a) + (player.y - eye.y) * std::sin(a) >=
                                  d * std::cos(kWatchHalfAngle) && HasLineOfSight(eye, player)) return true;
    }
    return false;
}

float StoryArc::SurgeX() const
{
    if (ActiveTask() != T::Pumps || (state.saga.pumps & 1)) return -1.f;
    const float phase = std::fmod(state.field.clock, kFloodPeriod);
    return phase >= kSweepSeconds ? -1.f : 45.f - phase * 42.f / kSweepSeconds;
}

void StoryArc::ResetFieldVisit()
{
    state.field = {};
    RestoreFieldEnemies();
}

void StoryArc::RecordFieldDefeat(int id)
{
    if (state.activeZone < Z::BrinaHarbor || state.activeZone >= Z::Count || id <= 0 || id > 6) return;
    state.saga.defeated[int(state.activeZone) - int(Z::BrinaHarbor)] |= 1u << (id - 1);
}

void StoryArc::RestoreFieldEnemies()
{
    if (state.activeZone < Z::BrinaHarbor || state.activeZone >= Z::Count) return;
    const auto defeated = state.saga.defeated[int(state.activeZone) - int(Z::BrinaHarbor)];
    for (auto &e : state.enemies)
    {
        if (e.id < 1 || e.id > 6) continue;
        if (defeated & (1u << (e.id - 1))) e.health = 0;
        bool awake = true;
        if (state.activeZone == Z::SolisPort) awake = state.field.alert;
        if (state.activeZone == Z::N4SubmergedCore && (state.saga.pumps & 2) &&
            e.kind == OpEnemyKind::ObservatoryDrone) awake = false;
        if (state.activeZone == Z::N00OriginDome)
            awake = unsigned((e.id - 1) / 2) == state.saga.legs;
        e.active = e.health > 0 && awake;
        if (!e.active) e.walking = false;
    }
}

bool StoryArc::ScanField(Vector2 player)
{
    const auto task = ActiveTask();
    if (task == T::None) return false;
    auto &p = state.saga;
    auto &f = state.field;
    auto &g = Game::Get();
    if (task == T::Bearings)
    {
        const float distance = Game::Distance(player, kLamp);
        state.scannerCooldown = 1.f;
        if (distance < 5.f || distance > 16.f)
            g.ShowNotice(distance < 5.f ? "반향이 너무 강합니다 · 잔해에서 떨어져 재측정 [V]"
                                        : "반향이 희미합니다 · 암초의 관측점으로 이동 [V]");
        else if (!p.bearings)
        {
            p.firstBearing = player;
            p.bearings = 1;
            g.ShowNotice("첫 방위 고정 · 빛줄기 옆으로 크게 이동한 뒤 다시 스캔하세요. [F]");
        }
        else if (!GoodBearing(p.firstBearing, player))
            g.ShowNotice("두 방위가 거의 평행합니다 · 첫 신호선과 직각 방향으로 이동하세요. [V]");
        else
        {
            p.bearings = 2;
            g.ShowNotice("교차점 확인 · 헤일로 휴대 조명의 일련번호를 대조하세요. [E]");
            RefreshNodeStates();
        }
    }
    else if (task == T::Constellation)
    {
        f.hint = 4.f;
        g.ShowNotice(std::string("별자리 해독 · 다음 발판은 ") + kNames[Glyph(state, p.glyphs)]);
    }
    else if (task == T::Pumps)
    {
        f.hint = 2.2f;
        g.ShowNotice("세라의 역위상 신호 · 2.2초 동안 수압 보호");
    }
    else if (task == T::Manifests)
    {
        f.hint = 2.f;
        g.ShowNotice("관제 영상 반복 재생 · 2초 동안 탐조등 무력화");
    }
    else if (task == T::Drift)
    {
        f.hint = 4.f;
        g.ShowNotice("조류 예측 · 점선을 따라 잔교 위 인양 지점에 서세요.");
    }
    else return false; // Dome keeps its existing pulse counter.
    return true;
}

void StoryArc::UpdateField(float dt)
{
    auto &g = Game::Get();
    const auto &world = g.GetState();
    const auto task = ActiveTask();
    if (task == T::None || dt <= 0.f || tutorial::Dialogue::Active() || tutorial::HospitalRecovery::Active()) return;
    auto &p = state.saga;
    auto &f = state.field;
    const auto hero = world.playerPosition;
    const bool walking = !world.Mounted();
    f.clock += dt;
    f.hint = (std::max)(0.f, f.hint - dt);
    if (task == T::Bearings) return;

    if (task == T::Escort)
    {
        int next;
        const auto star = StarPosition(p.legs, f.travel, next);
        const bool following = Game::Distance(hero, star) <= kEscortRange && HasLineOfSight(hero, star);
        const bool docked = next > kStops[p.legs + 1];
        if (!following && !docked)
        {
            if (f.travel > 0.f && (f.lost += dt) >= 7.f)
            {
                f.travel = f.lost = 0.f;
                g.ShowNotice("연결이 끊겨 직전 고정점에서 다시 시작합니다. [V]");
            }
            return;
        }
        f.lost = 0.f;
        if (!docked)
        {
            f.travel += dt * 2.65f;
            return;
        }
        if (!following || HasGuards(state)) return;
        ++p.legs;
        f.travel = 0.f;
        RestoreFieldEnemies();
        RefreshNodeStates();
        if (p.legs == 3)
        {
            state.bullets.clear();
            g.ShowNotice("세 도시의 별자리 연결 완료 · 중앙의 오린에게 돌아가세요. [E]");
        }
        else
        {
            for (auto &e : state.enemies)
                if (e.active) { e.alertSeconds = 6.f; e.fireCooldown = 1.25f; }
            g.ShowNotice(p.legs == 1 ? "헤일로 좌표 고정 · 다음은 브리나입니다."
                                    : "브리나 좌표 고정 · 솔리스 항로를 연결하세요.");
        }
        return;
    }

    if (task == T::Manifests)
    {
        const bool seen = f.hint <= 0.f && PatrolAvailable() && WatchSees(hero);
        if (f.alert)
        {
            f.quiet = seen ? 0.f : f.quiet + dt;
            if (f.quiet >= 5.f || !HasGuards(state))
            {
                f.alert = false;
                f.quiet = f.exposure = 0.f;
                f.hint = 2.f;
                for (auto &e : state.enemies) { e.position = e.home; e.alertSeconds = 0.f; }
                state.bullets.clear();
                RestoreFieldEnemies();
                RefreshNodeStates();
                g.ShowNotice("경보 해제 · 이미 확보한 운항 기록은 유지됩니다.");
            }
            return;
        }
        f.exposure = std::clamp(f.exposure + dt * (seen ? .92f : -.65f), 0.f, 1.f);
        if (f.exposure >= 1.f)
        {
            p.detected = true;
            f.alert = true;
            f.hold = 0.f;
            RestoreFieldEnemies();
            for (auto &e : state.enemies)
                if (e.active) { e.alertSeconds = 7.f; e.fireCooldown = 1.1f; }
            g.ShowNotice("항만 경보 · 탐조등을 5초간 피하거나 순찰대를 제압하세요.");
            return;
        }
    }

    if (task == T::Pumps)
    {
        const float x = SurgeX();
        if (x < 0.f) f.surgeHit = false;
        else if (!f.surgeHit && std::fabs(hero.x - x) < .95f)
        {
            f.surgeHit = true;
            if (f.hint <= 0.f && !world.playerMotion.mobility.Invulnerable() &&
                HasLineOfSight({45.f, hero.y}, hero))
            {
                f.hold = 0.f;
                g.ShowNotice("수압에 연결이 끊겼습니다 · 기둥 뒤로 피하거나 스캔 [F]");
                DamagePlayer(8);
                return;
            }
        }
    }

    const auto sites = FieldSites();
    int inside = -1;
    if (walking)
        for (int i = 0; i < int(sites.size()); ++i)
            if (Game::Distance(hero, sites[i].point) <= sites[i].radius) { inside = i; break; }

    if (task == T::Constellation)
    {
        if (inside == f.lastGlyph) return;
        f.lastGlyph = inside;
        if (inside < 0 || sites[inside].complete) return;
        if (inside == Glyph(state, p.glyphs))
        {
            ++p.glyphs;
            f.hint = 0.f;
            g.ShowNotice(p.glyphs == 4 ? "성도 복원 · 기준점 단말에 최초 발신 기록이 열렸습니다."
                                       : std::string(sites[inside].name) + " 연결 · " + std::to_string(p.glyphs) + "/4");
        }
        else
        {
            if (p.glyphs) --p.glyphs;
            f.hint = 3.f;
            g.ShowNotice(std::string("위상 불일치 · 청록색 발판부터 다시 연결하세요. 다음은 ") +
                         kNames[Glyph(state, p.glyphs)]);
        }
        RefreshNodeStates();
        return;
    }

    if (inside < 0 || sites[inside].complete)
    {
        f.hold = (std::max)(0.f, f.hold - dt * .65f);
        if (!f.hold) f.focus = -1;
        return;
    }
    if (f.focus != inside) { f.focus = inside; f.hold = 0.f; }
    const float duration = task == T::Drift ? 1.65f : task == T::Pumps ? 3.f : 2.4f;
    f.hold += dt / duration;
    if (f.hold < 1.f) return;
    f.hold = 0.f;
    f.focus = -1;
    const unsigned bit = 1u << inside;
    if (task == T::Drift)
    {
        p.floats |= bit;
        g.ShowNotice(p.floats == 3 ? "부력통 두 개 확보 · 간조 부표로 돌아가 수리하세요. [E]"
                                  : "첫 부력통 인양 · 남은 부력통의 궤도를 추적하세요.");
    }
    else if (task == T::Pumps)
    {
        p.pumps |= bit;
        RestoreFieldEnemies();
        g.ShowNotice(inside == 0 ? "해수 유입 차단 · 수압 파동 정지" : "보조 전원 분리 · 무인기 정지");
    }
    else
    {
        p.manifests |= bit;
        g.ShowNotice(p.HasManifestPair() ? "입항 시각 대조 완료 · 베라에게 두 항해록을 전달하세요."
                                                : "운항 기록 복사 · 다른 적하함에서 한 건 더 확보하세요.");
    }
    RefreshNodeStates();
}

std::string StoryArc::FieldAction() const
{
    const auto &p = state.saga;
    const auto &f = state.field;
    switch (ActiveTask())
    {
    case T::Drift: return "잔교에서 인양 줄 따라가기 " + std::to_string(CountBits(p.floats)) + "/2";
    case T::Bearings: return p.bearings ? "첫 신호선 옆으로 이동해 교차 측정 [F]" : "암초 관측점에서 조명 신호 탐색 [F]";
    case T::Pumps:
        if (!p.pumps) return "배수판 점유 · 해수 차단 / 무인기 정지";
        return p.pumps & 1 ? "남은 배수판 점유 · 무인기 정지" : "남은 배수판 점유 · 해수 차단";
    case T::Manifests:
        if (f.alert) return "탐조등 5초 회피 또는 순찰대 제압";
        return "적하함 3곳 중 2곳 복사 " + std::to_string(CountBits(p.manifests)) + "/2 · 교란 [F]";
    case T::Constellation:
        if (f.hint > 0.f) return std::string("다음 문양 · ") + kNames[Glyph(state, p.glyphs)];
        return state.ch2ChannelChoice == NereusChannelChoice::KeepEcho
            ? "역순 복원 · 항해 일지를 거꾸로 읽기 [J]" : "순서 복원 · 항해 일지 확인 [J]";
    case T::Escort: {
        int next;
        StarPosition(p.legs, f.travel, next);
        if (next > kStops[p.legs + 1])
            return HasGuards(state) ? "고정점 방어 · 남은 방어체 제압" : "빛의 원으로 돌아가 좌표 고정";
        return "빛의 원을 따라 세 도시 연결 " + std::to_string(p.legs) + "/3";
    }
    default: return {};
    }
}

std::string StoryArc::FieldMeter(float &fill, bool &warning) const
{
    const auto &f = state.field;
    const auto &p = state.saga;
    warning = false;
    fill = f.hold;
    const auto task = ActiveTask();
    if (task == T::None) return {};
    if (Game::Get().GetState().Mounted()) return "하차 후 현장 작업";
    if (task == T::Manifests)
    {
        if (f.alert) { fill = f.quiet / 5.f; warning = true; return "경보 · 시야 이탈"; }
        if (!PatrolAvailable()) return "항만 확보 · 적하함 접근";
        if (f.hint > 0.f) return f.focus >= 0 ? "교란 중 · 항해록 전송" : "관제 교란 중";
        if (f.exposure > 0.f) { fill = f.exposure; warning = true; return "노출 · 탐조등 회피"; }
        return f.focus >= 0 ? "항해록 전송 중" : "발각 전 [F] 교란";
    }
    if (task == T::Pumps)
    {
        if (f.hint > 0.f) return "수압 보호 중";
        return p.pumps & 1 ? "배수판 위에 서기" : "수압 보호 [F]";
    }
    if (task == T::Drift) return f.focus >= 0 ? "부력통 인양 중" : "조류 예측 [F] · 원 따라가기";
    if (task == T::Bearings) { fill = p.bearings * .5f; return "수신 방위 " + std::to_string(p.bearings) + "/2"; }
    if (task == T::Constellation) { fill = p.glyphs * .25f; return "순서대로 밟기 · 힌트 [F]"; }
    if (f.lost > 0.f) { fill = f.lost / 7.f; warning = true; return "이탈 · 원으로 복귀"; }
    int next;
    StarPosition(p.legs, f.travel, next);
    if (next > kStops[p.legs + 1])
    {
        const auto count = std::count_if(state.enemies.begin(), state.enemies.end(),
                                         [](const OpEnemy &e) { return e.active && e.health > 0; });
        fill = 1.f - float(count) * .5f;
        return count ? "남은 방어체 " + std::to_string(count) + "기" : "고정점으로 복귀";
    }
    fill = p.legs / 3.f;
    return f.travel > 0.f ? "기준점 연결 중" : "이동 기준점 접근";
}
} // namespace story
