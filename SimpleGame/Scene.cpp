#include "stdafx.h"
#include "Scene.h"
#include "Civic.h"
#include "CityFacilities.h"
#include "Drawing.h"
#include "Hud.h"
#include "Level.h"
#include "StoryArc.h"
#include "WorldEncounters.h"
#include "Overworld.h"
#include "Profiler.h"
#include "RenderCache.h"
#include "RenderQueue.h"
#include "ResidentAI.h"
#include "ResourceAssets.h"
#include "TransitLayout.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <utility>
#include <set>
#include <string_view>
#include <unordered_set>
#include <chrono>
#include <map>

namespace game
{
using namespace tutorial;
namespace
{
std::uint64_t AppearanceSeed(std::string_view id, std::uint64_t ordinal = 0)
{
    std::uint64_t hash = 14695981039346656037ull;
    for (const unsigned char c : id)
        hash = (hash ^ c) * 1099511628211ull;
    hash ^= ordinal * 0x9e3779b97f4a7c15ull;
    return hash ? hash : 1;
}

std::uint64_t StoryNpcAppearance(const story::OpNpc &npc)
{
    if (npc.isCompanion || npc.survivorIndex >= 0 || npc.id == "ria" || npc.id == "kain" || npc.id == "mara" ||
        npc.id == "sera" || npc.id == "orin" || npc.id == "vera" || npc.id == "obs_director")
        return 0;
    return AppearanceSeed(npc.id);
}

float EffectDepth(Vector2 position, float height)
{
    return (position.x + position.y) * 36.f + height * (1296.f / 44.f);
}
RenderPoint SurfaceEffectPoint(Vector2 position, float height)
{
    const auto screen = Drawing::WorldToScreen(position.x, position.y, height * WorldCamera::IsoZScale());
    return {screen.x, screen.y, EffectDepth(position, height)};
}
void EncounterGround(EncounterEffect effect, Vector2 position, float width, float depth, ColorRGBA tint,
                     float yaw = 0, float elevation = .045f)
{
    const Vector2 forward{std::cos(yaw) * width * .5f, std::sin(yaw) * width * .5f};
    const Vector2 side{-std::sin(yaw) * depth * .5f, std::cos(yaw) * depth * .5f};
    const Vector2 corners[] = {{position.x-forward.x-side.x, position.y-forward.y-side.y},
                               {position.x+forward.x-side.x, position.y+forward.y-side.y},
                               {position.x+forward.x+side.x, position.y+forward.y+side.y},
                               {position.x-forward.x+side.x, position.y-forward.y+side.y}};
    std::array<RenderPoint, 4> quad;
    for (size_t i = 0; i < quad.size(); ++i)
    {
        const auto p = Drawing::WorldToScreen(corners[i].x, corners[i].y, elevation * WorldCamera::IsoZScale());
        quad[i] = {p.x, p.y, EffectDepth(corners[i], elevation)};
    }
    GameRenderer::Get().Backend().DrawEncounterEffect(quad, effect, {tint.r,tint.g,tint.b,tint.a});
}
void EncounterBillboard(EncounterEffect effect, Vector2 position, float height, float size, ColorRGBA tint)
{
    const auto p = Drawing::WorldToScreen(position.x, position.y, height * WorldCamera::IsoZScale());
    const float z = EffectDepth(position, height), r = size * .5f;
    GameRenderer::Get().Backend().DrawEncounterEffect(
        {{{p.x-r,p.y-r,z}, {p.x+r,p.y-r,z}, {p.x+r,p.y+r,z}, {p.x-r,p.y+r,z}}},
        effect, {tint.r,tint.g,tint.b,tint.a});
}
void EncounterTrail(Vector2 start, Vector2 end, float height, ColorRGBA tint)
{
    const auto a = Drawing::WorldToScreen(start.x, start.y, height * WorldCamera::IsoZScale());
    const auto b = Drawing::WorldToScreen(end.x, end.y, height * WorldCamera::IsoZScale());
    const float length = std::hypot(b.x - a.x, b.y - a.y);
    if (length <= .01f) return;
    const Vector2 side{(a.y - b.y) / length * 5.f, (b.x - a.x) / length * 5.f};
    const float az = EffectDepth(start, height), bz = EffectDepth(end, height);
    GameRenderer::Get().Backend().DrawEncounterEffect(
        {{{a.x-side.x,a.y-side.y,az}, {b.x-side.x,b.y-side.y,bz},
          {b.x+side.x,b.y+side.y,bz}, {a.x+side.x,a.y+side.y,az}}},
        EncounterEffect::Trail, {tint.r,tint.g,tint.b,tint.a});
}
models::CharacterPose EncounterPose(const char *clip, float time, bool loop = false)
{
    models::CharacterPose pose{};
    pose.authoredClip = clip;
    pose.authoredTime = time;
    pose.authoredLoop = loop;
    return pose;
}
void DrawEncounterModel(const models::Model &model, Vector2 position, float yaw, float elevation,
                        const models::CharacterPose &pose, ColorRGBA emission, float scale = 1.f)
{
    models::Transform3D transform;
    transform.yaw = yaw;
    transform.position.z = elevation;
    models::Palette palette;
    palette.emission = {emission.r, emission.g, emission.b, 1.f};
    Drawing::DrawModel3D(model, Drawing::WorldToScreen(position.x, position.y), {scale,scale,scale}, transform,
                         EffectDepth(position, 0), palette, &pose);
}
void EncounterSocketEffect(const models::Model &model, size_t socket, Vector2 position, float yaw,
                           float height, EncounterEffect effect, float size, ColorRGBA tint,
                           const models::CharacterPose &pose, float scale = 1.f)
{
    const auto &mesh = models::ResourceAssets::Get(model.resourceId);
    auto point = mesh.sockets[socket];
    const auto &bones = mesh.sockets[3];
    const int bone = int(socket == 0 ? bones.x : socket == 1 ? bones.y : bones.z);
    if (pose.authoredClip && bone >= 0 && unsigned(bone) < mesh.boneCount)
    {
        models::SkinMatrices matrices;
        models::ResourceAssets::Sample(model.resourceId, &pose, matrices);
        const float *m = matrices.data() + size_t(bone) * 16;
        point = {m[0]*point.x + m[4]*point.y + m[8]*point.z + m[12],
                 m[1]*point.x + m[5]*point.y + m[9]*point.z + m[13],
                 m[2]*point.x + m[6]*point.y + m[10]*point.z + m[14]};
    }
    models::Transform3D transform;
    transform.yaw = yaw;
    const auto offset = transform.Apply({point.x * scale,point.y * scale,point.z * scale});
    EncounterBillboard(effect, {position.x + offset.x, position.y + offset.y}, height + offset.z, size, tint);
}

bool IsGuardian(const Enemy &enemy)
{
    return enemy.kind == MineEnemyKind::RuinElite || enemy.kind == MineEnemyKind::RuinBoss;
}
models::CharacterPose GuardianPhasePose(const Enemy &enemy, MineAttackPhase phase, float age)
{
    const float tempo = enemy.enraged ? 1.4f : 1.f;
    switch (phase)
    {
    case MineAttackPhase::ChargeWindup: return EncounterPose("Guardian_Charge_Tell", age);
    case MineAttackPhase::Charge: return EncounterPose("Guardian_Charge_Loop", age * tempo, true);
    case MineAttackPhase::EnergyWindup: return EncounterPose("Guardian_Energy_Tell", age);
    case MineAttackPhase::EnergyBurst: return EncounterPose("Guardian_Energy_Release", age);
    case MineAttackPhase::Absorb: return EncounterPose("Guardian_Absorb_Loop", age, true);
    case MineAttackPhase::Volley:
        if (age < .4f / tempo) return EncounterPose("Guardian_Volley_Aim", age * tempo);
        return EncounterPose("Guardian_Volley_Fire", age * tempo - .4f, true);
    case MineAttackPhase::Recovery:
        if (enemy.patternCycle == 2) return EncounterPose("Guardian_Energy_Recover", age * tempo);
        if (enemy.patternCycle == 3) return EncounterPose("Guardian_Volley_Recover", age * tempo);
        if (enemy.patternCycle != 4) return EncounterPose("Guardian_Charge_End", age * tempo);
        return {};
    default:
        return enemy.facing.walking ? EncounterPose("Guardian_Charge_Loop", age * .55f, true)
                                    : EncounterPose("Guardian_Absorb_Loop", age * .35f, true);
    }
}
bool DrawGuardian(const Enemy &enemy, float clock)
{
    const bool boss = enemy.kind == MineEnemyKind::RuinBoss;
    const auto *model = models::ModelLibrary::ColonyV4(boss ? "RuinGuardianBoss_v4" : "RuinElite_v4");
    if (!model) return false;
    const float yaw = enemy.facing.yaw;
    const float death = clock - enemy.defeatedAt, awaken = clock - enemy.awakenedAt, rage = clock - enemy.enragedAt;
    auto pose = GuardianPhasePose(enemy, enemy.phase, enemy.phaseAge);
    if (enemy.health <= 0)
        pose = EncounterPose("Guardian_Death", death);
    else if (enemy.phase == MineAttackPhase::Idle && awaken < 1.5f)
        pose = EncounterPose("Guardian_Awaken", awaken * (1.9f / 1.5f));
    else if ((enemy.phase == MineAttackPhase::Idle || enemy.phase == MineAttackPhase::Recovery) && rage < .9f)
        pose = EncounterPose("Guardian_Enrage", rage);
    else if (enemy.phaseAge < .14f && enemy.phase != MineAttackPhase::Idle && pose.authoredClip)
    {
        const auto previous = GuardianPhasePose(enemy, enemy.previousVisualPhase, enemy.previousPhaseAge);
        pose.previousAuthoredClip = previous.authoredClip;
        pose.previousAuthoredTime = previous.authoredTime;
        pose.previousAuthoredLoop = previous.authoredLoop;
        pose.authoredBlend = Game::Clamp(enemy.phaseAge / .14f, 0.f, 1.f);
    }
    const bool absorbing = enemy.phase == MineAttackPhase::Absorb && enemy.health > 0;
    const ColorRGBA core = absorbing ? ColorRGBA(.64f,.55f,1.f) : enemy.enraged ? ColorRGBA(1.f,.37f,.18f)
                                                                                : ColorRGBA(1.f,.67f,.30f);
    DrawEncounterModel(*model, enemy.position, yaw, 0, pose, core);
    if (enemy.health <= 0)
    {
        const float fade = 1.f - Game::Clamp((death - .65f) / .72f, 0.f, 1.f);
        if (death >= .65f && fade > 0)
        {
            EncounterSocketEffect(*model, 1, enemy.position, yaw, 0, EncounterEffect::Fragments, 84.f,
                                  {core.r,core.g,core.b,fade}, pose);
            EncounterGround(EncounterEffect::SettleGlow, enemy.position, 4.f, 4.f, {core.r,core.g,core.b,fade});
        }
        return true;
    }
    if (absorbing || enemy.enraged)
        EncounterSocketEffect(*model, 1, enemy.position, yaw, 0,
                              absorbing ? EncounterEffect::AbsorbInflow : EncounterEffect::EnrageCore,
                              absorbing ? 132.f : 66.f,
                              {core.r,core.g,core.b,.76f + .2f * std::sin(clock * 14.f)}, pose);
    if (rage >= 0.f && rage < .45f)
        EncounterGround(EncounterEffect::SettleGlow, enemy.position, 4.5f, 4.5f, {1.f,.34f,.16f,1.f-rage/.45f});
    if (enemy.phase == MineAttackPhase::Charge)
    {
        EncounterGround(EncounterEffect::Dust, enemy.position, 3.2f, 2.6f, {.76f,.54f,.39f,.85f}, yaw);
        EncounterGround(EncounterEffect::SettleGlow, enemy.position, 2.8f, 2.2f, {1.f,.43f,.19f,.74f}, yaw);
    }
    const float shot = clock - enemy.firedAt;
    if (shot >= 0.f && shot < .1f)
        EncounterSocketEffect(*model, 0, enemy.position, yaw, 0, EncounterEffect::Muzzle, 55.f,
                              {1.f,.78f,.48f,1.f-shot/.1f}, pose);
    return true;
}
models::SceneryType FieldProp(encounters::Archetype type, int index)
{
    using A = encounters::Archetype;
    using S = models::SceneryType;
    switch (type)
    {
    case A::AncientMonolithPuzzle:
    case A::RuinsResonance: return S::ObserverMonolith;
    case A::MineCollapseRescue: return S::PipeRack;
    case A::FieldCampTrade: return index == 1 ? S::CargoContainer : S::AirfieldBeacon;
    case A::CrashedFreighter:
    case A::SmugglerStandoff: return S::CargoContainer;
    case A::SignalRelayRepair: return index == 1 ? S::Transformer : S::CommRelay;
    case A::OutlawBountyRaid:
    case A::BanditRoadblock: return S::CommRelay;
    case A::StrandedTraveler:
    case A::ConvoyAmbush:
    case A::DroneSalvage: return S::ChargePost;
    case A::WildernessAnomaly: return S::PrismBloom;
    case A::MeteoriteCrash: return index == 1 ? S::SolarArray : S::SurveyTripod;
    case A::RelayDefenseHold:
    case A::RogueDroneSwarm: return S::Transformer;
    default: return S::SurveyTripod;
    }
}

bool DrawResonanceNest(const encounters::EncounterInstance &enc, const encounters::EncounterNode &node,
                       Vector2 position)
{
    if (enc.archetype != encounters::Archetype::NestContainment || node.requiredStage != 2) return false;
    const auto *nest = models::ModelLibrary::ColonyV4("ResonanceNest_v4");
    const float clock = Game::Get().GetState().animationTimeSeconds;
    const float age = clock - node.damagedAt;
    if (node.completed && (!nest || age < 0.f || age > 1.27f)) return true;
    if (!nest)
    {
        Drawing::DrawProp(models::ModelLibrary::Get().crystal, position, {1.1f,1.1f,1.2f});
        return true;
    }
    const auto pose = node.completed ? EncounterPose("Nest_Collapse", age)
                      : node.integrity < 80 ? EncounterPose("Nest_Crack", (std::max)(0.f, age))
                                           : EncounterPose("Nest_Breathe", clock + node.index * .4f, true);
    const float light = node.completed ? 1.f - Game::Clamp((age - .6f) / .25f, 0.f, 1.f) : 1.f;
    DrawEncounterModel(*nest, position, 0, 0, pose, {.36f*light,1.f*light,.66f*light});
    if (age >= 0.f && age < .65f)
    {
        EncounterGround(EncounterEffect::NestWave, position, 4.f + age * 5.f, 4.f + age * 5.f,
                        {.36f,1.f,.66f,1.f-age/.65f});
        EncounterSocketEffect(*nest, 1, position, 0, 0, node.completed ? EncounterEffect::Fragments : EncounterEffect::SettleGlow,
                              60.f, {.56f,1.f,.66f,1.f-age/.65f}, pose);
    }
    return true;
}

void DrawFieldCombatant(const encounters::EncounterEnemy &enemy, Vector2 position, ColorRGBA color,
                        std::uint64_t appearance = 0)
{
    if (enemy.kind == encounters::EncounterEnemyKind::Human)
    {
        const bool dead = enemy.health <= 0;
        Drawing::DrawPerson(position, color, false,
            enemy.isBoss ? models::CharacterType::HeavyCombat : models::CharacterType::Guard,
            !dead && enemy.moving, enemy.yaw, models::Gender::Male, models::HairStyle::Buzz, !enemy.meleeOnly && !dead,
            0, dead, 2.1f, -1, nullptr, nullptr, 0, enemy.isBoss ? 0 : appearance, &enemy.impact);
        return;
    }
    const bool drone = enemy.kind == encounters::EncounterEnemyKind::Drone;
    const float clock = Game::Get().GetState().animationTimeSeconds;
    const float shot = clock - enemy.attackedAt;
    const float hit = clock - enemy.damagedAt;
    if (const auto *model = models::ModelLibrary::ColonyV4(drone ? "SurveyDefenseDrone_v4" : "ResonanceFauna_v4"))
    {
        const bool dead = enemy.health <= 0;
        const float height = drone && !dead ? .7f : drone ? .7f * (1.f - Game::Clamp(hit / .85f, 0.f, 1.f)) : 0.f;
        const auto pose = dead ? EncounterPose(drone ? "Drone_Crash" : "Fauna_Death", (std::max)(0.f, hit))
                          : (hit >= 0.f && hit < .36f) ? EncounterPose(drone ? "Drone_Hit" : "Fauna_Hit", hit)
                          : (shot >= 0.f && shot < (drone ? .267f : .486f)) ? EncounterPose(drone ? "Drone_Fire" : "Fauna_Melee",
                                                                         drone ? shot : shot + .414f)
                          : !drone && enemy.alertSeconds > 0 && !enemy.moving && enemy.fireCooldown < .414f
                              ? EncounterPose("Fauna_Melee", .414f - enemy.fireCooldown)
                          : drone && enemy.alertSeconds > 0 && enemy.fireCooldown < .53f
                              ? EncounterPose("Drone_Aim", .53f - enemy.fireCooldown)
                          : drone ? EncounterPose("Drone_Hover_Idle", clock + enemy.id * .21f, true)
                          : enemy.moving ? EncounterPose(enemy.alertSeconds > 0 ? "Fauna_Pursuit" : "Fauna_Walk",
                                                         clock + enemy.id * .21f, true)
                                         : EncounterPose("Fauna_Alert_Loop", clock + enemy.id * .21f, true);
        DrawEncounterModel(*model, position, enemy.yaw, height, pose,
                           drone ? ColorRGBA(1.f,.57f,.22f) : ColorRGBA(.38f,.94f,.76f), enemy.isBoss ? 1.35f : 1.f);
        if (drone && !dead && shot >= 0.f && shot < .1f)
            EncounterSocketEffect(*model, 0, position, enemy.yaw, height, EncounterEffect::Muzzle, 30.f,
                                  {1.f,.72f,.35f,1.f-shot/.1f}, pose, enemy.isBoss ? 1.35f : 1.f);
        if (drone && hit >= 0.f && hit < .46f)
        {
            EncounterBillboard(dead ? EncounterEffect::Dust : EncounterEffect::Spark, position, height + .3f, 36.f,
                               {1.f,.72f,.34f,1.f-hit/.46f});
            EncounterBillboard(EncounterEffect::Impact, position, height + .34f, 25.f,
                               {1.f,.54f,.26f,1.f-hit/.46f});
        }
        return;
    }
    if (enemy.health <= 0) return;
    models::Transform3D transform;
    transform.yaw = enemy.yaw;
    models::Palette palette;
    palette.body = {color.r,color.g,color.b,1};
    palette.emission = {.34f,.92f,.78f,1};
    const float scale = enemy.isBoss ? 1.35f : 1.f;
    if (enemy.kind == encounters::EncounterEnemyKind::Drone)
    {
        transform.position.z = .7f;
        Drawing::DrawModel3D(models::ModelLibrary::Aircraft(models::AircraftType::Survey),
            Drawing::WorldToScreen(position.x,position.y), {.23f*scale,.23f*scale,.23f*scale}, transform,
            (position.x+position.y)*36.f, palette);
    }
    else
    {
        auto pose = models::ModelRig::Pose(Game::Get().GetState().animationTimeSeconds*10.f,true);
        Drawing::DrawModel3D(models::ModelLibrary::Get().creatures[enemy.isBoss ? 5 : 2],
            Drawing::WorldToScreen(position.x,position.y), {scale,scale,scale}, transform,
            (position.x+position.y)*36.f, palette, &pose);
    }
}

class WorldView
{
  public:
    WorldView()
    {
        renderqueue::Flush();
        const auto first = WorldCamera::FromViewport({0, 0}),
                   last = WorldCamera::FromViewport({WorldCamera::LogicalWidth(), float(kCanvasHeight)});
        glMatrixMode(GL_PROJECTION);
        glPushMatrix();
        glLoadIdentity();
        glOrtho(first.x, last.x, last.y, first.y, -65536, 65536);
        glMatrixMode(GL_MODELVIEW);
    }
    ~WorldView()
    {
        renderqueue::Flush();
        glMatrixMode(GL_PROJECTION);
        glPopMatrix();
        glMatrixMode(GL_MODELVIEW);
    }
};
} // namespace

// ============================================================================
// Scene ? Actor placement
// ============================================================================
void Scene::BeginPlacement()
{
    if (++placementGeneration == 0)
    {
        for (auto &entry : placements)
        {
            entry.second = 0;
        }
        placementGeneration = 1;
    }
}
Actor &Scene::Place(const std::string &name, const std::string &group, Bounds bounds, int layer, float depth,
                    Actor::DrawCallback callback)
{
    const std::string groupName = "group/" + group;
    profiling::Count(profiling::Counter::ScenePlacements);
    Actor *parent = graph.Find(groupName);
    if (!parent)
    {
        parent = &graph.Add(std::make_unique<Actor>(groupName), graph.GetRoot());
    }
    Actor *actor = graph.Find(name);
    if (!actor)
    {
        actor = &graph.Add(std::make_unique<Actor>(name), *parent);
    }
    else if (actor->GetParent() != parent && actor->GetParent()->GetName().find("group/") == 0)
    {
        graph.Reparent(name, *parent);
    }
    actor->SetBounds(bounds);
    actor->SetDrawOrder(layer, depth);
    actor->SetDrawCallback(std::move(callback));
    placements[name] = placementGeneration;
    return *actor;
}
void Scene::EndPlacement()
{
    for (auto it = placements.begin(); it != placements.end();)
    {
        if (it->second != placementGeneration)
        {
            graph.Remove(it->first);
            it = placements.erase(it);
        }
        else
        {
            ++it;
        }
    }
}
bool Scene::ReusePlacement(const std::string &name)
{
    auto found = placements.find(name);
    if (found == placements.end() || !graph.Find(name))
    {
        return false;
    }
    found->second = placementGeneration;
    profiling::Count(profiling::Counter::ScenePlacements);
    return true;
}
SceneGraph &Scene::GetGraph()
{
    return graph;
}
Bounds Scene::WorldBounds(float x, float y, float width, float depth, float height, float margin)
{
    return {(x - y - depth) * 36 - margin, (x + y) * 18 - height - margin, (x + width - y) * 36 + margin,
            (x + width + y + depth) * 18 + margin};
}
void Scene::PlaceWorldActor(const std::string &name, float x, float y, Bounds bounds, int layer, float depth,
                            std::function<void()> draw)
{
    // 8x8 world-cell groups reject whole regions before testing individual objects.
    std::string group = std::to_string(int(std::floor(x / 8))) + "/" + std::to_string(int(std::floor(y / 8)));
    Place(name, group, bounds, layer, depth * 18, [draw = std::move(draw)](const game::Actor &actor) {
        // The bridge alone knows OpenGL; Actor and SceneGraph do not depend on the renderer.
        auto offset = actor.GetWorldPosition();
        renderqueue::PushMatrix();
        renderqueue::Translate(offset.x, offset.y, 0);
        draw();
        renderqueue::PopMatrix();
    });
}
void Scene::DrawActors()
{
    EndPlacement();
    Vector2 origin = Drawing::WorldToScreen(0, 0);
    auto &graph = GetGraph();
    const float canvasW = WorldCamera::LogicalWidth();
    const auto &actors = graph.CollectVisible(
        {WorldCamera::FromViewport({0, 0}).x - origin.x, WorldCamera::FromViewport({0, 0}).y - origin.y,
         WorldCamera::FromViewport({canvasW, float(kCanvasHeight)}).x - origin.x,
         WorldCamera::FromViewport({canvasW, float(kCanvasHeight)}).y - origin.y});
    auto &renderer = GameRenderer::Get().Backend();
    renderer.BeginModels();
    for (const game::Actor *actor : actors)
    {
        renderer.BindObject(&actor->GetRenderObjects());
        actor->Draw();
    }
    renderer.EndModels();
}

namespace
{
void DrawShowcaseProp(const models::Model &model, Vector2 center, float targetPixels,
                      const models::Transform3D &rot, const models::Palette &pal)
{
    if (!model.resourceId)
    {
        return;
    }
    const auto &mesh = models::ResourceAssets::Get(model.resourceId);
    const float sx = mesh.maximum.x - mesh.minimum.x;
    const float sy = mesh.maximum.y - mesh.minimum.y;
    const float sz = mesh.maximum.z - mesh.minimum.z;
    const float span = (std::max)({sx, sy, sz, 0.05f});
    const float scale = targetPixels / (span * 52.f);
    // Subtract rotated 3D bounding-box center so every asset sits dead-center in its showcase window!
    const models::Point mid{(mesh.minimum.x + mesh.maximum.x) * 0.5f * scale,
                            (mesh.minimum.y + mesh.maximum.y) * 0.5f * scale,
                            (mesh.minimum.z + mesh.maximum.z) * 0.5f * scale};
    models::Transform3D xform = rot;
    const models::Point rMid = rot.Apply(mid);
    xform.position = {-rMid.x, -rMid.y, -rMid.z};
    Drawing::DrawModel3D(model, center, {scale, scale, scale}, xform, 0.f, pal);
}
} // namespace

// ============================================================================
// InteriorScene
// ============================================================================
void InteriorScene::Draw()
{
    const auto &w = Game::Get().GetState();
    if (w.ui.screen == UiScreen::Wardrobe)
    {
        auto &backend = GameRenderer::Get().Backend();
        const float logicalW = WorldCamera::LogicalWidth();
        const float cxOff = WorldCamera::CenterOffsetX();
        const float t = w.animationTimeSeconds;
        const float centerX = cxOff + 640.f;

        rendering::SceneLighting light;
        light.keyDirection = {-.34f, .64f, .68f};
        light.keyColor = {1.00f, .96f, .92f};
        light.keyIntensity = .84f;
        light.skyColor = {.46f, .62f, .74f};
        light.groundColor = {.28f, .32f, .38f};
        light.ambientIntensity = .52f;
        light.rimColor = {.34f, .86f, .84f};
        light.rimIntensity = .44f;
        light.exposure = 1.00f;
        light.shadowStrength = .18f;
        backend.SetLighting(light);

        // Full-viewport dressing bay studio backdrop with glowing turntable pedestal.
        Drawing::DrawRectangle(0, 0, logicalW, kCanvasHeight, {.04f, .06f, .09f, 1.f});
        Drawing::DrawRectangle(cxOff + 412.f, 64.f, 456.f, 650.f, {.06f, .10f, .14f, .82f});
        Drawing::DrawGlow({centerX, 390.f}, 270.f, {.26f, .78f, .84f, .24f});
        Drawing::DrawGlow({centerX, 646.f}, 180.f, {.36f, .94f, .86f, .30f});
        Drawing::DrawEllipse(centerX, 648.f, 152.f, 26.f, {.10f, .22f, .28f, .92f});
        Drawing::DrawEllipse(centerX, 648.f, 132.f, 20.f, {.34f, .88f, .86f, .34f});
        Drawing::DrawEllipse(centerX, 648.f, 88.f, 13.f, {.42f, .96f, .90f, .44f});
        renderqueue::Flush();

        // Centered full-body live rotating 3D player character.
        backend.SetProjectionBasis(18.f, 44.f, true);
        backend.BeginModels();
        models::CharacterPose pose =
            models::ModelRig::Pose(t * 1.45f, false, false, 0, false, w.playerGender);
        pose.motionForwardLean = 0.018f * std::sin(t * 1.5f);
        pose.motionSideLean = 0.025f * std::sin(t * 0.9f);
        models::Transform3D rot;
        const float autoYaw = w.ui.wardrobeAutoRotate ? (t * 0.55f) : 0.f;
        rot.yaw = kPi * 0.5f + w.ui.wardrobeYawOffset + autoYaw;
        const float fullBodyScale = models::WorldScale::characterScale * 10.6f;
        const Vector2 anchor{centerX, 644.f};
        const ColorRGBA coat = Drawing::PlayerCoatColor(w.playerCoatColor);
        models::Palette pal;
        pal.body = {coat.r, coat.g, coat.b, 1.f};
        pal.accent = {.38f, .92f, .88f, 1.f};
        pal.emission = {.38f, .92f, .88f, 1.f};
        Drawing::DrawPlayerModel(anchor, {fullBodyScale, fullBodyScale, fullBodyScale}, rot, 0.f, pal, pose,
                                 true, w.ui.wardrobePreviewHair);
        backend.EndModels();
        backend.SetProjectionBasis(WorldCamera::IsoYScale(), WorldCamera::IsoZScale(), false);
        renderqueue::Flush();
        return;
    }
    if (w.ui.screen == UiScreen::HomeStorage || w.ui.screen == UiScreen::HomeWorkbench ||
        w.ui.screen == UiScreen::HomeTerminal || w.ui.screen == UiScreen::HomeBed)
    {
        auto &backend = GameRenderer::Get().Backend();
        const float logicalW = WorldCamera::LogicalWidth();
        const float cxOff = WorldCamera::CenterOffsetX();

        rendering::SceneLighting light;
        light.keyDirection = {-.34f, .62f, .70f};
        light.keyColor = {1.04f, 1.00f, .94f};
        light.keyIntensity = 1.08f;
        light.skyColor = {.54f, .72f, .84f};
        light.groundColor = {.34f, .38f, .42f};
        light.ambientIntensity = .76f;
        light.rimColor = {.40f, .92f, .86f};
        light.rimIntensity = .58f;
        light.exposure = 1.20f;
        backend.SetLighting(light);

        Drawing::DrawRectangle(0, 0, logicalW, kCanvasHeight, {.04f, .06f, .09f, 1.f});
        const auto &lib = models::ModelLibrary::Get();
        // Fixed isometric 3/4 view from upper-right showing front, top, and left faces cleanly with zero spin!
        models::Transform3D fixedIso;
        fixedIso.yaw = 0.0f;
        fixedIso.pitch = 0.0f;
        fixedIso.roll = 0.0f;

        if (w.ui.screen == UiScreen::HomeStorage)
        {
            const float cardCenters[3] = {cxOff + 266.f, cxOff + 640.f, cxOff + 1014.f};
            const ColorRGBA cardGlows[3] = {
                {1.f, .78f, .32f, .24f}, {.34f, .96f, .78f, .24f}, {.48f, .82f, 1.f, .24f}};
            for (int i = 0; i < 3; ++i)
            {
                Drawing::DrawGlow({cardCenters[i], 283.f}, 104.f, cardGlows[i]);
            }
            renderqueue::Flush();
            backend.SetProjectionBasis(20.f, 44.f, false);
            backend.BeginModels();
            const models::Model *mSafe = models::ModelLibrary::ColonyV4("prop_storage_locker_v4");
            const models::Model *mKit = models::ModelLibrary::ColonyV4("prop_recovery_kit_v4");
            const models::Model *mParts = models::ModelLibrary::ColonyV4("prop_tool_rack_v4");
            DrawShowcaseProp(mSafe ? *mSafe : lib.box, {cardCenters[0], 283.f}, 118.f, fixedIso,
                             {{.76f, .58f, .22f, 1}, {1.f, .84f, .36f, 1}, {1.f, .86f, .40f, 1}});
            DrawShowcaseProp(mKit ? *mKit : lib.recoveryKit, {cardCenters[1], 283.f}, 116.f, fixedIso,
                             {{.28f, .82f, .68f, 1}, {.86f, .98f, .95f, 1}, {.38f, 1.f, .84f, 1}});
            DrawShowcaseProp(mParts ? *mParts : lib.salvage, {cardCenters[2], 283.f}, 118.f, fixedIso,
                             {{.42f, .56f, .68f, 1}, {.88f, .68f, .32f, 1}, {.44f, .92f, 1.f, 1}});
            backend.EndModels();
            backend.SetProjectionBasis(WorldCamera::IsoYScale(), WorldCamera::IsoZScale(), false);
            renderqueue::Flush();
            return;
        }
        if (w.ui.screen == UiScreen::HomeWorkbench)
        {
            const float xs[4] = {cxOff + 220.f, cxOff + 500.f, cxOff + 780.f, cxOff + 1060.f};
            const ColorRGBA glows[4] = {{.34f, .96f, .78f, .24f},
                                        {.42f, .84f, 1.f, .24f},
                                        {1.f, .72f, .30f, .24f},
                                        {.62f, .92f, .46f, .24f}};
            for (int i = 0; i < 4; ++i)
            {
                Drawing::DrawGlow({xs[i], 283.f}, 96.f, glows[i]);
            }
            renderqueue::Flush();
            backend.SetProjectionBasis(20.f, 44.f, false);
            backend.BeginModels();
            const models::Model *mKit = models::ModelLibrary::ColonyV4("prop_recovery_kit_v4");
            const models::Model *mArmor = models::ModelLibrary::ColonyV4("prop_wardrobe_bay_v4");
            const models::Model *mWeapon = models::ModelLibrary::ColonyV4("prop_tool_rack_v4");
            const models::Model *mLift = models::ModelLibrary::ColonyV4("prop_vehicle_lift_v4");
            DrawShowcaseProp(mKit ? *mKit : lib.recoveryKit, {xs[0], 283.f}, 108.f, fixedIso,
                             {{.28f, .82f, .68f, 1}, {.86f, .98f, .95f, 1}, {.38f, 1.f, .84f, 1}});
            DrawShowcaseProp(mArmor ? *mArmor : lib.box, {xs[1], 283.f}, 114.f, fixedIso,
                             {{.34f, .62f, .82f, 1}, {.70f, .92f, 1.f, 1}, {.42f, .86f, 1.f, 1}});
            DrawShowcaseProp(mWeapon ? *mWeapon : lib.salvage, {xs[2], 283.f}, 114.f, fixedIso,
                             {{.68f, .46f, .22f, 1}, {1.f, .80f, .38f, 1}, {1.f, .76f, .32f, 1}});
            DrawShowcaseProp(mLift ? *mLift : lib.vehicles[0].body, {xs[3], 283.f}, 116.f, fixedIso,
                             {{.38f, .66f, .46f, 1}, {.76f, .96f, .62f, 1}, {.52f, .96f, .64f, 1}});
            backend.EndModels();
            backend.SetProjectionBasis(WorldCamera::IsoYScale(), WorldCamera::IsoZScale(), false);
            renderqueue::Flush();
            return;
        }
        if (w.ui.screen == UiScreen::HomeTerminal)
        {
            Drawing::DrawGlow({cxOff + 318.f, 385.f}, 160.f, {.30f, .88f, .96f, .26f});
            renderqueue::Flush();
            backend.SetProjectionBasis(20.f, 44.f, false);
            backend.BeginModels();
            const models::Model *mHolo = models::ModelLibrary::ColonyV4("prop_holo_briefing_table_v4");
            DrawShowcaseProp(mHolo ? *mHolo : lib.console, {cxOff + 318.f, 385.f}, 210.f, fixedIso,
                             {{.24f, .52f, .64f, 1}, {.42f, .94f, .96f, 1}, {.36f, .96f, 1.f, 1}});
            backend.EndModels();
            backend.SetProjectionBasis(WorldCamera::IsoYScale(), WorldCamera::IsoZScale(), false);
            renderqueue::Flush();
            return;
        }
        // UiScreen::HomeBed
        Drawing::DrawGlow({cxOff + 340.f, 395.f}, 160.f, {.42f, .92f, .78f, .24f});
        renderqueue::Flush();
        backend.SetProjectionBasis(20.f, 44.f, false);
        backend.BeginModels();
        const models::Model *mBed = models::ModelLibrary::ColonyV4("prop_bed_v4");
        DrawShowcaseProp(mBed ? *mBed : lib.bed, {cxOff + 340.f, 395.f}, 215.f, fixedIso,
                         {{.28f, .48f, .56f, 1}, {.46f, .94f, .82f, 1}, {.40f, .94f, .84f, 1}});
        backend.EndModels();
        backend.SetProjectionBasis(WorldCamera::IsoYScale(), WorldCamera::IsoZScale(), false);
        renderqueue::Flush();
        return;
    }
    WorldView view;
    auto &scene = *this;
    {
        rendering::SceneLighting light;
        light.keyDirection = {-.25f, -.35f, .90f};
        light.keyColor = {1.02f, .96f, .88f};
        light.keyIntensity = .94f;
        light.skyColor = {.54f, .68f, .80f};
        light.groundColor = {.46f, .42f, .38f};
        light.ambientIntensity = .86f;
        light.rimColor = {.42f, .78f, .90f};
        light.rimIntensity = .24f;
        light.exposure = 1.20f;
        light.shadowStrength = .26f;
        GameRenderer::Get().Backend().SetLighting(light);
        Drawing::AddPointLight({-.3f, -2.5f}, 1.4f, 5.0f, {.32f, .80f, .94f}, .85f);
        Drawing::AddPointLight({-2.05f, -1.85f}, .65f, 3.8f, {.45f, .80f, .95f}, .72f);
        Drawing::AddPointLight({1.6f, -2.2f}, .95f, 4.4f, {.30f, .95f, .90f}, .92f);
        Drawing::AddPointLight({-1.9f, 1.4f}, .95f, 4.6f, {1.f, .65f, .28f}, 1.05f);
        Drawing::AddPointLight({2.25f, -.15f}, .75f, 3.4f, {.95f, .74f, .34f}, .62f);
    }
    {
        profiling::Scope placementTimer(profiling::Timer::ScenePlacement);
        scene.BeginPlacement();
        for (int x = -3; x < 3; ++x)
        {
            for (int y = -3; y < 3; ++y)
            {
                scene.PlaceWorldActor(
                    "tile/" + std::to_string(x) + "/" + std::to_string(y), float(x), float(y),
                    WorldBounds(float(x), float(y), 1, 1, 0), 0, 0, [this, x, y]() {
                        Drawing::DrawMaterialTile(float(x), float(y), SurfaceMaterial::Metal,
                                                  ColorRGBA(.23f, .3f, .34f));
                    });
            }
        }
        scene.PlaceWorldActor("wall/back", -3, -3, WorldBounds(-3, -3, 6, .12f, 95), 1, 0, [this]() {
            for (int i = 0; i < 6; ++i)
            {
                Drawing::DrawProp(models::ModelLibrary::Get().wall, {-3.f + i, -3}, {1, .12f, 95.f / 44});
            }
        });
        scene.PlaceWorldActor("wall/side", -3, -3, WorldBounds(-3, -3, .12f, 6, 95), 1, 1, [this]() {
            for (int i = 0; i < 6; ++i)
            {
                Drawing::DrawProp(models::ModelLibrary::Get().wall, {-3, -3.f + i}, {1, .12f, 95.f / 44}, {},
                                  kPi / 2);
            }
        });
        scene.PlaceWorldActor("window", -1, -2.85f, WorldBounds(-1, -2.85f, 0, 0, 80, 150), 1, 2, [this]() {
            Vector2 window = Drawing::WorldToScreen(-1, -2.85f, 68);
            Drawing::DrawLine(window, {window.x + 110, window.y + 55}, ColorRGBA(.25f, .72f, .82f), 18);
        });
        scene.PlaceWorldActor("bed", -2.6f, -2.6f, WorldBounds(-2.6f, -2.6f, 1.8f, 1.1f, 22), 1, 3, [this]() {
            Drawing::DrawProp(models::ModelLibrary::Get().bed, {-2.05f, -2.05f});
            Drawing::DrawGlow(Drawing::WorldToScreen(-2.05f, -1.85f, 16), 16, ColorRGBA(.45f, .78f, .92f, .7f));
        });
        scene.PlaceWorldActor("terminal", 1.3f, -2.6f, WorldBounds(1, -2.6f, 1.6f, 1.4f, 65), 1, 4, [this]() {
            Drawing::DrawModel3D(models::ModelLibrary::Get().console, Drawing::WorldToScreen(1.6f, -2.4f),
                                 {1, 1, 1}, {}, (1.6f - 2.4f) * 36, {});
            Drawing::DrawGlow(Drawing::WorldToScreen(1, -1.2f), 20, ColorRGBA(.3f, .95f, .9f));
        });
        scene.PlaceWorldActor("table", -2.4f, 1.1f, WorldBounds(-2.4f, 1.1f, 1.2f, .6f, 55), 1, 5, [this]() {
            Drawing::DrawProp(models::ModelLibrary::Get().table, {-1.8f, 1.4f});
            Drawing::DrawProp(models::ModelLibrary::Get().chair, {-1.8f, 2.15f});
            Drawing::DrawProp(models::ModelLibrary::Get().recoveryKit, {-1.55f, 1.35f}, {.65f, .65f, .65f}, {},
                              .3f, .44f);
            Drawing::DrawProp(models::ModelLibrary::Get().salvage, {-2.08f, 1.42f}, {.55f, .55f, .55f}, {},
                              -.4f, .44f);
            Drawing::DrawGlow(Drawing::WorldToScreen(-2, 1.4f, 35), 18, ColorRGBA(1, .63f, .28f));
        });
        scene.PlaceWorldActor("storage", 1.85f, -.55f, WorldBounds(1.85f, -.55f, .9f, .9f, 45), 1, 5.5f, [this]() {
            models::Palette palette;
            palette.body = {.24f, .36f, .42f, 1};
            palette.accent = {.88f, .64f, .28f, 1};
            Drawing::DrawProp(models::ModelLibrary::Get().box, {2.25f, -.15f}, {.78f, .78f, .78f}, palette);
            Drawing::DrawGlow(Drawing::WorldToScreen(2.25f, -.15f, 34), 16, ColorRGBA(.95f, .74f, .32f, .8f));
        });
        scene.PlaceWorldActor("door", 1.9f, 1.9f, WorldBounds(1.9f, 1.9f, 1, 1, 0), 1, 6,
                              [this]() { Drawing::DrawTile(1.9f, 1.9f, 1, 1, ColorRGBA(.15f, .45f, .47f)); });
        scene.PlaceWorldActor(
            "player", Game::Get().GetState().playerPosition.x, Game::Get().GetState().playerPosition.y,
            WorldBounds(Game::Get().GetState().playerPosition.x, Game::Get().GetState().playerPosition.y, 0,
                        0, 90),
            2, 0, [this]() {
                Drawing::DrawPerson(Game::Get().GetState().playerPosition, ColorRGBA(.67f, .8f, .82f), true);
            });
        scene.PlaceWorldActor("bed-label", -2.05f, -2.05f, WorldBounds(-2.05f, -2.05f, 0, 0, 55, 80), 3, 0,
                              [this]() {
                                  Vector2 label = Drawing::WorldToScreen(-2.05f, -2.05f, 48);
                                  Drawing::DrawLabel(label.x - 42, label.y, "침대 · 휴식",
                                                     ColorRGBA(.75f, .92f, 1));
                              });
        scene.PlaceWorldActor("workbench-label", -1.8f, 1.4f, WorldBounds(-1.8f, 1.4f, 0, 0, 65, 80), 3, 0,
                              [this]() {
                                  Vector2 label = Drawing::WorldToScreen(-1.8f, 1.4f, 58);
                                  Drawing::DrawLabel(label.x - 48, label.y, "작업대 · 정비",
                                                     ColorRGBA(1, .84f, .52f));
                              });
        scene.PlaceWorldActor("storage-label", 2.25f, -.15f, WorldBounds(2.25f, -.15f, 0, 0, 60, 80), 3, 0,
                              [this]() {
                                  Vector2 label = Drawing::WorldToScreen(2.25f, -.15f, 54);
                                  Drawing::DrawLabel(label.x - 50, label.y, "보관함 · 옷장",
                                                     ColorRGBA(1, .86f, .55f));
                              });
        scene.PlaceWorldActor("terminal-label", 1, -1.2f, WorldBounds(1, -1.2f, 0, 0, 120, 120), 3, 0,
                              [this]() {
                                  const auto &st = Game::Get().GetState();
                                  if (!st.homeMessageRead ||
                                      Game::Get().IsQuestInteraction(InteractionTarget::HomeTerminal))
                                  {
                                      Drawing::DrawInteractionMarker({1.f, -1.2f}, "단말 · 미확인 수신 기록",
                                                                     {.96f, .82f, .38f});
                                  }
                                  else
                                  {
                                      Vector2 label = Drawing::WorldToScreen(1, -1.2f, 65);
                                      Drawing::DrawLabel(label.x - 30, label.y, "단말");
                                  }
                              });
        scene.PlaceWorldActor("door-label", 2.4f, 2.4f, WorldBounds(2.4f, 2.4f, 0, 0, 0, 80), 3, 0, [this]() {
            Vector2 label = Drawing::WorldToScreen(2.4f, 2.4f);
            Drawing::DrawLabel(label.x - 20, label.y + 25, "출구");
        });
        scene.GetGraph().Reparent("bed-label", *scene.GetGraph().Find("bed"));
        scene.GetGraph().Reparent("workbench-label", *scene.GetGraph().Find("table"));
        scene.GetGraph().Reparent("storage-label", *scene.GetGraph().Find("storage"));
        scene.GetGraph().Reparent("terminal-label", *scene.GetGraph().Find("terminal"));
        scene.GetGraph().Reparent("door-label", *scene.GetGraph().Find("door"));
    }
    scene.DrawActors();
}

// ============================================================================
// FacilityInteriorScene — CQ-04 C2 walkable Market / Clinic / Workshop / CivicHall
// ============================================================================
void FacilityInteriorScene::Draw()
{
    const auto &w = Game::Get().GetState();
    const auto kind = w.facilityInterior.kind;
    const ColorRGBA floorCol = kind == UrbanFacilityKind::Market    ? ColorRGBA(.24f, .31f, .29f)
                               : kind == UrbanFacilityKind::Clinic  ? ColorRGBA(.27f, .36f, .39f)
                               : kind == UrbanFacilityKind::Workshop ? ColorRGBA(.28f, .27f, .25f)
                                                                    : ColorRGBA(.22f, .28f, .36f);
    const ColorRGBA accentCol = kind == UrbanFacilityKind::Market    ? ColorRGBA(.28f, .92f, .64f)
                                : kind == UrbanFacilityKind::Clinic  ? ColorRGBA(.32f, .92f, .98f)
                                : kind == UrbanFacilityKind::Workshop ? ColorRGBA(1.f, .68f, .24f)
                                                                     : ColorRGBA(.62f, .78f, 1.f);
    const ColorRGBA clerkCoat = kind == UrbanFacilityKind::Market    ? ColorRGBA(.28f, .62f, .52f)
                                : kind == UrbanFacilityKind::Clinic  ? ColorRGBA(.82f, .92f, .95f)
                                : kind == UrbanFacilityKind::Workshop ? ColorRGBA(.78f, .52f, .24f)
                                                                     : ColorRGBA(.28f, .44f, .72f);
    const char *clerkRole = kind == UrbanFacilityKind::Market    ? "보급 상인"
                            : kind == UrbanFacilityKind::Clinic  ? "의무관"
                            : kind == UrbanFacilityKind::Workshop ? "정비사"
                                                                 : "행정관";
    const models::CharacterType clerkType = kind == UrbanFacilityKind::Clinic    ? models::CharacterType::Medic
                                            : kind == UrbanFacilityKind::Workshop ? models::CharacterType::Engineer
                                            : kind == UrbanFacilityKind::CivicHall ? models::CharacterType::Researcher
                                                                                   : models::CharacterType::Civilian;
    const models::Gender clerkGender =
        (kind == UrbanFacilityKind::Clinic || kind == UrbanFacilityKind::Market) ? models::Gender::Female
                                                                                 : models::Gender::Male;
    const models::HairStyle clerkHair = kind == UrbanFacilityKind::Clinic    ? models::HairStyle::Ponytail
                                        : kind == UrbanFacilityKind::Workshop ? models::HairStyle::Buzz
                                        : kind == UrbanFacilityKind::CivicHall ? models::HairStyle::SidePart
                                                                               : models::HairStyle::Bob;
    const auto &facility = w.facilityInterior;
    const auto clerkAppearance = models::ModelLibrary::CharacterForNpc(clerkType, clerkGender, clerkHair,
        AppearanceSeed(facility.facilityId.empty() ? facility.regionId : facility.facilityId, unsigned(kind)));

    // First-person player-perspective view when conversing with the facility NPC across the counter.
    if (w.ui.screen == UiScreen::FacilityShop)
    {
        auto &backend = GameRenderer::Get().Backend();
        const float logicalW = WorldCamera::LogicalWidth();
        const float cxOff = WorldCamera::CenterOffsetX();
        const float t = w.animationTimeSeconds;
        const float react = Game::Clamp(w.facilityReactionSeconds / 1.4f, 0.f, 1.f);
        const float reactNod = std::sin(react * kPi);
        const float lightPulse = 0.94f + 0.06f * std::sin(t * 1.9f);

        rendering::SceneLighting light;
        light.keyDirection = {-.28f, .68f, .62f};
        light.keyColor = {1.04f * lightPulse, .97f * lightPulse, .90f * lightPulse};
        light.keyIntensity = 1.08f;
        light.skyColor = {.50f + accentCol.r * .25f, .58f + accentCol.g * .22f, .68f + accentCol.b * .22f};
        light.groundColor = {.38f, .34f, .32f};
        light.ambientIntensity = .64f;
        light.rimColor = {accentCol.r, accentCol.g, accentCol.b};
        light.rimIntensity = .58f;
        light.exposure = 1.24f;
        light.shadowStrength = .20f;
        backend.SetLighting(light);

        // 1st-person eye-level interior perspective backdrop filling the entire active aspect ratio.
        Drawing::DrawRectangle(0, 0, logicalW, kCanvasHeight,
                               {0.05f + accentCol.r * 0.04f, 0.07f + accentCol.g * 0.05f, 0.10f + accentCol.b * 0.06f,
                                1.f});
        Drawing::DrawRectangle(0, 0, logicalW, 114, {0.03f, 0.05f, 0.07f, 1.f});
        Drawing::DrawRectangle(cxOff + 64.f, 88, 468, 7,
                               {accentCol.r * .75f, accentCol.g * .82f, accentCol.b * .90f, 0.85f * lightPulse});
        Drawing::DrawGlow({cxOff + 298.f, 124}, 170, {accentCol.r, accentCol.g, accentCol.b, 0.25f * lightPulse});
        for (int i = 0; i < 4; ++i)
        {
            const float px = cxOff + 32.f + float(i) * 134.f;
            Drawing::DrawRectangle(px, 138, 118, 454, {0.08f, 0.11f, 0.15f, 0.78f});
            Drawing::DrawLine({px, 138}, {px + 118, 138},
                              {accentCol.r * .45f, accentCol.g * .52f, accentCol.b * .60f, 0.55f}, 1.5f);
            for (int shelf = 0; shelf < 3; ++shelf)
            {
                const float sy = 216.f + float(shelf) * 98.f;
                Drawing::DrawRectangle(px + 10, sy, 98, 6, {0.14f, 0.19f, 0.24f, 0.85f});
                Drawing::DrawRectangle(
                    px + 16, sy - 26, 28, 26,
                    {0.18f + accentCol.r * 0.12f, 0.24f + accentCol.g * 0.12f, 0.28f + accentCol.b * 0.12f, 0.75f});
                Drawing::DrawRectangle(px + 54, sy - 18, 34, 18, {0.12f, 0.17f, 0.22f, 0.75f});
            }
        }
        Drawing::DrawGlow({cxOff + 295.f, 375}, 260, {accentCol.r * 0.9f, accentCol.g * 0.9f, accentCol.b, 0.26f});
        renderqueue::Flush();

        // Render live-animated 3D NPC upper-body close-up on the LEFT side in eye-level 1st-person projection.
        backend.SetProjectionBasis(18.f, 44.f, true);
        backend.BeginModels();
        models::CharacterPose talkPose =
            models::ModelRig::Pose(t * 1.35f, false, false, 0, false, clerkGender);
        talkPose.motionForwardLean = 0.025f * std::sin(t * 1.4f) + 0.085f * reactNod;
        talkPose.motionSideLean = 0.045f * std::sin(t * 0.85f);
        if (w.facilityReactionSeconds > 0.f)
        {
            const bool isTrade = w.facilityReactionSeconds > 1.15f;
            talkPose.facilityClip = isTrade ? 2 : 1; // Shop_Trade_HandOver / Shop_Talk_Welcome
            talkPose.facilityPhase =
                isTrade ? std::clamp((1.4f - w.facilityReactionSeconds) / 1.133f, 0.f, 1.f)
                        : std::clamp((1.15f - w.facilityReactionSeconds) / 1.15f, 0.f, 1.f);
            talkPose.facilityWeight = 1.f;
        }
        else
        {
            talkPose.facilityClip =
                (kind == UrbanFacilityKind::Workshop || kind == UrbanFacilityKind::Clinic) ? 5 : 3;
            talkPose.facilityPhase = std::fmod(t / 3.2f, 1.f);
            talkPose.facilityWeight = 1.f;
        }
        models::Palette npcPal;
        npcPal.body = {clerkCoat.r, clerkCoat.g, clerkCoat.b, 1.f};
        npcPal.accent = {accentCol.r, accentCol.g, accentCol.b, 1.f};
        npcPal.emission = {accentCol.r, accentCol.g, accentCol.b, 1.f};
        const float portraitScale = models::WorldScale::characterScale * 15.8f;
        models::Transform3D rot;
        // Character local +X is forward; live breathing sway + attentive turn + greeting/trade nod.
        rot.yaw = kPi * 0.5f - 0.14f + std::sin(t * 1.15f) * 0.09f + std::sin(t * 0.47f) * 0.05f;
        rot.roll = std::sin(t * 0.85f) * 0.032f;
        rot.pitch = -0.075f * reactNod - 0.015f * std::sin(t * 2.1f);
        const float breatheY = std::sin(t * 2.1f) * 3.5f + reactNod * 6.0f;
        const float swayX = std::sin(t * 0.85f) * 5.0f;
        const Vector2 npcAnchor{cxOff + 295.f + swayX, 920.f + breatheY};
        int sharedSlot = -1;
        Drawing::DrawModel3D(clerkAppearance.model, npcAnchor,
                             {portraitScale, portraitScale, portraitScale}, rot, 0.f, npcPal, &talkPose, 0.f,
                             0.f, &sharedSlot, 0, true);
        Drawing::DrawHair(npcAnchor, {portraitScale, portraitScale, portraitScale}, rot, 0.f, talkPose,
                          clerkType, clerkGender, clerkAppearance.hair, &sharedSlot, true);
        // Also render live spinning 3D item models inside the right-side shop visual cards where applicable.
        const auto services = Game::Get().FacilityServices();
        const auto &lib = models::ModelLibrary::Get();
        for (size_t i = 0; i < services.size() && i < 4; ++i)
        {
            if (services[i].propKind == 0)
            {
                continue;
            }
            const Vector2 itemCenter{cxOff + 634.f, 332.f + float(i) * 106.f};
            models::Transform3D itemRot;
            itemRot.yaw = t * 1.15f + float(i) * 0.9f + 0.55f;
            itemRot.pitch = -0.24f;
            if (services[i].propKind == 1)
            {
                DrawShowcaseProp(lib.recoveryKit, itemCenter, 54.f, itemRot,
                                 {{.28f, .84f, .70f, 1}, {.92f, .98f, .96f, 1}, {.36f, 1.f, .84f, 1}});
            }
            else if (services[i].propKind == 2)
            {
                DrawShowcaseProp(lib.salvage, itemCenter, 56.f, itemRot,
                                 {{.46f, .56f, .66f, 1}, {.92f, .70f, .34f, 1}, {.46f, .90f, 1.f, 1}});
            }
            else if (services[i].propKind == 3)
            {
                DrawShowcaseProp(lib.box, itemCenter, 52.f, itemRot,
                                 {{.32f, .44f, .54f, 1}, {.86f, .72f, .36f, 1}, {.96f, .78f, .34f, 1}});
            }
            else if (services[i].propKind == 4)
            {
                DrawShowcaseProp(lib.vehicles[size_t(models::VehicleType::JetBike)].body, itemCenter, 60.f,
                                 itemRot, {{.34f, .66f, .74f, 1}, {1.f, .72f, .28f, 1}, {.38f, .96f, .92f, 1}});
            }
        }
        backend.EndModels();
        backend.SetProjectionBasis(WorldCamera::IsoYScale(), WorldCamera::IsoZScale(), false);

        // Foreground service counter framing the NPC at upper-body / waist height across full viewport width.
        Drawing::DrawRectangle(0, 628, logicalW, 172, {0.06f, 0.08f, 0.11f, 0.97f});
        Drawing::DrawRectangle(0, 624, logicalW, 6,
                               {accentCol.r * .58f, accentCol.g * .68f, accentCol.b * .74f, 0.85f});
        Drawing::DrawLine({0, 631}, {logicalW, 631}, {1.f, 1.f, 1.f, 0.12f}, 1.5f);
        renderqueue::Flush();
        return;
    }

    WorldView view;
    auto &scene = *this;
    {
        rendering::SceneLighting light;
        light.keyDirection = {-.22f, -.30f, .92f};
        light.keyColor = kind == UrbanFacilityKind::Clinic     ? std::array<float, 3>{.96f, 1.04f, 1.08f}
                         : kind == UrbanFacilityKind::Workshop ? std::array<float, 3>{1.08f, .92f, .76f}
                         : kind == UrbanFacilityKind::Market   ? std::array<float, 3>{1.00f, 1.04f, .94f}
                                                               : std::array<float, 3>{.96f, 1.00f, 1.08f};
        light.keyIntensity = 1.00f;
        light.skyColor = {accentCol.r * .40f + .44f, accentCol.g * .40f + .48f, accentCol.b * .40f + .54f};
        light.groundColor = {.44f, .44f, .46f};
        light.ambientIntensity = .90f;
        light.rimColor = {accentCol.r, accentCol.g, accentCol.b};
        light.rimIntensity = .26f;
        light.exposure = 1.22f;
        light.shadowStrength = .26f;
        GameRenderer::Get().Backend().SetLighting(light);
        Drawing::AddPointLight({0.f, -2.1f}, 1.45f, 5.8f, accentCol, .95f);
        Drawing::AddPointLight({-1.6f, -1.4f}, .95f, 4.4f, {1.f, .96f, .88f}, .78f);
        Drawing::AddPointLight({1.8f, -1.4f}, .95f, 4.4f, accentCol, .82f);
    }
    {
        profiling::Scope placementTimer(profiling::Timer::ScenePlacement);
        scene.BeginPlacement();
        for (int x = -3; x < 4; ++x)
        {
            for (int y = -2; y < 3; ++y)
            {
                scene.PlaceWorldActor(
                    "ftile/" + std::to_string(x) + "/" + std::to_string(y), float(x), float(y),
                    WorldBounds(float(x), float(y), 1, 1, 0), 0, 0, [this, x, y, floorCol]() {
                        Drawing::DrawMaterialTile(float(x), float(y), SurfaceMaterial::Metal, floorCol);
                    });
            }
        }
        scene.PlaceWorldActor("fwall/back", -3, -2.5f, WorldBounds(-3, -2.5f, 7, .12f, 95), 1, 0, [this]() {
            for (int i = 0; i < 7; ++i)
            {
                Drawing::DrawProp(models::ModelLibrary::Get().wall, {-3.f + i, -2.5f}, {1, .12f, 95.f / 44});
            }
        });
        scene.PlaceWorldActor("fwall/side", -3.4f, -2.5f, WorldBounds(-3.4f, -2.5f, .12f, 5, 95), 1, 1, [this]() {
            for (int i = 0; i < 5; ++i)
            {
                Drawing::DrawProp(models::ModelLibrary::Get().wall, {-3.4f, -2.5f + i}, {1, .12f, 95.f / 44}, {},
                                  kPi / 2);
            }
        });
        scene.PlaceWorldActor("fbanner", -1.f, -2.4f, WorldBounds(-1.f, -2.4f, 0, 0, 80, 150), 1, 2,
                              [this, accentCol]() {
                                  Vector2 pt = Drawing::WorldToScreen(-1.f, -2.4f, 68);
                                  Drawing::DrawLine(pt, {pt.x + 120, pt.y + 60}, accentCol, 14);
                              });
        scene.PlaceWorldActor("fcounter", -2.2f, -1.9f, WorldBounds(-2.2f, -1.9f, 4.4f, .9f, 45), 1, 3,
                              [this, kind, accentCol]() {
                                  Drawing::DrawProp(models::ModelLibrary::Get().table, {-1.1f, -1.55f}, {1.6f, 1.f, 1.f});
                                  Drawing::DrawProp(models::ModelLibrary::Get().console, {1.25f, -1.65f}, {.95f, .95f, .95f});
                                  if (kind == UrbanFacilityKind::Market || kind == UrbanFacilityKind::Clinic)
                                  {
                                      Drawing::DrawProp(models::ModelLibrary::Get().recoveryKit, {-1.35f, -1.5f},
                                                        {.75f, .75f, .75f}, {}, .2f, .44f);
                                  }
                                  else
                                  {
                                      Drawing::DrawProp(models::ModelLibrary::Get().salvage, {-1.35f, -1.5f},
                                                        {.65f, .65f, .65f}, {}, -.3f, .44f);
                                  }
                                  Drawing::DrawGlow(Drawing::WorldToScreen(-1.05f, -1.25f, 34), 20, accentCol);
                                  Drawing::DrawGlow(Drawing::WorldToScreen(1.25f, -1.25f, 34), 18, accentCol);
                              });
        scene.PlaceWorldActor("fcrates", -2.9f, 1.2f, WorldBounds(-2.9f, 1.2f, .9f, .9f, 45), 1, 4, [this, kind]() {
            if (kind == UrbanFacilityKind::Clinic)
            {
                Drawing::DrawProp(models::ModelLibrary::Get().bed, {-2.6f, 1.2f});
            }
            else
            {
                Drawing::DrawProp(models::ModelLibrary::Get().box, {-2.75f, 1.35f}, {.85f, .85f, .85f});
            }
        });
        scene.PlaceWorldActor("fclerk", -.2f, -2.05f, WorldBounds(-.2f, -2.05f, 0, 0, 90), 1, 2.5f,
                              [this, &w, clerkCoat, clerkType, clerkGender, clerkAppearance, clerkRole, accentCol]() {
                                  models::CharacterPose idlePose = models::ModelRig::Pose(
                                      w.animationTimeSeconds, false, false, 0, false, clerkGender);
                                  idlePose.facilityClip = 0; // Shop_Idle_Counter_Loop
                                  idlePose.facilityPhase = std::fmod(w.animationTimeSeconds / 3.6f, 1.f);
                                  idlePose.facilityWeight = 1.f;
                                  const Vector2 clerkPos{-.2f, -2.05f};
                                  const Vector2 screen = Drawing::WorldToScreen(clerkPos.x, clerkPos.y);
                                  const float depth = (clerkPos.x + clerkPos.y) * 36.f;
                                  const float s = models::WorldScale::characterScale;
                                  models::Transform3D rot;
                                  rot.yaw = kPi * .5f;
                                  int sharedSlot = -1;
                                  models::Palette pal;
                                  pal.body = {clerkCoat.r, clerkCoat.g, clerkCoat.b, 1.f};
                                  Drawing::DrawModel3D(clerkAppearance.model,
                                                       screen, {s, s, s}, rot, depth, pal, &idlePose, 0.f, 0.f,
                                                       &sharedSlot);
                                  Drawing::DrawHair(screen, {s, s, s}, rot, depth, idlePose, clerkType,
                                                    clerkGender, clerkAppearance.hair, &sharedSlot);
                                  Vector2 pt = Drawing::WorldToScreen(-.2f, -2.05f, 84);
                                  Drawing::DrawLabel(pt.x - 42, pt.y, std::string(clerkRole) + " · E 대화", accentCol);
                              });
        scene.PlaceWorldActor("fdoor", 2.1f, 1.6f, WorldBounds(2.1f, 1.6f, 1, 1, 0), 1, 5, [this, accentCol]() {
            Drawing::DrawTile(2.1f, 1.6f, 1, 1, ColorRGBA(accentCol.r * .35f, accentCol.g * .45f, accentCol.b * .45f));
        });
        scene.PlaceWorldActor("player", w.playerPosition.x, w.playerPosition.y,
                              WorldBounds(w.playerPosition.x, w.playerPosition.y, 0, 0, 90), 2, 0, [this, &w]() {
                                  Drawing::DrawPerson(w.playerPosition, ColorRGBA(.67f, .8f, .82f), true);
                              });
        scene.PlaceWorldActor("fdoor-label", 2.5f, 1.9f, WorldBounds(2.5f, 1.9f, 0, 0, 0, 80), 3, 0, [this]() {
            Vector2 p = Drawing::WorldToScreen(2.5f, 1.9f);
            Drawing::DrawLabel(p.x - 26, p.y + 24, "거리 출구");
        });
    }
    scene.DrawActors();
}

// ============================================================================
// CityScene
// ============================================================================
Vector2 CityScene::GetTrafficPosition(int index)
{
    return Overworld::Traffic().RenderPosition(size_t(index));
}

models::Palette CityScene::GetTrafficPalette(int index)
{
    constexpr std::array<float, 4> bodyColors[] = {
        {.72f, .38f, .26f, 1}, {.28f, .49f, .65f, 1}, {.42f, .63f, .45f, 1}, {.58f, .43f, .65f, 1}};
    models::Palette palette;
    palette.body = bodyColors[(index / 4 + index) % 4];
    palette.accent = {.5f, .65f, .72f, 1};
    palette.emission =
        index % 2 == 0 ? std::array<float, 4>{.2f, .8f, 1, 1} : std::array<float, 4>{1, .55f, .22f, 1};
    return palette;
}

void CityScene::DrawStreetTiles(game::Scene &scene)
{
    constexpr int chunkSize = 8;
    const auto camera = Game::Get().GetState().cameraPosition;
    int minX = (std::max)(CityLayout::kTerrainMinX, int(std::floor((camera.x - 28) / chunkSize)) * chunkSize);
    int minY = (std::max)(CityLayout::kTerrainMinY, int(std::floor((camera.y - 28) / chunkSize)) * chunkSize);
    int maxX = (std::min)(CityLayout::kTerrainMaxX, int(std::ceil(camera.x + 28)));
    int maxY = (std::min)(CityLayout::kTerrainMaxY, int(std::ceil(camera.y + 28)));
    for (int x0 = minX; x0 < maxX; x0 += chunkSize)
    {
        for (int y0 = minY; y0 < maxY; y0 += chunkSize)
        {
            std::string key = "terrain/city/" + std::to_string(x0) + "/" + std::to_string(y0);
            scene.PlaceWorldActor(
                key, float(x0), float(y0), WorldBounds(float(x0), float(y0), chunkSize, chunkSize, 0), 0, 0,
                [this, x0, y0, key, chunkSize]() {
                    rendercache::DrawWorld(key, [this, x0, y0, chunkSize]() {
                        for (const auto &patch : CityPlan::Terrain(x0, y0, chunkSize))
                        {
                            Drawing::DrawModel3D(CityPlan::Ground(patch.ground),
                                                 Drawing::WorldToScreen(patch.position.x, patch.position.y),
                                                 {patch.length + .012f, 1.012f, 1}, {},
                                                 (patch.position.x + patch.position.y) * 36, {});
                        }
                    });
                });
        }
    }
}

void CityScene::DrawTrafficInfrastructure(game::Scene &scene)
{
    const auto &net = RoadNetwork::Get();
    const auto camera = Game::Get().GetState().cameraPosition;
    auto add = [](Vector2 a, Vector2 b) { return Vector2{a.x + b.x, a.y + b.y}; };
    auto mul = [](Vector2 a, float b) { return Vector2{a.x * b, a.y * b}; };
    const auto &modules = TransitLayout::Get();
    for (size_t i = 0; i < modules.size(); ++i)
    {
        const auto &module = modules[i];
        if (Game::Distance(module.position, camera) > (module.air ? 85.f : 48.f) + module.radius)
        {
            continue;
        }
        const auto name = "transit/" + std::to_string(i);
        if (scene.ReusePlacement(name))
        {
            continue; // TransitLayout's published placements are immutable.
        }
        const float r = module.radius;
        const auto &surface =
            models::ResourceAssets::Get(models::ModelLibrary::Transit(module.asset).resourceId);
        const float top = module.altitude + surface.maximum.z;
        scene.PlaceWorldActor(
            name, module.position.x, module.position.y,
            WorldBounds(module.position.x - r, module.position.y - r, r * 2, r * 2, (top + 2) * 44, 24), 1, 0,
            [module]() {
                Drawing::DrawProp(models::ModelLibrary::Transit(module.asset), module.position, {1, 1, 1}, {},
                                  module.yaw, module.altitude);
            });
    }
    const auto &alleys = CityPlan::Walkways();
    for (size_t i = 0; i < alleys.size(); ++i)
    {
        const auto &m = alleys[i];
        if (Game::Distance(m.position, camera) > 48 + m.radius)
        {
            continue;
        }
        scene.PlaceWorldActor(
            "frontage/" + std::to_string(i), m.position.x, m.position.y,
            WorldBounds(m.position.x - m.radius, m.position.y - m.radius, m.radius * 2, m.radius * 2, 20), 1,
            0, [m]() {
                Drawing::DrawProp(models::ModelLibrary::Transit(m.asset), m.position, {1, 1, 1}, {}, m.yaw,
                                  m.altitude);
            });
    }
    for (size_t junction = 0; junction < net.junctions.size(); ++junction)
    {
        const auto &j = net.junctions[junction];
        if (Game::Distance(j.position, camera) > 46)
        {
            continue;
        }
        auto p = j.position;
        scene.PlaceWorldActor(
            "junction/" + std::to_string(junction), p.x, p.y,
            WorldBounds(p.x - j.radius - 4, p.y - j.radius - 4, (j.radius + 4) * 2, (j.radius + 4) * 2, 150),
            1, 0, [=, &net]() {
                std::vector<int> arms;
                for (int lane : j.outgoing)
                {
                    if (net.lanes[lane].slot == 0)
                    {
                        arms.push_back(lane);
                    }
                }
                if (arms.size() < 3)
                {
                    return;
                }
                for (int arm : arms)
                {
                    const auto &out = net.lanes[arm];
                    auto d = out.direction;
                    Vector2 n = RoadNetwork::RightOf(d);
                    const bool walk = Overworld::Traffic().PedestrianGreen(int(junction), out.road);
                    const bool flashing = Overworld::Traffic().PedestrianFlashing(int(junction), out.road);
                    const bool flashOn = !flashing || std::fmod(Game::Get().GetState().animationTimeSeconds * 2.5f, 1.f) < .5f;
                    ColorRGBA pedestrian = !walk     ? ColorRGBA(.95f, .21f, .28f)
                                           : flashOn ? ColorRGBA(.15f, 1, .78f)
                                                     : ColorRGBA(1, .74f, .18f);
                    float half = net.roads[out.road].lanes * RoadNetwork::kLaneWidth * .5f;
                    auto across = add(p, mul(d, j.radius + 1.f));
                    // Rails sit on the two long edges of the native four-metre crosswalk.
                    // Its actual road width is shared with the mesh placement and navigation.
                    for (float edge : {-1.f, 1.f})
                    {
                        auto center = add(across, mul(d, .90f * edge));
                        Drawing::DrawHologramStrip(add(center, mul(n, -half + .08f)),
                                                   add(center, mul(n, half - .08f)), .10f, pedestrian, .085f);
                    }
                    for (int incoming = 0; incoming < int(net.lanes.size()); ++incoming)
                    {
                        const auto &lane = net.lanes[incoming];
                        if (lane.road != out.road || lane.to != int(junction))
                        {
                            continue;
                        }
                        std::vector<TrafficTurn> turns;
                        for (auto turn : {TrafficTurn::Straight, TrafficTurn::Left, TrafficTurn::Right})
                        {
                            if (net.CanTurn(incoming, turn))
                            {
                                turns.push_back(turn);
                            }
                        }
                        unsigned int signal = 0;
                        for (auto turn : turns)
                        {
                            signal = (std::max)(signal, unsigned(Overworld::Traffic().Light(incoming, turn)));
                        }
                        auto head = add(add(p, mul(d, j.radius + 2.2f)),
                                        mul(n, -(lane.slot + .5f) * RoadNetwork::kLaneWidth));
                        bool leftOnly =
                            Overworld::Traffic().Light(incoming, TrafficTurn::Left) == TrafficLight::Green &&
                            Overworld::Traffic().Light(incoming, TrafficTurn::Straight) !=
                                TrafficLight::Green;
                        // A protected left must not look like another straight-ahead green.
                        Drawing::DrawProp(models::ModelLibrary::TrafficSignal(leftOnly ? 0 : signal), head,
                                          {.9f, 1, 1}, {}, std::atan2(d.y, d.x) + kPi * .5f);
                        if (leftOnly)
                        {
                            const auto &resource = models::ResourceAssets::Get(
                                models::ModelLibrary::TrafficSignal(0).resourceId);
                            auto label = Drawing::WorldToScreen(head.x, head.y, resource.maximum.z * 44 + 12);
                            Drawing::DrawLabel(label.x - 24, label.y, "◀ 좌회전", {.2f, 1, .75f});
                        }
                        else if (Overworld::Traffic().HasRightTurnSignal(incoming) &&
                                 Overworld::Traffic().Light(incoming, TrafficTurn::Straight) != TrafficLight::Green)
                        {
                            const auto &resource = models::ResourceAssets::Get(
                                models::ModelLibrary::TrafficSignal(0).resourceId);
                            auto label = Drawing::WorldToScreen(head.x, head.y, resource.maximum.z * 44 + 12);
                            Drawing::DrawLabel(label.x - 28, label.y, "우회전 정지", {1.f, .35f, .32f});
                        }
                    }
                    // Paint the stop line at the actual approach boundary, immediately before the crossing.
                    auto lineCenter = add(add(p, mul(d, j.radius + 2.2f)), mul(n, -half * .5f));
                    Drawing::DrawGroundStrip(add(lineCenter, mul(n, -half * .5f)),
                                             add(lineCenter, mul(n, half * .5f)), .09f, {.78f, .86f, .87f},
                                             .045f);
                    // Small glowing sidewalk pads keep the pedestrian light legible from either side.
                    for (float side : {-1.f, 1.f})
                    {
                        auto pad = add(across, mul(n, (half + .45f) * side));
                        Drawing::DrawHologramStrip(add(pad, mul(d, -.48f)), add(pad, mul(d, .48f)), .45f,
                                                   pedestrian, .18f);
                    }
                }
            });
    }
}

void CityScene::DrawStreetFurniture(game::Scene &scene)
{
    auto minimum = CityLayout::kPlazaMin, maximum = CityLayout::kPlazaMax;
    scene.PlaceWorldActor("quest-plaza", minimum.x, minimum.y,
                          WorldBounds(minimum.x, minimum.y, maximum.x - minimum.x, maximum.y - minimum.y, 0),
                          1, 0, [=]() {
                              float centerY = (minimum.y + maximum.y) * .5f;
                              Drawing::DrawGroundStrip({minimum.x, centerY}, {maximum.x, centerY},
                                                       maximum.y - minimum.y, {.25f, .33f, .36f}, .025f);
                          });
    auto bayMin = CityLayout::kBikeAccessMin, bayMax = CityLayout::kBikeAccessMax;
    scene.PlaceWorldActor(
        "bike-bay", kJetBikePosition.x, kJetBikePosition.y,
        WorldBounds(bayMin.x, bayMin.y, bayMax.x - bayMin.x, bayMax.y - bayMin.y, 0), 2, 0, [=]() {
            // A visible driveway connects the reserved bay to the six-lane boulevard.
            float roadEdgeY = kBikeRoadExit.y + 3 * RoadNetwork::kLaneWidth + .05f;
            Drawing::DrawGroundStrip({kJetBikePosition.x, CityLayout::kPlazaMin.y},
                                     {kJetBikePosition.x, roadEdgeY}, bayMax.x - bayMin.x, {.18f, .27f, .3f},
                                     .045f);
            for (float side : {-1.f, 1.f})
            {
                Drawing::DrawHologramStrip({kJetBikePosition.x + side * .8f, kJetBikePosition.y - 1},
                                           {kJetBikePosition.x + side * .8f, kJetBikePosition.y + 1}, .045f,
                                           {.3f, .78f, .87f}, .08f);
            }
        });
    auto beacon = kBeaconPosition;
    scene.PlaceWorldActor("beacon-platform", beacon.x, beacon.y,
                          WorldBounds(beacon.x - 1.3f, beacon.y - .6f, 2.6f, 1.2f, 0), 2, 0, [beacon]() {
                              Drawing::DrawGroundStrip({beacon.x - 1.3f, beacon.y},
                                                       {beacon.x + 1.3f, beacon.y}, 1.2f, {.2f, .28f, .34f},
                                                       .05f);
                          });
    scene.PlaceWorldActor("home-entry", kHomeDoor.x, kHomeDoor.y,
                          WorldBounds(kHomeDoor.x - 1, kHomeDoor.y - 1.4f, 2, 1.7f, 0), 2, 0, []() {
                              Drawing::DrawGroundStrip({kHomeDoor.x, kHomeDoor.y - 1.25f}, kHomeDoor, 1.4f,
                                                       {.22f, .36f, .39f}, .04f);
                          });
    for (int i = -6; i <= 6; i += 3)
    {
        if (i == 0)
        {
            continue; // The widened north/south carriageway must remain clear.
        }
        scene.PlaceWorldActor(
            "lamp/" + std::to_string(i), float(i), 3.7f, WorldBounds(float(i), 3.7f, .55f, .6f, 80), 2, 0,
            [this, i]() {
                Drawing::DrawProp(models::ModelLibrary::Scenery(models::SceneryType::Streetlight),
                                  {float(i), 3.7f});
                Vector2 p = Drawing::WorldToScreen((float)i, 3.7f, 52);
                Drawing::DrawLine(Drawing::WorldToScreen((float)i, 3.7f), p, ColorRGBA(.25f, .4f, .47f), 2);
                Drawing::DrawGlow(
                    p, 18,
                    ColorRGBA(.35f, .85f, .85f,
                              !GameLevels::Chapter().IsAvailable() ||
                                      GameLevels::Chapter().GetState().generatorRestored
                                  ? 1.f
                                  : .45f + .2f * std::sin(Game::Get().GetState().animationTimeSeconds * 3)));
            });
    }
}

void CityScene::DrawImportedScenery(game::Scene &scene)
{
    const auto &scenery = Overworld::Scenery();
    const bool unchanged = sceneryRevision == scenery.Revision();
    for (size_t i = 0; i < scenery.Props().size(); ++i)
    {
        const auto name = "scenery/" + std::to_string(i);
        if (unchanged && scene.ReusePlacement(name))
        {
            continue;
        }
        const auto &prop = scenery.Props()[i];
        const auto &resource = models::ResourceAssets::Get(prop.model->resourceId);
        scene.PlaceWorldActor(
            name, prop.position.x, prop.position.y,
            WorldBounds(prop.minimum.x, prop.minimum.y, prop.maximum.x - prop.minimum.x,
                        prop.maximum.y - prop.minimum.y, (resource.maximum.z + prop.elevation) * 44 + 8),
            prop.model->ground ? 1 : 3, prop.position.x + prop.position.y, [prop]() {
                Drawing::DrawProp(*prop.model, prop.position, {1, 1, 1}, {}, prop.yaw, prop.elevation);
            });
    }
    sceneryRevision = scenery.Revision();
    for (const auto &craft : Overworld::Flights().Aircraft())
    {
        const auto &model = models::ModelLibrary::Aircraft(craft.type, craft.alternate);
        const auto &resource = models::ResourceAssets::Get(model.resourceId);
        // Parent Actor bounds must retain a visible ground shadow even when the hull is above view.
        float radius = (std::max)(resource.physicalSize.x, resource.physicalSize.y) +
                       (craft.altitude + resource.maximum.z + 2) * .55f + 2;
        auto p = craft.position;
        scene.PlaceWorldActor("aircraft/" + std::to_string(craft.id), p.x, p.y,
                              WorldBounds(p.x - radius, p.y - radius, radius * 2, radius * 2,
                                          (craft.altitude + resource.maximum.z + 3) * 44 + 24),
                              3, p.x + p.y, [craft]() {
                                  Drawing::DrawWorldAircraft(
                                      craft.position, craft.altitude, craft.type, craft.alternate, craft.yaw,
                                      craft.bank, craft.health <= 0,
                                      VehicleWreck::Opacity(craft.wreckSeconds, craft.altitude <= .2f));
                              });
    }
}
void CityScene::DrawDepthSortedObjects(game::Scene &scene)
{
    enum class SceneObjectKind
    {
        Building,
        Player,
        Lia,
        Mara,
        Resident,
        Vehicle,
        JetBike
    };
    struct SceneObject
    {
        float depth;
        SceneObjectKind kind;
        int index;
    };
    auto placeObject = [this, &scene](SceneObject item) {
        Vector2 position = Game::Get().GetState().playerPosition;
        game::Bounds bounds;
        if (item.kind == SceneObjectKind::Building)
        {
            const auto &building = Game::Get().GetState().buildings[item.index];
            position = {building.x, building.y};
            bounds = WorldBounds(position.x, position.y, building.width, building.depth,
                                 building.height * 1.14f + 40);
        }
        else
        {
            if (item.kind == SceneObjectKind::Vehicle)
            {
                position = GetTrafficPosition(item.index);
            }
            else if (item.kind == SceneObjectKind::JetBike)
            {
                position = Game::Get().GetState().bikePosition;
            }
            else if (item.kind == SceneObjectKind::Resident)
            {
                position = Game::Get().GetState().residents[item.index].position;
            }
            else if (item.kind == SceneObjectKind::Lia)
            {
                position = kLiaPosition;
            }
            else if (item.kind == SceneObjectKind::Mara)
            {
                position = kMaraPosition;
            }
            float elevation = item.kind == SceneObjectKind::Vehicle
                                  ? Overworld::Traffic().RenderElevation(size_t(item.index))
                              : item.kind == SceneObjectKind::JetBike ? Game::Get().GetState().bikeElevation
                                                                      : 0;
            bounds = WorldBounds(position.x, position.y, 0, 0, 90 + elevation * 44, 120);
        }
        std::string name;
        switch (item.kind)
        {
        case SceneObjectKind::Building:
            name = "building/" + std::to_string(item.index);
            break;
        case SceneObjectKind::Player:
            name = "player";
            break;
        case SceneObjectKind::Lia:
            name = "lia";
            break;
        case SceneObjectKind::Mara:
            name = "mara";
            break;
        case SceneObjectKind::Resident:
            name = "resident/" + std::to_string(item.index);
            break;
        case SceneObjectKind::Vehicle:
            name = "vehicle/" + std::to_string(Overworld::Traffic().Vehicles()[item.index].id);
            break;
        case SceneObjectKind::JetBike:
            name = "personal-jet-bike";
            break;
        }
        scene.PlaceWorldActor(name, position.x, position.y, bounds, 3, item.depth, [this, item]() {
            if (item.kind == SceneObjectKind::Vehicle)
            {
                Vector2 position = GetTrafficPosition(item.index);
                const auto &car = Overworld::Traffic().Vehicles()[item.index];
                const auto palette =
                    car.health <= 0 ? VehicleWreck::Appearance(VehicleWreck::Opacity(car.wreckSeconds, true))
                                    : GetTrafficPalette(int(car.id % 12));
                Drawing::DrawWorldVehicle(
                    position, 3.3f + Overworld::Traffic().RenderElevation(size_t(item.index)) * 44, 1.f,
                    static_cast<models::VehicleType>(car.id % 4), palette, car.speed / 10.f,
                    Overworld::Traffic().RenderYaw(size_t(item.index)), car.health <= 0,
                    false, 0, car.pitch, car.roll);
                if (car.hitFlash > 0)
                {
                    Drawing::DrawGlow(Drawing::WorldToScreen(position.x, position.y, 32), 18,
                                      {1, .6f, .2f, car.hitFlash / .15f});
                }
            }
            if (item.kind == SceneObjectKind::JetBike)
            {
                const auto &world = Game::Get().GetState();
                Drawing::DrawWorldBike(world.bikePosition, world.bikeYaw,
                                       .08f + .92f * std::fabs(world.bikeSpeed) / Overworld::kBikeBoostSpeed,
                                       world.isBikeMounted);
            }
            if (item.kind == SceneObjectKind::Resident)
            {
                const auto &resident = Game::Get().GetState().residents[item.index];
                Drawing::DrawPerson(
                    resident.position, ColorRGBA(resident.coat[0], resident.coat[1], resident.coat[2]), false,
                    resident.type, resident.facing.walking, resident.facing.yaw, resident.gender,
                    resident.hair, false, 0,
                    resident.health <= 0 || resident.impact.response == BodyResponse::Knockdown,
                    resident.speed, -1, &resident.facing, nullptr, 0,
                    item.index == Overworld::kKainResidentSlot ? 0 : AppearanceSeed("resident", item.index),
                    &resident.impact);
                if (Game::Distance(Game::Get().GetState().playerPosition, resident.position) < 2.2f)
                {
                    Vector2 label = Drawing::WorldToScreen(resident.position.x, resident.position.y, 62);
                    Drawing::DrawLabel(label.x - 20, label.y, resident.name);
                    Drawing::DrawLabel(label.x - 20, label.y + 16, CityResidents::ActivityLabel(resident),
                                       {.5f, .8f, .85f});
                }
                else if (resident.health > 0 && resident.peerChatSeconds > 0.f && !resident.ambientLine.empty() &&
                         !Dialogue::Active() &&
                         Game::Distance(Game::Get().GetState().playerPosition, resident.position) < 8.f)
                {
                    Vector2 label = Drawing::WorldToScreen(resident.position.x, resident.position.y, 50);
                    Drawing::DrawLabel(label.x - 68, label.y - 12, resident.ambientLine, {.84f, .94f, .96f, .88f});
                }
            }
            if (item.kind == SceneObjectKind::Building)
            {
                Drawing::DrawBuilding(Game::Get().GetState().buildings[item.index]);
            }
            if (item.kind == SceneObjectKind::Player)
            {
                Drawing::DrawPerson(Game::Get().GetState().playerPosition, ColorRGBA(.68f, .8f, .83f), true);
            }
            if (item.kind == SceneObjectKind::Lia)
            {
                Drawing::DrawPerson(kLiaPosition, ColorRGBA(.89f, .52f, .28f), false,
                                    models::CharacterType::Engineer, false, .78539816f,
                                    models::Gender::Female, models::HairStyle::Ponytail, false, 0,
                                    CivicJustice::State().landmarkHealth[0] <= 0);
            }
            if (item.kind == SceneObjectKind::Mara)
            {
                Drawing::DrawPerson(kMaraPosition, ColorRGBA(.48f, .4f, .64f), false,
                                    models::CharacterType::Medic, false, .78539816f, models::Gender::Female,
                                    models::HairStyle::Bun, false, 0,
                                    CivicJustice::State().landmarkHealth[1] <= 0);
            }
        });
    };
    for (size_t i = 0; i < Game::Get().GetState().buildings.size(); i++)
    {
        placeObject({Game::Get().GetState().buildings[i].x + Game::Get().GetState().buildings[i].width +
                         Game::Get().GetState().buildings[i].y + Game::Get().GetState().buildings[i].depth,
                     SceneObjectKind::Building, (int)i});
    }
    if (!Game::Get().GetState().isBikeMounted)
    {
        placeObject({Game::Get().GetState().playerPosition.x + Game::Get().GetState().playerPosition.y,
                     SceneObjectKind::Player, 0});
    }
    if (!story::StoryArc::Get().IsRiaMissing())
    {
        placeObject({kLiaPosition.x + kLiaPosition.y, SceneObjectKind::Lia, 0});
    }
    placeObject({kMaraPosition.x + kMaraPosition.y, SceneObjectKind::Mara, 0});
    for (int i = 0; i < int(Overworld::Traffic().Vehicles().size()); ++i)
    {
        Vector2 position = GetTrafficPosition(i);
        placeObject({position.x + position.y, SceneObjectKind::Vehicle, i});
    }
    auto bike = Game::Get().GetState().bikePosition;
    placeObject({bike.x + bike.y, SceneObjectKind::JetBike, 0});
    for (size_t i = 0; i < Game::Get().GetState().residents.size(); ++i)
    {
        if (i == Overworld::kKainResidentSlot && GameLevels::Chapter().GetState().kainJoined)
        {
            continue;
        }
        placeObject(
            {Game::Get().GetState().residents[i].position.x + Game::Get().GetState().residents[i].position.y,
             SceneObjectKind::Resident, int(i)});
    }
}

void CityScene::DrawUtilityDevices(game::Scene &scene)
{
    auto entrance = Overworld::kMineEntrance;
    scene.PlaceWorldActor(
        "mine-entrance", entrance.x, entrance.y, WorldBounds(entrance.x - 3, entrance.y - 2, 6, 4, 140), 3,
        entrance.x + entrance.y, [entrance]() {
            Drawing::DrawProp(models::ModelLibrary::Get().trafficGate, {entrance.x - 3, entrance.y - 1},
                              {6, .3f, 2.5f});
            Drawing::DrawInteractionMarker(entrance, "광산 입구 / 하차 후 E 입장", {.4f, .9f, 1});
        });
    for (const auto &city : Overworld::Cities())
    {
        auto p = city.center;
        std::string label =
            std::string(city.name) + " / 주민 " +
            std::to_string(CivicJustice::LivingPopulation(int(&city - Overworld::Cities().data()))) + "명";
        scene.PlaceWorldActor(
            std::string("city-sign/") + city.id, p.x, p.y, WorldBounds(p.x, p.y, 0, 0, 100, 150), 4, 0,
            [p, label]() { Drawing::DrawInteractionMarker({p.x, p.y + 4}, label, {.5f, .8f, .85f}); });
    }
    scene.PlaceWorldActor("relay", kRelayPosition.x, kRelayPosition.y,
                          WorldBounds(kRelayPosition.x, kRelayPosition.y, .35f, .35f, 50), 4, 0, [this]() {
                              Drawing::DrawProp(models::ModelLibrary::Get().breaker, kRelayPosition);
                              Drawing::DrawGlow(
                                  Drawing::WorldToScreen(kRelayPosition.x, kRelayPosition.y, 29), 14,
                                  Game::Get().GetState().isPowerRestored ? ColorRGBA(.3f, 1, .65f)
                                                                         : ColorRGBA(1, .65f, .25f));
                          });
    scene.PlaceWorldActor("beacon", kBeaconPosition.x, kBeaconPosition.y,
                          WorldBounds(kBeaconPosition.x, kBeaconPosition.y, .4f, .4f, 60), 4, 0, [this]() {
                              Drawing::DrawProp(models::ModelLibrary::Get().beacon, kBeaconPosition);
                              Drawing::DrawGlow(
                                  Drawing::WorldToScreen(kBeaconPosition.x, kBeaconPosition.y, 34), 20,
                                  ColorRGBA(.5f, .83f, 1));
                          });
    const CityFacility *nearest = nullptr;
    float distance = 5;
    for (const auto &facility : CityFacilities::All())
    {
        const auto d = Game::Distance(Game::Get().GetState().playerPosition, facility.exterior);
        if (d < distance)
        {
            nearest = &facility;
            distance = d;
        }
    }
    if (nearest)
    {
        const auto facility = *nearest;
        const auto p = facility.exterior;
        scene.PlaceWorldActor(
            "facility/" + std::string(facility.id), p.x, p.y, WorldBounds(p.x, p.y, 0, 0, 90, 150), 5, 0,
            [facility]() {
                if (facility.hasInterior)
                {
                    Drawing::DrawHologramStrip(CityFacilities::StandingPoint(facility), facility.exterior,
                                               .3f, {.3f, .8f, .85f}, .07f);
                }
                if (!Game::Get().IsQuestInteraction(facility.target))
                {
                    Drawing::DrawInteractionMarker(facility.exterior, facility.label, {.4f, .85f, .9f});
                }
            });
    }
}

void CityScene::DrawQuestMarkers(game::Scene &scene)
{
    auto marker = [this, &scene](const std::string &name, Vector2 position, std::string label,
                                 ColorRGBA color) {
        scene.PlaceWorldActor(
            "marker/" + name, position.x, position.y, WorldBounds(position.x, position.y, 0, 0, 70, 230), 5,
            0, [this, position, label, color]() { Drawing::DrawInteractionMarker(position, label, color); });
    };
    auto &game = Game::Get();
    if (game.IsQuestInteraction(InteractionTarget::HomeEntrance))
    {
        marker("home", kHomeDoor, "집 단말 확인", {.6f, .78f, .81f});
    }
    if (game.IsQuestInteraction(InteractionTarget::Lia))
    {
        marker("lia", kLiaPosition, "리아 / E 대화", {1, .69f, .38f});
    }
    if (game.IsQuestInteraction(InteractionTarget::Mara))
    {
        const auto &arc = story::StoryArc::Get().State();
        const char *maraLabel = arc.chapter4Complete    ? "마라 / 대피소 [E]"
                                : arc.sectorLossTriggered ? "마라 / 실종 접수 · 지원팀 기록 [E]"
                                                          : "마라 / 선택 의뢰";
        marker("mara", kMaraPosition, maraLabel, {1, .77f, .4f});
    }
    if (game.IsQuestInteraction(InteractionTarget::PowerRelay))
    {
        marker("relay", kRelayPosition, "전력 복구 [E]", {1, .7f, .3f});
    }
    if (game.IsQuestInteraction(InteractionTarget::GateBeacon))
    {
        marker("beacon", kBeaconPosition, "전망대 승강기 [E]", {.4f, .93f, .96f});
    }
    if (game.IsQuestInteraction(InteractionTarget::JetBike))
    {
        if (!game.GetState().isBikeMounted)
        {
            marker("jet-bike", game.GetState().bikePosition, "제트 바이크 탑승 [E]", {1, .75f, .4f});
        }
    }
    const auto &arc = story::StoryArc::Get().State();
    if (arc.sectorLossTriggered)
    {
        scene.PlaceWorldActor("halo-missing-sector", 25.f, 7.f, WorldBounds(25.f, 7.f, 6.f, 10.f, 60.f, 80.f), 1, 32.f,
                              []() {
                                  const Vector2 a = Drawing::WorldToScreen(25.f, 2.f);
                                  const Vector2 b = Drawing::WorldToScreen(25.f, 12.f);
                                  const Vector2 c = Drawing::WorldToScreen(31.f, 12.f);
                                  const Vector2 d = Drawing::WorldToScreen(31.f, 2.f);
                                  Drawing::DrawPolygon({a, b, c, d}, {.03f, .05f, .08f, .92f});
                                  Drawing::DrawLine(a, b, {.96f, .44f, .34f, .90f}, 2.5f);
                              });
        if (!arc.chapter4Complete)
        {
            marker("safety-line", {24.f, 7.f}, "소실 구역 안전선 확인 [E]", {.98f, .52f, .38f});
        }
    }
    if (arc.chapter4Complete)
    {
        if (!arc.epilogueClinicVisited)
        {
            marker("epilogue-clinic", {11.f, -2.f}, "임시 의료소 · 구조 탐사대 3명 [E]", {.38f, .94f, .76f});
        }
        if (!arc.epilogueWorkshopVisited)
        {
            marker("epilogue-workshop", {19.f, 2.f}, "정비소 · 카인 · 복구팀 [E]", {1.f, .78f, .36f});
        }
        if (GameLevels::Chapter().GetState().portableLightRepaired)
        {
            const Vector2 lampPos{kMaraPosition.x + 1.6f, kMaraPosition.y};
            marker("shelter-lamp", lampPos,
                   arc.shelterLampOn ? "대피소 휴대 조명 (켜짐) [E]" : "대피소 휴대 조명 (꺼짐) [E]",
                   arc.shelterLampOn ? ColorRGBA(1.f, .88f, .46f) : ColorRGBA(.56f, .64f, .70f));
        }
    }
}

void CityScene::Draw()
{
    WorldView view;
    auto &scene = *this;
    rendering::SceneLighting cityLight{};
    const auto &arc = story::StoryArc::Get().State();
    if (arc.cityPhase == story::CityPhase::Uneasy)
    {
        cityLight.keyColor = {.92f, .96f, 1.04f};
        cityLight.groundColor = {.38f, .42f, .48f};
    }
    else if (arc.cityPhase == story::CityPhase::Evacuation)
    {
        cityLight.keyColor = {1.06f, .76f, .64f};
        cityLight.skyColor = {.52f, .42f, .64f};
        cityLight.groundColor = {.36f, .28f, .36f};
    }
    else if (arc.cityPhase == story::CityPhase::Recovery)
    {
        cityLight.keyColor = {.94f, .95f, 1.00f};
        cityLight.skyColor = {.60f, .72f, .82f};
        cityLight.groundColor = {.44f, .48f, .52f};
    }
    GameRenderer::Get().Backend().SetLighting(cityLight);
    Drawing::AddPointLight(kObservatoryBuildingPosition, 1.8f, 6.5f, {.42f, .84f, 1.f}, .75f);
    if (arc.chapter4Complete && GameLevels::Chapter().GetState().portableLightRepaired && arc.shelterLampOn)
    {
        Drawing::AddPointLight({kMaraPosition.x + 1.6f, kMaraPosition.y}, 0.9f, 4.2f, {1.f, .86f, .46f}, 1.1f);
    }
    {
        profiling::Scope placementTimer(profiling::Timer::ScenePlacement);
        scene.BeginPlacement();
        DrawStreetTiles(scene);
        DrawTrafficInfrastructure(scene);
        DrawStreetFurniture(scene);
        DrawImportedScenery(scene);
        // Open arterial roads replace the closed tutorial boundary.
        DrawDepthSortedObjects(scene);
        DrawUtilityDevices(scene);
        DrawQuestMarkers(scene);
        if (GameLevels::Chapter().GetState().kainJoined)
        {
            auto p = kCityKainPosition;
            scene.PlaceWorldActor(
                "chapter/kain", p.x, p.y, WorldBounds(p.x, p.y, 0, 0, 85, 100), 1, p.x + p.y, [p]() {
                    Drawing::DrawPerson(p, {.38f, .53f, .66f}, false, models::CharacterType::Guard, false,
                                        .785f, models::Gender::Male, models::HairStyle::Buzz, false, 0,
                                        CivicJustice::State().landmarkHealth[2] <= 0);
                    if (Game::Distance(p, Game::Get().GetState().playerPosition) < 3)
                    {
                        auto label = Drawing::WorldToScreen(p.x, p.y, 60);
                        Drawing::DrawLabel(label.x - 16, label.y, "카인");
                    }
                });
        }
        for (const auto &enc : encounters::WorldEncounters::Get().State().live)
        {
            if (enc.surfaceSpace || !enc.activeInRange || enc.phase == encounters::Phase::Completed)
            {
                continue;
            }
            const auto &we = encounters::WorldEncounters::Get();
            const Vector2 anchor = enc.legacyAnchor;
            scene.PlaceWorldActor("enc/" + enc.id, anchor.x, anchor.y,
                                  WorldBounds(anchor.x - 12.f, anchor.y - 12.f, 24.f, 24.f, 90.f, 140.f), 1, anchor.x + anchor.y,
                                  [&enc, &we]() {
                                      for (const auto &n : enc.nodes)
                                      {
                                          if (!n.revealed) continue;
                                          const Vector2 wp = we.ToLegacyWorld(enc, n.offset);
                                          const bool nest = DrawResonanceNest(enc, n, wp);
                                          if (n.completed)
                                          {
                                              continue;
                                          }
                                          const bool usable =
                                              (n.requiredStage == 0 &&
                                               (enc.phase == encounters::Phase::Dormant ||
                                                enc.phase == encounters::Phase::Stage4)) ||
                                              (n.requiredStage == int(enc.phase));
                                          if (!usable)
                                          {
                                              continue;
                                          }
                                          Drawing::DrawGlow(Drawing::WorldToScreen(wp.x, wp.y), 24.f,
                                                            {n.glow.r, n.glow.g, n.glow.b, .35f});
                                          Drawing::DrawInteractionMarker(wp, n.label + (nest ? " [공격]" : " [E]"), n.glow);
                                      }
                                      for (const auto &npc : enc.npcs)
                                      {
                                          if (!npc.visible)
                                          {
                                              continue;
                                          }
                                          const Vector2 wp = we.ToLegacyWorld(enc, npc.offset);
                                          Drawing::DrawPerson(wp, npc.coat, false, npc.type, npc.escorting, npc.yaw,
                                                              npc.gender, npc.hair, false, 0, false, 2.1f, -1,
                                                              nullptr, nullptr, 0, AppearanceSeed(enc.id, &npc - enc.npcs.data()));
                                          const Vector2 sp = Drawing::WorldToScreen(wp.x, wp.y, 58.f);
                                          Drawing::DrawWorldNameplate(sp, npc.name, {.92f, .96f, 1.f});
                                      }
                                      for (const auto &e : enc.enemies)
                                      {
                                          const float death = Game::Get().GetState().animationTimeSeconds - e.damagedAt;
                                          const float maxDeath = e.kind == encounters::EncounterEnemyKind::Human ? 4.5f : 1.15f;
                                          if ((!e.active || e.health <= 0) &&
                                              (e.health > 0 || death < 0.f || death > maxDeath))
                                          {
                                              continue;
                                          }
                                          const Vector2 wp = we.ToLegacyWorld(enc, e.offset);
                                          const ColorRGBA col = e.hitFlash > .1f ? ColorRGBA(1.f, .94f, .78f)
                                                                : e.isBoss       ? ColorRGBA(.86f, .24f, .22f)
                                                                                 : ColorRGBA(.56f, .28f, .26f);
                                          DrawFieldCombatant(e, wp, col, AppearanceSeed(enc.id, unsigned(e.id)));
                                          if (e.health <= 0) continue;
                                          const Vector2 sp = Drawing::WorldToScreen(wp.x, wp.y, 62.f);
                                          const float ratio =
                                              Game::Clamp(float(e.health) / float((std::max)(1, e.maxHealth)), 0.f, 1.f);
                                          Drawing::DrawRectangle(sp.x - 22.f, sp.y, 44.f, 5.f, {.05f, .08f, .10f, .85f});
                                          Drawing::DrawRectangle(sp.x - 21.f, sp.y + 1.f, 42.f * ratio, 3.f,
                                                                 e.isBoss ? ColorRGBA(1.f, .64f, .22f)
                                                                          : ColorRGBA(.96f, .32f, .30f));
                                      }
                                      for (const auto &tr : enc.tracers)
                                      {
                                          const Vector2 a =
                                              Drawing::WorldToScreen(enc.legacyAnchor.x + tr.from.x,
                                                                     enc.legacyAnchor.y + tr.from.y, 18.f);
                                          const Vector2 b =
                                              Drawing::WorldToScreen(enc.legacyAnchor.x + tr.to.x,
                                                                     enc.legacyAnchor.y + tr.to.y, 18.f);
                                          Drawing::DrawLine(a, b, {tr.color.r, tr.color.g, tr.color.b, tr.life * 6.f},
                                                            2.f);
                                      }
                                  });
        }
        auto &graph = scene.GetGraph();
        for (size_t i = 0; i < Game::Get().GetState().buildings.size(); ++i)
        {
            graph.Reparent("shadow/building/" + std::to_string(i),
                           *graph.Find("building/" + std::to_string(i)));
        }
        for (const auto &vehicle : Overworld::Traffic().Vehicles())
        {
            auto name = "vehicle/" + std::to_string(vehicle.id);
            graph.Reparent("shadow/" + name, *graph.Find(name));
        }
        if (auto *liaNode = graph.Find("lia"))
        {
            if (graph.Find("marker/lia"))
            {
                graph.Reparent("marker/lia", *liaNode);
            }
        }
        graph.Reparent("marker/mara", *graph.Find("mara"));
        graph.Reparent("marker/relay", *graph.Find("relay"));
        graph.Reparent("marker/beacon", *graph.Find("beacon"));
        graph.Reparent("shadow/personal-jet-bike", *graph.Find("personal-jet-bike"));
        graph.Reparent("marker/jet-bike", *graph.Find("personal-jet-bike"));
    }
    scene.DrawActors();
    CivicPresentation::DrawWorld();
}

// ============================================================================
// ObservatoryScene
// ============================================================================
void ObservatoryScene::Draw()
{
    WorldView view;
    auto &scene = *this;
    {
        rendering::SceneLighting light;
        light.keyDirection = {-.32f, -.40f, .85f};
        light.keyColor = {.98f, 1.03f, 1.08f};
        light.keyIntensity = 1.08f;
        light.skyColor = {.62f, .80f, .96f};
        light.groundColor = {.44f, .52f, .58f};
        light.ambientIntensity = .92f;
        light.rimColor = {.48f, .86f, 1.f};
        light.rimIntensity = .30f;
        light.exposure = 1.22f;
        GameRenderer::Get().Backend().SetLighting(light);
        Drawing::AddPointLight(kObservatoryConsole, 1.0f, 5.5f, {.30f, .92f, 1.f}, 1.05f);
    }
    {
        profiling::Scope timer(profiling::Timer::ScenePlacement);
        scene.BeginPlacement();
        scene.PlaceWorldActor("deck", -4, -4, WorldBounds(-4, -4, 8, 8, 0, 60), 0, 0, [this]() {
            rendercache::DrawWorld("terrain/observatory/deck", [this]() {
                Vector2 center = Drawing::WorldToScreen(0, 0);

                for (int x = -4; x < 4; ++x)
                {
                    for (int y = -4; y < 4; ++y)
                    {
                        Drawing::DrawMaterialTile(float(x), float(y), SurfaceMaterial::Metal,
                                                  ColorRGBA(.19f, .3f, .34f));
                    }
                }
            });
        });
        scene.PlaceWorldActor("deck-label", 0, 0, WorldBounds(0, 0, 0, 0, 0, 150), 1, 0, [this]() {
            Vector2 center = Drawing::WorldToScreen(0, 0);
            Drawing::DrawLabel(center.x - 74, center.y + 8, "관측 데크 / 180 m", ColorRGBA(.5f, .8f, .82f));
        });
        scene.PlaceWorldActor("panorama-railing", -4, -4, WorldBounds(-4, -4, 8, 8, 78, 70), 1, 0, [this]() {
            for (int i = 0; i < 9; ++i)
            {
                float x = -4.f + i;
                Vector2 first = Drawing::WorldToScreen(x, -4, 62);
                Vector2 second = Drawing::WorldToScreen(x + 1, -4, 62);
                if (i < 8)
                {
                    Drawing::DrawMaterialQuad(first, second, {second.x, second.y + 45},
                                              {first.x, first.y + 45}, SurfaceMaterial::Glass,
                                              ColorRGBA(.21f, .59f, .68f, .38f));
                    Drawing::DrawLine(first, second, ColorRGBA(.42f, .77f, .82f), 3);
                }
                Drawing::DrawLine(Drawing::WorldToScreen(x, -4), first, ColorRGBA(.32f, .48f, .55f), 4);
                Vector2 left = Drawing::WorldToScreen(-4, x, 62);
                Vector2 next = Drawing::WorldToScreen(-4, x + 1, 62);
                if (i < 8)
                {
                    Drawing::DrawLine(left, next, ColorRGBA(.42f, .77f, .82f), 3);
                }
                Drawing::DrawLine(Drawing::WorldToScreen(-4, x), left, ColorRGBA(.32f, .48f, .55f), 4);
            }
        });
        scene.PlaceWorldActor(
            "signal-console", kObservatoryConsole.x, kObservatoryConsole.y,
            WorldBounds(kObservatoryConsole.x, kObservatoryConsole.y, .8f, .65f, 95, 75), 2, 0, [this]() {
                Drawing::DrawModel3D(models::ModelLibrary::Get().console,
                                     Drawing::WorldToScreen(kObservatoryConsole.x, kObservatoryConsole.y),
                                     {.64f, .64f, .64f}, {},
                                     (kObservatoryConsole.x + kObservatoryConsole.y) * 36, {});
            });
        scene.PlaceWorldActor("telescope", 2.6f, -3.2f, WorldBounds(2.6f, -3.2f, 0, 0, 140, 90), 2, -2,
                              [this]() {
                                  models::Transform3D rotation;
                                  rotation.yaw = -kPi / 2;
                                  Drawing::DrawModel3D(models::ModelLibrary::Get().telescope,
                                                       Drawing::WorldToScreen(2.6f, -3.2f), {.8f, .8f, .8f},
                                                       rotation, (2.6f - 3.2f) * 36, {});
                              });
        scene.PlaceWorldActor(
            "stairs", kObservatoryStairs.x, kObservatoryStairs.y,
            WorldBounds(kObservatoryStairs.x, kObservatoryStairs.y, 1, 1, 0, 65), 2, 0, [this]() {
                Drawing::DrawTile(-3.3f, 2.3f, 1.2f, 1.2f, ColorRGBA(.13f, .34f, .4f));
                for (int i = 0; i < 5; ++i)
                {
                    float x = -3.3f + i * .22f;
                    Drawing::DrawLine(Drawing::WorldToScreen(x, 2.3f), Drawing::WorldToScreen(x, 3.4f),
                                      ColorRGBA(.45f, .7f, .76f), 3);
                }
            });
        scene.PlaceWorldActor(
            "lia", kObservatoryLiaPosition.x, kObservatoryLiaPosition.y,
            WorldBounds(kObservatoryLiaPosition.x, kObservatoryLiaPosition.y, 0, 0, 95), 3, -2.5f, [this]() {
                if (story::StoryArc::Get().IsRiaMissing() ||
                    Game::Get().GetState().surfaceExploration ||
                    Game::Get().GetState().hasDescendedObservatory ||
                    (Game::Get().SurfaceParty() && Game::Get().SurfaceParty()->Joined(CompanionId::Ria)))
                {
                    return;
                }
                Drawing::DrawPerson(kObservatoryLiaPosition, ColorRGBA(.89f, .52f, .28f), false,
                                    models::CharacterType::Engineer, false, .78539816f,
                                    models::Gender::Female, models::HairStyle::Ponytail);
            });
        scene.PlaceWorldActor(
            "player", Game::Get().GetState().playerPosition.x, Game::Get().GetState().playerPosition.y,
            WorldBounds(Game::Get().GetState().playerPosition.x, Game::Get().GetState().playerPosition.y, 0,
                        0, 95),
            3, Game::Get().GetState().playerPosition.x + Game::Get().GetState().playerPosition.y, [this]() {
                Drawing::DrawPerson(Game::Get().GetState().playerPosition, ColorRGBA(.68f, .8f, .83f), true,
                                    models::CharacterType::Explorer);
            });
        scene.PlaceWorldActor(
            "signal-marker", kObservatoryConsole.x, kObservatoryConsole.y,
            WorldBounds(kObservatoryConsole.x, kObservatoryConsole.y, 0, 0, 100, 190), 4, 0, [this]() {
                if (!Game::Get().IsQuestInteraction(InteractionTarget::ObservatorySignal))
                {
                    return;
                }
                Drawing::DrawInteractionMarker(kObservatoryConsole,
                                               Game::Get().GetState().gateSignalHeard ? "관문 응답 기록"
                                                                                      : "신호 측정 [E]",
                                               ColorRGBA(.4f, .93f, .96f));
            });
        scene.PlaceWorldActor("exit-marker", kObservatoryStairs.x, kObservatoryStairs.y,
                              WorldBounds(kObservatoryStairs.x, kObservatoryStairs.y, 0, 0, 80, 160), 4, 0,
                              [this]() {
                                  if (!Game::Get().IsQuestInteraction(InteractionTarget::ObservatoryExit))
                                  {
                                      return;
                                  }
                                  Drawing::DrawInteractionMarker(kObservatoryStairs, "도시로 내려가기 [E]",
                                                                 ColorRGBA(1, .75f, .4f));
                              });
        scene.GetGraph().Reparent("signal-marker", *scene.GetGraph().Find("signal-console"));
        scene.GetGraph().Reparent("exit-marker", *scene.GetGraph().Find("stairs"));
    }
    scene.DrawActors();
}

// ============================================================================
// MineScene
// ============================================================================
void MineScene::PlacePerson(game::Scene &scene, const std::string &id, Vector2 position, ColorRGBA coat,
                            models::CharacterType type, bool walking, const std::string &label,
                            float facingYaw, models::Gender gender, models::HairStyle hair,
                            const NpcCombatState &combat, const MovementFacing &motion)
{
    if (GameLevels::Mine().Lighting().At(position) < .025f)
    {
        return;
    }
    scene.PlaceWorldActor(
        id, position.x, position.y, WorldBounds(position.x, position.y, 0, 0, 85, 100), 1,
        position.x + position.y,
        [this, position, coat, type, walking, label, facingYaw, gender, hair, combat, motion, id]() {
            bool downed = combat.health <= 0;
            Drawing::DrawPerson(
                position, coat, false, type, walking && !downed, combat.engaged ? combat.aimYaw : facingYaw,
                gender, hair,
                combat.engaged && !downed && (type == models::CharacterType::Guard || id == "ria"),
                combat.muzzleFlash, downed, 2.1f,
                combat.pistol.IsReloading() ? combat.pistol.GetReloadProgress() : -1, &motion,
                &combat.support, 0, id.rfind("survivor/", 0) == 0 ? AppearanceSeed(id) : 0);
            if (Game::Distance(position, Game::Get().GetState().playerPosition) < 3 && !label.empty())
            {
                auto screen = Drawing::WorldToScreen(position.x, position.y, 66);
                Drawing::DrawLabel(screen.x - 25, screen.y, downed ? "E 응급 처치" : label, coat);
                if (combat.health < 100)
                {
                    Drawing::DrawRectangle(screen.x - 18, screen.y + 8, 36, 3, {.12f, .18f, .2f});
                    Drawing::DrawRectangle(screen.x - 18, screen.y + 8, 36.f * combat.health / 100, 3,
                                           {.25f, .85f, .65f});
                }
            }
        });
}

void MineScene::PlaceClue(game::Scene &scene, const char *id, Vector2 position, const char *label,
                          ColorRGBA color, MineQuestStage expected, bool glyph)
{
    scene.PlaceWorldActor(
        id, position.x, position.y, WorldBounds(position.x, position.y, 1, 1, 80, 180), 1,
        position.x + position.y, [this, id, position, label, color, glyph, expected]() {
            Drawing::DrawProp(glyph ? models::ModelLibrary::Scenery(models::SceneryType::ObserverMonolith)
                                    : models::ModelLibrary::Get().console,
                              position, glyph ? models::Point{.6f, .6f, .6f} : models::Point{1, 1, 1});
            auto center = Drawing::WorldToScreen(position.x, position.y, glyph ? 48.f : 30.f);
            Drawing::DrawGlow(center, 15, color);
            if (glyph)
            {
                Drawing::DrawPolygon({{center.x, center.y - 12},
                                      {center.x + 15, center.y},
                                      {center.x, center.y + 12},
                                      {center.x - 15, center.y}},
                                     color);
                Drawing::DrawEllipse(center.x, center.y, 3, 7, {.04f, .06f, .08f});
            }
            bool relevant = GameLevels::Mine().GetState().quest.GetStage() == expected;
            if (Game::Get().GetState().surfaceExploration &&
                !Game::Get().GetState().missions.Active(MissionId::Mine))
            {
                relevant = std::string(id) == "mine-exit";
            }
            if (expected == MineQuestStage::BypassPower && !GameLevels::Mine().CanBypassPower())
            {
                relevant = false;
            }
            if (relevant && Game::Distance(position, Game::Get().GetState().playerPosition) < 4 &&
                GameLevels::Mine().Lighting().At(position) > .1f)
            {
                Drawing::DrawLabel(center.x - 55, center.y - 26, label, color);
            }
        });
}

// A short moving trail keeps the far end of an unexplored tunnel out of view.
static void DrawLocalGuidance()
{
    const auto &route = ActivityJournal::LocalRoute();
    if (route.empty()) return;
    const float time = Game::Get().GetState().animationTimeSeconds;
    const auto screen = [](Vector2 p) { return Drawing::WorldToScreen(p.x, p.y, 3.f); };
    for (size_t i = 1; i < route.size() && i <= 14; ++i)
    {
        const Vector2 a = screen(route[i - 1]), b = screen(route[i]);
        const float intensity = .5f + .5f * std::cos(float(i) * 1.04f - time * 5.f);
        Drawing::DrawLine(a, b, {.08f, .88f, .88f, .38f + .45f * intensity}, 2.5f);
        Drawing::DrawEllipse(b.x, b.y, 2.f + intensity, 2.f + intensity,
                             {.52f, 1.f, .93f, .45f + .48f * intensity});
    }
    if (route.size() <= 15)
        Drawing::DrawGlow(screen(route.back()), 20.f + 4.f * std::sin(time * 5.f), {.28f, 1.f, .92f, .72f});
}

void MineScene::Draw()
{
    WorldView view;
    auto &scene = *this;
    const float clock = Game::Get().GetState().animationTimeSeconds;
    {
        rendering::SceneLighting light;
        light.keyDirection = {-.25f, -.30f, .92f};
        light.keyColor = {.88f, .94f, 1.00f};
        light.keyIntensity = .82f;
        light.skyColor = {.46f, .58f, .70f};
        light.groundColor = {.38f, .36f, .42f};
        light.ambientIntensity = .84f;
        light.rimColor = {.42f, .78f, .92f};
        light.rimIntensity = .26f;
        light.exposure = 1.24f;
        light.shadowStrength = .32f;
        GameRenderer::Get().Backend().SetLighting(light);
        const auto &w = Game::Get().GetState();
        Drawing::AddPointLight(w.playerPosition, 1.05f, 6.2f, {.76f, .92f, 1.f}, 1.10f);
        Drawing::AddPointLight(kPowerBypass, 1.1f, 5.2f, {1.f, .68f, .28f}, .95f);
        Drawing::AddPointLight(kRuinSignal, 1.2f, 6.5f, {.38f, .94f, 1.f}, 1.15f);
        Drawing::AddPointLight(kObserverGlyph, 1.3f, 6.8f, {.58f, .44f, 1.f}, 1.15f);
        Drawing::AddPointLight(kCoordinateTerminal, 1.1f, 5.5f, {.34f, .96f, .88f}, .95f);
    }
    if (cachedRevision != GameLevels::Mine().GetState().mapRevision)
    {
        rendercache::InvalidateTerrain();
        GetGraph().Clear();
        cachedRevision = GameLevels::Mine().GetState().mapRevision;
    }
    scene.BeginPlacement();
    constexpr int chunkSize = 8;
    const auto camera = Game::Get().GetState().cameraPosition;
    int minX = (std::max)(0, int(std::floor((camera.x - 28) / chunkSize)) * chunkSize);
    int minY = (std::max)(0, int(std::floor((camera.y - 28) / chunkSize)) * chunkSize);
    int maxX = (std::min)(kMapSize, int(std::ceil(camera.x + 28)));
    int maxY = (std::min)(kMapSize, int(std::ceil(camera.y + 28)));
    for (int y0 = minY; y0 < maxY; y0 += chunkSize)
    {
        for (int x0 = minX; x0 < maxX; x0 += chunkSize)
        {
            std::string key = "terrain/mine/" + std::to_string(x0) + "/" + std::to_string(y0);
            scene.PlaceWorldActor(
                key, float(x0), float(y0), WorldBounds(float(x0), float(y0), chunkSize, chunkSize, 0), 0, -1,
                [this, x0, y0, key, chunkSize]() {
                    rendercache::DrawWorld(key, [this, x0, y0, chunkSize]() {
                        for (int y = y0; y < y0 + chunkSize; ++y)
                        {
                            for (int x = x0; x < x0 + chunkSize; ++x)
                            {
                                if (GameLevels::Mine().GetState().tiles[y * kMapSize + x] != Tile::Wall)
                                {
                                    bool ruins = x >= 84 && y >= 84;
                                    Drawing::DrawProp(models::ModelLibrary::Get().mineGround,
                                                      {float(x), float(y)}, {1, 1, 1},
                                                      {ruins ? std::array<float, 4>{.8f, .72f, .9f, 1}
                                                             : std::array<float, 4>{1, 1, 1, 1}});
                                    if ((x * 13 + y * 7) % 31 == 0)
                                    {
                                        auto a = Drawing::WorldToScreen(x + .2f, y + .2f);
                                        auto b = Drawing::WorldToScreen(x + .8f, y + .8f);
                                        Drawing::DrawLine(a, b, {.42f, .38f, .28f}, 2);
                                    }
                                }
                            }
                        }
                    });
                });
        }
    }
    for (int y = (std::max)(1, minY); y < (std::min)(kMapSize - 1, maxY); ++y)
    {
        for (int x = (std::max)(1, minX); x < (std::min)(kMapSize - 1, maxX); ++x)
        {
            bool gate = GameLevels::Mine().Map().IsGateCell(x, y);
            if (GameLevels::Mine().GetState().tiles[y * kMapSize + x] != Tile::Wall && !gate)
            {
                continue;
            }
            if (gate && GameLevels::Mine().PowerAvailable())
            {
                continue;
            }
            bool adjacent = false;
            for (int dy = -1; dy <= 1; ++dy)
            {
                for (int dx = -1; dx <= 1; ++dx)
                {
                    adjacent =
                        adjacent ||
                        GameLevels::Mine().GetState().tiles[(y + dy) * kMapSize + x + dx] != Tile::Wall;
                }
            }
            if (adjacent)
            {
                scene.PlaceWorldActor(
                    "rock/" + std::to_string(y * kMapSize + x), float(x), float(y),
                    WorldBounds(float(x), float(y), 1, 1, 38), 1, float(x + y + 2), [this, x, y, gate]() {
                        if (gate)
                        {
                            Drawing::DrawProp(models::ModelLibrary::Get().bulkhead, {float(x), float(y)},
                                              {1, 1, 48.f / 44});
                        }
                        else
                        {
                            // Stable per-cell variation, still sharing one instanced rock mesh.
                            unsigned int seed = unsigned(x * 73 + y * 151);
                            models::Transform3D rotation;
                            rotation.yaw = float(seed % 8) * .78539816f;
                            rotation.position = {
                                .5f - .5f * (std::cos(rotation.yaw) - std::sin(rotation.yaw)),
                                .5f - .5f * (std::sin(rotation.yaw) + std::cos(rotation.yaw)), 0};
                            Drawing::DrawModel3D(
                                models::ModelLibrary::Get().rock, Drawing::WorldToScreen(float(x), float(y)),
                                {1, 1, .86f + float(seed % 7) * .045f}, rotation, float(x + y) * 36,
                                {{.31f, .28f, .27f, 1}, {.3f, .4f, .42f, 1}, {1, 1, 1, 1}});
                        }
                    });
            }
        }
    }
    for (size_t i = 0; i < GameLevels::Mine().GetState().lights.size(); ++i)
    {
        const auto lamp = GameLevels::Mine().GetState().lights[i];
        if (lamp.needsPower && !GameLevels::Mine().PowerAvailable())
        {
            continue;
        }
        scene.PlaceWorldActor("lamp/" + std::to_string(i), lamp.position.x, lamp.position.y,
                              WorldBounds(lamp.position.x, lamp.position.y, 0, 0, 45, 100), 1,
                              lamp.position.x + lamp.position.y, [this, lamp]() {
                                  auto center = Drawing::WorldToScreen(lamp.position.x, lamp.position.y, 16);
                                  Drawing::DrawProp(models::ModelLibrary::Get().lantern, lamp.position);
                                  Drawing::DrawGlow(center, 32, {.95f, .63f, .23f});
                              });
    }
    PlaceClue(scene, "power-bypass", kPowerBypass, "E 비상 전력 우회", {1, .7f, .3f},
              MineQuestStage::BypassPower);
    PlaceClue(scene, "ruin-signal", kRuinSignal, "E 구조 신호 조사", {.3f, .8f, 1},
              MineQuestStage::InvestigateSignal);
    PlaceClue(scene, "observer-glyph", kObserverGlyph, "E 관측자 문양", {.7f, .55f, 1},
              MineQuestStage::InvestigateGlyph, true);
    PlaceClue(scene, "relay-coordinates", kCoordinateTerminal, "E 중계 좌표 확보", {.4f, 1, .8f},
              MineQuestStage::CollectCoordinates);
    PlaceClue(scene, "mine-exit", GameLevels::Mine().GetState().entry, "E 광산 밖으로", {.4f, .9f, .8f},
              MineQuestStage::ReturnToHalo);
    for (size_t i = 0; i < GameLevels::Mine().GetState().resourceNodes.size(); ++i)
    {
        const auto &node = GameLevels::Mine().GetState().resourceNodes[i];
        const bool failed = node.harvested && node.failures >= 3;
        if ((node.harvested && !failed) || GameLevels::Mine().Lighting().At(node.position) < .02f)
        {
            continue;
        }
        scene.PlaceWorldActor(
            "mine-node/" + std::to_string(i), node.position.x, node.position.y,
            WorldBounds(node.position.x, node.position.y, 0, 0, 48), 1, node.position.x + node.position.y,
            [node, clock, failed]() {
                auto center = Drawing::WorldToScreen(node.position.x, node.position.y);
                const bool isPrism = node.kind == MineNodeKind::PrismCrystal;
                const bool isCrate = node.kind == MineNodeKind::SupplyCrate;
                const ColorRGBA glow = isPrism  ? ColorRGBA(.45f, .92f, 1.f)
                                       : isCrate ? ColorRGBA(1.f, .76f, .28f)
                                                 : ColorRGBA(.86f, .64f, .36f);
                const float age = clock - node.failedAt;
                if (age >= 0.f && age < .48f)
                {
                    const float fade = 1.f - age / .48f;
                    EncounterBillboard(EncounterEffect::Spark, node.position, .55f, 54.f, {1.f,.72f,.30f,fade});
                    EncounterBillboard(EncounterEffect::Fragments, node.position, .40f, 63.f, {1.f,.52f,.26f,fade});
                    EncounterGround(EncounterEffect::Dust, node.position, 2.4f, 2.4f, {.70f,.52f,.36f,fade});
                }
                if (failed)
                {
                    if (const auto *remains = models::ModelLibrary::ColonyV4(
                            isCrate ? "ScorchedSupplyCache_v4" : "CollapsedOreVein_v4"))
                        Drawing::DrawProp(*remains, node.position);
                    return;
                }
                Drawing::DrawGlow({center.x, center.y - 12.f}, isPrism ? 26.f : 18.f, glow);
                if (isCrate)
                {
                    Drawing::DrawModel3D(models::ModelLibrary::Get().box, center, {.78f, .78f, .78f}, {},
                                         (node.position.x + node.position.y) * 36,
                                         {{.48f, .40f, .26f, 1}, {.92f, .74f, .32f, 1}, {1, .82f, .36f, 1}});
                }
                else
                {
                    const models::Palette pal =
                        isPrism ? models::Palette{{.28f, .68f, .92f, 1}, {.58f, .96f, 1.f, 1},
                                                  {.65f, .96f, 1.f, 1}}
                                : models::Palette{{.46f, .38f, .30f, 1}, {.82f, .62f, .34f, 1},
                                                  {.96f, .72f, .32f, 1}};
                    Drawing::DrawModel3D(models::ModelLibrary::Get().crystal, center,
                                         isPrism ? models::Point{.95f, .95f, 1.15f}
                                                 : models::Point{.78f, .78f, .86f},
                                         {}, (node.position.x + node.position.y) * 36, pal);
                }
                if (GameLevels::Mine().IsNear(node.position))
                {
                    Drawing::DrawInteractionMarker(node.position,
                                                   isPrism   ? "프리즘 수정맥 [E]"
                                                   : isCrate ? "보급 상자 [E]"
                                                             : "철광맥 [E]",
                                                   glow);
                }
            });
    }
    for (size_t i = 0; i < GameLevels::Mine().GetState().enemies.size(); ++i)
    {
        auto enemy = GameLevels::Mine().GetState().enemies[i];
        if ((enemy.health <= 0 && (!IsGuardian(enemy) || clock - enemy.defeatedAt > 1.77f)) ||
            (enemy.kind != MineEnemyKind::RuinBoss && GameLevels::Mine().Lighting().At(enemy.position) < .025f))
        {
            continue;
        }
        scene.PlaceWorldActor(
            "enemy/" + std::to_string(i), enemy.position.x, enemy.position.y,
            WorldBounds(enemy.position.x, enemy.position.y, 0, 0, IsGuardian(enemy) ? 105.f : 75.f),
            1, enemy.position.x + enemy.position.y,
            [enemy, i, clock]() {
                auto screen = Drawing::WorldToScreen(enemy.position.x, enemy.position.y);
                const bool authored = IsGuardian(enemy) && DrawGuardian(enemy, clock);
                if (enemy.health <= 0) return;
                const float scale = enemy.kind == MineEnemyKind::RuinBoss ? 2.05f : enemy.kind == MineEnemyKind::RuinElite      ? 1.38f
                                    : enemy.kind == MineEnemyKind::ArmoredBrute ? 1.20f
                                    : enemy.kind == MineEnemyKind::Spitter      ? 0.92f
                                                                                : 1.0f;
                if (!authored) Drawing::DrawSoftShadow(screen, 22.f * scale, 8.f * scale, .6f);
                if (!authored && IsGuardian(enemy))
                {
                    Drawing::DrawGlow({screen.x, screen.y - 20.f}, enemy.kind == MineEnemyKind::RuinBoss ? 48.f : 34.f,
                        enemy.phase == MineAttackPhase::Absorb ? ColorRGBA(.25f,.8f,1.f) : ColorRGBA(1.f,.36f,.24f));
                }
                else if (enemy.kind == MineEnemyKind::Spitter)
                {
                    Drawing::DrawGlow({screen.x, screen.y - 14.f}, 18.f, {.42f, .96f, .36f});
                }
                models::Transform3D rotation;
                rotation.yaw = enemy.facing.yaw;
                auto pose = models::ModelRig::Pose(Game::Get().GetState().animationTimeSeconds * 10,
                                                   enemy.facing.walking);
                const size_t variant = enemy.kind == MineEnemyKind::RuinBoss ? 5 : enemy.kind == MineEnemyKind::RuinElite      ? 5
                                       : enemy.kind == MineEnemyKind::ArmoredBrute ? 3
                                       : enemy.kind == MineEnemyKind::Spitter      ? 2
                                       : enemy.position.x < kMineGateX             ? i % 2
                                                                                   : 2 + i % 4;
                const models::Palette pal =
                    enemy.kind == MineEnemyKind::RuinElite
                        ? models::Palette{{.42f, .16f, .22f, 1}, {.96f, .42f, .24f, 1}, {1.f, .78f, .22f, 1}}
                    : enemy.kind == MineEnemyKind::ArmoredBrute
                        ? models::Palette{{.34f, .30f, .28f, 1}, {.72f, .52f, .30f, 1}, {1.f, .46f, .18f, 1}}
                    : enemy.kind == MineEnemyKind::Spitter
                        ? models::Palette{{.22f, .36f, .24f, 1}, {.46f, .86f, .34f, 1}, {.52f, 1.f, .38f, 1}}
                        : models::Palette{{.35f, .27f, .2f, 1}, {.75f, .35f, .2f, 1}, {1, .2f, .08f, 1}};
                if (!authored) Drawing::DrawModel3D(models::ModelLibrary::Get().creatures[variant], screen,
                                     {scale, scale, scale}, rotation,
                                     (enemy.position.x + enemy.position.y) * 36, pal, &pose);
                const float showDist = enemy.kind == MineEnemyKind::RuinBoss ? 28.f : enemy.kind == MineEnemyKind::RuinElite ? 9.5f : 5.5f;
                if (enemy.kind != MineEnemyKind::RuinBoss &&
                    Game::Distance(enemy.position, Game::Get().GetState().playerPosition) < showDist)
                {
                    const int maxHp = enemy.maxHealth > 0 ? enemy.maxHealth : kEnemyMaxHealth;
                    const float ratio = Game::Clamp(float(enemy.health) / float(maxHp), 0.f, 1.f);
                    const float barW = enemy.kind == MineEnemyKind::RuinElite ? 54.f : 36.f;
                    const float barY = screen.y - (enemy.kind == MineEnemyKind::RuinElite ? 67.f : 39.f);
                    Drawing::DrawRectangle(screen.x - barW * .5f, barY, barW, 4.f, {.15f, .05f, .04f});
                    Drawing::DrawRectangle(screen.x - barW * .5f, barY, barW * ratio, 4.f,
                                           enemy.kind == MineEnemyKind::RuinElite
                                               ? ColorRGBA(1.f, .72f, .22f)
                                               : ColorRGBA(.9f, .32f, .2f));
                    if (enemy.kind == MineEnemyKind::RuinElite)
                    {
                        Drawing::DrawLabel(screen.x - 32.f, barY - 14.f, "유적 수호체", {1.f, .80f, .34f});
                    }
                }
            });
    }
    for (const auto &drop : GameLevels::Mine().GetState().drops)
    {
        if (GameLevels::Mine().Lighting().At(drop.position) < .025f)
        {
            continue;
        }
        scene.PlaceWorldActor("drop/" + std::to_string(drop.actorId), drop.position.x, drop.position.y,
                              WorldBounds(drop.position.x, drop.position.y, 0, 0, 30), 1,
                              drop.position.x + drop.position.y, [this, drop]() {
                                  auto center = Drawing::WorldToScreen(drop.position.x, drop.position.y);
                                  Drawing::DrawModel3D(drop.kind == ItemKind::RecoveryKit
                                                           ? models::ModelLibrary::Get().recoveryKit
                                                           : models::ModelLibrary::Get().salvage,
                                                       center, {1, 1, 1}, {},
                                                       (drop.position.x + drop.position.y) * 36, {});
                              });
    }
    for (const auto &npc : GameLevels::Mine().GetState().survivors)
    {
        bool guard = GameLevels::Mine().GetState().rescueGroups[npc.group].combatants;
        PlacePerson(scene, "survivor/" + std::to_string(npc.id), npc.position,
                    guard ? ColorRGBA(.38f, .62f, .8f) : ColorRGBA(.9f, .68f, .28f),
                    guard ? models::CharacterType::HeavyCombat : models::CharacterType::Miner,
                    npc.facing.walking,
                    npc.evacuating ? "헤일로로 철수 중"
                    : guard        ? "고립 전투원 / E 구조"
                                   : "광부 / E 구조",
                    npc.facing.yaw, npc.gender, npc.hair, npc.combat, npc.facing);
    }
    if (Game::Get().HasCompanion(CompanionId::Ria, CompanionPlace::Mine))
    {
        PlacePerson(scene, "ria", GameLevels::Mine().GetState().riaPosition, {.95f, .55f, .25f},
                    models::CharacterType::Engineer, GameLevels::Mine().GetState().riaFacing.walking, "리아",
                    GameLevels::Mine().GetState().riaFacing.yaw, models::Gender::Female,
                    models::HairStyle::Ponytail, GameLevels::Mine().GetState().riaCombat,
                    GameLevels::Mine().GetState().riaFacing);
    }
    if (Game::Get().HasCompanion(CompanionId::Kain, CompanionPlace::Mine))
    {
        const auto &npc = GameLevels::Mine().GetState().kain;
        PlacePerson(scene, "kain", npc.position, {.38f, .53f, .66f}, models::CharacterType::Guard,
                    npc.facing.walking, "카인", npc.facing.yaw, models::Gender::Male, models::HairStyle::Buzz,
                    npc.combat, npc.facing);
    }
    auto player = Game::Get().GetState().playerPosition;
    scene.PlaceWorldActor("player", player.x, player.y, WorldBounds(player.x, player.y, 0, 0, 85), 1,
                          player.x + player.y,
                          [this, player]() { Drawing::DrawPerson(player, {.7f, .84f, .9f}, true); });
    scene.DrawActors();
    // Projectile segments stop at the collision point and are masked with the rest of the world.
    const auto &scan = GameLevels::Mine().GetState();
    const bool authoredEffects = GameRenderer::Get().Backend().HasEncounterEffects();
    for (const auto &enemy : scan.enemies)
    {
        if (enemy.health <= 0) continue;
        if (enemy.phase == MineAttackPhase::ChargeWindup)
        {
            const auto a = enemy.patternOrigin, b = enemy.patternTarget;
            const float width = enemy.kind == MineEnemyKind::RuinBoss ? 1.9f : 1.4f;
            const float length = Game::Distance(a, b);
            if (authoredEffects && length > .01f)
                EncounterGround(EncounterEffect::ChargeLane, {(a.x+b.x)*.5f,(a.y+b.y)*.5f}, length / .88f,
                                width / .91f, {1.f,.46f,.24f,.85f+.15f*std::sin(clock*13.f)},
                                std::atan2(b.y-a.y,b.x-a.x));
            else
                Drawing::DrawHologramStrip(a, b, width, {1.f,.37f,.19f,.9f}, .045f);
        }
        if (enemy.phase == MineAttackPhase::EnergyWindup || enemy.phase == MineAttackPhase::EnergyBurst)
        {
            const float pulse = enemy.phase == MineAttackPhase::EnergyBurst ? .7f + .3f * enemy.patternSeconds / .35f
                                                                           : .78f + .18f * std::sin(clock * 9.f);
            if (authoredEffects)
            {
                // Artwork places the ring at 84% of its UV radius.
                constexpr float diameterScale = 2.f / .84f;
                EncounterGround(EncounterEffect::EnergyRadius, enemy.position, 8.f*diameterScale, 8.f*diameterScale,
                                {1.f,.46f,.30f,pulse});
                for (const auto zone : enemy.safeZones)
                    EncounterGround(EncounterEffect::SafeRing, zone, 1.25f*diameterScale, 1.25f*diameterScale,
                                    {.45f,1.f,.94f,1.f}, 0, .052f);
            }
            else
            {
                for (const auto zone : enemy.safeZones) Drawing::DrawScannerPulse(zone, 1.25f, 1.f);
            }
        }
    }
    if (scan.scannerSeconds > 0)
    {
        Drawing::DrawScannerPulse(scan.scannerOrigin, scan.scannerRadius,
                                  (std::min)(1.f, scan.scannerSeconds / .3f));
    }
    constexpr float projectileHeight = .72f;
    if (authoredEffects)
    {
        for (const auto &shot : scan.bullets)
        {
            if (!shot.guardianVolley) continue;
            EncounterBillboard(EncounterEffect::Projectile, shot.position, projectileHeight, 28.f,
                               {1.f,.63f,.34f,.96f});
            const Vector2 tail{shot.position.x-shot.direction.x*.65f, shot.position.y-shot.direction.y*.65f};
            EncounterTrail(tail, shot.position, projectileHeight, {1.f,.54f,.22f,.78f});
        }
    }
    DrawLocalGuidance();
    for (const auto &tracer : scan.tracers)
    {
        if (authoredEffects && tracer.guardianVolley)
        {
            if (tracer.impact)
                EncounterBillboard(EncounterEffect::Impact, tracer.end, projectileHeight, 42.f,
                                   {1.f,.60f,.32f,tracer.remaining/.18f});
            continue;
        }
        auto start =
            Drawing::WorldToScreen(tracer.start.x, tracer.start.y, models::WorldScale::aimHeightPixels);
        auto end = Drawing::WorldToScreen(tracer.end.x, tracer.end.y, models::WorldScale::aimHeightPixels);
        float fade = tracer.remaining / .12f;
        Drawing::DrawLine(
            start, end,
            tracer.npcOwned ? ColorRGBA(.2f, .8f, 1, fade * .45f) : ColorRGBA(1, .65f, .2f, fade * .45f), 7);
        Drawing::DrawLine(start, end, {1, .96f, .7f, fade}, 2);
        Drawing::DrawGlow(end, 10, {1, .68f, .3f, fade});
    }
}

// ============================================================================
// MineScene ? darkness overlay
// ============================================================================
void MineScene::DrawDarkness()
{
    profiling::Scope timer(profiling::Timer::MineLighting);
    // Apply after bloom so concealed rooms cannot leak emissive surfaces or glow.
    if (GameRenderer::Get().Backend().DrawMineDarkness())
    {
        return;
    }

    // Keep the CPU visibility mask for devices without the GPU darkness path.
    constexpr int step = 16;
    const int columns = int(std::ceil(WorldCamera::LogicalWidth())) / step + 1;
    constexpr int rows = kCanvasHeight / step + 1;
    std::vector<float> alpha(columns * rows);
    auto origin = Drawing::WorldToScreen(0, 0);
    for (int y = 0; y < rows; ++y)
    {
        for (int x = 0; x < columns; ++x)
        {
            auto screen = WorldCamera::FromViewport({float(x * step), float(y * step)});
            float sx = (screen.x - origin.x) / 36;
            float sy = (screen.y - origin.y) / 18;
            Vector2 world = {(sx + sy) * .5f, (sy - sx) * .5f};
            alpha[y * columns + x] = 1 - GameLevels::Mine().Lighting().At(world);
        }
    }
    renderqueue::Texture(0);
    renderqueue::Effect(0, 0, 0);
    renderqueue::Begin(GL_QUADS);
    for (int y = 0; y < rows - 1; ++y)
    {
        for (int x = 0; x < columns - 1; ++x)
        {
            const int corners[4][2] = {{x, y}, {x + 1, y}, {x + 1, y + 1}, {x, y + 1}};
            for (const auto &corner : corners)
            {
                renderqueue::Color(0, 0, 0, alpha[corner[1] * columns + corner[0]]);
                renderqueue::Vertex(float(corner[0] * step), float(corner[1] * step));
            }
        }
    }
    renderqueue::End();
}

// ============================================================================
// FrontierScene : Scene
// ============================================================================
void FrontierScene::Draw()
{
    WorldView view;
    auto &level = GameLevels::Chapter();
    const auto &state = level.GetState();
    {
        rendering::SceneLighting light;
        light.keyDirection = {-.48f, -.36f, .76f};
        light.keyColor = {1.10f, .99f, .85f};
        light.keyIntensity = 1.16f;
        light.skyColor = {.64f, .80f, .92f};
        light.groundColor = {.58f, .50f, .38f};
        light.ambientIntensity = .92f;
        light.rimColor = {.92f, .78f, .56f};
        light.rimIntensity = .26f;
        light.exposure = 1.22f;
        GameRenderer::Get().Backend().SetLighting(light);
        Drawing::AddPointLight({10.5f, 10.5f}, 1.2f, 6.0f, {.34f, .92f, .96f}, .95f);
        Drawing::AddPointLight({32.5f, 12.5f}, 1.1f, 5.5f, {1.f, .74f, .34f}, .85f);
        Drawing::AddPointLight({33.5f, 32.5f}, 1.2f, 6.0f, {.52f, .76f, 1.f}, .90f);
    }
    BeginPlacement();
    for (int y0 = -16; y0 < kFrontierHeight + 16; y0 += 8)
    {
        for (int x0 = -16; x0 < kFrontierWidth + 16; x0 += 8)
        {
            std::string key = "terrain/frontier/" + std::to_string(x0) + "/" + std::to_string(y0);
            PlaceWorldActor(
                key, float(x0), float(y0), WorldBounds(float(x0), float(y0), 8, 8, 0), 0, 0,
                [x0, y0, key, &level]() {
                    rendercache::DrawWorld(key, [x0, y0, &level]() {
                        const auto &s = level.GetState();
                        for (int y = y0; y < y0 + 8; ++y)
                        {
                            for (int x = x0; x < x0 + 8; ++x)
                            {
                                auto tile = x < 24 ? FrontierTile::Grass : FrontierTile::Sand;
                                if (x >= 0 && y >= 0 && x < kFrontierWidth && y < kFrontierHeight)
                                {
                                    tile = s.tiles[y * kFrontierWidth + x];
                                }
                                ColorRGBA color = tile == FrontierTile::Grass   ? ColorRGBA(.24f, .37f, .26f)
                                                  : tile == FrontierTile::Sand  ? ColorRGBA(.55f, .44f, .28f)
                                                  : tile == FrontierTile::Canal ? ColorRGBA(.12f, .15f, .14f)
                                                  : tile == FrontierTile::Road  ? ColorRGBA(.28f, .30f, .30f)
                                                                                : ColorRGBA(.31f, .34f, .35f);
                                if (tile == FrontierTile::Grass || tile == FrontierTile::Sand)
                                {
                                    const auto &ground =
                                        models::ModelLibrary::Get()
                                            .outdoorGrounds[tile == FrontierTile::Grass ? 0 : 1];
                                    models::Palette palette;
                                    palette.body = {color.r, color.g, color.b, color.a};
                                    Drawing::DrawProp(ground, {float(x), float(y)}, {1, 1, 1}, palette);
                                }
                                else
                                {
                                    Drawing::DrawMaterialTile(float(x), float(y),
                                                              tile == FrontierTile::Road
                                                                  ? SurfaceMaterial::Asphalt
                                                                  : SurfaceMaterial::Concrete,
                                                              color);
                                }
                            }
                        }
                    });
                });
        }
    }
    auto prop = [this](const std::string &id, Vector2 p, float height, std::function<void()> draw) {
        PlaceWorldActor(id, p.x, p.y, WorldBounds(p.x, p.y, 3, 3, height, 70), 1, p.x + p.y, std::move(draw));
    };
    for (size_t i = 0; i < state.structures.size(); ++i)
    {
        auto b = state.structures[i];
        PlaceWorldActor("facility/" + std::to_string(i), b.x, b.y,
                        WorldBounds(b.x, b.y, b.width, b.depth, b.height * 1.14f + 40), 1, b.x + b.y,
                        [b]() { Drawing::DrawBuilding(b); });
    }
    for (int i = 0; i < 75; ++i)
    {
        Vector2 p = {2.5f + float((i * 17) % 43), 3.5f + float((i * 13) % 37)};
        if (level.IsBlocked(p) || std::fabs(p.x - 5.5f) < 1.5f || std::fabs(p.x - 24.5f) < 1.5f ||
            std::fabs(p.y - 20.5f) < 1.5f)
        {
            continue;
        }
        prop("flora/" + std::to_string(i), p, 28, [p, i]() {
            if (p.x < 24)
            {
                const auto &plant = i % 3 == 0
                                        ? models::ModelLibrary::Scenery(models::SceneryType::PrismBloom)
                                        : models::ModelLibrary::Get().reeds;
                Drawing::DrawProp(plant, p, {.8f, .8f, .8f});
                Drawing::DrawGlow(Drawing::WorldToScreen(p.x, p.y, 17), 7, {.35f, .85f, .64f, .5f});
            }
            else
            {
                Drawing::DrawModel3D(models::ModelLibrary::Get().rock, Drawing::WorldToScreen(p.x, p.y),
                                     {.3f, .3f, .28f}, {}, (p.x + p.y) * 36, {{.65f, .47f, .28f, 1}});
            }
        });
    }
    for (int edge = 0; edge < 4; ++edge)
    {
        int length = edge < 2 ? kFrontierWidth : kFrontierHeight;
        for (int n = 1; n < length - 1; n += 2)
        {
            if (edge == 0 && n >= 3 && n <= 7)
            {
                continue;
            }
            Vector2 p = edge < 2 ? Vector2{float(n), edge == 0 ? 1.f : float(kFrontierHeight - 1)}
                                 : Vector2{edge == 2 ? 1.f : float(kFrontierWidth - 1), float(n)};
            prop("boundary/" + std::to_string(edge) + "/" + std::to_string(n), p, 45, [p, edge]() {
                Drawing::DrawProp(models::ModelLibrary::Get().bulkhead, p, {2, .15f, 35.f / 44}, {},
                                  edge < 2 ? 0.f : kPi / 2);
            });
        }
    }
    prop("return-gate", {4, 1}, 115, []() {
        Drawing::DrawModel3D(models::ModelLibrary::Get().trafficGate, Drawing::WorldToScreen(4, 1),
                             {1.5f, 1, 1}, {}, 5 * 36, {});
    });
    prop("generator", {10, 9.5f}, 55, [&state]() {
        for (int i = 0; i < 3; ++i)
        {
            Drawing::DrawProp(i == 0 ? models::ModelLibrary::Scenery(models::SceneryType::Transformer)
                                     : models::ModelLibrary::Get().generator,
                              {9.5f + i * .9f, 9.7f});
            Drawing::DrawGlow(Drawing::WorldToScreen(9.5f + i * .9f, 9.7f, 28), 7,
                              state.generatorRestored ? ColorRGBA(.35f, .94f, .8f)
                                                      : ColorRGBA(.9f, .52f, .2f));
        }
        Drawing::DrawModel3D(models::ModelLibrary::Get().console, Drawing::WorldToScreen(10.5f, 10.5f),
                             {.7f, .7f, .7f}, {}, 21 * 36, {});
        Drawing::DrawProp(models::ModelLibrary::Get().breaker, {12.4f, 10.5f});
        // Even after isolation, the one remaining gauge repeats the recorded pulse.
        float pulse = .5f + .5f * std::sin(Game::Get().GetState().animationTimeSeconds * 2.4f);
        Drawing::DrawGlow(Drawing::WorldToScreen(12.4f, 10.5f, 31), 8, {1, .67f, .28f, .35f + pulse * .65f});
    });
    prop("workbench", {9.5f, 13.5f}, 36, [&state]() {
        Drawing::DrawProp(models::ModelLibrary::Get().table, {9.5f, 13.5f});
        Drawing::DrawProp(models::ModelLibrary::Get().lantern, {9.5f, 13.5f}, {.7f, .7f, .7f});
        if (state.portableLightRepaired)
        {
            Drawing::DrawGlow(Drawing::WorldToScreen(9.55f, 13.55f, 35), 18, {1, .82f, .5f});
        }
    });
    for (int i = 0; i < 2; ++i)
    {
        Vector2 p = {32.5f + i * 3.5f, 9.5f};
        prop("convoy/vehicle/" + std::to_string(i), p, 65, [p, i, &state]() {
            models::Palette palette;
            palette.body = state.vehicleRepaired ? std::array<float, 4>{.42f, .65f, .65f, 1}
                                                 : std::array<float, 4>{.57f, .43f, .27f, 1};
            Drawing::DrawWorldVehicle(p, 4, 1, i ? models::VehicleType::Shuttle : models::VehicleType::Hauler,
                                      palette, 0, 0);
        });
    }
    for (int i = 0; i < 3; ++i)
    {
        constexpr Vector2 markers[] = {{36.5f, 13.5f}, {36.5f, 18.5f}, {29.5f, 18.5f}};
        auto p = markers[i];
        prop("survey/" + std::to_string(i), p, 38, [p, i, &state]() {
            Drawing::DrawProp(models::ModelLibrary::Scenery(models::SceneryType::SurveyTripod), p);
            Drawing::DrawGlow(Drawing::WorldToScreen(p.x, p.y, 34), 12,
                              state.surveyMarkers > i ? ColorRGBA(.3f, 1, .8f)
                                                      : ColorRGBA(1, .6f, .25f, .5f));
        });
    }
    for (int i = 0; i < 3; ++i)
    {
        Vector2 p = i == 0 ? Vector2{24.5f, 30.5f} : i == 1 ? Vector2{33.5f, 32.5f} : Vector2{35.5f, 33.5f};
        prop("relay/device/" + std::to_string(i), p, 45, [p, i]() {
            Drawing::DrawModel3D(i == 1 ? models::ModelLibrary::Get().console
                                        : models::ModelLibrary::Get().salvage,
                                 Drawing::WorldToScreen(p.x, p.y), {1, 1, 1}, {}, (p.x + p.y) * 36, {});
        });
    }
    prop("camp", {24, 20}, 50, [&state]() {
        Drawing::DrawProp(models::ModelLibrary::Get().table, {24.5f, 21.7f});
        if (state.portableLightRepaired)
        {
            Drawing::DrawProp(models::ModelLibrary::Get().lantern, {24.5f, 21.6f});
            Drawing::DrawGlow(Drawing::WorldToScreen(24.5f, 21.6f, 37), 26, {1, .82f, .5f});
        }
    });
    auto person = [this](std::string id, const FrontierPerson &npc, models::CharacterType role,
                         models::Gender gender, models::HairStyle hair, ColorRGBA color, std::string label,
                         bool armed) {
        auto p = npc.position;
        PlaceWorldActor(
            id, p.x, p.y, WorldBounds(p.x, p.y, 0, 0, 85, 110), 1, p.x + p.y,
            [npc, role, gender, hair, color, label, armed, id]() {
                Drawing::DrawPerson(npc.position, color, false, role, npc.facing.walking,
                                    npc.combat.engaged ? npc.combat.aimYaw : npc.facing.yaw, gender, hair,
                                    armed && npc.combat.engaged && npc.combat.health > 0,
                                    npc.combat.muzzleFlash, npc.combat.health <= 0, 2.1f,
                                    npc.combat.pistol.IsReloading() ? npc.combat.pistol.GetReloadProgress()
                                                                    : -1,
                                    &npc.facing, &npc.combat.support, 0,
                                    id.rfind("companion/", 0) == 0 ? 0 : AppearanceSeed(id), &npc.impact);
                if (Game::Distance(npc.position, Game::Get().GetState().playerPosition) < 4 && !label.empty())
                {
                    auto screen = Drawing::WorldToScreen(npc.position.x, npc.position.y, 60);
                    Drawing::DrawLabel(screen.x - 20, screen.y, label, color);
                    if (label == "폐설비 점거자")
                    {
                        Drawing::DrawRectangle(screen.x - 15, screen.y + 7, 30, 3, {.2f, .08f, .05f});
                        Drawing::DrawRectangle(screen.x - 15, screen.y + 7, 30.f * npc.combat.health / 60, 3,
                                               {.95f, .4f, .2f});
                    }
                }
            });
    };
    person("companion/ria", state.ria, models::CharacterType::Engineer, models::Gender::Female,
           models::HairStyle::Ponytail, {.9f, .58f, .3f}, "리아", true);
    person("companion/kain", state.kain, models::CharacterType::Guard, models::Gender::Male,
           models::HairStyle::Buzz, {.38f, .53f, .66f}, "카인", state.kainJoined);
    for (size_t i = 0; i < state.survivors.size(); ++i)
    {
        person("convoy/person/" + std::to_string(i), state.survivors[i],
               i % 3 ? models::CharacterType::Engineer : models::CharacterType::Explorer,
               i % 2 ? models::Gender::Female : models::Gender::Male, models::HairStyle(i % 6),
               {.65f, .69f, .51f},
               i == 0 ? (state.convoyRescued ? "구조된 운송대 · 5명" : "운송대 생존자 · 5명") : "", false);
    }
    for (size_t i = 0; i < state.scrappers.size(); ++i)
    {
        const auto &npc = state.scrappers[i];
        if (state.negotiated && npc.arrived)
        {
            continue;
        }
        person("scrapper/" + std::to_string(i), npc,
               i ? models::CharacterType::Guard : models::CharacterType::Explorer,
               i == 1 ? models::Gender::Female : models::Gender::Male, models::HairStyle::Curls,
               {.7f, .36f, .25f},
               state.negotiated         ? "철수 중"
               : npc.combat.health <= 0 ? "제압됨"
                                        : "폐설비 점거자",
               true);
    }
    auto player = Game::Get().GetState().playerPosition;
    PlaceWorldActor("player", player.x, player.y, WorldBounds(player.x, player.y, 0, 0, 85, 110), 1,
                    player.x + player.y,
                    [player]() { Drawing::DrawPerson(player, {.67f, .8f, .82f}, true); });
    auto optionalDone = [&](ChapterAction action) {
        const char *id = action == ChapterAction::RiaTalk    ? "chapter1/followup/ria"
                         : action == ChapterAction::KainTalk ? "chapter1/followup/kain"
                                                             : nullptr;
        if (!id)
        {
            return false;
        }
        const auto &scenes = Game::Get().GetState().dialogue.scenes;
        auto it = scenes.find(id);
        return it != scenes.end() && it->second.phase == DialoguePhase::Completed;
    };
    ChapterInteraction nearestAct{};
    const bool hasNearestAct = level.NearestInteraction(nearestAct);
    const auto allPoints = level.Interactions();
    const ChapterInteraction *primaryMarker = nullptr;
    int primaryRank = 999;
    float primaryDist = 1.e9f;
    for (const auto &point : allPoints)
    {
        if (point.action == ChapterAction::ConvoySupply || optionalDone(point.action))
        {
            continue;
        }
        const float dist = Game::Distance(player, point.position);
        if (point.action == ChapterAction::Exit && dist > 9)
        {
            continue;
        }
        const bool isOpt = ChapterOneLevel::IsOptionalConversation(point.action) ||
                           point.action == ChapterAction::PortableLight ||
                           point.action == ChapterAction::Vehicle ||
                           point.action == ChapterAction::DetailLedger;
        if (isOpt && dist > 6.5f)
        {
            continue;
        }
        int rank = isOpt ? 40 : 10;
        if (hasNearestAct && nearestAct.action == point.action &&
            Game::Distance(nearestAct.position, point.position) < .5f)
        {
            rank = 0;
        }
        else if (point.action == ChapterAction::CompareRecords)
        {
            rank = 5;
        }
        else if (point.action == ChapterAction::Generator || point.action == ChapterAction::IsolateLine)
        {
            rank = 11;
        }
        else if (point.action == ChapterAction::Kain)
        {
            rank = 12;
        }
        else if (point.action == ChapterAction::Receiver)
        {
            rank = state.convoyBriefed ? 13 : 20;
        }
        else if (point.action == ChapterAction::SurveyOne || point.action == ChapterAction::SurveyTwo ||
                 point.action == ChapterAction::SurveyThree || point.action == ChapterAction::Escort)
        {
            rank = 14;
        }
        else if (point.action == ChapterAction::TradeProof)
        {
            rank = 15;
        }
        else if (point.action == ChapterAction::Scrappers)
        {
            rank = state.tradeProofFound ? 16 : 22;
        }
        else if (point.action == ChapterAction::Ledger)
        {
            rank = 17;
        }
        if (rank < primaryRank || (rank == primaryRank && dist < primaryDist))
        {
            primaryRank = rank;
            primaryDist = dist;
            primaryMarker = &point;
        }
    }
    if (primaryMarker)
    {
        const auto point = *primaryMarker;
        PlaceWorldActor(
            (ChapterOneLevel::IsOptionalConversation(point.action) ? "conversation/" : "objective/") +
                std::to_string(int(point.action)),
            point.position.x, point.position.y,
            WorldBounds(point.position.x, point.position.y, 0, 0, 70, 230), 5, 0, [point]() {
                Drawing::DrawInteractionMarker(point.position, point.label,
                                               ChapterOneLevel::IsOptionalConversation(point.action)
                                                   ? ColorRGBA(.4f, .85f, .8f)
                                                   : ColorRGBA(.9f, .78f, .4f));
            });
    }
    DrawActors();
    for (const auto &tracer : state.tracers)
    {
        auto start =
            Drawing::WorldToScreen(tracer.start.x, tracer.start.y, models::WorldScale::aimHeightPixels);
        auto end = Drawing::WorldToScreen(tracer.end.x, tracer.end.y, models::WorldScale::aimHeightPixels);
        Drawing::DrawLine(start, end,
                          tracer.npcOwned ? ColorRGBA(.3f, .85f, 1, tracer.remaining / .12f)
                                          : ColorRGBA(1, .74f, .3f, tracer.remaining / .12f),
                          2);
    }
}

// ============================================================================
// ScreenScene
// ============================================================================
void ScreenScene::PlaceScreenActor(game::Scene &scene, const std::string &name, game::Bounds bounds,
                                   int layer, std::function<void()> draw)
{
    scene.Place(name, "travel", bounds, layer, 0, [draw = std::move(draw)](const game::Actor &) { draw(); });
}

void ScreenScene::DrawScreenScene(game::Scene &scene)
{
    scene.EndPlacement();
    auto &renderer = GameRenderer::Get().Backend();
    renderer.BeginModels();
    for (const auto *actor :
         scene.GetGraph().CollectVisible({0, 0, float(kCanvasWidth), float(kCanvasHeight)}))
    {
        renderer.BindObject(&actor->GetRenderObjects());
        actor->Draw();
    }
    renderer.EndModels();
}

// ============================================================================
// BackgroundScene / HudScene ? screen-space compositions
// ============================================================================

void BackgroundScene::Draw()
{
    BeginPlacement();
    if (SceneManager::Current() == SceneKind::Exterior)
    {
        // The city now fills the view with world geometry, including outside its walkable bounds.
        EndPlacement();
        return;
    }
    PlaceScreenActor(*this, "background", {0, 0, float(kCanvasWidth), float(kCanvasHeight)}, 0,
                     []() { Drawing::DrawBackdrop(); });
    DrawScreenScene(*this);
}
void HudScene::Draw()
{
    BeginPlacement();
    PlaceScreenActor(*this, "hud", {0, 0, float(kCanvasWidth), float(kCanvasHeight)}, 0,
                     []() { Hud::Render(); });
    // HUD labels and panels must retain painter order; deferring labels with 3D meshes
    // would draw ordinary HUD text over dialogue/journal panels.
    EndPlacement();
    for (const auto *actor : GetGraph().CollectVisible({0, 0, float(kCanvasWidth), float(kCanvasHeight)}))
    {
        actor->Draw();
    }
}

// ============================================================================
// PlanetScene : Scene ? main-thread terrain model/GPU ownership
// ============================================================================

namespace
{
world::Vector3d SurfaceProjection(const world::SurfacePoint &point, const world::TangentFrame &frame,
                                  double radius)
{
    auto p = world::SurfaceGeometry::Cartesian(radius, point),
         o = world::SurfaceGeometry::Cartesian(radius, frame.origin);
    world::Vector3d delta{p.x - o.x, p.y - o.y, p.z - o.z};
    return {world::SurfaceGeometry::Dot(delta, frame.right),
            world::SurfaceGeometry::Dot(delta, frame.forward),
            world::SurfaceGeometry::Dot(delta, frame.origin.normal)};
}
std::array<float, 4> TerrainColor(world::Biome biome, std::string_view planetId = {})
{
    if (planetId == "seira")
    {
        switch (biome)
        {
        case world::Biome::Ocean:
            return {.12f, .28f, .33f, 1};
        case world::Biome::Coast:
            return {.66f, .52f, .36f, 1};
        case world::Biome::Forest:
            return {.40f, .43f, .26f, 1};
        case world::Biome::Desert:
            return {.67f, .44f, .27f, 1};
        case world::Biome::Rocky:
            return {.54f, .36f, .27f, 1};
        case world::Biome::Alpine:
            return {.62f, .48f, .39f, 1};
        case world::Biome::Ice:
            return {.78f, .76f, .72f, 1};
        default:
            return {.52f, .45f, .30f, 1};
        }
    }
    if (planetId == "orren")
    {
        switch (biome)
        {
        case world::Biome::Ocean:
            return {.06f, .16f, .28f, 1};
        case world::Biome::Coast:
            return {.48f, .52f, .56f, 1};
        case world::Biome::Forest:
            return {.18f, .31f, .32f, 1};
        case world::Biome::Desert:
            return {.55f, .50f, .44f, 1};
        case world::Biome::Rocky:
            return {.36f, .40f, .47f, 1};
        case world::Biome::Alpine:
            return {.56f, .64f, .72f, 1};
        case world::Biome::Ice:
            return {.76f, .88f, .96f, 1};
        default:
            return {.34f, .42f, .44f, 1};
        }
    }
    if (planetId == "nereus")
    {
        switch (biome)
        {
        case world::Biome::Ocean:
            return {.04f, .26f, .38f, 1};
        case world::Biome::Coast:
            return {.66f, .64f, .46f, 1};
        case world::Biome::Forest:
            return {.14f, .40f, .29f, 1};
        case world::Biome::Desert:
            return {.60f, .56f, .40f, 1};
        case world::Biome::Rocky:
            return {.34f, .38f, .41f, 1};
        case world::Biome::Alpine:
            return {.48f, .56f, .59f, 1};
        case world::Biome::Ice:
            return {.76f, .88f, .93f, 1};
        default:
            return {.24f, .49f, .35f, 1};
        }
    }
    if (planetId == "arka")
    {
        switch (biome)
        {
        case world::Biome::Ocean:
            return {.08f, .10f, .20f, 1};
        case world::Biome::Coast:
            return {.44f, .42f, .46f, 1};
        case world::Biome::Forest:
            return {.22f, .32f, .34f, 1};
        case world::Biome::Desert:
            return {.49f, .40f, .37f, 1};
        case world::Biome::Rocky:
            return {.35f, .34f, .42f, 1};
        case world::Biome::Alpine:
            return {.53f, .55f, .65f, 1};
        case world::Biome::Ice:
            return {.74f, .80f, .90f, 1};
        default:
            return {.32f, .37f, .40f, 1};
        }
    }
    switch (biome)
    {
    case world::Biome::Ocean:
        return {.065f, .24f, .32f, 1};
    case world::Biome::Coast:
        return {.52f, .51f, .35f, 1};
    case world::Biome::Forest:
        return {.20f, .36f, .29f, 1};
    case world::Biome::Desert:
        return {.53f, .43f, .30f, 1};
    case world::Biome::Rocky:
        return {.40f, .42f, .43f, 1};
    case world::Biome::Alpine:
        return {.52f, .57f, .58f, 1};
    case world::Biome::Ice:
        return {.74f, .86f, .88f, 1};
    default:
        return {.31f, .43f, .31f, 1};
    }
}
std::array<float, 4> SmoothTerrainColor(const world::TerrainVertex &vertex, std::string_view pid,
                                        double planetRadiusMeters)
{
    if (vertex.biome == world::Biome::Ocean)
    {
        return TerrainColor(world::Biome::Ocean, pid);
    }
    auto smoothStep = [](float edge0, float edge1, float x) {
        const float t = std::clamp((x - edge0) / (std::max)(1e-4f, edge1 - edge0), 0.f, 1.f);
        return t * t * (3.f - 2.f * t);
    };
    auto mixCol = [](const std::array<float, 4> &a, const std::array<float, 4> &b, float w) -> std::array<float, 4> {
        return {a[0] + (b[0] - a[0]) * w, a[1] + (b[1] - a[1]) * w, a[2] + (b[2] - a[2]) * w, 1.f};
    };
    const float heightScale = float(std::clamp(std::pow((std::max)(10000., planetRadiusMeters) / 1200000., .78), .10, 1.5));
    const float elev = float(vertex.point.altitudeMeters);
    const float sea = float(world::PlanetTerrain::SeaLevelMeters);
    const float temp = vertex.temperature;
    const float moist = vertex.moisture;
    const float slope = vertex.slope;
    const auto cGrass = TerrainColor(world::Biome::Grassland, pid);
    const auto cDesert = TerrainColor(world::Biome::Desert, pid);
    const auto cForest = TerrainColor(world::Biome::Forest, pid);
    const auto cRocky = TerrainColor(world::Biome::Rocky, pid);
    const auto cAlpine = TerrainColor(world::Biome::Alpine, pid);
    const auto cIce = TerrainColor(world::Biome::Ice, pid);
    const auto cCoast = TerrainColor(world::Biome::Coast, pid);

    const bool isSeira = pid == "seira";
    const bool isOrren = pid == "orren";
    const bool isNereus = pid == "nereus";
    const bool isArka = pid == "arka";

    const float coastH = sea + (isSeira ? 50.f : isOrren ? 65.f : isNereus ? 110.f : isArka ? 60.f : 80.f) *
                                   (std::max)(.30f, heightScale);
    const float iceT = isSeira ? .06f : isOrren ? .31f : isNereus ? .10f : isArka ? .20f : .16f;
    const float alpineH = (isSeira ? 2100.f : isOrren ? 1150.f : isNereus ? 1600.f : isArka ? 1280.f : 1700.f) * heightScale;
    const float rockyS = isSeira ? .034f : isOrren ? .044f : isNereus ? .058f : isArka ? .036f : .055f;

    // Start with moisture-driven lowland blend (Desert <-> Grassland <-> Forest).
    std::array<float, 4> col = cGrass;
    if (isSeira)
    {
        const float grassW = smoothStep(.37f, .49f, moist);
        col = mixCol(cDesert, cGrass, grassW);
    }
    else if (isNereus)
    {
        const float forestW = smoothStep(.45f, .59f, moist);
        col = mixCol(cGrass, cForest, forestW);
    }
    else
    {
        const float desertT = isOrren ? .42f : isArka ? .36f : .40f;
        const float forestT = isOrren ? .66f : isArka ? .62f : .59f;
        const float desertW = 1.f - smoothStep(desertT - .065f, desertT + .065f, moist);
        const float forestW = smoothStep(forestT - .065f, forestT + .065f, moist);
        col = mixCol(col, cDesert, desertW);
        col = mixCol(col, cForest, forestW);
    }
    // Smooth rocky hillside, high-altitude alpine, cold ice/snow, and coastal shoreline bands.
    const float rockyW = smoothStep(rockyS - .014f, rockyS + .018f, slope);
    col = mixCol(col, cRocky, rockyW);
    const float alpineSpan = (std::max)(45.f, 180.f * heightScale);
    const float alpineW = smoothStep(alpineH - alpineSpan, alpineH + alpineSpan, elev);
    col = mixCol(col, cAlpine, alpineW);
    const float iceW = 1.f - smoothStep(iceT - .045f, iceT + .055f, temp);
    col = mixCol(col, cIce, iceW);
    const float coastSpan = (std::max)(12.f, 22.f * (std::max)(.35f, heightScale));
    const float coastW = 1.f - smoothStep(coastH - coastSpan, coastH + coastSpan, elev);
    col = mixCol(col, cCoast, coastW);
    return col;
}
struct UrbanJunctionArt
{
    const models::Model *model = nullptr;
    int firstArm = 0;
    int lanesX = 2, lanesY = 2;
    float sx = 1, sy = 1, startMeters = 0;
    double portX = 0, portY = 0;
    bool straight = false, taper = false;
};

int JunctionLanes(double width) { return width > 15.0 ? 6 : width > 9.0 ? 4 : 2; }
double JunctionPavedWidth(int lanes) { return lanes >= 6 ? 19.4 : lanes >= 4 ? 12.8 : 6.; }
double JunctionTotalWidth(int lanes) { return lanes >= 6 ? 25. : lanes >= 4 ? 17.6 : 10.8; }
double JunctionPort(int crossLanes) { return (std::min)(14.0, JunctionPavedWidth(crossLanes) * .5 + 4.4); }

const models::Model *JunctionStreet(int lanes)
{
    return models::ModelLibrary::Cq04b(lanes >= 6 ? "road_arterial_6lane_16m" :
                                      lanes >= 4 ? "road_collector_4lane_16m" : "road_local_2lane_16m");
}

double ApproachPort(const world::SurfaceIntersection &inter, int arm)
{
    const double port = inter.approachPortMeters[size_t(arm)];
    return port > 0. ? port : inter.radiusMeters;
}

double ApproachTotalWidth(const world::SurfaceIntersection &inter, int arm)
{
    const double w = inter.approachWidths[size_t(arm)];
    const double sidewalk = inter.approachSidewalkMeters[size_t(arm)];
    return w + 2. * (sidewalk > 0. ? sidewalk : JunctionLanes(w) == 6 ? 2.8 : 2.4);
}

UrbanJunctionArt JunctionArtFor(const world::SurfaceIntersection &inter)
{
    UrbanJunctionArt art;
    if (inter.control == world::IntersectionControl::GradeSeparated ||
        inter.control == world::IntersectionControl::Roundabout) return art;
    std::vector<int> arms;
    for (int arm = 0; arm < 4; ++arm)
        if (inter.approachWidths[size_t(arm)] > 0.) arms.push_back(arm);
    if (arms.empty())
    {
        // Preserve the original crossing rendering for legacy, unmeasured intersection records.
        if (inter.arms < 3) return art;
        auto authored = inter;
        const int missing = inter.missingArm >= 0 ? inter.missingArm : 3;
        for (int arm = 0; arm < 4; ++arm)
        {
            if (inter.arms == 3 && arm == missing) continue;
            const int lanes = inter.arms == 3 ? (arm % 2 == missing % 2 ? 2 : int(inter.maxLanes)) :
                              int(arm % 2 == 0 ? inter.lanesX : inter.lanesY);
            authored.approachWidths[size_t(arm)] = JunctionPavedWidth(lanes);
            authored.approachSidewalkMeters[size_t(arm)] = lanes >= 6 ? 2.8 : 2.4;
        }
        authored.missingArm = inter.arms == 3 ? missing : -1;
        return JunctionArtFor(authored);
    }
    const auto width = [&](int arm) { return inter.approachWidths[size_t(arm % 4)]; };
    const auto lanePair = [&](int arm) { return JunctionLanes((std::max)(width(arm), width(arm + 2))); };
    if (arms.size() == 1 || (arms.size() == 2 && (arms[1] - arms[0]) == 2))
    {
        // These nodes connect roads, not crosswalk intersections. Continue the same road deck and markings.
        art.straight = true;
        art.firstArm = arms[0];
        if (arms.size() == 2 && width(arms[0]) > width(arms[1])) art.firstArm = arms[1];
        const int opposite = (art.firstArm + 2) % 4;
        const int endLanes = JunctionLanes(width(art.firstArm));
        const int startLanes = arms.size() == 2 ? JunctionLanes(width(opposite)) : endLanes;
        art.lanesX = startLanes;
        art.model = JunctionStreet(startLanes);
        if (startLanes != endLanes)
        {
            art.taper = true;
            art.model = models::ModelLibrary::Cq04b("road_taper_" + std::to_string(startLanes) + "to" +
                                                    std::to_string(endLanes) + (startLanes == 4 ? "_24m" : "_32m"));
        }
        if (!art.model) art.model = JunctionStreet(startLanes);
        if (!art.model) return art;
        const auto &mesh = models::ResourceAssets::Get(art.model->resourceId);
        const double back = arms.size() == 2 ? ApproachPort(inter, opposite) : 0.;
        art.startMeters = float(-back);
        art.sx = float((back + ApproachPort(inter, art.firstArm)) * .5 /
                      (mesh.maximum.x - mesh.minimum.x));
        const int startArm = arms.size() == 2 ? opposite : art.firstArm;
        art.sy = float(ApproachTotalWidth(inter, startArm) / JunctionTotalWidth(startLanes));
        return art;
    }
    std::string shape;
    if (arms.size() == 2)
    {
        shape = "corner";
        art.firstArm = arms[0];
        if ((art.firstArm + 1) % 4 != arms[1]) art.firstArm = arms[1];
    }
    else if (arms.size() == 3)
    {
        shape = "tee";
        const int missing = (6 - arms[0] - arms[1] - arms[2]);
        art.firstArm = (missing + 1) % 4; // authored T is open on -Y
    }
    else
    {
        shape = "cross";
        art.firstArm = lanePair(1) > lanePair(0) ? 1 : 0;
    }
    art.lanesX = lanePair(art.firstArm);
    art.lanesY = lanePair(art.firstArm + 1);
    art.model = models::ModelLibrary::Cq04b("junc_" + shape + "_" + std::to_string(art.lanesX) + "x" +
                                            std::to_string(art.lanesY));
    const auto maxTotal = [&](int arm) {
        const int reverse = (arm + 2) % 4;
        return (std::max)(width(arm) > 0. ? ApproachTotalWidth(inter, arm % 4) : 0.,
                          width(reverse) > 0. ? ApproachTotalWidth(inter, reverse) : 0.);
    };
    art.sx = float(maxTotal(art.firstArm + 1) / JunctionTotalWidth(art.lanesY));
    art.sy = float(maxTotal(art.firstArm) / JunctionTotalWidth(art.lanesX));
    art.portX = JunctionPort(art.lanesY) * art.sx;
    art.portY = JunctionPort(art.lanesX) * art.sy;
    return art;
}

std::unique_ptr<models::Model> SurfaceModel(const world::SurfaceChunk &chunk, double radius, bool skirts,
                                            bool cutawayUnderpass = false)
{
    auto model = std::make_unique<models::Model>();
    model->ground = true;
    model->space = models::CoordinateSpace::World;
    auto triangle = [&](std::array<models::Point, 3> points, std::array<models::Point, 3> normals,
                        std::array<float, 4> color, models::Surface surf = models::Surface::Default) {
        models::Part part;
        part.count = 3;
        part.color = color;
        part.surface = surf;
        for (unsigned i = 0; i < 3; ++i)
        {
            part.points[i] = points[i];
            part.normals[i] = normals[i];
        }
        model->parts.push_back(part);
    };
    auto triangleBlended = [&](std::array<models::Point, 3> points, std::array<models::Point, 3> normals,
                               std::array<std::array<float, 4>, 3> colors,
                               std::array<std::array<float, 2>, 3> uvs, models::Surface surf) {
        models::Part part;
        part.count = 3;
        part.color = colors[0];
        part.surface = surf;
        part.perVertexColor = true;
        for (unsigned i = 0; i < 3; ++i)
        {
            part.points[i] = points[i];
            part.normals[i] = normals[i];
            part.vertexColors[i] = colors[i];
            part.vertexUvs[i] = uvs[i];
        }
        model->parts.push_back(part);
    };
    // Pre-project unpaved rural road segments (Dirt / Gravel) in chunk-local meters so outer roads are
    // painted directly onto the terrain mesh with soft feathered edges instead of floating mesh strips!
    // Prefer border-padded paintRoads so feathered shoulders cross chunk seams with zero sharp cuts.
    struct UnpavedRoadSeg
    {
        double ax, ay, bx, by, halfW;
        bool gravel = false;
        bool openStart = false;
        bool openEnd = false;
    };
    std::vector<UnpavedRoadSeg> unpavedSegs;
    const auto &unpavedSource = chunk.paintRoads.empty() ? chunk.roads : chunk.paintRoads;
    for (const auto &road : unpavedSource)
    {
        if (road.surface == world::RoadSurface::Paved || road.points.size() < 2)
        {
            continue;
        }
        const bool isGravel = road.surface == world::RoadSurface::Gravel;
        const double hw = (std::max)(2.4, road.widthMeters * .5);
        for (size_t i = 1; i < road.points.size(); ++i)
        {
            const auto pa = SurfaceProjection(road.points[i - 1], chunk.frame, radius);
            const auto pb = SurfaceProjection(road.points[i], chunk.frame, radius);
            unpavedSegs.push_back({pa.x, pa.y, pb.x, pb.y, hw, isGravel, i == 1, i + 1 == road.points.size()});
        }
    }
    // Detect whether open ribbon endpoints connect to another unpaved segment or sit near a paved road/junction
    // (if truly disconnected in open wilderness, taper softly instead of creating a blunt sausage cap).
    std::vector<std::array<double, 2>> pavedEndpoints;
    for (const auto &road : chunk.roads)
    {
        if (road.surface != world::RoadSurface::Paved || road.points.empty())
        {
            continue;
        }
        for (const auto &pt : road.points)
        {
            const auto p2 = SurfaceProjection(pt, chunk.frame, radius);
            pavedEndpoints.push_back({p2.x, p2.y});
        }
    }
    for (const auto &inter : chunk.intersections)
    {
        const auto p2 = SurfaceProjection(inter.center, chunk.frame, radius);
        pavedEndpoints.push_back({p2.x, p2.y});
    }
    auto nearPaved = [&](double x, double y) {
        for (const auto &p2 : pavedEndpoints)
        {
            if (std::hypot(x - p2[0], y - p2[1]) <= 15.)
            {
                return true;
            }
        }
        return false;
    };
    for (size_t i = 0; i < unpavedSegs.size(); ++i)
    {
        auto &seg = unpavedSegs[i];
        if (seg.openStart)
        {
            if (nearPaved(seg.ax, seg.ay))
            {
                seg.openStart = false;
            }
            else
            {
                for (size_t j = 0; j < unpavedSegs.size(); ++j)
                {
                    if (i == j) continue;
                    const auto &o = unpavedSegs[j];
                    if (std::hypot(seg.ax - o.ax, seg.ay - o.ay) < 2.2 || std::hypot(seg.ax - o.bx, seg.ay - o.by) < 2.2)
                    {
                        seg.openStart = false;
                        break;
                    }
                }
            }
        }
        if (seg.openEnd)
        {
            if (nearPaved(seg.bx, seg.by))
            {
                seg.openEnd = false;
            }
            else
            {
                for (size_t j = 0; j < unpavedSegs.size(); ++j)
                {
                    if (i == j) continue;
                    const auto &o = unpavedSegs[j];
                    if (std::hypot(seg.bx - o.ax, seg.by - o.ay) < 2.2 || std::hypot(seg.bx - o.bx, seg.by - o.by) < 2.2)
                    {
                        seg.openEnd = false;
                        break;
                    }
                }
            }
        }
    }
    const std::string_view chunkPid = chunk.key.planetId;
    const std::array<float, 3> terrainDirtCol =
        chunkPid == "seira"    ? std::array<float, 3>{.64f, .42f, .26f}
        : chunkPid == "orren"  ? std::array<float, 3>{.49f, .48f, .47f}
        : chunkPid == "nereus" ? std::array<float, 3>{.44f, .40f, .30f}
        : chunkPid == "arka"   ? std::array<float, 3>{.39f, .35f, .40f}
                               : std::array<float, 3>{.51f, .43f, .32f};
    const std::array<float, 3> terrainGravelCol =
        chunkPid == "seira"    ? std::array<float, 3>{.60f, .45f, .33f}
        : chunkPid == "orren"  ? std::array<float, 3>{.53f, .55f, .58f}
        : chunkPid == "nereus" ? std::array<float, 3>{.49f, .48f, .40f}
        : chunkPid == "arka"   ? std::array<float, 3>{.43f, .41f, .47f}
                               : std::array<float, 3>{.52f, .49f, .43f};
    auto evalUnpavedRoad = [&](double mx, double my, float &outBlend, float &outKind, float &outLatRatio) {
        outBlend = 0.f;
        outKind = 0.f;
        outLatRatio = 2.5f;
        if (unpavedSegs.empty())
        {
            return;
        }
        double bestNormDist = 1.e9;
        double bestDist = 1.e9;
        double bestHw = 3.2;
        double bestCapFade = 1.;
        bool bestGravel = false;
        for (const auto &seg : unpavedSegs)
        {
            const double dx = seg.bx - seg.ax, dy = seg.by - seg.ay;
            const double len2 = dx * dx + dy * dy;
            const double rawT = len2 > 1e-6 ? ((mx - seg.ax) * dx + (my - seg.ay) * dy) / len2 : 0.;
            const double t = std::clamp(rawT, 0., 1.);
            const double px = seg.ax + dx * t, py = seg.ay + dy * t;
            const double d = std::hypot(mx - px, my - py);
            const double nd = d / (seg.halfW + 3.6);
            if (nd < bestNormDist)
            {
                bestNormDist = nd;
                bestDist = d;
                bestHw = seg.halfW;
                bestGravel = seg.gravel;
                double capFade = 1.;
                const double len = std::sqrt(len2);
                if (seg.openStart && rawT * len < 4.0)
                {
                    capFade = (std::min)(capFade, std::clamp((rawT * len + 1.2) / 5.2, 0., 1.));
                }
                if (seg.openEnd && (1. - rawT) * len < 4.0)
                {
                    capFade = (std::min)(capFade, std::clamp(((1. - rawT) * len + 1.2) / 5.2, 0., 1.));
                }
                bestCapFade = capFade;
            }
        }
        // Always output smooth continuous lateral distance ratio for per-pixel GLSL wheel tracks (zero vertex aliasing).
        outLatRatio = float(std::clamp(bestDist / (std::max)(1.5, bestHw), 0., 2.5));
        // Subtle organic shoulder wobble so dirt road edges blend naturally into surrounding soil/grass.
        const double wobble = (std::sin(mx * .41 + my * .33) * .55 + std::cos(mx * .23 - my * .51) * .45) * .48;
        const double innerW = bestHw * .74 + wobble * .45;
        const double outerW = bestHw + 3.4 + wobble;
        if (bestDist < outerW)
        {
            const double u = std::clamp((outerW - bestDist) / (std::max)(.5, outerW - innerW), 0., 1.);
            outBlend = float(u * u * (3. - 2. * u) * bestCapFade);
            outKind = bestGravel ? 1.f : 0.f;
        }
    };
    std::vector<models::Point> positions, normals;
    std::vector<double> origGroundMeters;
    std::vector<double> rawAltMeters;
    std::vector<std::array<float, 4>> vertCol;
    std::vector<bool> carvedTrench;
    positions.reserve(chunk.vertices.size());
    normals.reserve(chunk.vertices.size());
    origGroundMeters.reserve(chunk.vertices.size());
    rawAltMeters.reserve(chunk.vertices.size());
    vertCol.reserve(chunk.vertices.size());
    const double seaLevel = world::PlanetTerrain::SeaLevelMeters;
    for (const auto &vertex : chunk.vertices)
    {
        rawAltMeters.push_back(vertex.point.altitudeMeters);
        auto point = vertex.point;
        point.altitudeMeters = (std::max)(seaLevel, point.altitudeMeters);
        auto v = SurfaceProjection(point, chunk.frame, radius);
        auto n = vertex.point.altitudeMeters < seaLevel ? point.normal : vertex.normal;
        positions.push_back({float(v.x / 2), float(v.y / 2), float(v.z / 2)});
        const models::Point nrm{float(world::SurfaceGeometry::Dot(n, chunk.frame.right)),
                                float(world::SurfaceGeometry::Dot(n, chunk.frame.forward)),
                                float(world::SurfaceGeometry::Dot(n, chunk.frame.origin.normal))};
        normals.push_back(nrm);
        origGroundMeters.push_back(v.z);

        // Precompute continuous per-vertex terrain shading (100% identical across chunk seams & 4x4 road cells).
        std::array<float, 4> vc = SmoothTerrainColor(vertex, chunkPid, chunk.planetRadiusMeters);
        if (vertex.biome != world::Biome::Ocean)
        {
            const auto &pn = vertex.point.normal;
            const double mx = pn.x * 27411.9, my = pn.y * 44141.1, mz = pn.z * 57693.3;
            const float coarse = float(std::sin(mx * .17 + my * .23) * std::cos(mz * .19 - mx * .11));
            const float fine = float(std::sin(mx * 1.13 + my * 1.41 + mz * .87));
            const float aboveSea = float(vertex.point.altitudeMeters - seaLevel);
            const float sunDot = Game::Clamp(nrm.x * .52f + nrm.y * .34f + nrm.z * .78f, .52f, 1.18f);
            const float shade = (0.86f + sunDot * .22f) * (1.f + coarse * .075f + fine * .032f);
            const float warm = coarse * .022f + (sunDot - .85f) * .040f;
            const float steep = Game::Clamp((1.f - nrm.z) * 4.2f, 0.f, .78f);
            vc[0] = std::clamp(vc[0] * shade + warm, 0.f, 1.f);
            vc[1] = std::clamp(vc[1] * shade - warm * .25f, 0.f, 1.f);
            vc[2] = std::clamp(vc[2] * shade - warm * .45f, 0.f, 1.f);
            if (aboveSea < 4.5f)
            {
                const float wet = Game::Clamp(1.f - (std::max)(0.f, aboveSea) / 4.5f, 0.f, 1.f);
                vc[0] = vc[0] * (1.f - wet * .45f) + .34f * (wet * .45f);
                vc[1] = vc[1] * (1.f - wet * .45f) + .33f * (wet * .45f);
                vc[2] = vc[2] * (1.f - wet * .45f) + .26f * (wet * .45f);
            }
            if (steep > .12f)
            {
                const float strata = .90f + .14f * std::sin(aboveSea * .55f + coarse * 1.6f);
                const float cliffMix = Game::Clamp((steep - .12f) / .52f, 0.f, .82f);
                const float cr = chunkPid == "seira" ? .52f : chunkPid == "arka" ? .31f : .37f;
                const float cg = chunkPid == "seira" ? .34f : chunkPid == "arka" ? .30f : .38f;
                const float cb2 = chunkPid == "seira" ? .25f : chunkPid == "arka" ? .39f : .40f;
                vc[0] = vc[0] * (1.f - cliffMix) + (cr * strata) * cliffMix;
                vc[1] = vc[1] * (1.f - cliffMix) + (cg * strata) * cliffMix;
                vc[2] = vc[2] * (1.f - cliffMix) + (cb2 * strata) * cliffMix;
            }
            if (chunkPid != "seira" && aboveSea > (chunkPid == "orren" ? 110.f : 180.f) && nrm.z > .82f)
            {
                const float frost = Game::Clamp((aboveSea - (chunkPid == "orren" ? 110.f : 180.f)) / 140.f, 0.f, .62f);
                vc[0] = vc[0] * (1.f - frost) + .82f * frost;
                vc[1] = vc[1] * (1.f - frost) + .87f * frost;
                vc[2] = vc[2] * (1.f - frost) + .90f * frost;
            }
        }
        vertCol.push_back(vc);
    }
    // Punch a crisp terrain mesh cutout ONLY along the open-cut UnderpassRamp mouths (0.22 m < depth < 3.35 m)
    // so coarse terrain triangles never bridge over the sunken ramp deck. The deeper buried tunnel section
    // (depth >= 3.35 m) stays 100% covered by intact terrain and crossing surface roads!
    auto overlapsOpenUnderpass = [&](double vx, double vy, double vz) -> bool {
        for (const auto &cr : chunk.contactRoads)
        {
            if (!cr.layered ||
                (cr.kind != world::StreetKind::Underpass && cr.kind != world::StreetKind::UnderpassRamp))
            {
                continue;
            }
            if (cr.a.z >= vz - .02 && cr.b.z >= vz - .02)
            {
                continue;
            }
            const double dx = cr.b.x - cr.a.x, dy = cr.b.y - cr.a.y;
            const double len2 = dx * dx + dy * dy;
            if (len2 < 1e-4)
            {
                continue;
            }
            const double rawT = ((vx - cr.a.x) * dx + (vy - cr.a.y) * dy) / len2;
            if (rawT < -.02 || rawT > 1.02)
            {
                continue;
            }
            const double t = std::clamp(rawT, 0., 1.);
            const double px = cr.a.x + dx * t, py = cr.a.y + dy * t;
            const double roadZ = cr.a.z + (cr.b.z - cr.a.z) * t;
            const double depth = vz - roadZ;
            if (depth <= .02 || (!cutawayUnderpass && depth >= 3.35))
            {
                continue;
            }
            const double halfSpan =
                (std::max)(cr.halfWidth, cr.startHalfWidth) + cr.sidewalk + (cutawayUnderpass ? 1.85 : .55);
            if (std::hypot(vx - px, vy - py) <= halfSpan)
            {
                return true;
            }
        }
        return false;
    };
    carvedTrench.assign(positions.size(), false);
    auto waterColor = [&](const world::SurfacePoint &point) {
        const auto pid = std::string_view(chunk.key.planetId);
        const float aboveSea = float(point.altitudeMeters - seaLevel);
        const auto &normal = point.normal;
        const double x = normal.x * 27411.9, y = normal.y * 44141.1, z = normal.z * 57693.3;
        const float coarse = float(std::sin(x * .17 + y * .23) * std::cos(z * .19 - x * .11));
        const float fine = float(std::sin(x * 1.13 + y * 1.41 + z * .87));
        std::array<float, 4> color{0.f, 0.f, 0.f, 1.f};
        // Bathymetric ocean depth shading tailored per planet (pelagic reef vs glacial fjord vs obsidian sea)
        const float depth = Game::Clamp(-aboveSea / 140.f, 0.f, 1.f);
        const float shelf = Game::Clamp(-aboveSea / 24.f, 0.f, 1.f);
        const float ripple = coarse * .028f + fine * .018f;
        if (pid == "nereus")
        {
            color[0] = std::clamp(0.02f + (1.f - shelf) * 0.16f + (1.f - depth) * 0.05f + ripple, 0.f, 1.f);
            color[1] = std::clamp(0.16f + (1.f - shelf) * 0.36f + (1.f - depth) * 0.18f + ripple, 0.f, 1.f);
            color[2] = std::clamp(0.28f + (1.f - shelf) * 0.30f + (1.f - depth) * 0.22f + ripple * 1.2f, 0.f, 1.f);
        }
        else if (pid == "arka")
        {
            color[0] = std::clamp(0.06f + (1.f - shelf) * 0.08f + (1.f - depth) * 0.04f + ripple, 0.f, 1.f);
            color[1] = std::clamp(0.08f + (1.f - shelf) * 0.12f + (1.f - depth) * 0.06f + ripple, 0.f, 1.f);
            color[2] = std::clamp(0.16f + (1.f - shelf) * 0.16f + (1.f - depth) * 0.12f + ripple * 1.1f, 0.f, 1.f);
        }
        else if (pid == "seira")
        {
            color[0] = std::clamp(0.09f + (1.f - shelf) * 0.16f + (1.f - depth) * 0.06f + ripple, 0.f, 1.f);
            color[1] = std::clamp(0.20f + (1.f - shelf) * 0.22f + (1.f - depth) * 0.10f + ripple, 0.f, 1.f);
            color[2] = std::clamp(0.24f + (1.f - shelf) * 0.18f + (1.f - depth) * 0.12f + ripple, 0.f, 1.f);
        }
        else if (pid == "orren")
        {
            color[0] = std::clamp(0.05f + (1.f - shelf) * 0.10f + (1.f - depth) * 0.05f + ripple, 0.f, 1.f);
            color[1] = std::clamp(0.12f + (1.f - shelf) * 0.22f + (1.f - depth) * 0.12f + ripple, 0.f, 1.f);
            color[2] = std::clamp(0.24f + (1.f - shelf) * 0.26f + (1.f - depth) * 0.20f + ripple * 1.2f, 0.f, 1.f);
        }
        else
        {
            color[0] = std::clamp(0.03f + (1.f - shelf) * 0.14f + (1.f - depth) * 0.04f + ripple, 0.f, 1.f);
            color[1] = std::clamp(0.11f + (1.f - shelf) * 0.30f + (1.f - depth) * 0.14f + ripple, 0.f, 1.f);
            color[2] = std::clamp(0.20f + (1.f - shelf) * 0.24f + (1.f - depth) * 0.18f + ripple * 1.2f, 0.f, 1.f);
        }
        if (-aboveSea < 3.6f)
        {
            const float foam = Game::Clamp(1.f - (-aboveSea) / 3.6f, 0.f, 1.f) * (.55f + .25f * fine);
            color[0] = color[0] * (1.f - foam) + .84f * foam;
            color[1] = color[1] * (1.f - foam) + .93f * foam;
            color[2] = color[2] * (1.f - foam) + .95f * foam;
        }
        return color;
    };
    auto add = [&](unsigned a, unsigned b, unsigned c) {
        if (!chunk.contactRoads.empty())
        {
            const double ax = double(positions[a].x) * 2., ay = double(positions[a].y) * 2., az = origGroundMeters[a];
            const double bx = double(positions[b].x) * 2., by = double(positions[b].y) * 2., bz = origGroundMeters[b];
            const double cx = double(positions[c].x) * 2., cy = double(positions[c].y) * 2., cz = origGroundMeters[c];
            if (overlapsOpenUnderpass((ax + bx + cx) / 3., (ay + by + cy) / 3., (az + bz + cz) / 3.) ||
                overlapsOpenUnderpass((ax + bx) * .5, (ay + by) * .5, (az + bz) * .5) ||
                overlapsOpenUnderpass((bx + cx) * .5, (by + cy) * .5, (bz + cz) * .5) ||
                overlapsOpenUnderpass((cx + ax) * .5, (cy + ay) * .5, (cz + az) * .5) ||
                overlapsOpenUnderpass(ax, ay, az) || overlapsOpenUnderpass(bx, by, bz) ||
                overlapsOpenUnderpass(cx, cy, cz))
            {
                return;
            }
        }
        const std::array<unsigned, 3> corners{a, b, c};
        const auto underwater = [&](unsigned i) { return rawAltMeters[i] < seaLevel; };
        const bool ocean = underwater(a) && underwater(b) && underwater(c);
        const bool shoreline = !ocean && (underwater(a) || underwater(b) || underwater(c));
        constexpr std::array<std::array<float, 2>, 3> uv{};
        auto waterUv = [&](unsigned idx) -> std::array<float, 2> {
            const float d = (std::max)(0.f, float(seaLevel - rawAltMeters[idx]));
            const float shore = Game::Clamp(1.f - d / 6.5f, 0.f, 1.f);
            return {d, shore};
        };
        if (ocean)
        {
            triangleBlended({positions[a], positions[b], positions[c]}, {normals[a], normals[b], normals[c]},
                            {waterColor(chunk.vertices[a].point), waterColor(chunk.vertices[b].point),
                             waterColor(chunk.vertices[c].point)},
                            {waterUv(a), waterUv(b), waterUv(c)}, models::Surface::TerrainWater);
            return;
        }
        if (shoreline)
        {
            struct CoastVertex
            {
                models::Point position, normal;
                std::array<float, 4> color;
                std::array<float, 2> uv;
            };
            for (bool water : {false, true})
            {
                std::array<CoastVertex, 4> polygon{};
                unsigned count = 0;
                for (unsigned i = 0; i < corners.size(); ++i)
                {
                    const unsigned from = corners[i], to = corners[(i + 1) % corners.size()];
                    if (underwater(from) == water)
                    {
                        polygon[count++] = {positions[from], normals[from],
                                            water ? waterColor(chunk.vertices[from].point) : vertCol[from],
                                            water ? waterUv(from) : std::array<float, 2>{0.f, 0.f}};
                    }
                    if (underwater(from) == underwater(to))
                    {
                        continue;
                    }
                    const double t = (seaLevel - rawAltMeters[from]) / (rawAltMeters[to] - rawAltMeters[from]);
                    const auto &f = chunk.vertices[from].point.normal;
                    const auto &q = chunk.vertices[to].point.normal;
                    const auto n = world::SurfaceGeometry::Unit(
                        {f.x + (q.x - f.x) * t, f.y + (q.y - f.y) * t, f.z + (q.z - f.z) * t});
                    const world::SurfacePoint edge{n, seaLevel};
                    const auto v = SurfaceProjection(edge, chunk.frame, radius);
                    const models::Point position{float(v.x * .5), float(v.y * .5), float(v.z * .5)};
                    const models::Point normal{float(world::SurfaceGeometry::Dot(n, chunk.frame.right)),
                                               float(world::SurfaceGeometry::Dot(n, chunk.frame.forward)),
                                               float(world::SurfaceGeometry::Dot(n, chunk.frame.origin.normal))};
                    const auto land = underwater(from) ? to : from;
                    polygon[count++] = {position, normal, water ? waterColor(edge) : vertCol[land],
                                        water ? std::array<float, 2>{0.f, 1.f} : std::array<float, 2>{0.f, 0.f}};
                }
                const auto material = water ? models::Surface::TerrainWater : models::Surface::TerrainCoast;
                for (unsigned i = 1; i + 1 < count; ++i)
                {
                    const auto &v = polygon[0], &u = polygon[i], &w = polygon[i + 1];
                    triangleBlended({v.position, u.position, w.position}, {v.normal, u.normal, w.normal},
                                    {v.color, u.color, w.color}, {v.uv, u.uv, w.uv}, material);
                }
            }
            return;
        }
        models::Surface triSurf = models::Surface::Default;
        const float avgNz = (normals[a].z + normals[b].z + normals[c].z) / 3.f;
        const float steep = Game::Clamp((1.f - avgNz) * 4.2f, 0.f, .78f);
        const auto domBiome = chunk.vertices[a].biome;
        if (steep > .30f)
        {
            triSurf = models::Surface::TerrainCliffBasalt;
        }
        else if (steep > .15f && domBiome != world::Biome::Ice && domBiome != world::Biome::Desert)
        {
            triSurf = models::Surface::TerrainSoilDirt;
        }
        else if (domBiome == world::Biome::Coast)
        {
            triSurf = models::Surface::TerrainCoast;
        }
        else if (domBiome == world::Biome::Desert)
        {
            triSurf = models::Surface::TerrainDunes;
        }
        else if (domBiome == world::Biome::Forest)
        {
            triSurf = models::Surface::TerrainForest;
        }
        else if (domBiome == world::Biome::Ice || domBiome == world::Biome::Alpine)
        {
            triSurf = models::Surface::TerrainSnowIce;
        }
        else if (domBiome == world::Biome::Rocky)
        {
            triSurf = models::Surface::TerrainRegolith;
        }
        else
        {
            triSurf = models::Surface::TerrainGrass;
        }
        triangleBlended({positions[a], positions[b], positions[c]}, {normals[a], normals[b], normals[c]},
                        {vertCol[a], vertCol[b], vertCol[c]}, uv, triSurf);
    };
    auto emitCell = [&](unsigned a, unsigned b, unsigned c, unsigned d) {
        if (!unpavedSegs.empty())
        {
            const bool anyOcean = rawAltMeters[a] < seaLevel || rawAltMeters[b] < seaLevel ||
                                  rawAltMeters[c] < seaLevel || rawAltMeters[d] < seaLevel;
            const double qmx = double(positions[a].x + positions[b].x + positions[c].x + positions[d].x) * .5;
            const double qmy = double(positions[a].y + positions[b].y + positions[c].y + positions[d].y) * .5;
            bool nearUnpaved = false;
            if (!anyOcean)
            {
                for (const auto &seg : unpavedSegs)
                {
                    const double dx = seg.bx - seg.ax, dy = seg.by - seg.ay;
                    const double len2 = dx * dx + dy * dy;
                    const double t =
                        len2 > 1e-6 ? std::clamp(((qmx - seg.ax) * dx + (qmy - seg.ay) * dy) / len2, 0., 1.) : 0.;
                    const double px = seg.ax + dx * t, py = seg.ay + dy * t;
                    if (std::hypot(qmx - px, qmy - py) <= seg.halfW + 9.5)
                    {
                        nearUnpaved = true;
                        break;
                    }
                }
            }
            if (nearUnpaved)
            {
                // Subdivide terrain quads bordering unpaved roads into a 4x4 fine grid (~1.15m spacing)
                // using the exact same precomputed smooth corner colors so borders match adjacent terrain seamlessly!
                const auto &ca = vertCol[a];
                const auto &cb = vertCol[b];
                const auto &cc = vertCol[c];
                const auto &cd = vertCol[d];
                const auto domBiome = chunk.vertices[a].biome;
                const models::Surface baseSurf =
                    domBiome == world::Biome::Coast    ? models::Surface::TerrainCoast
                    : domBiome == world::Biome::Desert ? models::Surface::TerrainDunes
                    : domBiome == world::Biome::Forest ? models::Surface::TerrainForest
                    : (domBiome == world::Biome::Ice || domBiome == world::Biome::Alpine)
                        ? models::Surface::TerrainSnowIce
                    : domBiome == world::Biome::Rocky ? models::Surface::TerrainRegolith
                                                      : models::Surface::TerrainGrass;
                constexpr unsigned kSub = 4u;
                models::Point subPos[(kSub + 1) * (kSub + 1)];
                models::Point subNrm[(kSub + 1) * (kSub + 1)];
                std::array<float, 4> subCol[(kSub + 1) * (kSub + 1)];
                std::array<float, 2> subUv[(kSub + 1) * (kSub + 1)];
                for (unsigned sy = 0; sy <= kSub; ++sy)
                {
                    const float fv = float(sy) / float(kSub);
                    for (unsigned sx = 0; sx <= kSub; ++sx)
                    {
                        const float fu = float(sx) / float(kSub);
                        const float w00 = (1.f - fu) * (1.f - fv);
                        const float w10 = fu * (1.f - fv);
                        const float w01 = (1.f - fu) * fv;
                        const float w11 = fu * fv;
                        const unsigned idx = sy * (kSub + 1) + sx;
                        subPos[idx] = {
                            positions[a].x * w00 + positions[b].x * w10 + positions[c].x * w01 + positions[d].x * w11,
                            positions[a].y * w00 + positions[b].y * w10 + positions[c].y * w01 + positions[d].y * w11,
                            positions[a].z * w00 + positions[b].z * w10 + positions[c].z * w01 + positions[d].z * w11};
                        models::Point n{
                            normals[a].x * w00 + normals[b].x * w10 + normals[c].x * w01 + normals[d].x * w11,
                            normals[a].y * w00 + normals[b].y * w10 + normals[c].y * w01 + normals[d].y * w11,
                            normals[a].z * w00 + normals[b].z * w10 + normals[c].z * w01 + normals[d].z * w11};
                        const float nLen = std::sqrt(n.x * n.x + n.y * n.y + n.z * n.z);
                        if (nLen > 1e-4f)
                        {
                            n.x /= nLen;
                            n.y /= nLen;
                            n.z /= nLen;
                        }
                        subNrm[idx] = n;
                        const float sunDot = Game::Clamp(n.x * .52f + n.y * .34f + n.z * .78f, .58f, 1.15f);
                        const float roadShade = 0.88f + sunDot * .20f;
                        std::array<float, 4> col{
                            std::clamp(ca[0] * w00 + cb[0] * w10 + cc[0] * w01 + cd[0] * w11, 0.f, 1.f),
                            std::clamp(ca[1] * w00 + cb[1] * w10 + cc[1] * w01 + cd[1] * w11, 0.f, 1.f),
                            std::clamp(ca[2] * w00 + cb[2] * w10 + cc[2] * w01 + cd[2] * w11, 0.f, 1.f),
                            1.f};
                        float rb = 0.f, rk = 0.f, latRatio = 2.5f;
                        evalUnpavedRoad(double(subPos[idx].x) * 2., double(subPos[idx].y) * 2., rb, rk, latRatio);
                        if (rb > .001f)
                        {
                            const auto &rc = rk > .5f ? terrainGravelCol : terrainDirtCol;
                            col[0] = std::clamp(col[0] * (1.f - rb) + rc[0] * roadShade * rb, 0.f, 1.f);
                            col[1] = std::clamp(col[1] * (1.f - rb) + rc[1] * roadShade * rb, 0.f, 1.f);
                            col[2] = std::clamp(col[2] * (1.f - rb) + rc[2] * roadShade * rb, 0.f, 1.f);
                        }
                        subCol[idx] = col;
                        // Encode signed blend (negative=gravel, positive=dirt) + smooth lateral ratio for per-pixel GLSL ruts.
                        subUv[idx] = {rb > .001f ? (rk > .5f ? -rb : rb) : 0.f, latRatio};
                    }
                }
                for (unsigned sy = 0; sy < kSub; ++sy)
                {
                    for (unsigned sx = 0; sx < kSub; ++sx)
                    {
                        const unsigned i0 = sy * (kSub + 1) + sx;
                        const unsigned i1 = i0 + 1;
                        const unsigned i2 = i0 + (kSub + 1);
                        const unsigned i3 = i2 + 1;
                        triangleBlended({subPos[i0], subPos[i1], subPos[i2]}, {subNrm[i0], subNrm[i1], subNrm[i2]},
                                        {subCol[i0], subCol[i1], subCol[i2]}, {subUv[i0], subUv[i1], subUv[i2]},
                                        baseSurf);
                        triangleBlended({subPos[i1], subPos[i3], subPos[i2]}, {subNrm[i1], subNrm[i3], subNrm[i2]},
                                        {subCol[i1], subCol[i3], subCol[i2]}, {subUv[i1], subUv[i3], subUv[i2]},
                                        baseSurf);
                    }
                }
                return;
            }
        }
        add(a, b, c);
        add(b, d, c);
    };
    for (unsigned y = 0; y < chunk.cells; ++y)
    {
        for (unsigned x = 0; x < chunk.cells; ++x)
        {
            unsigned a = y * (chunk.cells + 1) + x, b = a + 1, c = a + chunk.cells + 1, d = c + 1;
            emitCell(a, b, c, d);
        }
    }
    if (skirts)
    {
        for (unsigned edge = 0; edge < 4; ++edge)
        {
            for (unsigned i = 0; i < chunk.cells; ++i)
            {
                unsigned a = edge == 0   ? i
                             : edge == 1 ? i * (chunk.cells + 1) + chunk.cells
                             : edge == 2 ? chunk.cells * (chunk.cells + 1) + i
                                         : i * (chunk.cells + 1);
                unsigned b = a + (edge % 2 ? chunk.cells + 1 : 1);
                if (!chunk.contactRoads.empty())
                {
                    const double ax = double(positions[a].x) * 2., ay = double(positions[a].y) * 2., az = origGroundMeters[a];
                    const double bx = double(positions[b].x) * 2., by = double(positions[b].y) * 2., bz = origGroundMeters[b];
                    if (overlapsOpenUnderpass(ax, ay, az) || overlapsOpenUnderpass(bx, by, bz) ||
                        overlapsOpenUnderpass((ax + bx) * .5, (ay + by) * .5, (az + bz) * .5))
                    {
                        continue;
                    }
                }
                auto lowA = positions[a], lowB = positions[b];
                lowA.z -= 1;
                lowB.z -= 1;
                auto n = normals[a];
                auto color = TerrainColor(chunk.vertices[a].biome);
                triangle({positions[a], lowA, positions[b]}, {n, n, n}, color);
                triangle({positions[b], lowA, lowB}, {n, n, n}, color);
            }
        }
    }
    // Helper: estimate local terrain slope (dz/dx, dz/dy in world units) near (wx, wy) from chunk terrain grid
    // so intersection pads & roundabouts conform smoothly to hillside slopes without clipping into roads.
    auto terrainSlopeAt = [&](double wx, double wy, double &dzdx, double &dzdy) {
        dzdx = 0.;
        dzdy = 0.;
        if (chunk.cells == 0 || positions.size() < size_t((chunk.cells + 1) * (chunk.cells + 1)))
        {
            return;
        }
        double bestDist2 = 1.e30;
        unsigned bestX = 0, bestY = 0;
        const unsigned stride = chunk.cells + 1;
        for (unsigned y = 0; y < chunk.cells; ++y)
        {
            for (unsigned x = 0; x < chunk.cells; ++x)
            {
                const auto &p = positions[y * stride + x];
                const double dx = double(p.x) - wx, dy = double(p.y) - wy;
                const double d2 = dx * dx + dy * dy;
                if (d2 < bestDist2)
                {
                    bestDist2 = d2;
                    bestX = x;
                    bestY = y;
                }
            }
        }
        const auto &p00 = positions[bestY * stride + bestX];
        const auto &p10 = positions[bestY * stride + bestX + 1];
        const auto &p01 = positions[(bestY + 1) * stride + bestX];
        const double ux = double(p10.x - p00.x), uy = double(p10.y - p00.y), uz = double(p10.z - p00.z);
        const double vx = double(p01.x - p00.x), vy = double(p01.y - p00.y), vz = double(p01.z - p00.z);
        const double det = ux * vy - uy * vx;
        if (std::fabs(det) > 1.e-6)
        {
            dzdx = std::clamp((uz * vy - uy * vz) / det, -.35, .35);
            dzdy = std::clamp((ux * vz - uz * vx) / det, -.35, .35);
        }
    };
    // Helper: estimate un-carved surrounding ground height (in chunk.frame meters) for retaining walls & bridge piers.
    auto groundMetersAt = [&](double mx, double my, double fallbackMeters) -> double {
        if (chunk.cells == 0 || origGroundMeters.size() != positions.size())
        {
            return fallbackMeters;
        }
        const double wx = mx * .5, wy = my * .5;
        double bestDist2 = 1.e30;
        double bestZ = fallbackMeters;
        for (size_t i = 0; i < positions.size(); ++i)
        {
            const double dx = double(positions[i].x) - wx, dy = double(positions[i].y) - wy;
            const double d2 = dx * dx + dy * dy;
            if (d2 < bestDist2)
            {
                bestDist2 = d2;
                bestZ = origGroundMeters[i];
            }
        }
        return bestZ;
    };
    // Detailed chunks render all paved roads, plazas, tapers, bridges, elevated viaducts, and underpass decks
    // with authored 3D CQ-04B / ColonyV4 models; SurfaceModel only supplies coarse distant-LOD strips (!skirts)
    // plus terrain-matched open-cut ramp collars, buried tunnel caps, and lower ramp embankments.
    const bool hasFlushDeckModel = models::ModelLibrary::Cq04b("road_collector_4lane_16m") != nullptr;
    const bool hasBridgeModel = models::ModelLibrary::Cq04b("bridge_4lane_32m") != nullptr ||
                                models::ModelLibrary::Cq04b("bridge_2lane_32m") != nullptr;
    const bool hasPlazaModel = models::ModelLibrary::Cq04b("plaza_tile_8m") != nullptr;
    const bool hasElevAuthored = models::ModelLibrary::ColonyV4("Elevated_GirderPier_v4") != nullptr &&
                                 models::ModelLibrary::ColonyV4("Elevated_Parapet_v4") != nullptr;
    const bool hasUnderpassAuthored = models::ModelLibrary::ColonyV4("Underpass_Portal_v4") != nullptr &&
                                      models::ModelLibrary::ColonyV4("Underpass_TunnelWall_v4") != nullptr;
    for (const auto &road : chunk.roads)
    {
        if (road.points.size() < 2)
        {
            continue;
        }
        // Filter duplicate consecutive projected points and build continuous 3D miter normals so sloped
        // roads and curves share exact vertices with zero horizontal cap chevrons and zero V-gaps.
        std::vector<world::Vector3d> pts;
        pts.reserve(road.points.size());
        for (const auto &rp : road.points)
        {
            const auto proj = SurfaceProjection(rp, chunk.frame, radius);
            if (!pts.empty() && std::hypot(proj.x - pts.back().x, proj.y - pts.back().y) < .01)
            {
                continue;
            }
            pts.push_back(proj);
        }
        const std::size_t nPts = pts.size();
        if (nPts < 2)
        {
            continue;
        }
        std::vector<double> segNx(nPts - 1, 0.), segNy(nPts - 1, 1.);
        for (std::size_t i = 0; i + 1 < nPts; ++i)
        {
            const double dx = pts[i + 1].x - pts[i].x, dy = pts[i + 1].y - pts[i].y;
            const double len = std::hypot(dx, dy);
            segNx[i] = -dy / len;
            segNy[i] = dx / len;
        }
        std::vector<double> miterX(nPts, 0.), miterY(nPts, 1.), miterScale(nPts, 1.);
        miterX[0] = segNx[0];
        miterY[0] = segNy[0];
        miterX[nPts - 1] = segNx[nPts - 2];
        miterY[nPts - 1] = segNy[nPts - 2];
        for (std::size_t i = 1; i + 1 < nPts; ++i)
        {
            const double ax = segNx[i - 1] + segNx[i], ay = segNy[i - 1] + segNy[i];
            const double alen = std::hypot(ax, ay);
            if (alen > 1.e-4)
            {
                const double mx = ax / alen, my = ay / alen;
                const double denom = mx * segNx[i - 1] + my * segNy[i - 1];
                miterX[i] = mx;
                miterY[i] = my;
                miterScale[i] = (std::min)(1.35, 1. / (std::max)(.5, denom));
            }
            else
            {
                miterX[i] = segNx[i];
                miterY[i] = segNy[i];
                miterScale[i] = 1.;
            }
        }
        const bool isUnderpass =
            road.kind == world::StreetKind::Underpass || road.kind == world::StreetKind::UnderpassRamp;
        const bool isElevated =
            road.kind == world::StreetKind::Elevated || road.kind == world::StreetKind::ElevatedRamp;
        const bool isBridge = road.kind == world::StreetKind::Bridge;
        const bool isUnpaved = road.surface != world::RoadSurface::Paved;
        const bool isDirt = road.surface == world::RoadSurface::Dirt;
        const std::string_view roadPid = chunk.key.planetId;
        const std::array<float, 4> roadAsphalt =
            isUnderpass ? std::array<float, 4>{.12f, .15f, .19f, 1}
                        : std::array<float, 4>{.16f, .2f, .23f, 1};
        const std::array<float, 4> roadApron =
            road.sidewalkMeters >= 1.5 ? std::array<float, 4>{.38f, .43f, .43f, 1}
                                       : std::array<float, 4>{.31f, .35f, .36f, 1};
        const std::array<float, 4> dirtBase =
            roadPid == "seira"    ? std::array<float, 4>{.62f, .40f, .25f, 1}
            : roadPid == "orren"  ? std::array<float, 4>{.48f, .47f, .46f, 1}
            : roadPid == "nereus" ? std::array<float, 4>{.42f, .38f, .29f, 1}
            : roadPid == "arka"   ? std::array<float, 4>{.38f, .34f, .38f, 1}
                                  : std::array<float, 4>{.49f, .41f, .31f, 1};
        const std::array<float, 4> gravelBase =
            roadPid == "seira"    ? std::array<float, 4>{.58f, .43f, .31f, 1}
            : roadPid == "orren"  ? std::array<float, 4>{.52f, .54f, .57f, 1}
            : roadPid == "nereus" ? std::array<float, 4>{.48f, .47f, .39f, 1}
            : roadPid == "arka"   ? std::array<float, 4>{.42f, .40f, .46f, 1}
                                  : std::array<float, 4>{.50f, .47f, .41f, 1};
        for (std::size_t i = 1; i < nPts; ++i)
        {
            const auto &a = pts[i - 1];
            const auto &b = pts[i];
            const double t0 = double(i - 1) / double((std::max)(std::size_t(1), nPts - 1));
            const double t1 = double(i) / double((std::max)(std::size_t(1), nPts - 1));
            const double wStart = (road.kind == world::StreetKind::Taper && road.startWidthMeters > .5)
                                      ? (road.startWidthMeters + (road.widthMeters - road.startWidthMeters) * t0)
                                      : road.widthMeters;
            const double wEnd = (road.kind == world::StreetKind::Taper && road.startWidthMeters > .5)
                                    ? (road.startWidthMeters + (road.widthMeters - road.startWidthMeters) * t1)
                                    : road.widthMeters;
            auto taperedStrip = [&](double wA, double wB, double offA, double offB, double lift,
                                    std::array<float, 4> color,
                                    models::Surface surf = models::Surface::Default) {
                const double lA = (offA + wA * .5) * miterScale[i - 1];
                const double rA = (offA - wA * .5) * miterScale[i - 1];
                const double lB = (offB + wB * .5) * miterScale[i];
                const double rB = (offB - wB * .5) * miterScale[i];
                const double nxA = miterX[i - 1], nyA = miterY[i - 1];
                const double nxB = miterX[i], nyB = miterY[i];
                models::Point p{float((a.x + nxA * lA) / 2), float((a.y + nyA * lA) / 2),
                                float((a.z + lift) / 2)},
                    q{float((b.x + nxB * lB) / 2), float((b.y + nyB * lB) / 2), float((b.z + lift) / 2)},
                    r{float((a.x + nxA * rA) / 2), float((a.y + nyA * rA) / 2), float((a.z + lift) / 2)},
                    s{float((b.x + nxB * rB) / 2), float((b.y + nyB * rB) / 2), float((b.z + lift) / 2)},
                    n{0, 0, 1};
                triangle({p, r, q}, {n, n, n}, color, surf);
                triangle({q, r, s}, {n, n, n}, color, surf);
            };
            auto strip = [&](double width, double offset, double lift, std::array<float, 4> color,
                             models::Surface surf = models::Surface::Default) {
                taperedStrip(width, width, offset, offset, lift, color, surf);
            };
            if (road.kind == world::StreetKind::PedestrianPlaza)
            {
                if (skirts && hasPlazaModel)
                {
                    continue; // Authored plaza_tile_8m 3D modules own detailed pedestrian plazas.
                }
                taperedStrip(wStart, wEnd, 0, 0, .01, {.46f, .51f, .52f, 1});
                taperedStrip(wStart * .92, wEnd * .92, 0, 0, .022, {.54f, .59f, .60f, 1});
                continue;
            }
            if (isUnpaved)
            {
                // Unpaved outer roads are painted directly onto the terrain mesh with soft feathered borders
                // above (zero floating road ribbon quads!).
                continue;
            }
            if (skirts && hasBridgeModel && isBridge)
            {
                continue; // Authored CQ-04B bridge_2lane_32m / bridge_4lane_32m own bridge deck and parapets.
            }
            if (skirts && hasFlushDeckModel && !isElevated && !isBridge && !isUnderpass)
            {
                continue; // Authored CQ-04B 3D road/taper modules own detailed paved surface roads completely.
            }
            if (!skirts || !hasFlushDeckModel)
            {
                if (road.sidewalkMeters > 0)
                {
                    taperedStrip(wStart + road.sidewalkMeters * 2, wEnd + road.sidewalkMeters * 2, 0, 0, 0.,
                                 roadApron);
                }
                taperedStrip(wStart, wEnd, 0, 0, .001, roadAsphalt);
            }
            if (isUnderpass)
            {
                // Open-cut ramp mouths (depth < 3.35 m) display 3D concrete retaining walls and parapet copings;
                // once depth >= 3.35 m the buried underpass is capped with a solid concrete tunnel portal roof
                // underneath the intact ground terrain and crossing surface roads.
                const double gZA = groundMetersAt(a.x, a.y, a.z + 5.4);
                const double gZB = groundMetersAt(b.x, b.y, b.z + 5.4);
                const double depthA = gZA - a.z, depthB = gZB - b.z;
                const double midDepth = (depthA + depthB) * .5;
                const bool coveredA = !cutawayUnderpass && depthA >= 3.35;
                const bool coveredB = !cutawayUnderpass && depthB >= 3.35;
                const bool authoredBuried = skirts && hasUnderpassAuthored && midDepth >= 2.9;
                const double topZA = cutawayUnderpass ? (a.z + 1.55) : (std::max)(a.z + .75, gZA + (coveredA ? .02 : .46));
                const double topZB = cutawayUnderpass ? (b.z + 1.55) : (std::max)(b.z + .75, gZB + (coveredB ? .02 : .46));
                const double nxA = miterX[i - 1], nyA = miterY[i - 1];
                const double nxB = miterX[i], nyB = miterY[i];
                const double innerA = (wStart * .5 + road.sidewalkMeters) * miterScale[i - 1];
                const double innerB = (wEnd * .5 + road.sidewalkMeters) * miterScale[i];
                const double outerA = innerA + .65 * miterScale[i - 1];
                const double outerB = innerB + .65 * miterScale[i];
                auto ptM = [](double x, double y, double z) {
                    return models::Point{float(x * .5), float(y * .5), float(z * .5)};
                };
                auto quad = [&](models::Point p0, models::Point p1, models::Point p2, models::Point p3,
                                models::Point n, std::array<float, 4> col) {
                    const float e1x = p1.x - p0.x, e1y = p1.y - p0.y, e1z = p1.z - p0.z;
                    const float e2x = p2.x - p0.x, e2y = p2.y - p0.y, e2z = p2.z - p0.z;
                    const float cx = e1y * e2z - e1z * e2y;
                    const float cy = e1z * e2x - e1x * e2z;
                    const float cz = e1x * e2y - e1y * e2x;
                    if (cx * n.x + cy * n.y + cz * n.z >= 0.f)
                    {
                        triangle({p0, p1, p2}, {n, n, n}, col);
                        triangle({p0, p2, p3}, {n, n, n}, col);
                    }
                    else
                    {
                        triangle({p0, p2, p1}, {n, n, n}, col);
                        triangle({p0, p3, p2}, {n, n, n}, col);
                    }
                };
                for (double side : {-1., 1.})
                {
                    if (authoredBuried)
                    {
                        break; // Authored Underpass_Portal_v4 / Underpass_TunnelWall_v4 own the buried walls & cyan strips.
                    }
                    const models::Point inN{float(-side * nxA), float(-side * nyA), 0.f};
                    const models::Point outN{float(side * nxA), float(side * nyA), 0.f};
                    const models::Point upN{0.f, 0.f, 1.f};
                    const double ixA = a.x + nxA * (side * innerA), iyA = a.y + nyA * (side * innerA);
                    const double ixB = b.x + nxB * (side * innerB), iyB = b.y + nyB * (side * innerB);
                    const double oxA = a.x + nxA * (side * outerA), oyA = a.y + nyA * (side * outerA);
                    const double oxB = b.x + nxB * (side * outerB), oyB = b.y + nyB * (side * outerB);
                    const double midZA = a.z + (topZA - a.z) * .55;
                    const double midZB = b.z + (topZB - b.z) * .55;
                    const auto wallLowCol =
                        side > 0 ? std::array<float, 4>{.17f, .21f, .25f, 1} : std::array<float, 4>{.23f, .28f, .33f, 1};
                    const auto wallHighCol =
                        side > 0 ? std::array<float, 4>{.26f, .31f, .35f, 1} : std::array<float, 4>{.34f, .40f, .44f, 1};
                    quad(ptM(ixA, iyA, a.z), ptM(ixB, iyB, b.z), ptM(ixB, iyB, midZB), ptM(ixA, iyA, midZA), inN,
                         wallLowCol);
                    quad(ptM(ixA, iyA, midZA), ptM(ixB, iyB, midZB), ptM(ixB, iyB, topZB), ptM(ixA, iyA, topZA), inN,
                         wallHighCol);
                    // Recessed cyan tunnel guide strip mounted on the inner retaining wall
                    const double lxA = a.x + nxA * (side * (innerA - .08)), lyA = a.y + nyA * (side * (innerA - .08));
                    const double lxB = b.x + nxB * (side * (innerB - .08)), lyB = b.y + nyB * (side * (innerB - .08));
                    const double gLoA = a.z + .85, gHiA = (std::min)(topZA - .15, a.z + 1.08);
                    const double gLoB = b.z + .85, gHiB = (std::min)(topZB - .15, b.z + 1.08);
                    if (gHiA > gLoA + .04 && gHiB > gLoB + .04)
                    {
                        const std::array<float, 4> glowCol{.20f, .86f, .94f, 1};
                        quad(ptM(lxA, lyA, gLoA), ptM(lxB, lyB, gLoB), ptM(lxB, lyB, gHiB), ptM(lxA, lyA, gHiA), inN,
                             glowCol);
                    }
                    if (!coveredA || !coveredB)
                    {
                        // Top concrete parapet coping along open-cut ramp mouths only
                        const std::array<float, 4> copingCol{.48f, .54f, .56f, 1};
                        quad(ptM(ixA, iyA, topZA), ptM(oxA, oyA, topZA), ptM(oxB, oyB, topZB), ptM(ixB, iyB, topZB),
                             upN, copingCol);
                        const std::array<float, 4> outerCol{.32f, .37f, .40f, 1};
                        quad(ptM(oxA, oyA, topZA), ptM(oxA, oyA, gZA - .25), ptM(oxB, oyB, gZB - .25),
                             ptM(oxB, oyB, topZB), outN, outerCol);
                        // Seamless ground apron collar extending outward from the parapet wall so the terrain
                        // mesh cutout around open-cut ramp mouths has zero gaps or jagged green triangles.
                        const double curbA = outerA + 1.15 * miterScale[i - 1];
                        const double curbB = outerB + 1.15 * miterScale[i];
                        const double skirtA = outerA + 13.5 * miterScale[i - 1];
                        const double skirtB = outerB + 13.5 * miterScale[i];
                        const double cxA = a.x + nxA * (side * curbA), cyA = a.y + nyA * (side * curbA);
                        const double cxB = b.x + nxB * (side * curbB), cyB = b.y + nyB * (side * curbB);
                        const double sxA = a.x + nxA * (side * skirtA), syA = a.y + nyA * (side * skirtA);
                        const double sxB = b.x + nxB * (side * skirtB), syB = b.y + nyB * (side * skirtB);
                        const std::array<float, 4> curbCol{.40f, .46f, .48f, 1};
                        quad(ptM(oxA, oyA, gZA - .02), ptM(cxA, cyA, gZA - .02), ptM(cxB, cyB, gZB - .02),
                             ptM(oxB, oyB, gZB - .02), upN, curbCol);
                        const auto tc = vertCol.empty() ? std::array<float, 4>{.33f, .64f, .51f, 1.f}
                                                        : vertCol[vertCol.size() / 2];
                        const std::array<float, 4> skirtCol{tc[0], tc[1], tc[2], 1.f};
                        quad(ptM(cxA, cyA, gZA - .04), ptM(sxA, syA, gZA - .14), ptM(sxB, syB, gZB - .14),
                             ptM(cxB, cyB, gZB - .04), upN, skirtCol);
                    }
                }
                if (coveredA && coveredB)
                {
                    // Solid concrete tunnel roof cap + seamless terrain-colored deck sealing the buried
                    // box culvert beneath the intact ground and crossing surface roads.
                    const models::Point upN{0.f, 0.f, 1.f};
                    const double roofZA = (std::min)(gZA - .05, topZA);
                    const double roofZB = (std::min)(gZB - .05, topZB);
                    const auto tc = vertCol.empty()
                                        ? std::array<float, 4>{.33f, .64f, .51f, 1.f}
                                        : vertCol[vertCol.size() / 2];
                    const std::array<float, 4> roofCol{tc[0], tc[1], tc[2], 1.f};
                    const double capA = outerA + 13.5 * miterScale[i - 1];
                    const double capB = outerB + 13.5 * miterScale[i];
                    quad(ptM(a.x + nxA * capA, a.y + nyA * capA, roofZA),
                         ptM(a.x - nxA * capA, a.y - nyA * capA, roofZA),
                         ptM(b.x - nxB * capB, b.y - nyB * capB, roofZB),
                         ptM(b.x + nxB * capB, b.y + nyB * capB, roofZB), upN, roofCol);
                }
                else if (coveredA != coveredB && !(skirts && hasUnderpassAuthored))
                {
                    // Crisp concrete tunnel portal headwall & lintel arch where the open ramp enters the covered tunnel!
                    const double px = coveredB ? b.x : a.x, py = coveredB ? b.y : a.y;
                    const double pnx = coveredB ? nxB : nxA, pny = coveredB ? nyB : nyA;
                    const double pOut = coveredB ? outerB : outerA;
                    const double pIn = coveredB ? innerB : innerA;
                    const double pGround = coveredB ? gZB : gZA;
                    const double pRoad = coveredB ? b.z : a.z;
                    const double lintelTop = pGround + .62;
                    const double lintelBot = pRoad + 3.05;
                    const double segDx = b.x - a.x, segDy = b.y - a.y;
                    const double segLen = (std::max)(.1, std::hypot(segDx, segDy));
                    const double fDir = coveredB ? -1. : 1.;
                    const models::Point faceN{float(fDir * segDx / segLen), float(fDir * segDy / segLen), 0.f};
                    const models::Point upN{0.f, 0.f, 1.f};
                    const double thickX = (segDx / segLen) * (coveredB ? 1.8 : -1.8);
                    const double thickY = (segDy / segLen) * (coveredB ? 1.8 : -1.8);
                    const std::array<float, 4> portalCol{.42f, .47f, .50f, 1};
                    quad(ptM(px + pnx * pOut, py + pny * pOut, lintelBot),
                         ptM(px - pnx * pOut, py - pny * pOut, lintelBot),
                         ptM(px - pnx * pOut, py - pny * pOut, lintelTop),
                         ptM(px + pnx * pOut, py + pny * pOut, lintelTop), faceN, portalCol);
                    const std::array<float, 4> stripCol{.96f, .76f, .24f, 1};
                    quad(ptM(px + pnx * pIn * .85, py + pny * pIn * .85, lintelBot + .10),
                         ptM(px - pnx * pIn * .85, py - pny * pIn * .85, lintelBot + .10),
                         ptM(px - pnx * pIn * .85, py - pny * pIn * .85, lintelBot + .32),
                         ptM(px + pnx * pIn * .85, py + pny * pIn * .85, lintelBot + .32), faceN, stripCol);
                    const std::array<float, 4> capCol{.50f, .56f, .58f, 1};
                    quad(ptM(px + pnx * pOut, py + pny * pOut, lintelTop),
                         ptM(px - pnx * pOut, py - pny * pOut, lintelTop),
                         ptM(px + thickX - pnx * pOut, py + thickY - pny * pOut, lintelTop),
                         ptM(px + thickX + pnx * pOut, py + thickY + pny * pOut, lintelTop), upN, capCol);
                }
                if (skirts && hasFlushDeckModel)
                {
                    continue; // Authored road_collector_4lane_16m owns the underpass/ramp driving surface & markings.
                }
            }
            else if (isElevated || isBridge)
            {
                // Thick 3D concrete box-girder underside, solid lower ramp embankments, 3D side parapet guardrails,
                // ground cast shadow, and twin support piers so +8.4 m viaducts join surface roads seamlessly.
                const double halfA = (wStart * .5 + road.sidewalkMeters) * miterScale[i - 1];
                const double halfB = (wEnd * .5 + road.sidewalkMeters) * miterScale[i];
                const double nxA = miterX[i - 1], nyA = miterY[i - 1];
                const double nxB = miterX[i], nyB = miterY[i];
                const double girderDepth = isElevated ? 1.35 : 1.05;
                const double gZA = groundMetersAt(a.x, a.y, a.z - 8.4);
                const double gZB = groundMetersAt(b.x, b.y, b.z - 8.4);
                const double clearA = a.z - gZA, clearB = b.z - gZB;
                const double midClear = (clearA + clearB) * .5;
                auto ptM = [](double x, double y, double z) {
                    return models::Point{float(x * .5), float(y * .5), float(z * .5)};
                };
                auto quad = [&](models::Point p0, models::Point p1, models::Point p2, models::Point p3,
                                models::Point n, std::array<float, 4> col) {
                    const float e1x = p1.x - p0.x, e1y = p1.y - p0.y, e1z = p1.z - p0.z;
                    const float e2x = p2.x - p0.x, e2y = p2.y - p0.y, e2z = p2.z - p0.z;
                    const float cx = e1y * e2z - e1z * e2y;
                    const float cy = e1z * e2x - e1x * e2z;
                    const float cz = e1x * e2y - e1y * e2x;
                    if (cx * n.x + cy * n.y + cz * n.z >= 0.f)
                    {
                        triangle({p0, p1, p2}, {n, n, n}, col);
                        triangle({p0, p2, p3}, {n, n, n}, col);
                    }
                    else
                    {
                        triangle({p0, p2, p1}, {n, n, n}, col);
                        triangle({p0, p3, p2}, {n, n, n}, col);
                    }
                };
                const bool authoredSpan = skirts && hasElevAuthored && isElevated && midClear > 3.5;
                // 3D Concrete side parapet guardrails rising 0.78m above lower ramp deck (authored Elevated_Parapet_v4 owns viaduct span)
                if (!authoredSpan && (midClear > .25 || isBridge))
                {
                    const double railH = std::clamp(midClear * .65, .28, .78);
                    const double railInA = (wStart * .5 + road.sidewalkMeters - .45) * miterScale[i - 1];
                    const double railInB = (wEnd * .5 + road.sidewalkMeters - .45) * miterScale[i];
                    const models::Point upN{0.f, 0.f, 1.f};
                    for (double side : {-1., 1.})
                    {
                        const models::Point inN{float(-side * nxA), float(-side * nyA), 0.f};
                        const models::Point outN{float(side * nxA), float(side * nyA), 0.f};
                        const double ixA = a.x + nxA * (side * railInA), iyA = a.y + nyA * (side * railInA);
                        const double ixB = b.x + nxB * (side * railInB), iyB = b.y + nyB * (side * railInB);
                        const double oxA = a.x + nxA * (side * halfA), oyA = a.y + nyA * (side * halfA);
                        const double oxB = b.x + nxB * (side * halfB), oyB = b.y + nyB * (side * halfB);
                        const std::array<float, 4> railTop{.54f, .60f, .64f, 1};
                        const auto railSide = side > 0 ? std::array<float, 4>{.42f, .48f, .52f, 1}
                                                       : std::array<float, 4>{.30f, .36f, .40f, 1};
                        quad(ptM(ixA, iyA, a.z + railH), ptM(oxA, oyA, a.z + railH), ptM(oxB, oyB, b.z + railH),
                             ptM(ixB, iyB, b.z + railH), upN, railTop);
                        quad(ptM(ixA, iyA, a.z), ptM(ixB, iyB, b.z), ptM(ixB, iyB, b.z + railH),
                             ptM(ixA, iyA, a.z + railH), inN, railSide);
                        quad(ptM(oxA, oyA, a.z + railH), ptM(oxA, oyA, a.z), ptM(oxB, oyB, b.z),
                             ptM(oxB, oyB, b.z + railH), outN, railSide);
                    }
                }
                if (!authoredSpan)
                {
                    for (double side : {-1., 1.})
                    {
                        const models::Point outN{float(side * nxA), float(side * nyA), 0.f};
                        const double sxA = a.x + nxA * (side * halfA), syA = a.y + nyA * (side * halfA);
                        const double sxB = b.x + nxB * (side * halfB), syB = b.y + nyB * (side * halfB);
                        // Solid ramp embankment walls extend all the way down to ground when clearance < 3.2m;
                        // high viaduct span switches cleanly to a 1.35m deep concrete box girder above piers.
                        const double botZA = clearA < 3.2 ? (gZA - .20) : (std::max)(gZA - .15, a.z - girderDepth);
                        const double botZB = clearB < 3.2 ? (gZB - .20) : (std::max)(gZB - .15, b.z - girderDepth);
                        const auto fasciaCol =
                            side > 0 ? std::array<float, 4>{.34f, .40f, .44f, 1} : std::array<float, 4>{.22f, .26f, .30f, 1};
                        quad(ptM(sxA, syA, a.z), ptM(sxB, syB, b.z), ptM(sxB, syB, botZB), ptM(sxA, syA, botZA), outN,
                             fasciaCol);
                    }
                }
                // Ground-level cast shadow strip + vertical concrete support piers when well above ground.
                if (!authoredSpan && midClear > 2.4)
                {
                    const models::Point upN{0.f, 0.f, 1.f};
                    const std::array<float, 4> shadowCol{.09f, .13f, .14f, 1};
                    const double shA = halfA * .94, shB = halfB * .94;
                    triangle({ptM(a.x + nxA * shA, a.y + nyA * shA, gZA + .04),
                              ptM(a.x - nxA * shA, a.y - nyA * shA, gZA + .04),
                              ptM(b.x + nxB * shB, b.y + nyB * shB, gZB + .04)},
                             {upN, upN, upN}, shadowCol);
                    triangle({ptM(b.x + nxB * shB, b.y + nyB * shB, gZB + .04),
                              ptM(a.x - nxA * shA, a.y - nyA * shA, gZA + .04),
                              ptM(b.x - nxB * shB, b.y - nyB * shB, gZB + .04)},
                             {upN, upN, upN}, shadowCol);
                }
                if (!authoredSpan && isElevated && midClear > 3.2 && (i % 2 == 1))
                {
                    const double mx = (a.x + b.x) * .5, my = (a.y + b.y) * .5;
                    const double deckZ = (a.z + b.z) * .5 - girderDepth + .1;
                    const double footZ = (gZA + gZB) * .5 - .35;
                    bool nearCrossRoad = false;
                    const auto &jList =
                        chunk.contactIntersections.empty() ? chunk.intersections : chunk.contactIntersections;
                    for (const auto &inter : jList)
                    {
                        const auto ic = SurfaceProjection(inter.center, chunk.frame, radius);
                        if (std::hypot(mx - ic.x, my - ic.y) < inter.radiusMeters + 4.5)
                        {
                            nearCrossRoad = true;
                            break;
                        }
                    }
                    if (!nearCrossRoad && deckZ > footZ + 1.0)
                    {
                        // Twin concrete support columns under the viaduct box girder.
                        const double segDx = b.x - a.x, segDy = b.y - a.y;
                        const double segL = (std::max)(.1, std::hypot(segDx, segDy));
                        const double tx = segDx / segL, ty = segDy / segL;
                        const double pnx = -ty, pny = tx;
                        const double colHalf = .85;
                        for (double colOff : {-halfA * .45, halfA * .45})
                        {
                            const double cx = mx + pnx * colOff, cy = my + pny * colOff;
                            const std::array<std::pair<double, double>, 4> cPts = {
                                {{cx - tx * colHalf - pnx * colHalf, cy - ty * colHalf - pny * colHalf},
                                 {cx + tx * colHalf - pnx * colHalf, cy + ty * colHalf - pny * colHalf},
                                 {cx + tx * colHalf + pnx * colHalf, cy + ty * colHalf + pny * colHalf},
                                 {cx - tx * colHalf + pnx * colHalf, cy - ty * colHalf + pny * colHalf}}};
                            for (int f = 0; f < 4; ++f)
                            {
                                const auto &p0 = cPts[size_t(f)];
                                const auto &p1 = cPts[size_t((f + 1) % 4)];
                                const double fx = p1.first - p0.first, fy = p1.second - p0.second;
                                const double fl = (std::max)(.01, std::hypot(fx, fy));
                                const models::Point fn{float(fy / fl), float(-fx / fl), 0.f};
                                const auto colC = (f % 2 == 0) ? std::array<float, 4>{.38f, .44f, .47f, 1}
                                                               : std::array<float, 4>{.26f, .31f, .35f, 1};
                                triangle({ptM(p0.first, p0.second, footZ), ptM(p1.first, p1.second, footZ),
                                          ptM(p1.first, p1.second, deckZ)},
                                         {fn, fn, fn}, colC);
                                triangle({ptM(p0.first, p0.second, footZ), ptM(p1.first, p1.second, deckZ),
                                          ptM(p0.first, p0.second, deckZ)},
                                         {fn, fn, fn}, colC);
                            }
                        }
                    }
                }
                if (skirts && hasFlushDeckModel && isElevated)
                {
                    continue; // Flush road_collector_4lane_16m owns the top asphalt/lane markings.
                }
            }
            // Draw standard centreline & lane markings on urban streets AND regional intercity highways.
            if (road.hasMedian && road.lanes >= 6)
            {
                strip(1.3, 0, .04, {.34f, .40f, .40f, 1});
                strip(.75, 0, .06, {.25f, .44f, .33f, 1});
            }
            else if (road.hasMedian && road.lanes >= 4)
            {
                strip(.12, -.22, .03, {.85f, .73f, .34f, 1});
                strip(.12, .22, .03, {.85f, .73f, .34f, 1});
            }
            else
            {
                strip(.12, 0, .03, {.82f, .71f, .36f, 1});
            }
            if (road.sidewalkMeters < 1.5 && wStart >= 6.)
            {
                // Crisp outer white edge lines for regional highways & bridges.
                taperedStrip(.10, .10, wStart * .5 - .35, wEnd * .5 - .35, .028, {.66f, .72f, .73f, 1});
                taperedStrip(.10, .10, -(wStart * .5 - .35), -(wEnd * .5 - .35), .028, {.66f, .72f, .73f, 1});
            }
            for (unsigned lane = 1; lane < road.lanes; ++lane)
            {
                if (lane * 2 == road.lanes)
                {
                    continue;
                }
                const double frac = double(lane) / double(road.lanes) - .5;
                taperedStrip(.09, .09, wStart * frac, wEnd * frac, .03, {.61f, .68f, .68f, 1});
            }
        }
    }
    // CQ-04B: All planar cross, T, corner, straight, and taper junctions are rendered by authored 3D CQ-04B
    // models in PlanetScene::Draw, and GradeSeparated crossings let the lower/upper road decks span continuously.
    // SurfaceModel only provides rural unpaved roundabout discs and subtle approach neck aprons under roundabouts.
    const bool hasCq04bJunc = models::ModelLibrary::Cq04b("junc_cross_4x4") != nullptr;
    for (const auto &inter : chunk.intersections)
    {
        if (inter.control != world::IntersectionControl::Roundabout || inter.islandRadiusMeters <= 1.)
            continue;
        const auto c = SurfaceProjection(inter.center, chunk.frame, radius);
        // Sit slightly above road deck/markings and tilt along local hillside slope so zero clipping occurs.
        const double cx = c.x / 2., cy = c.y / 2., cz = (c.z + .108) / 2.;
        double dzdx = 0., dzdy = 0.;
        terrainSlopeAt(cx, cy, dzdx, dzdy);
        auto padZ = [&](double px, double py, double lift) {
            return float(cz + dzdx * (px - cx) + dzdy * (py - cy) + lift);
        };
        const models::Point n{0, 0, 1};
        auto disc = [&](double innerR, double outerR, double lift, unsigned segs, std::array<float, 4> col,
                        double rotYaw = 0., models::Surface surf = models::Surface::Default) {
            for (unsigned s = 0; s < segs; ++s)
            {
                const double a0 = rotYaw + double(s) * (6.28318530718 / segs);
                const double a1 = rotYaw + double(s + 1) * (6.28318530718 / segs);
                const double c0 = std::cos(a0), s0 = std::sin(a0), c1 = std::cos(a1), s1 = std::sin(a1);
                const double ox0 = cx + c0 * outerR, oy0 = cy + s0 * outerR;
                const double ox1 = cx + c1 * outerR, oy1 = cy + s1 * outerR;
                models::Point o0{float(ox0), float(oy0), padZ(ox0, oy0, lift)};
                models::Point o1{float(ox1), float(oy1), padZ(ox1, oy1, lift)};
                if (innerR <= .01)
                {
                    models::Point centerPt{float(cx), float(cy), float(cz + lift)};
                    triangle({centerPt, o0, o1}, {n, n, n}, col, surf);
                }
                else
                {
                    const double ix0 = cx + c0 * innerR, iy0 = cy + s0 * innerR;
                    const double ix1 = cx + c1 * innerR, iy1 = cy + s1 * innerR;
                    models::Point i0{float(ix0), float(iy0), padZ(ix0, iy0, lift)};
                    models::Point i1{float(ix1), float(iy1), padZ(ix1, iy1, lift)};
                    triangle({i0, o0, o1}, {n, n, n}, col, surf);
                    triangle({i0, o1, i1}, {n, n, n}, col, surf);
                }
            }
        };
        const double rWorld = inter.radiusMeters * .5;
        const double islW = inter.islandRadiusMeters * .5;
        const bool isRuralTurnout = inter.id.find("hwy.inter.") != std::string::npos;
        const std::array<float, 4> padCol =
            isRuralTurnout ? std::array<float, 4>{.49f, .42f, .33f, 1}
                           : std::array<float, 4>{.16f, .2f, .23f, 1};
        const models::Surface padSurf =
            isRuralTurnout ? models::Surface::TerrainSoilDirt : models::Surface::Default;
        disc(rWorld * .65, rWorld + .65, -.053, 48, padCol, 0., padSurf);
        // Fill the gap between the road's square end and the circular edge under both modules.
        for (const auto &road : chunk.roads)
        {
            if (road.points.size() < 2 || (road.kind != world::StreetKind::Surface &&
                road.kind != world::StreetKind::RingRoad && road.kind != world::StreetKind::Taper))
            {
                continue;
            }
            for (bool start : {true, false})
            {
                const auto a = SurfaceProjection(start ? road.points.front() : road.points.back(), chunk.frame, radius);
                const auto b = SurfaceProjection(road.points[start ? 1 : road.points.size() - 2], chunk.frame, radius);
                const double ax = a.x * .5, ay = a.y * .5;
                const double endRadius = std::hypot(ax - cx, ay - cy);
                const double length = std::hypot(b.x - a.x, b.y - a.y);
                if (std::abs(endRadius - rWorld) > 2.2 || length < .1)
                    continue;
                const double dx = (b.x - a.x) / length, dy = (b.y - a.y) / length;
                if (dx * (ax - cx) + dy * (ay - cy) < rWorld * .75)
                    continue;
                const double width = start && road.startWidthMeters > 0 ? road.startWidthMeters : road.widthMeters;
                const double halfWidth = width * .25;
                const double neck = (std::min)(halfWidth, rWorld * .58);
                const double overlap = endRadius - std::sqrt(rWorld * rWorld - neck * neck) + .52;
                auto vertex = [&](double advance, double side, bool ring) {
                    const double x = ax + advance * dx - side * dy, y = ay + advance * dy + side * dx;
                    const float z = ring ? padZ(x, y, -.054)
                                         : float(a.z * .5 + advance * (b.z - a.z) / length - .004);
                    return models::Point{float(x), float(y), z};
                };
                const auto q0 = vertex(-overlap, -neck, true), q1 = vertex(.28, -halfWidth, false);
                const auto q2 = vertex(.28, halfWidth, false), q3 = vertex(-overlap, neck, true);
                triangle({q0, q1, q2}, {n, n, n}, padCol, padSurf);
                triangle({q0, q2, q3}, {n, n, n}, padCol, padSurf);
            }
        }
        if (!hasCq04bJunc || isRuralTurnout)
        {
            disc(islW, rWorld, -.052, 48, padCol, 0., padSurf);
            disc(0., islW, -.016, 32,
                 isRuralTurnout ? std::array<float, 4>{.34f, .42f, .29f, 1}
                                : std::array<float, 4>{.24f, .44f, .33f, 1},
                 0., isRuralTurnout ? models::Surface::TerrainGrass : models::Surface::Default);
        }
    }
    model->count = std::uint32_t(model->parts.size());
    return model;
}
void DrawSurfaceModel(const models::Model &model, const world::TangentFrame &frame,
                      const world::SurfaceSession &session, float lower = 0)
{
    const auto &origin = session.Origin();
    auto p = SurfaceProjection(frame.origin, origin, session.Planet().radiusMeters);
    auto x = world::SurfaceGeometry::TransformDirection({1, 0, 0}, frame, origin);
    auto y = world::SurfaceGeometry::TransformDirection({0, 1, 0}, frame, origin);
    auto z = world::SurfaceGeometry::TransformDirection({0, 0, 1}, frame, origin);
    models::Transform3D transform;
    transform.yaw = float(std::atan2(x.y, x.x));
    transform.pitch = float(std::asin(std::clamp(-x.z, -1., 1.)));
    transform.roll = float(std::atan2(y.z, z.z));
    transform.position.z = float(p.z / 2) + lower;
    float px = float(p.x / 2), py = float(p.y / 2);
    Drawing::DrawModel3D(model, Drawing::WorldToScreen(px, py), {1, 1, 1}, transform, (px + py) * 36, {});
}
const models::Model &StructureModel(world::ContentForm form, std::uint16_t variant,
                                    const std::string &assetName)
{
    using F = world::ContentForm;
    using B = models::BuildingType;
    using S = models::SceneryType;
    auto &library = models::ModelLibrary::Get();
    switch (form)
    {
    case F::Building:
        return library.buildings.at(variant);
    case F::MeasuredBuilding:
        return models::ModelLibrary::MeasuredBuilding(
            models::MeasuredBuildingType(variant % unsigned(models::MeasuredBuildingType::Count)));
    case F::Scenery:
        return models::ModelLibrary::Scenery(S(variant));
    case F::Console:
        return library.console;
    case F::Breaker:
        return library.breaker;
    case F::Beacon:
        return library.beacon;
    case F::TransitMesh:
        return models::ModelLibrary::Transit(assetName);
    case F::Aircraft:
        return models::ModelLibrary::Aircraft(models::AircraftType(variant / 2), variant % 2 != 0);
    case F::Generator:
        return library.generator;
    case F::Table:
        return library.table;
    case F::Lantern:
        return library.lantern;
    case F::Salvage:
        return library.salvage;
    case F::Reeds:
        return library.reeds;
    case F::Rock:
        return library.rock;
    case F::Vehicle:
        return library.vehicles.at(variant).body;
    case F::Habitat:
        return library.buildings[size_t(B::Habitat)];
    case F::Terrace:
        return library.buildings[size_t(B::Terraced)];
    case F::Workshop:
        return library.buildings[size_t(B::Workshop)];
    case F::Dome:
        return library.buildings[size_t(B::Dome)];
    case F::Spire:
        return library.buildings[size_t(B::SpireHelix)];
    case F::TwinBridge:
        return library.buildings[size_t(B::TwinBridge)];
    case F::Arcology:
        return library.buildings[size_t(B::ArcologyTerrace)];
    case F::Transit:
        return library.buildings[size_t(B::TransitAtrium)];
    case F::Courtyard:
        return library.buildings[size_t(B::CourtyardHabitat)];
    case F::Cargo:
        return models::ModelLibrary::Scenery(S::CargoContainer);
    case F::Relay:
        return models::ModelLibrary::Scenery(S::CommRelay);
    case F::Solar:
        return models::ModelLibrary::Scenery(S::SolarArray);
    case F::WaterTank:
        return models::ModelLibrary::Scenery(S::WaterTank);
    case F::Conveyor:
        return models::ModelLibrary::Scenery(S::MiningConveyor);
    case F::Monolith:
        return models::ModelLibrary::Scenery(S::ObserverMonolith);
    case F::Arch:
        return models::ModelLibrary::Scenery(S::FracturedArch);
    default:
        return models::ModelLibrary::Scenery(S::FieldShelter);
    }
}
struct ScreenFrustum
{
    Vector2 minPt, maxPt;
    static ScreenFrustum Current()
    {
        return {WorldCamera::FromViewport({0, 0}),
                WorldCamera::FromViewport({WorldCamera::LogicalWidth(), float(kCanvasHeight)})};
    }
    bool Visible(Vector2 screen, float padLeft, float padRight, float padUp, float padDown) const
    {
        return screen.x + padRight >= minPt.x && screen.x - padLeft <= maxPt.x &&
               screen.y + padDown >= minPt.y && screen.y - padUp <= maxPt.y;
    }
};
const models::Model &ResolveSurfaceStructureModel(const world::SurfaceStructure &structure,
                                                  const std::string &planetId)
{
    using F = world::ContentForm;
    using U = world::ContentUse;
    const auto h = std::hash<std::string>{}(structure.id);
    if (structure.regionId == "halo_07")
    {
        if (structure.id == "building_0" || structure.id.find("building_0") != std::string::npos)
        {
            if (const auto *m = models::ModelLibrary::ColonyV4("Halo_PlayerHome_v4"))
            {
                return *m;
            }
        }
        else if (structure.id == "building_1" || structure.id.find("building_1") != std::string::npos)
        {
            if (const auto *m = models::ModelLibrary::ColonyV4("Halo_Observatory_v4"))
            {
                return *m;
            }
        }
    }
    if (structure.form == F::Rock)
    {
        const char *rockName = planetId == "seira" ? "prop_rock_seira_v4"
                               : planetId == "nereus" ? "prop_rock_nereus_v4"
                               : planetId == "arka" ? "prop_rock_arka_v4"
                               : planetId == "orren" ? "prop_rock_orren_v4" : "prop_rock_erma_v4";
        if (const auto *m = models::ModelLibrary::ColonyV4(rockName))
        {
            return *m;
        }
    }
    if (structure.form == F::Scenery && structure.variant == unsigned(models::SceneryType::SailTree))
    {
        const char *treeName = planetId == "seira" ? "prop_plant_seira_v4"
                               : planetId == "nereus" ? "prop_plant_nereus_v4"
                               : planetId == "arka" ? "prop_tree_arka_v4"
                               : planetId == "orren" ? "prop_tree_orren_v4" : "prop_tree_erma_v4";
        if (const auto *m = models::ModelLibrary::ColonyV4(treeName))
        {
            return *m;
        }
    }
    if (structure.form == F::Table)
    {
        if (const auto *m = models::ModelLibrary::ColonyV4("prop_table_v4"))
        {
            return *m;
        }
    }
    if (structure.form == F::Relay)
    {
        if (const auto *m = models::ModelLibrary::ColonyV4("Frontier_RelayTower_v4"))
        {
            return *m;
        }
    }
    if (structure.form == F::Scenery &&
        structure.variant == std::uint16_t(models::SceneryType::LandingPad))
    {
        if (const auto *m = models::ModelLibrary::ColonyV4("Public_AircraftPad_v4"))
        {
            return *m;
        }
    }
    if (structure.regionId == "frontier")
    {
        if (structure.id.find("convoy_cover") != std::string::npos)
        {
            if (const auto *m = models::ModelLibrary::ColonyV4("prop_field_barricade_v4"))
            {
                return *m;
            }
        }
        if (structure.form == F::Rock)
        {
            static constexpr const char *kRubble[] = {"Frontier_RubblePile_v4_MixedStone",
                                                      "Frontier_RubblePile_v4_ExcavatedMound",
                                                      "Frontier_RubblePile_v4_ScatteredCut"};
            if (const auto *m = models::ModelLibrary::ColonyV4(kRubble[h % 3]))
            {
                return *m;
            }
        }
        if ((structure.form == F::Cargo || structure.form == F::Shelter) && (h % 2 == 0))
        {
            const char *frameId = ((h / 2) % 2 == 0) ? "Frontier_ConstructionFrame_v4_8x8"
                                                     : "Frontier_ConstructionFrame_v4_12x10";
            if (const auto *m = models::ModelLibrary::ColonyV4(frameId))
            {
                return *m;
            }
        }
    }
    // Mix newly delivered ColonyV4 urban building archetypes into procedural colony blocks.
    const bool genericUrbanBuilding =
        structure.form == F::Habitat || structure.form == F::Terrace || structure.form == F::Courtyard ||
        structure.form == F::Workshop || structure.form == F::Dome || structure.form == F::Transit ||
        structure.form == F::Spire;
    if (genericUrbanBuilding && (h % 3 != 0))
    {
        const char *pick = nullptr;
        switch (structure.use)
        {
        case U::Housing: {
            static constexpr const char *kRes[] = {"Colony_MidRise_Res_A_v4", "Colony_MidRise_Res_B_v4",
                                                   "Colony_MidRise_Res_C_v4"};
            pick = kRes[(h / 3) % 3];
            break;
        }
        case U::Services: {
            pick = ((h / 3) % 2 == 0) ? "Colony_MarketArcade_v4" : "Colony_KioskStrip_v4";
            break;
        }
        case U::Industry:
        case U::Mining: {
            pick = ((h / 3) % 2 == 0) ? "Colony_AtmoRefinery_v4" : "Colony_Substation_v4";
            break;
        }
        case U::Administration: {
            pick = ((h / 3) % 2 == 0) ? "Security_Precinct_v4" : "Spaceport_ControlTower_v4";
            break;
        }
        case U::Expedition:
        case U::Salvage:
        case U::Archaeology: {
            static constexpr const char *kExp[] = {"Spaceport_Hangar_v4", "Frontier_Bunker_v4",
                                                   "Frontier_RelayTower_v4"};
            pick = kExp[(h / 3) % 3];
            break;
        }
        default:
            break;
        }
        if (pick)
        {
            if (const auto *m = models::ModelLibrary::ColonyV4(pick))
            {
                return *m;
            }
        }
    }
    return StructureModel(structure.form, structure.variant, structure.assetName);
}

void DrawSurfaceStructure(const world::SurfaceStructure &structure, const world::SurfaceSession &session,
                          const ScreenFrustum &frustum, Vector2 playerScreen)
{
    const auto &origin = session.Origin();
    const auto p = SurfaceProjection(structure.frame.origin, origin, session.Planet().radiusMeters);
    const float px = float(p.x / 2), py = float(p.y / 2);
    const auto screen = Drawing::WorldToScreen(px, py, float(p.z / 2) * WorldCamera::IsoZScale());
    const float padH = float((structure.sizeMeters.x + structure.sizeMeters.y) * 11. + structure.sizeMeters.z * 10.) + 96.f;
    const float padUp = float(structure.sizeMeters.z * 24. + (structure.sizeMeters.x + structure.sizeMeters.y) * 6.) + 96.f;
    const float padDown =
        float((structure.sizeMeters.x + structure.sizeMeters.y) * 6. + structure.sizeMeters.z * 12. +
              structure.foundationMeters * 24.) +
        96.f;
    if (!frustum.Visible(screen, padH, padH, padUp, padDown))
    {
        return;
    }
    const auto &model = ResolveSurfaceStructureModel(structure, session.Planet().id);
    if (!model.resourceId)
    {
        return;
    }
    const auto &asset = models::ResourceAssets::Get(model.resourceId);
    if (asset.maximum.x <= asset.minimum.x || asset.maximum.y <= asset.minimum.y ||
        asset.maximum.z <= asset.minimum.z)
    {
        return;
    }
    // Prototype only: production parcels need native-sized buildings/modules
    // (Resource/RENDER_RESOURCE_REQUEST.md).
    models::Point scale = {float(structure.sizeMeters.x / 2 / (asset.maximum.x - asset.minimum.x)),
                           float(structure.sizeMeters.y / 2 / (asset.maximum.y - asset.minimum.y)),
                           float(structure.sizeMeters.z / 2 / (asset.maximum.z - asset.minimum.z))};
    if (structure.form == world::ContentForm::Rock)
    {
        // Keep natural boulder proportions without extreme non-uniform UV/mesh stretching.
        const float avgS = (scale.x + scale.y + scale.z) / 3.f;
        scale.x = std::clamp(scale.x, avgS * 0.72f, avgS * 1.28f);
        scale.y = std::clamp(scale.y, avgS * 0.72f, avgS * 1.28f);
        scale.z = std::clamp(scale.z, avgS * 0.65f, avgS * 1.22f);
    }
    auto x = world::SurfaceGeometry::TransformDirection({std::cos(structure.yaw), std::sin(structure.yaw), 0},
                                                        structure.frame, origin);
    auto y = world::SurfaceGeometry::TransformDirection(
        {-std::sin(structure.yaw), std::cos(structure.yaw), 0}, structure.frame, origin);
    auto z = world::SurfaceGeometry::TransformDirection({0, 0, 1}, structure.frame, origin);
    models::Transform3D transform;
    transform.yaw = float(std::atan2(x.y, x.x));
    transform.pitch = float(std::asin(std::clamp(-x.z, -1., 1.)));
    transform.roll = float(std::atan2(y.z, z.z));
    // Resource pivots differ: centre the real mesh bounds on the same rectangle used by collision.
    const double baseLift = structure.BaseClearanceMeters();
    auto offset = transform.Apply({-(asset.minimum.x + asset.maximum.x) * .5f * scale.x,
                                   -(asset.minimum.y + asset.maximum.y) * .5f * scale.y,
                                   -asset.minimum.z * scale.z + float(baseLift / 2)});
    transform.position = {offset.x, offset.y, offset.z + float(p.z / 2)};
    models::Palette palette;
    palette.body = {.28f + float(structure.appearance % 5) * .035f,
                    .38f + float((structure.appearance >> 4) % 4) * .025f, .44f, 1};
    palette.accent = {.35f, .63f, .68f, 1};
    palette.emission = {.25f, .78f, .87f, 1};
    if (structure.palette)
    {
        palette.body = structure.palette->body;
        palette.accent = structure.palette->accent;
        palette.emission = structure.palette->emission;
    }
    if (structure.regionId == "frontier" && structure.form == world::ContentForm::Vehicle &&
        GameLevels::Chapter().GetState().vehicleRepaired)
    {
        palette.body = {.42f, .65f, .65f, 1};
    }
    const bool isLandingPad = structure.form == world::ContentForm::Scenery &&
                              structure.variant == unsigned(models::SceneryType::LandingPad);
    const float isoZ = WorldCamera::IsoZScale();
    const double playerAlt = session.Pose().origin.altitudeMeters;
    const double structBaseAlt = structure.frame.origin.altitudeMeters;
    const double structTopAlt = structBaseAlt + structure.sizeMeters.z;
    const bool playerAboveRoof = playerAlt > structTopAlt + 1.0;
    float width = float((structure.sizeMeters.x + structure.sizeMeters.y) * 9);
    float fadeAlpha = 1.f;
    // Unified Z-above fade: whenever a structure sits above the player's current elevation (e.g. inside an
    // underpass or ramp below street level), smoothly dither-fade it like normal building occlusion while
    // compensating for the isometric Z projection shift.
    if (!isLandingPad && structBaseAlt > playerAlt + 1.2)
    {
        const double halfDiag = std::hypot(structure.sizeMeters.x, structure.sizeMeters.y) * .5;
        const double distM = world::SurfaceGeometry::Distance(session.Planet().radiusMeters, session.Pose().origin,
                                                              structure.frame.origin);
        const float zShiftPx = float((structBaseAlt - playerAlt) * .5) * isoZ;
        const float effectiveBaseY = screen.y + zShiftPx;
        const float heightPx = float(structure.sizeMeters.z * .5) * isoZ;
        const bool blocksUnderpassView =
            distM < 28.0 + halfDiag ||
            (effectiveBaseY > playerScreen.y - 36.f && playerScreen.y > screen.y - heightPx - 28.f &&
             std::fabs(screen.x - playerScreen.x) < width * 1.45f + 120.f);
        if (blocksUnderpassView)
        {
            const float depthFactor = Game::Clamp(float((structBaseAlt - playerAlt - 1.2) / 2.2), 0.f, 1.f);
            const float blend = (std::max)(Game::Get().GetState().underpassBlend, depthFactor);
            const float targetAlpha = distM < 18.0 + halfDiag * .5 ? .14f : .24f;
            fadeAlpha = 1.f + (targetAlpha - 1.f) * blend;
        }
    }
    auto occludes = [&](Vector2 focus) {
        return screen.y > focus.y - 12 && focus.y > screen.y - float(structure.sizeMeters.z * .5) * isoZ - 20 &&
               std::fabs(screen.x - focus.x) < width;
    };
    bool shouldFade = !isLandingPad && !playerAboveRoof && occludes(playerScreen);
    if (!shouldFade && !isLandingPad && !playerAboveRoof && structure.regionId == "frontier")
    {
        const auto &ch = GameLevels::Chapter();
        const auto &cs = ch.GetState();
        if (cs.generated)
        {
            if (auto kp = ch.Surface().Project(cs.kain.position))
            {
                const float kz = float(session.Local(ch.Surface().Point(cs.kain.position)).z / 2.);
                shouldFade = occludes(Drawing::WorldToScreen(kp->x, kp->y, kz * isoZ));
            }
        }
    }
    if (!shouldFade && !isLandingPad && !playerAboveRoof)
    {
        if (const auto *party = Game::Get().SurfaceParty())
        {
            for (const auto &member : party->State().members)
            {
                if (member.joined && member.place != CompanionPlace::Mine && member.combat.health > 0)
                {
                    const auto mp = SurfaceProjection(member.position, origin, session.Planet().radiusMeters);
                    const auto ms = Drawing::WorldToScreen(float(mp.x / 2), float(mp.y / 2),
                                                           float(mp.z / 2) * isoZ);
                    if (occludes(ms))
                    {
                        shouldFade = true;
                        break;
                    }
                }
            }
        }
    }
    if (shouldFade)
    {
        fadeAlpha = (std::min)(fadeAlpha, .28f);
    }
    if (fadeAlpha < .99f)
    {
        palette.body[3] = palette.accent[3] = palette.emission[3] = fadeAlpha;
    }
    const auto baseScreen = Drawing::WorldToScreen(px, py);
    if (structure.foundationMeters > .05 && structure.FoundationTopMeters() > 0.)
    {
        auto foundation = transform;
        foundation.position = {0, 0, float(p.z / 2)};
        auto shift = foundation.Apply({-float(structure.sizeMeters.x / 4), -float(structure.sizeMeters.y / 4),
                                       -float(structure.foundationMeters / 2)});
        foundation.position = shift;
        Drawing::DrawModel3D(models::ModelLibrary::Get().box, baseScreen,
                             {float(structure.sizeMeters.x / 2), float(structure.sizeMeters.y / 2),
                              float((structure.foundationMeters + structure.FoundationTopMeters()) / 2)},
                             foundation, (px + py) * 36, palette, nullptr, float(p.z / 2));
    }
    Drawing::DrawModel3D(model, baseScreen, scale, transform, (px + py) * 36, palette, nullptr, float(p.z / 2));
    if (isLandingPad)
    {
        const float half = float((std::max)(structure.sizeMeters.x, structure.sizeMeters.y) * .225);
        const float c = std::cos(transform.yaw), s = std::sin(transform.yaw);
        const auto &beacon = models::ModelLibrary::Scenery(models::SceneryType::AirfieldBeacon);
        for (float sx : {-1.f, 1.f})
        {
            for (float sy : {-1.f, 1.f})
            {
                const Vector2 corner{px + c * (sx * half) - s * (sy * half),
                                     py + s * (sx * half) + c * (sy * half)};
                Drawing::DrawProp(beacon, corner, {.85f, .85f, .85f}, {}, transform.yaw, float(p.z / 2));
            }
        }
        Drawing::AddPointLight({px, py}, float(p.z / 2) + 1.4f, 7.5f, {.28f, .88f, 1.f}, .95f);
        if (!Game::Get().GetState().aircraft.mounted &&
            world::SurfaceGeometry::Distance(session.Planet().radiusMeters, session.Pose().origin,
                                             structure.frame.origin) < 28.)
        {
            Drawing::DrawInteractionMarker({px, py}, "공용 비행체 탑승 구역", {.32f, .92f, 1.f});
        }
    }
}
void DrawPlanetTraffic(const world::SurfaceSession &session)
{
    const auto traffic = Game::Get().SurfaceTraffic();
    if (!traffic)
    {
        return;
    }
    const auto frustum = ScreenFrustum::Current();
    const auto &state = Game::Get().GetState();
    struct TrafficAltTrack
    {
        double alt = 0.;
        double lastTime = -10.;
    };
    static std::unordered_map<std::uint64_t, TrafficAltTrack> smoothedGroundAlt;
    const double nowTime = double(state.animationTimeSeconds);
    if (smoothedGroundAlt.size() > 256)
    {
        for (auto it = smoothedGroundAlt.begin(); it != smoothedGroundAlt.end();)
        {
            if (std::abs(nowTime - it->second.lastTime) > 2.0)
            {
                it = smoothedGroundAlt.erase(it);
            }
            else
            {
                ++it;
            }
        }
    }
    for (const auto &actor : traffic->State().actors)
    {
        if (actor.city >= 0 || traffic->Outside(actor, state, session, 80))
        {
            continue;
        }
        auto ground = actor.position;
        ground.altitudeMeters -= actor.altitudeMeters;
        if (!actor.airborne)
        {
            const double targetAlt = session.Stream().Contact(ground).heightMeters;
            auto &entry = smoothedGroundAlt[actor.id];
            const double dtAlt = (entry.lastTime >= 0.) ? std::clamp(nowTime - entry.lastTime, 0., 0.1) : 0.;
            if (entry.lastTime < 0. || std::abs(entry.alt - targetAlt) > 2.5)
            {
                entry.alt = targetAlt;
            }
            else if (dtAlt > 0.)
            {
                const double alpha = 1. - std::exp(-14. * dtAlt);
                entry.alt += (targetAlt - entry.alt) * alpha;
            }
            entry.lastTime = nowTime;
            ground.altitudeMeters = entry.alt;
        }
        const auto local = session.Local(ground);
        const float height = float(local.z / 2);
        const Vector2 position{float(local.x / 2), float(local.y / 2)};
        const auto scr = Drawing::WorldToScreen(
            position.x, position.y, (height + float(actor.altitudeMeters / 2)) * WorldCamera::IsoZScale());
        const float pad = actor.airborne ? 320.f : 220.f;
        if (!frustum.Visible(scr, pad, pad, pad, pad + float(actor.altitudeMeters * 22.)))
        {
            continue;
        }
        const float yaw =
            float(std::atan2(world::SurfaceGeometry::Dot(actor.heading, session.Origin().forward),
                             world::SurfaceGeometry::Dot(actor.heading, session.Origin().right)));
        renderqueue::PushMatrix();
        renderqueue::Translate(0, -height * WorldCamera::IsoZScale(), height * (1296.f / 44));
        if (actor.airborne)
        {
            Drawing::DrawWorldAircraft(
                position, float(actor.altitudeMeters / 2),
                models::AircraftType((actor.id / 2) % size_t(models::AircraftType::Count)), actor.id % 2 != 0,
                yaw, actor.bank, actor.health <= 0,
                VehicleWreck::Opacity(actor.wreckSeconds, actor.altitudeMeters == 0));
        }
        else
        {
            models::Palette palette;
            palette.body = {.25f + float(actor.id % 4) * .1f, .4f, .55f, 1};
            if (actor.health <= 0)
            {
                palette = VehicleWreck::Appearance(VehicleWreck::Opacity(actor.wreckSeconds, true));
            }
            Drawing::DrawWorldVehicle(position, 0.f, 1, models::VehicleType(actor.id % 4), palette,
                                      float(actor.speedMeters / 20), yaw, actor.health <= 0, false, 0,
                                      actor.pitch, actor.bank);
        }
        renderqueue::PopMatrix();
    }
}
void DrawPlanetCommunity(const world::SurfaceSession &session)
{
    const auto *community = Game::Get().SurfaceCommunity();
    if (!community)
    {
        return;
    }
    const auto frustum = ScreenFrustum::Current();
    const auto &hero = session.Pose().origin;
    const double communityMaxDist = Game::Get().GetState().aircraft.mounted ? 260. : 120.;
    auto withinDrawRange = [&](const world::SurfacePoint &point) {
        return world::SurfaceGeometry::Distance(session.Planet().radiusMeters, hero, point) < communityMaxDist;
    };
    static constexpr models::CharacterType types[] = {
        models::CharacterType::Engineer, models::CharacterType::Miner, models::CharacterType::Medic,
        models::CharacterType::Researcher};
    size_t drawn = 0;
    int ambientBubblesDrawn = 0;
    for (const auto &site : community->State().sites)
    {
        for (const auto &person : site.residents)
        {
            if (!withinDrawRange(person.position) || (person.health <= 0 && person.corpseSeconds >= 30) ||
                drawn >= PlanetCommunity::ActiveLimit)
            {
                continue;
            }
            ++drawn;
            const auto p = session.Local(person.position);
            const Vector2 position{float(p.x / 2), float(p.y / 2)};
            const float height = float(p.z / 2);
            if (!frustum.Visible(Drawing::WorldToScreen(position.x, position.y, height * WorldCamera::IsoZScale()), 160,
                                 160, 200, 140))
            {
                continue;
            }
            const float yaw =
                float(std::atan2(world::SurfaceGeometry::Dot(person.heading, session.Origin().forward),
                                 world::SurfaceGeometry::Dot(person.heading, session.Origin().right)));
            renderqueue::PushMatrix();
            renderqueue::Translate(0, -height * WorldCamera::IsoZScale(), height * (1296.f / 44));
            const ColorRGBA coat = person.hitFlash > 0
                                       ? ColorRGBA(1, .3f, .25f)
                                       : person.hostile
                                             ? ColorRGBA(.86f, .24f, .16f)
                                             : ColorRGBA(.3f + float(person.appearance % 5) * .08f, .5f, .6f);
            Drawing::DrawPerson(
                position, coat, false, person.hostile ? models::CharacterType::HeavyCombat
                                                     : types[(person.appearance >> 16) % std::size(types)],
                person.speed > .1f, yaw, models::Gender(person.appearance % 2),
                models::HairStyle((person.appearance >> 8) % size_t(models::HairStyle::Count)), person.hostile,
                0, person.health <= 0, person.speed / 2, -1, &person.motion, nullptr, 0,
                AppearanceSeed(person.id), &person.impact);
            if (ambientBubblesDrawn < 2 && person.health > 0 && person.speechTimer > 0.f &&
                !person.ambientLine.empty() && !Dialogue::Active() &&
                world::SurfaceGeometry::Distance(session.Planet().radiusMeters, hero, person.position) < 16.0)
            {
                const auto tip = Drawing::WorldToScreen(position.x, position.y, 44.f);
                Drawing::DrawLabel(tip.x - 74.f, tip.y - 16.f, person.ambientLine, {.84f, .94f, .96f, .88f});
                ++ambientBubblesDrawn;
            }
            renderqueue::PopMatrix();
        }
        auto terminal = [&](const world::SurfacePoint &point, const char *label, bool mark) {
            if (!withinDrawRange(point))
            {
                return;
            }
            const auto p = session.Local(point);
            const Vector2 position{float(p.x / 2), float(p.y / 2)};
            const float height = float(p.z / 2);
            renderqueue::PushMatrix();
            renderqueue::Translate(0, -height * WorldCamera::IsoZScale(), height * (1296.f / 44));
            models::Palette palette;
            palette.emission = {.25f, .85f, .9f, 1};
            Drawing::DrawProp(models::ModelLibrary::Scenery(models::SceneryType::Wayfinding), position,
                              {1, 1, 1}, palette);
            if (mark)
            {
                Drawing::DrawInteractionMarker(position, label, {1, .8f, .35f});
            }
            renderqueue::PopMatrix();
        };
        const auto *planetPtr = session.Stream().Snapshot() ? session.Stream().Snapshot()->planet.get() : nullptr;
        terminal(site.contact, site.task == 2 ? "현장 기록 제출" : "선택 의뢰",
                 site.task != 1 && site.task != 3);
        terminal(site.target, PlanetCommunity::ZoneTaskName(site, planetPtr), site.task == 1);
    }
    for (const auto &drv : community->TransientDrivers())
    {
        if (!withinDrawRange(drv.position) || (drv.health <= 0 && drv.corpseSeconds >= 25.f))
        {
            continue;
        }
        const auto p = session.Local(drv.position);
        const Vector2 position{float(p.x / 2), float(p.y / 2)};
        const float height = float(p.z / 2);
        if (!frustum.Visible(Drawing::WorldToScreen(position.x, position.y, height * WorldCamera::IsoZScale()), 160,
                             160, 200, 140))
        {
            continue;
        }
        const float yaw =
            float(std::atan2(world::SurfaceGeometry::Dot(drv.heading, session.Origin().forward),
                             world::SurfaceGeometry::Dot(drv.heading, session.Origin().right)));
        renderqueue::PushMatrix();
        renderqueue::Translate(0, -height * WorldCamera::IsoZScale(), height * (1296.f / 44));
        const bool armed = drv.reaction == EjectedDriver::Reaction::ArmedRetaliate;
        const bool melee = drv.reaction == EjectedDriver::Reaction::MeleeRetaliate;
        const ColorRGBA coat = drv.hitFlash > 0.f ? ColorRGBA(1.f, .3f, .25f)
                               : armed            ? ColorRGBA(.78f, .30f, .20f)
                               : melee            ? ColorRGBA(.78f, .52f, .22f)
                                                  : ColorRGBA(.36f + float(drv.appearance % 4) * .08f, .52f, .64f);
        Drawing::DrawPerson(position, coat, false,
                            drv.armedOutfit ? models::CharacterType::HeavyCombat : types[drv.appearance % std::size(types)],
                            drv.speed > .1f, yaw, models::Gender(drv.appearance % 2),
                            models::HairStyle((drv.appearance >> 8) % size_t(models::HairStyle::Count)), armed,
                            drv.muzzleFlash, drv.health <= 0, drv.speed / 2.f, -1.f, &drv.motion, nullptr,
                            drv.meleeSeconds, AppearanceSeed("ejected-driver", drv.id), &drv.impact);
        renderqueue::PopMatrix();
    }
    // CQ-04 C2: Render visible doorway markers and color-coded facility signs on all nearby enterable
    // urban facilities (within 46m) so players can identify Market / Clinic / Workshop / CivicHall at a glance.
    const auto snapshot = session.Stream().Snapshot();
    if (snapshot && snapshot->planet)
    {
        const double planetR = session.Planet().radiusMeters;
        size_t facilityBadges = 0;
        for (const auto *item : session.NearbyStructures())
        {
            if (!item || facilityBadges >= 18)
            {
                continue;
            }
            const auto kind = Game::EnterableUrbanFacility(*item, snapshot->planet.get());
            if (kind == UrbanFacilityKind::None)
            {
                continue;
            }
            const auto doorPt = Game::FacilityDoorPoint(*item, planetR);
            const double dist = world::SurfaceGeometry::Distance(planetR, hero, doorPt);
            if (dist > 46.)
            {
                continue;
            }
            const auto p = session.Local(doorPt);
            const Vector2 position{float(p.x / 2), float(p.y / 2)};
            const float height = float(p.z / 2);
            if (!frustum.Visible(Drawing::WorldToScreen(position.x, position.y, height * WorldCamera::IsoZScale()), 180,
                                 180, 220, 140))
            {
                continue;
            }
            const ColorRGBA badgeCol = kind == UrbanFacilityKind::Market    ? ColorRGBA(.28f, .94f, .64f)
                                       : kind == UrbanFacilityKind::Clinic  ? ColorRGBA(.32f, .94f, 1.f)
                                       : kind == UrbanFacilityKind::Workshop ? ColorRGBA(1.f, .70f, .24f)
                                                                            : ColorRGBA(.62f, .80f, 1.f);
            renderqueue::PushMatrix();
            renderqueue::Translate(0, -height * WorldCamera::IsoZScale(), height * (1296.f / 44));
            Drawing::DrawGlow(Drawing::WorldToScreen(position.x, position.y, 12), 20, badgeCol);
            Drawing::DrawInteractionMarker(position,
                                           dist < 14. ? Game::FacilityKindName(kind) : Game::FacilityShortLabel(kind),
                                           badgeCol);
            renderqueue::PopMatrix();
            ++facilityBadges;
        }
    }
}
void DrawSurfaceCities(const world::SurfaceSession &session)
{
    auto cities = Game::Get().SurfaceCities();
    if (!cities)
    {
        return;
    }
    const auto frustum = ScreenFrustum::Current();
    const auto &state = Game::Get().GetState();
    const auto planSnap = session.Stream().Snapshot();
    const auto *planetPtr = planSnap ? planSnap->planet.get() : nullptr;
    auto place = [&](int city, Vector2 legacy) -> std::optional<world::Vector3d> {
        if (cities->Status(city).band != CitySimulationBand::Detailed)
        {
            return std::nullopt;
        }
        if (city > 0 && planetPtr && planetPtr->cityCores)
        {
            if (const auto *core = planetPtr->cityCores->Find(Overworld::Cities()[size_t(city)].id);
                core && core->lots.empty() && core->roads.empty())
            {
                return std::nullopt;
            }
        }
        const double cityDrawDist = state.aircraft.mounted ? 260. : 100.;
        auto point = cities->Point(session, city, legacy);
        if (!point || world::SurfaceGeometry::Distance(session.Planet().radiusMeters, *point,
                                                       session.Pose().origin) > cityDrawDist)
        {
            return std::nullopt;
        }
        point->altitudeMeters = (std::max)(point->altitudeMeters, session.Stream().Contact(*point).heightMeters);
        return session.Local(*point);
    };
    int cityAmbientBubbles = 0;
    auto person = [&](int city, Vector2 legacy, ColorRGBA coat, models::CharacterType type, bool walking,
                      float yaw, models::Gender gender, models::HairStyle hair, bool downed,
                      const std::string &name, const MovementFacing *motion = nullptr,
                      const std::string &ambient = {}, std::uint64_t appearance = 0,
                      const BodyImpact *impact = nullptr) {
        auto point = place(city, legacy);
        if (!point)
        {
            return;
        }
        Vector2 local{float(point->x / 2), float(point->y / 2)};
        float height = float(point->z / 2);
        if (!frustum.Visible(Drawing::WorldToScreen(local.x, local.y, height * WorldCamera::IsoZScale()), 160, 160,
                             200, 140))
        {
            return;
        }
        renderqueue::PushMatrix();
        renderqueue::Translate(0, -height * WorldCamera::IsoZScale(), height * (1296.f / 44));
        Drawing::DrawPerson(local, coat, false, type, walking, cities->Yaw(session, city, yaw), gender, hair,
                            false, 0, downed, 0, -1, motion, nullptr, 0, appearance, impact);
        const float distToHero = Game::Distance(local, state.playerPosition);
        if (distToHero < 2.2f)
        {
            auto label = Drawing::WorldToScreen(local.x, local.y, 62);
            Drawing::DrawLabel(label.x - 20, label.y, name);
        }
        else if (!downed && !ambient.empty() && cityAmbientBubbles < 2 && !Dialogue::Active() && distToHero < 8.f)
        {
            auto tip = Drawing::WorldToScreen(local.x, local.y, 50);
            Drawing::DrawLabel(tip.x - 68, tip.y - 12, ambient, {.84f, .94f, .96f, .88f});
            ++cityAmbientBubbles;
        }
        renderqueue::PopMatrix();
    };
    for (size_t i = 0; i < state.residents.size(); ++i)
    {
        const auto &r = state.residents[i];
        if (planetPtr && planetPtr->cityCores)
        {
            if (const auto *core = planetPtr->cityCores->Find(Overworld::Cities()[size_t(r.cityIndex)].id);
                core && core->roads.empty())
            {
                continue;
            }
        }
        if (i == Overworld::kKainResidentSlot && GameLevels::Chapter().GetState().kainJoined)
        {
            continue;
        }
        person(r.cityIndex, r.position, {r.coat[0], r.coat[1], r.coat[2]}, r.type, r.facing.walking,
               r.facing.yaw, r.gender, r.hair, r.health <= 0, r.name, &r.facing,
               r.peerChatSeconds > 0.f ? r.ambientLine : std::string{},
               i == Overworld::kKainResidentSlot ? 0 : AppearanceSeed("resident", i), &r.impact);
    }
    if (!story::StoryArc::Get().IsRiaMissing() &&
        (!Game::Get().SurfaceParty() || !Game::Get().SurfaceParty()->Joined(CompanionId::Ria)))
    {
        person(0, kLiaPosition, {.89f, .52f, .28f}, models::CharacterType::Engineer, false, .7854f,
               models::Gender::Female, models::HairStyle::Ponytail,
               CivicJustice::State().landmarkHealth[0] <= 0, "리아");
    }
    person(0, kMaraPosition, {.48f, .4f, .64f}, models::CharacterType::Medic, false, .7854f,
           models::Gender::Female, models::HairStyle::Bun, CivicJustice::State().landmarkHealth[1] <= 0,
           "마라");
    if (GameLevels::Chapter().GetState().kainJoined &&
        (!Game::Get().SurfaceParty() || !Game::Get().SurfaceParty()->Joined(CompanionId::Kain)))
    {
        person(0, kCityKainPosition, {.38f, .53f, .66f}, models::CharacterType::Guard, false, .7854f,
               models::Gender::Male, models::HairStyle::Buzz, CivicJustice::State().landmarkHealth[2] <= 0,
               "카인");
    }
    for (int city = 0; city < Overworld::kCityCount; ++city)
    {
        if (cities->Status(city).band != CitySimulationBand::Detailed)
        {
            continue;
        }
        if (planetPtr && planetPtr->cityCores)
        {
            if (const auto *core = planetPtr->cityCores->Find(Overworld::Cities()[size_t(city)].id);
                core && core->roads.empty())
            {
                continue;
            }
        }
        const auto &traffic = cities->Traffic(city);
        for (size_t i = 0; i < traffic.Vehicles().size(); ++i)
        {
            const auto &car = traffic.Vehicles()[i];
            auto point = place(city, traffic.RenderPosition(i));
            if (!point)
            {
                continue;
            }
            const Vector2 carLocal{float(point->x / 2), float(point->y / 2)};
            if (!frustum.Visible(
                    Drawing::WorldToScreen(carLocal.x, carLocal.y, float(point->z / 2) * WorldCamera::IsoZScale()),
                    220, 220, 200, 180))
            {
                continue;
            }
            models::Palette palette;
            palette.body = {.25f + float(car.id % 4) * .1f, .4f, .55f, 1};
            if (car.health <= 0)
            {
                palette = VehicleWreck::Appearance(VehicleWreck::Opacity(car.wreckSeconds, true));
            }
            Drawing::DrawWorldVehicle({float(point->x / 2), float(point->y / 2)},
                                      float(point->z / 2) * WorldCamera::IsoZScale() + 3.3f, 1,
                                      models::VehicleType(car.id % 4), palette, car.speed / 10,
                                      cities->Yaw(session, city, traffic.RenderYaw(i)), car.health <= 0,
                                      false, 0, car.pitch, car.roll);
        }
        const auto &net = RoadNetwork::Get();
        for (size_t junction = 0; junction < net.junctions.size(); ++junction)
        {
            const auto &j = net.junctions[junction];
            if (!net.IsSignalized(int(junction)) ||
                Game::Distance(j.position, Overworld::Cities()[size_t(city)].center) > 110)
            {
                continue;
            }
            auto point = place(city, j.position);
            if (!point)
            {
                continue;
            }
            if (!frustum.Visible(Drawing::WorldToScreen(float(point->x / 2), float(point->y / 2),
                                                        float(point->z / 2) * WorldCamera::IsoZScale()),
                                 380, 380, 260, 260))
            {
                continue;
            }
            auto strip = [&](Vector2 a, Vector2 b, float width, ColorRGBA color, bool glow) {
                auto first = cities->Local(session, city, a), last = cities->Local(session, city, b);
                if (!first || !last)
                {
                    return;
                }
                float height = float(point->z / 2);
                renderqueue::PushMatrix();
                renderqueue::Translate(0, -height * WorldCamera::IsoZScale(), height * (1296.f / 44));
                if (glow)
                {
                    Drawing::DrawHologramStrip(*first, *last, width, color, .085f);
                }
                else
                {
                    Drawing::DrawGroundStrip(*first, *last, width, color, .07f);
                }
                renderqueue::PopMatrix();
            };
            auto add = [](Vector2 a, Vector2 b, float scale) {
                return Vector2{a.x + b.x * scale, a.y + b.y * scale};
            };
            for (int arm : j.outgoing)
            {
                const auto &out = net.lanes[size_t(arm)];
                if (out.slot != 0 || !TrafficSystem::CoreLane(arm, city))
                {
                    continue;
                }
                auto d = out.direction, normal = RoadNetwork::RightOf(d);
                float half = net.roads[size_t(out.road)].lanes * RoadNetwork::kLaneWidth * .5f;
                auto across = add(j.position, d, j.radius + 1);
                for (float offset = -half + .2f; offset < half; offset += .5f)
                {
                    auto stripe = add(across, normal, offset);
                    strip(add(stripe, d, -.8f), add(stripe, d, .8f), .22f, {.65f, .74f, .73f, 1}, false);
                }
                const bool walk = traffic.PedestrianGreen(int(junction), out.road);
                const bool flashing = traffic.PedestrianFlashing(int(junction), out.road);
                const bool flashOn =
                    !flashing || std::fmod(Game::Get().GetState().animationTimeSeconds * 2.5f, 1.f) < .5f;
                ColorRGBA pedestrian = !walk     ? ColorRGBA(.95f, .21f, .28f)
                                       : flashOn ? ColorRGBA(.15f, 1, .78f)
                                                 : ColorRGBA(1, .74f, .18f);
                for (float edge : {-1.f, 1.f})
                {
                    auto center = add(across, d, .9f * edge);
                    strip(add(center, normal, -half + .08f), add(center, normal, half - .08f), .1f,
                          pedestrian, true);
                }
                for (size_t index = 0; index < net.lanes.size(); ++index)
                {
                    const auto &incoming = net.lanes[index];
                    if (incoming.road != out.road || incoming.to != int(junction) ||
                        !TrafficSystem::CoreLane(int(index), city))
                    {
                        continue;
                    }
                    bool left = traffic.Light(int(index), TrafficTurn::Left) == TrafficLight::Green &&
                                traffic.Light(int(index), TrafficTurn::Straight) != TrafficLight::Green;
                    auto light =
                        left ? TrafficLight::Green : traffic.Light(int(index), TrafficTurn::Straight);
                    ColorRGBA color = light == TrafficLight::Green   ? ColorRGBA(.2f, 1, .78f)
                                      : light == TrafficLight::Amber ? ColorRGBA(1, .7f, .15f)
                                                                     : ColorRGBA(1, .2f, .28f);
                    auto stop = add(add(j.position, d, j.radius + 2.2f), normal,
                                    -(incoming.slot + .5f) * RoadNetwork::kLaneWidth);
                    strip(add(stop, normal, -.55f), add(stop, normal, .55f), .15f, color, true);
                    if (left)
                    {
                        if (auto at = cities->Local(session, city, stop))
                        {
                            auto label = Drawing::WorldToScreen(at->x, at->y,
                                                                float(point->z / 2) * WorldCamera::IsoZScale() + 24);
                            Drawing::DrawLabel(label.x - 16, label.y, "좌회전", {.2f, 1, .75f});
                        }
                    }
                }
            }
        }
    }
    const CityFacility *nearestFacility = nullptr;
    float facilityDistance = 5;
    for (const auto &facility : CityFacilities::All())
    {
        const auto p = place(0, facility.exterior);
        if (!p)
        {
            continue;
        }
        const float distance = Game::Distance({float(p->x / 2), float(p->y / 2)}, state.playerPosition);
        if (distance < facilityDistance)
        {
            nearestFacility = &facility;
            facilityDistance = distance;
        }
    }
    if (nearestFacility)
    {
        const auto &facility = *nearestFacility;
        const auto p = *place(0, facility.exterior);
        const Vector2 local{float(p.x / 2), float(p.y / 2)};
        const float height = float(p.z / 2);
        renderqueue::PushMatrix();
        renderqueue::Translate(0, -height * WorldCamera::IsoZScale(), height * (1296.f / 44));
        if (facility.hasInterior)
        {
            const float yaw = cities->Yaw(session, 0, std::atan2(facility.outward.y, facility.outward.x));
            const Vector2 padLocal{local.x + std::cos(yaw) * .75f, local.y + std::sin(yaw) * .75f};
            Drawing::DrawHologramStrip(padLocal, local, .3f, {.3f, .8f, .85f}, .07f);
        }
        if (!Game::Get().IsQuestInteraction(facility.target))
        {
            Drawing::DrawInteractionMarker(local, facility.label, {.4f, .85f, .9f});
        }
        renderqueue::PopMatrix();
    }
    struct Marker
    {
        Vector2 position;
        InteractionTarget target;
        const char *label;
    };
    const auto &arcMarker = story::StoryArc::Get().State();
    const char *surfaceMaraLabel = arcMarker.chapter4Complete    ? "마라 / 대피소"
                                   : arcMarker.sectorLossTriggered ? "마라 / 실종 접수"
                                                                   : "마라 / 선택 의뢰";
    for (auto marker : {Marker{kHomeDoor, InteractionTarget::HomeEntrance, "집 단말"},
                        Marker{kLiaPosition, InteractionTarget::Lia, "리아"},
                        Marker{kLiaPosition, InteractionTarget::CityReceiver, "세 현장 기록 대조 [E]"},
                        Marker{kMaraPosition, InteractionTarget::Mara, surfaceMaraLabel},
                        Marker{kRelayPosition, InteractionTarget::PowerRelay, "전력 장치"},
                        Marker{kBeaconPosition, InteractionTarget::GateBeacon, "전망대"}})
    {
        if (marker.target == InteractionTarget::Lia && Game::Get().SurfaceParty() &&
            Game::Get().SurfaceParty()->Joined(CompanionId::Ria))
        {
            continue;
        }
        if (marker.target == InteractionTarget::CityReceiver &&
            (!Game::Get().SurfaceParty() || !Game::Get().SurfaceParty()->Joined(CompanionId::Ria)))
        {
            continue;
        }
        if (!Game::Get().IsQuestInteraction(marker.target))
        {
            continue;
        }
        auto point = place(0, marker.position);
        if (!point)
        {
            continue;
        }
        renderqueue::PushMatrix();
        renderqueue::Translate(0, -float(point->z / 2) * WorldCamera::IsoZScale(), float(point->z / 2) * (1296.f / 44));
        const ColorRGBA markerColor = marker.target == InteractionTarget::CityReceiver
                                          ? ColorRGBA(1.f, .84f, .34f)
                                          : ColorRGBA(.4f, .9f, .85f);
        Drawing::DrawInteractionMarker({float(point->x / 2), float(point->y / 2)}, marker.label, markerColor);
        renderqueue::PopMatrix();
    }
}
void DrawPlanetParty(const world::SurfaceSession &session)
{
    const auto *party = Game::Get().SurfaceParty();
    if (!party || Game::Get().GetState().car.mounted || Game::Get().GetState().aircraft.mounted)
    {
        return;
    }
    const auto &members = party->State().members;
    // Deduplicate quest markers across Ria & Kain so only the single closest eligible companion shows one tooltip.
    int primaryQuestMember = -1;
    float bestQuestDist = 28.f;
    if (!GameLevels::Chapter().IsActive())
    {
        for (size_t i = 0; i < members.size(); ++i)
        {
            const auto &m = members[i];
            if (!m.joined || m.place != CompanionPlace::Surface || m.combat.health <= 0)
            {
                continue;
            }
            if (!Game::Get().IsQuestInteraction(i == 0 ? InteractionTarget::Lia : InteractionTarget::Kain))
            {
                continue;
            }
            auto local = session.Local(m.position);
            const float d = Game::Distance({float(local.x / 2), float(local.y / 2)},
                                           Game::Get().GetState().playerPosition);
            if (d < bestQuestDist)
            {
                bestQuestDist = d;
                primaryQuestMember = int(i);
            }
        }
    }
    for (size_t i = 0; i < members.size(); ++i)
    {
        const auto &m = members[i];
        if (!m.joined || m.place != CompanionPlace::Surface ||
            world::SurfaceGeometry::Distance(session.Planet().radiusMeters, m.position,
                                             session.Pose().origin) > 260)
        {
            continue;
        }
        auto local = session.Local(m.position);
        Vector2 position{float(local.x / 2), float(local.y / 2)};
        const float headingYaw = float(std::atan2(world::SurfaceGeometry::Dot(m.heading, session.Origin().forward),
                                                  world::SurfaceGeometry::Dot(m.heading, session.Origin().right)));
        const bool armed = m.combat.engaged && m.combat.health > 0;
        const float yaw = armed ? m.combat.aimYaw : headingYaw;
        renderqueue::PushMatrix();
        renderqueue::Translate(0, -float(local.z / 2) * WorldCamera::IsoZScale(), float(local.z / 2) * (1296.f / 44));
        Drawing::DrawPerson(position, i == 0 ? ColorRGBA(.9f, .58f, .3f) : ColorRGBA(.38f, .53f, .66f), false,
                            i == 0 ? models::CharacterType::Engineer : models::CharacterType::Guard,
                            m.walking, yaw, i == 0 ? models::Gender::Female : models::Gender::Male,
                            i == 0 ? models::HairStyle::Ponytail : models::HairStyle::Buzz,
                            armed, m.combat.muzzleFlash,
                            m.combat.health <= 0, 0, -1, &m.motion, &m.combat.support);
        const float playerDist = Game::Distance(position, Game::Get().GetState().playerPosition);
        const bool frontierCompare = m.combat.health > 0 && Game::Get().CanCompleteMission(MissionId::Frontier);
        if (playerDist < 4)
        {
            auto at = Drawing::WorldToScreen(position.x, position.y, 62);
            Drawing::DrawLabel(at.x - 20, at.y, i == 0 ? "리아" : "카인");
        }
        if (int(i) == primaryQuestMember)
        {
            const char *markerLabel = frontierCompare ? (i == 0 ? "리아 / 세 현장 기록 대조 [E]"
                                                                : "카인 / 세 현장 기록 대조 [E]")
                                                      : (i == 0 ? "리아 [E]" : "카인 [E]");
            Drawing::DrawInteractionMarker(
                position, markerLabel, frontierCompare ? ColorRGBA(1.f, .84f, .34f) : ColorRGBA(.4f, .9f, .85f));
        }
        renderqueue::PopMatrix();
    }
}
std::unique_ptr<models::Model> FrontierGround(const world::GeneratedPlanet &planet)
{
    const auto &region = planet.Region("frontier");
    const auto &state = GameLevels::Chapter().GetState();
    const auto &core = *planet.cityCores->Find("frontier");
    auto model = std::make_unique<models::Model>();
    model->ground = true;
    model->space = models::CoordinateSpace::World;
    auto outside = TerrainColor(region.biome);
    auto tileAt = [&](int tx, int ty) -> FrontierTile {
        if (tx < 0 || ty < 0 || tx >= kFrontierWidth || ty >= kFrontierHeight)
        {
            return FrontierTile::Sand;
        }
        return state.tiles[size_t(ty * kFrontierWidth + tx)];
    };
    auto makeSurfacePoint = [&](double fx, double fy, double altMeters) -> models::Point {
        auto p = world::SurfaceGeometry::FromLocal(
            region.frame, {(fx - kFrontierEntry.x) * 2., (fy - kFrontierEntry.y) * 2., 0.},
            planet.terrain.Planet().radiusMeters);
        p.altitudeMeters = altMeters;
        auto local = SurfaceProjection(p, region.frame, planet.terrain.Planet().radiusMeters);
        return {float(local.x / 2), float(local.y / 2), float(local.z / 2)};
    };
    const models::Point upN{0.f, 0.f, 1.f};
    for (int y = 0; y < kFrontierHeight; ++y)
    {
        for (int x = 0; x < kFrontierWidth; ++x)
        {
            const auto tile = state.tiles[size_t(y * kFrontierWidth + x)];
            const bool isCanal = tile == FrontierTile::Canal;
            const float strata = float(((x * 7 + y * 13) % 5)) * 0.012f;
            std::array<float, 4> color =
                tile == FrontierTile::Grass   ? std::array<float, 4>{.24f, .37f, .26f, 1}
                : tile == FrontierTile::Sand  ? std::array<float, 4>{.55f, .44f, .28f, 1}
                : isCanal                     ? std::array<float, 4>{.045f + strata, .058f + strata, .075f + strata, 1}
                : tile == FrontierTile::Road  ? std::array<float, 4>{.28f, .30f, .30f, 1}
                                              : std::array<float, 4>{.31f, .34f, .35f, 1};
            float edge = std::clamp(
                float((std::min)({x, y, kFrontierWidth - 1 - x, kFrontierHeight - 1 - y})) / 4, 0.f, 1.f);
            if (tile == FrontierTile::Grass || tile == FrontierTile::Sand)
            {
                for (unsigned i = 0; i < 3; ++i)
                {
                    color[i] = outside[i] + (color[i] - outside[i]) * edge;
                }
            }
            const double floorAlt = isCanal ? (core.elevationMeters + .045) : (core.elevationMeters + .03);
            const models::Point corners3D[4] = {makeSurfacePoint(x, y, floorAlt),
                                                makeSurfacePoint(x + 1, y, floorAlt),
                                                makeSurfacePoint(x + 1, y + 1, floorAlt),
                                                makeSurfacePoint(x, y + 1, floorAlt)};
            for (auto indices : {std::array<unsigned, 3>{0, 1, 2}, std::array<unsigned, 3>{0, 2, 3}})
            {
                models::Part part;
                part.count = 3;
                part.color = color;
                part.surface = models::Surface::Default;
                for (unsigned i = 0; i < 3; ++i)
                {
                    part.points[i] = corners3D[indices[i]];
                    part.normals[i] = upN;
                }
                model->parts.push_back(part);
            }
            // Emit rugged 3D fractured cliff embankments, broken concrete fault rims, and inner chasm rubble ridges
            // ABOVE the planet terrain surface so the depth buffer never occludes the collapsed fault gorge!
            if (isCanal)
            {
                auto hash01 = [](int hx, int hy, int salt) -> double {
                    unsigned h = unsigned(hx * 374761393 + hy * 668265263 + salt * 1442695041);
                    h = (h ^ (h >> 13)) * 1274126177u;
                    return double((h ^ (h >> 16)) & 0xFFFFu) / 65535.0;
                };
                auto pushTri = [&](models::Point a, models::Point b, models::Point c, models::Point n,
                                   std::array<float, 4> col) {
                    models::Part p;
                    p.count = 3;
                    p.color = col;
                    p.surface = models::Surface::Default;
                    p.points[0] = a;
                    p.points[1] = b;
                    p.points[2] = c;
                    p.normals[0] = p.normals[1] = p.normals[2] = n;
                    model->parts.push_back(p);
                };
                auto pushQuad = [&](models::Point a, models::Point b, models::Point c, models::Point d,
                                    models::Point n, std::array<float, 4> col) {
                    pushTri(a, b, c, n, col);
                    pushTri(a, c, d, n, col);
                };
                struct WallDir
                {
                    int dx, dy;
                    double x0, y0, x1, y1;
                    models::Point inN, outN;
                    std::array<float, 4> rimCol, cliffCol, outerCol;
                };
                const WallDir walls[4] = {
                    {0, -1, double(x), double(y), double(x + 1), double(y), {0, 1, .45f}, {0, -1, .65f},
                     {.46f, .38f, .29f, 1}, {.19f, .16f, .14f, 1}, {.50f, .41f, .29f, 1}},
                    {0, 1, double(x + 1), double(y + 1), double(x), double(y + 1), {0, -1, .45f}, {0, 1, .65f},
                     {.38f, .31f, .24f, 1}, {.14f, .12f, .11f, 1}, {.45f, .37f, .26f, 1}},
                    {-1, 0, double(x), double(y + 1), double(x), double(y), {1, 0, .45f}, {-1, 0, .65f},
                     {.49f, .40f, .30f, 1}, {.21f, .18f, .15f, 1}, {.52f, .42f, .30f, 1}},
                    {1, 0, double(x + 1), double(y), double(x + 1), double(y + 1), {-1, 0, .45f}, {1, 0, .65f},
                     {.36f, .29f, .22f, 1}, {.13f, .11f, .10f, 1}, {.44f, .36f, .25f, 1}},
                };
                for (const auto &wDir : walls)
                {
                    if (tileAt(x + wDir.dx, y + wDir.dy) == FrontierTile::Canal)
                    {
                        continue;
                    }
                    // Jagged 3D fractured lip crest rising +0.42..0.82m along the collapsed chasm edge,
                    // dropping steeply inward into the dark chasm floor and sloping smoothly into surrounding sand.
                    const double j0 = hash01(int(wDir.x0), int(wDir.y0), 11);
                    const double j1 = hash01(int(wDir.x1), int(wDir.y1), 11);
                    const double jMid = hash01(x + wDir.dx * 3, y + wDir.dy * 3, 29);
                    const double crestAlt0 = core.elevationMeters + 0.44 + j0 * 0.34;
                    const double crestAlt1 = core.elevationMeters + 0.44 + j1 * 0.34;
                    const double crestAltM = core.elevationMeters + 0.52 + jMid * 0.38;
                    const double outerAlt = core.elevationMeters + 0.03;
                    const double inStep = 0.24 + jMid * 0.14;
                    const double outStep = 0.34;
                    const double mx = (wDir.x0 + wDir.x1) * 0.5;
                    const double my = (wDir.y0 + wDir.y1) * 0.5;
                    const models::Point c0 = makeSurfacePoint(wDir.x0, wDir.y0, crestAlt0);
                    const models::Point cM =
                        makeSurfacePoint(mx - double(wDir.dx) * (jMid * 0.12 - 0.06),
                                         my - double(wDir.dy) * (jMid * 0.12 - 0.06), crestAltM);
                    const models::Point c1 = makeSurfacePoint(wDir.x1, wDir.y1, crestAlt1);
                    const models::Point in0 =
                        makeSurfacePoint(wDir.x0 - double(wDir.dx) * inStep, wDir.y0 - double(wDir.dy) * inStep,
                                         floorAlt + 0.01);
                    const models::Point in1 =
                        makeSurfacePoint(wDir.x1 - double(wDir.dx) * inStep, wDir.y1 - double(wDir.dy) * inStep,
                                         floorAlt + 0.01);
                    const models::Point out0 =
                        makeSurfacePoint(wDir.x0 + double(wDir.dx) * outStep, wDir.y0 + double(wDir.dy) * outStep,
                                         outerAlt);
                    const models::Point out1 =
                        makeSurfacePoint(wDir.x1 + double(wDir.dx) * outStep, wDir.y1 + double(wDir.dy) * outStep,
                                         outerAlt);
                    // Inner fractured cliff face (2 jagged facets meeting at crest midpoint)
                    pushTri(c0, cM, in0, wDir.inN, wDir.cliffCol);
                    pushTri(cM, in1, in0, wDir.inN, wDir.rimCol);
                    pushTri(cM, c1, in1, wDir.inN, wDir.cliffCol);
                    // Outer rubble apron blending back into the Frontier sand shoulder
                    pushTri(out0, cM, c0, wDir.outN, wDir.outerCol);
                    pushTri(out0, out1, cM, wDir.outN, wDir.outerCol);
                    pushTri(out1, c1, cM, wDir.outN, wDir.outerCol);
                }
                // Inner jagged fractured rock/concrete rubble slabs collapsed into the chasm floor.
                const double hSlab = hash01(x, y, 73);
                if (hSlab > 0.32)
                {
                    const double cx = double(x) + 0.25 + hash01(x, y, 81) * 0.50;
                    const double cy = double(y) + 0.25 + hash01(x, y, 89) * 0.50;
                    const double rad = 0.22 + hash01(x, y, 97) * 0.20;
                    const double peakZ = floorAlt + 0.22 + (hSlab - 0.32) * 0.55;
                    const models::Point peak = makeSurfacePoint(cx, cy, peakZ);
                    const models::Point p0 = makeSurfacePoint(cx - rad, cy - rad * 0.6, floorAlt);
                    const models::Point p1 = makeSurfacePoint(cx + rad * 0.9, cy - rad * 0.7, floorAlt);
                    const models::Point p2 = makeSurfacePoint(cx + rad * 0.7, cy + rad, floorAlt);
                    const models::Point p3 = makeSurfacePoint(cx - rad * 0.8, cy + rad * 0.8, floorAlt);
                    const std::array<float, 4> slabLit{.28f + strata, .24f + strata, .21f + strata, 1};
                    const std::array<float, 4> slabDark{.12f + strata, .11f + strata, .11f + strata, 1};
                    pushTri(peak, p0, p1, {0, -0.7f, 0.7f}, slabLit);
                    pushTri(peak, p1, p2, {0.7f, 0, 0.7f}, slabDark);
                    pushTri(peak, p2, p3, {0, 0.7f, 0.7f}, slabDark);
                    pushTri(peak, p3, p0, {-0.7f, 0, 0.7f}, slabLit);
                }
                (void)pushQuad;
            }
        }
    }
    model->count = std::uint32_t(model->parts.size());
    return model;
}
void DrawSurfaceFrontier(const world::SurfaceSession &session)
{
    auto &level = GameLevels::Chapter();
    const auto &state = level.GetState();
    const auto &surface = level.Surface();
    if (!state.generated ||
        world::SurfaceGeometry::Distance(
            session.Planet().radiusMeters, session.Pose().origin,
            session.Stream().Snapshot()->planet->Region("frontier").access.position) > 260)
    {
        return;
    }
    auto height = [&](Vector2 authored) {
        auto point = surface.Point(authored);
        point.altitudeMeters = (std::max)(point.altitudeMeters, session.Stream().Contact(point).heightMeters);
        return float(session.Local(point).z / 2);
    };
    auto person = [&](const FrontierPerson &npc, models::CharacterType role, models::Gender gender,
                      models::HairStyle hair, ColorRGBA color, const char *label, bool armed,
                      std::uint64_t appearance = 0) {
        auto point = surface.Project(npc.position);
        if (!point)
        {
            return;
        }
        float z = height(npc.position);
        renderqueue::PushMatrix();
        renderqueue::Translate(0, -z * WorldCamera::IsoZScale(), z * (1296.f / 44));
        Drawing::DrawPerson(*point, color, false, role, npc.facing.walking,
                            surface.Yaw(npc.combat.engaged ? npc.combat.aimYaw : npc.facing.yaw), gender,
                            hair, armed && npc.combat.engaged && npc.combat.health > 0,
                            npc.combat.muzzleFlash, npc.combat.health <= 0, 2.1f,
                            npc.combat.pistol.IsReloading() ? npc.combat.pistol.GetReloadProgress() : -1,
                            &npc.facing, &npc.combat.support, 0, appearance, &npc.impact);
        if (Game::Distance(*point, Game::Get().GetState().playerPosition) < 4 && label[0])
        {
            auto at = Drawing::WorldToScreen(point->x, point->y, 60);
            Drawing::DrawLabel(at.x - 20, at.y, label, color);
        }
        renderqueue::PopMatrix();
    };
    if (Game::Get().HasCompanion(CompanionId::Ria, CompanionPlace::Frontier))
    {
        person(state.ria, models::CharacterType::Engineer, models::Gender::Female,
               models::HairStyle::Ponytail, {.9f, .58f, .3f}, "리아", true);
    }
    if (!state.kainJoined || Game::Get().HasCompanion(CompanionId::Kain, CompanionPlace::Frontier))
    {
        person(state.kain, models::CharacterType::Guard, models::Gender::Male, models::HairStyle::Buzz,
               {.38f, .53f, .66f}, "카인", true);
    }
    for (size_t i = 0; i < state.survivors.size(); ++i)
    {
        const auto survivorType = i % 3 ? models::CharacterType::Engineer : models::CharacterType::Explorer;
        const auto survivorGender = i % 2 ? models::Gender::Female : models::Gender::Male;
        const auto survivorHair = models::HairStyle(i % 6);
        const auto appearance = AppearanceSeed("convoy/person/" + std::to_string(i));
        const ColorRGBA survivorCoat{.65f, .69f, .51f};
        const bool barricadeInjured = !state.escortStarted && !state.convoyRescued && (i == 0 || i == 1);
        const bool pocketTrapped =
            !state.escortStarted && !state.convoyRescued && i >= 2 && state.surveyMarkers <= int(i - 2);
        if (barricadeInjured || pocketTrapped)
        {
            if (auto point = surface.Project(state.survivors[i].position))
            {
                const float z = height(state.survivors[i].position);
                renderqueue::PushMatrix();
                renderqueue::Translate(0, -z * WorldCamera::IsoZScale(), z * (1296.f / 44));
                if (pocketTrapped)
                {
                    const float pulse = 0.75f + 0.25f * std::sin(Game::Get().GetState().animationTimeSeconds * 5.f + float(i));
                    const auto ringScr = Drawing::WorldToScreen(point->x, point->y, 6.f);
                    Drawing::DrawEllipse(ringScr.x, ringScr.y, 28.f * pulse, 14.f * pulse, {1.f, .32f, .24f, .30f});
                    Drawing::DrawGlow(ringScr, 20.f * pulse, {1.f, .46f, .22f, .48f});
                }
                Drawing::DrawPerson(*point, survivorCoat, false, survivorType, false,
                                    surface.Yaw(state.survivors[i].facing.yaw),
                                    survivorGender, survivorHair,
                                    false, 0.f, true, 2.1f, -1, nullptr, nullptr, 0, appearance);
                const auto at = Drawing::WorldToScreen(point->x, point->y, 46.f);
                Drawing::DrawLabel(at.x - 40.f, at.y,
                                   pocketTrapped ? "고립 대원 (구출 필요)" : "부상 대원 (엄호 필요)",
                                   pocketTrapped ? ColorRGBA(1.f, .72f, .34f) : ColorRGBA(1.f, .52f, .38f));
                renderqueue::PopMatrix();
            }
        }
        else
        {
            person(state.survivors[i], survivorType, survivorGender, survivorHair,
                   survivorCoat, i == 0 ? "운송대 생존자" : "", false, appearance);
        }
    }
    for (size_t i = 0; i < state.scrappers.size(); ++i)
    {
        if (!(state.negotiated && state.scrappers[i].arrived))
        {
            person(state.scrappers[i], i ? models::CharacterType::Guard : models::CharacterType::Explorer,
                   i == 1 ? models::Gender::Female : models::Gender::Male, models::HairStyle::Curls,
                   {.7f, .36f, .25f}, state.negotiated ? "철수 중" : "폐설비 점거자", true,
                   AppearanceSeed("scrapper/" + std::to_string(i)));
            if (state.hostile && state.scrappers[i].combat.health > 0)
            {
                if (auto sp = surface.Project(state.scrappers[i].position))
                {
                    const float z = height(state.scrappers[i].position);
                    const auto bar = Drawing::WorldToScreen(sp->x, sp->y, z * WorldCamera::IsoZScale() + 68.f);
                    const float ratio = Game::Clamp(float(state.scrappers[i].combat.health) / 60.f, 0.f, 1.f);
                    Drawing::DrawRectangle(bar.x - 20.f, bar.y, 40.f, 5.f, {.06f, .08f, .10f, .86f});
                    Drawing::DrawRectangle(bar.x - 19.f, bar.y + 1.f, 38.f * ratio, 3.f, {.96f, .34f, .28f});
                }
            }
        }
    }
    // Render open-world Frontier threats (rogue generator drones, convoy raiders, escort ambushers).
    for (const auto &threat : state.frontierThreats)
    {
        const bool drone = threat.kind == FrontierThreatKind::RogueDrone;
        const float age = Game::Get().GetState().animationTimeSeconds - threat.damagedAt;
        if ((!threat.active || threat.health <= 0) && (!drone || threat.health > 0 || age > 1.1f))
        {
            continue;
        }
        auto p = surface.Project(threat.position);
        if (!p)
        {
            continue;
        }
        const float z = height(threat.position);
        renderqueue::PushMatrix();
        renderqueue::Translate(0, -z * WorldCamera::IsoZScale(), z * (1296.f / 44));
        if (drone)
        {
            encounters::EncounterEnemy appearance;
            appearance.kind = encounters::EncounterEnemyKind::Drone;
            appearance.yaw = surface.Yaw(threat.yaw);
            appearance.health = threat.health;
            appearance.attackedAt = threat.attackedAt;
            appearance.damagedAt = threat.damagedAt;
            appearance.fireCooldown = threat.fireCooldown;
            appearance.alertSeconds = threat.walking ? 0.f : 1.f;
            DrawFieldCombatant(appearance, *p, {.76f,.64f,.46f});
            if (threat.health <= 0)
            {
                renderqueue::PopMatrix();
                continue;
            }
            const auto lbl = Drawing::WorldToScreen(p->x, p->y, 78.f);
            Drawing::DrawLabel(lbl.x - 42.f, lbl.y, "오작동 정비 드론", {1.f, .76f, .36f});
        }
        else
        {
            const float yaw = surface.Yaw(threat.yaw);
            Drawing::DrawPerson(*p, {.76f, .28f, .22f}, false, models::CharacterType::Guard, threat.walking, yaw,
                                models::Gender::Male, models::HairStyle::Buzz, true, threat.muzzleFlash,
                                false, 2.1f, -1, nullptr, nullptr, 0,
                                AppearanceSeed("frontier-threat", &threat - state.frontierThreats.data()));
            const auto lbl = Drawing::WorldToScreen(p->x, p->y, 78.f);
            Drawing::DrawLabel(lbl.x - 32.f, lbl.y,
                               threat.maxHealth >= 60 ? "중무장 습격자" : "약탈자 습격조", {1.f, .50f, .42f});
        }
        const auto bar = Drawing::WorldToScreen(p->x, p->y, 64.f);
        const float ratio = Game::Clamp(float(threat.health) / float((std::max)(1, threat.maxHealth)), 0.f, 1.f);
        Drawing::DrawRectangle(bar.x - 20.f, bar.y, 40.f, 5.f, {.05f, .08f, .10f, .86f});
        Drawing::DrawRectangle(bar.x - 19.f, bar.y + 1.f, 38.f * ratio, 3.f,
                               threat.kind == FrontierThreatKind::RogueDrone ? ColorRGBA(1.f, .64f, .22f)
                                                                             : ColorRGBA(.96f, .30f, .26f));
        renderqueue::PopMatrix();
    }
    // Render high-speed raider assault vehicles (approaching from off-screen and parked after dismount).
    for (const auto &tr : state.raiderTransports)
    {
        if (!tr.active)
        {
            continue;
        }
        auto p = surface.Project(tr.position);
        if (!p)
        {
            continue;
        }
        const float z = height(tr.position);
        models::Palette raiderPal;
        raiderPal.body = {.34f, .14f, .13f, 1.f};
        raiderPal.accent = {.94f, .30f, .18f, 1.f};
        raiderPal.emission = {1.f, .38f, .16f, 1.f};
        renderqueue::PushMatrix();
        renderqueue::Translate(0, -z * WorldCamera::IsoZScale(), z * (1296.f / 44));
        if (const auto *raiderTruck = models::ModelLibrary::ColonyV4("Raider_Transport_v4"))
        {
            Drawing::DrawProp(*raiderTruck, *p, {1.f, 1.f, 1.f}, raiderPal, surface.Yaw(tr.yaw));
        }
        else
        {
            Drawing::DrawWorldVehicle(*p, 3.3f, 1.f, tr.vehicleType, raiderPal, tr.throttle, surface.Yaw(tr.yaw));
        }
        if (!tr.dismounted)
        {
            const auto lbl = Drawing::WorldToScreen(p->x, p->y, 68.f);
            Drawing::DrawLabel(lbl.x - 42.f, lbl.y, "약탈자 돌격 차량", {1.f, .44f, .26f});
        }
        renderqueue::PopMatrix();
    }
    auto glow = [&](Vector2 authored, float z, float radius, ColorRGBA color) {
        if (auto p = surface.Project(authored))
        {
            Drawing::DrawGlow(Drawing::WorldToScreen(p->x, p->y, height(authored) * 44 + z), radius, color);
        }
    };
    // Delivered ColonyV4 tilted high-voltage pillars, canyon wreckage, rubble & construction frames stay
    // persistently on the open-world Frontier terrain (never popping out upon convoy rescue!).
    {
        if (const auto *hvPillar = models::ModelLibrary::ColonyV4("prop_high_voltage_pillar_v4"))
        {
            constexpr Vector2 kPillars[4] = {{26.2f, 8.2f}, {26.2f, 13.8f}, {30.5f, 15.2f}, {36.8f, 15.2f}};
            for (int pIdx = 0; pIdx < 4; ++pIdx)
            {
                if (auto pp = surface.Project(kPillars[pIdx]))
                {
                    const float pz = height(kPillars[pIdx]);
                    models::Transform3D tr;
                    tr.yaw = surface.Yaw(pIdx * 0.85f);
                    tr.pitch = (pIdx % 2 == 0) ? 0.28f : -0.22f;
                    tr.position.z = pz + 0.06f;
                    Drawing::DrawModel3D(*hvPillar, Drawing::WorldToScreen(pp->x, pp->y), {.92f, .92f, .92f}, tr,
                                         (pp->x + pp->y) * 36.f, {});
                }
            }
        }
        if (const auto *wreckProp = models::ModelLibrary::ColonyV4("convoy_wreck_v4"))
        {
            if (auto wp = surface.Project({27.6f, 15.8f}))
            {
                const float wz = height({27.6f, 15.8f});
                models::Transform3D tr;
                tr.yaw = surface.Yaw(0.65f);
                tr.roll = 0.24f;
                tr.pitch = -0.14f;
                tr.position.z = wz + 0.08f;
                Drawing::DrawModel3D(*wreckProp, Drawing::WorldToScreen(wp->x, wp->y), {.86f, .86f, .86f}, tr,
                                     (wp->x + wp->y) * 36.f, {});
            }
        }
        {
            static constexpr const char *kRubbleNames[3] = {"Frontier_RubblePile_v4_MixedStone",
                                                            "Frontier_RubblePile_v4_ExcavatedMound",
                                                            "Frontier_RubblePile_v4_ScatteredCut"};
            const models::Model *rubbleMods[3] = {
                models::ModelLibrary::ColonyV4(kRubbleNames[0]),
                models::ModelLibrary::ColonyV4(kRubbleNames[1]),
                models::ModelLibrary::ColonyV4(kRubbleNames[2])};
            const auto *fallbackRock = models::ModelLibrary::ColonyV4("prop_rock_erma_v4");
            constexpr struct
            {
                Vector2 pos;
                float scale;
                float yaw;
            } kRubble[] = {
                {{26.8f, 7.2f}, 0.85f, 0.3f},  {{27.1f, 11.4f}, 0.95f, 1.4f}, {{26.4f, 15.1f}, 0.90f, 2.2f},
                {{29.2f, 16.2f}, 0.92f, 0.8f}, {{33.4f, 15.7f}, 0.88f, 2.7f}, {{37.8f, 16.0f}, 0.94f, 1.9f},
            };
            for (size_t ri = 0; ri < std::size(kRubble); ++ri)
            {
                const auto &rb = kRubble[ri];
                const auto *rm = rubbleMods[ri % 3] ? rubbleMods[ri % 3] : fallbackRock;
                if (!rm)
                {
                    continue;
                }
                if (auto rp = surface.Project(rb.pos))
                {
                    models::Transform3D tr;
                    tr.yaw = surface.Yaw(rb.yaw);
                    tr.position.z = height(rb.pos) + 0.02f;
                    Drawing::DrawModel3D(*rm, Drawing::WorldToScreen(rp->x, rp->y),
                                         {rb.scale, rb.scale, rb.scale * 0.92f}, tr, (rp->x + rp->y) * 36.f, {});
                }
            }
            if (const auto *frame8 = models::ModelLibrary::ColonyV4("Frontier_ConstructionFrame_v4_8x8"))
            {
                if (auto fp = surface.Project({14.5f, 14.5f}))
                {
                    models::Transform3D tr;
                    tr.yaw = surface.Yaw(0.f);
                    tr.position.z = height({14.5f, 14.5f}) + 0.02f;
                    Drawing::DrawModel3D(*frame8, Drawing::WorldToScreen(fp->x, fp->y), {1.f, 1.f, 1.f}, tr,
                                         (fp->x + fp->y) * 36.f, {});
                }
            }
            if (const auto *frame12 = models::ModelLibrary::ColonyV4("Frontier_ConstructionFrame_v4_12x10"))
            {
                if (auto fp = surface.Project({29.5f, 36.5f}))
                {
                    models::Transform3D tr;
                    tr.yaw = surface.Yaw(kPi * .5f);
                    tr.position.z = height({29.5f, 36.5f}) + 0.02f;
                    Drawing::DrawModel3D(*frame12, Drawing::WorldToScreen(fp->x, fp->y), {1.f, 1.f, 1.f}, tr,
                                         (fp->x + fp->y) * 36.f, {});
                }
            }
        }
    }
    // Kain's distress flare column + burning convoy flames + high-voltage arcs while canyon siege is active.
    if (!state.convoyRescued)
    {
        const float animT = Game::Get().GetState().animationTimeSeconds;
        const float pulse = 0.72f + 0.28f * std::sin(animT * 4.5f);
        // Burning/sparking convoy vehicles visually sell the siege peril.
        for (const Vector2 wreck : {Vector2{32.5f, 9.5f}, Vector2{36.0f, 9.5f}})
        {
            glow(wreck, 26.f, 22.f * pulse, {1.f, .42f, .16f, .62f});
        }
        // Jagged animated high-voltage electrical arc bolts jumping across the sunken 3D canyon walls!
        struct ArcSpan
        {
            Vector2 a, b;
        };
        constexpr ArcSpan kArcs[4] = {
            {{25.8f, 9.2f}, {28.1f, 10.6f}},
            {{25.8f, 13.4f}, {28.1f, 14.2f}},
            {{29.6f, 14.8f}, {31.8f, 17.1f}},
            {{35.4f, 14.8f}, {37.6f, 17.1f}},
        };
        for (int h = 0; h < 4; ++h)
        {
            const auto pa = surface.Project(kArcs[h].a);
            const auto pb = surface.Project(kArcs[h].b);
            if (!pa || !pb)
            {
                continue;
            }
            const float zBase = height(kArcs[h].a) * 44.f - 10.f;
            const auto sa = Drawing::WorldToScreen(pa->x, pa->y, zBase + 16.f);
            const auto sb = Drawing::WorldToScreen(pb->x, pb->y, zBase + 16.f);
            const float arcPhase = std::sin(animT * 9.f + float(h) * 2.1f);
            if (arcPhase > -0.35f)
            {
                Vector2 prev = sa;
                for (int seg = 1; seg <= 5; ++seg)
                {
                    const float t = float(seg) / 5.f;
                    const float jitter = (seg == 5) ? 0.f : std::sin(animT * 27.f + float(h * 7 + seg * 5)) * 10.f;
                    const Vector2 next{sa.x + (sb.x - sa.x) * t + jitter * 0.45f,
                                       sa.y + (sb.y - sa.y) * t + jitter};
                    Drawing::DrawLine(prev, next, {.42f, .88f, 1.f, .78f}, 3.2f);
                    Drawing::DrawLine(prev, next, {.94f, .98f, 1.f, .95f}, 1.3f);
                    prev = next;
                }
                Drawing::DrawGlow({(sa.x + sb.x) * .5f, (sa.y + sb.y) * .5f}, 18.f * pulse,
                                  {.36f, .82f, 1.f, .38f});
            }
            if (h == 2)
            {
                Drawing::DrawLabel((sa.x + sb.x) * .5f - 42.f, (sa.y + sb.y) * .5f - 28.f, "붕괴 협곡 · 고압 단층",
                                   {.82f, .94f, 1.f});
            }
        }
        if (!state.convoyBriefed)
        {
            if (auto flarePt = surface.Project({30.8f, 10.8f}))
            {
                const float z = height({30.8f, 10.8f});
                const auto base = Drawing::WorldToScreen(flarePt->x, flarePt->y, z * 44.f + 18.f);
                const auto top = Drawing::WorldToScreen(flarePt->x, flarePt->y, z * 44.f + 220.f);
                Drawing::DrawLine(base, top, {1.f, .38f, .20f, .52f * pulse}, 6.f);
                Drawing::DrawLine(base, top, {1.f, .86f, .46f, .82f * pulse}, 2.f);
                Drawing::DrawGlow(top, 26.f * pulse, {1.f, .44f, .22f, .85f});
                Drawing::DrawLabel(top.x - 48.f, top.y - 16.f, "협곡 운송대 구조 신호", {1.f, .78f, .38f});
            }
        }
    }
    for (int i = 0; i < 3; ++i)
    {
        glow({9.5f + i * .9f, 9.7f}, 28, 7,
             state.generatorRestored ? ColorRGBA(.35f, .94f, .8f) : ColorRGBA(.9f, .52f, .2f));
    }
    if (!state.generatorRestored)
    {
        auto g0 = surface.Project({9.5f, 9.7f});
        auto g2 = surface.Project({11.3f, 9.7f});
        if (g0 && g2 && std::sin(state.generatorArcPhase * 3.f) > 0.f)
        {
            const auto a = Drawing::WorldToScreen(g0->x, g0->y, height({9.5f, 9.7f}) * 44.f + 34.f);
            const auto b = Drawing::WorldToScreen(g2->x, g2->y, height({11.3f, 9.7f}) * 44.f + 34.f);
            Drawing::DrawLine(a, b, {.46f, .90f, 1.f, .72f}, 2.5f);
        }
    }
    constexpr Vector2 markers[] = {{38.5f, 6.5f}, {42.5f, 13.0f}, {37.5f, 19.5f}};
    for (unsigned i = 0; i < 3; ++i)
    {
        glow(markers[i], 34, 14,
             state.surveyMarkers > int(i) ? ColorRGBA(.3f, 1, .8f) : ColorRGBA(1, .38f, .22f, .68f));
    }
    // Render glowing canyon extraction corridor between cleared rescue pockets toward the safe camp.
    constexpr Vector2 corridor[] = {
        {30.8f, 10.8f}, {38.5f, 6.5f}, {42.5f, 13.0f}, {42.5f, 18.5f}, {37.5f, 19.5f}, {24.5f, 20.5f}};
    const int activeSegments = state.surveyMarkers >= 3 ? 5 : state.surveyMarkers;
    for (int seg = 0; seg < activeSegments; ++seg)
    {
        auto p0 = surface.Project(corridor[seg]);
        auto p1 = surface.Project(corridor[seg + 1]);
        if (p0 && p1)
        {
            const auto s0 = Drawing::WorldToScreen(p0->x, p0->y, height(corridor[seg]) * 44.f + 22.f);
            const auto s1 = Drawing::WorldToScreen(p1->x, p1->y, height(corridor[seg + 1]) * 44.f + 22.f);
            Drawing::DrawLine(s0, s1, {.32f, .98f, .84f, .58f}, 4.f);
            Drawing::DrawLine(s0, s1, {.76f, 1.f, .94f, .85f}, 1.5f);
        }
    }
    if (state.generatorRestored)
    {
        // "멈추지 않는 바늘": isolated N-0 breaker gauge keeps pulsing faintly even after restoration.
        const float gaugePulse = .45f + .55f * std::fabs(std::sin(Game::Get().GetState().animationTimeSeconds * 2.8f));
        glow({13.5f, 10.5f}, 30, 12 + gaugePulse * 6.f, {.42f, .92f, 1.f, .55f + .35f * gaugePulse});
        if (auto gp = surface.Project({10.5f, 9.7f}))
        {
            Drawing::AddPointLight(*gp, height({10.5f, 9.7f}) + 1.2f, 9.f, {.38f, .92f, .86f}, 1.15f);
        }
    }
    if (state.portableLightRepaired)
    {
        glow({9.5f, 13.5f}, 35, 18, {1, .82f, .5f});
        glow({21.4f, 23.0f}, 37, 24, {1, .82f, .5f});
        if (auto lp = surface.Project({21.4f, 23.0f}))
        {
            Drawing::AddPointLight(*lp, height({21.4f, 23.0f}) + 1.1f, 8.5f, {1.f, .82f, .48f}, 1.25f);
        }
    }
    if (state.vehicleRepaired)
    {
        glow({23.0f, 19.2f}, 24, 14, {.38f, .96f, .86f, .72f});
    }
    // Show floating world markers for ALL active uncompleted Frontier sites (true free-order Sites A/B/C!)
    // while keeping non-overlapping nearest/nearby optional markers clean.
    auto optionalDone = [&](ChapterAction action) {
        const char *id = action == ChapterAction::RiaTalk    ? "chapter1/followup/ria"
                         : action == ChapterAction::KainTalk ? "chapter1/followup/kain"
                                                             : nullptr;
        if (!id)
        {
            return false;
        }
        const auto &scenes = Game::Get().GetState().dialogue.scenes;
        auto it = scenes.find(id);
        return it != scenes.end() && it->second.phase == DialoguePhase::Completed;
    };
    const auto playerLocal = surface.Local(Game::Get().GetState().playerPosition);
    ChapterInteraction nearestAct{};
    const bool hasNearestAct = level.NearestInteraction(nearestAct);
    const auto clues = level.Interactions();
    std::vector<const ChapterInteraction *> drawnMarkers;
    auto pushMarker = [&](const ChapterInteraction &clue) {
        for (const auto *existing : drawnMarkers)
        {
            if (Game::Distance(existing->position, clue.position) < 4.5f)
            {
                return;
            }
        }
        drawnMarkers.push_back(&clue);
    };
    if (hasNearestAct && nearestAct.action != ChapterAction::Exit && !optionalDone(nearestAct.action))
    {
        for (const auto &clue : clues)
        {
            if (clue.action == nearestAct.action && Game::Distance(clue.position, nearestAct.position) < .5f)
            {
                pushMarker(clue);
                break;
            }
        }
    }
    for (const auto &clue : clues)
    {
        if (clue.action == ChapterAction::Exit || clue.action == ChapterAction::ConvoySupply ||
            optionalDone(clue.action))
        {
            continue;
        }
        const float dist = Game::Distance(playerLocal, clue.position);
        const bool isOpt = ChapterOneLevel::IsOptionalConversation(clue.action) ||
                           clue.action == ChapterAction::PortableLight ||
                           clue.action == ChapterAction::Vehicle ||
                           clue.action == ChapterAction::DetailLedger;
        if (isOpt && dist > 6.5f)
        {
            continue;
        }
        if (!isOpt && dist <= 28.f)
        {
            pushMarker(clue);
        }
        else if (isOpt)
        {
            pushMarker(clue);
        }
    }
    for (const auto *m : drawnMarkers)
    {
        if (auto p = surface.Project(m->position))
        {
            float z = height(m->position);
            renderqueue::PushMatrix();
            renderqueue::Translate(0, -z * WorldCamera::IsoZScale(), z * (1296.f / 44));
            Drawing::DrawInteractionMarker(*p, m->label,
                                           ChapterOneLevel::IsOptionalConversation(m->action)
                                               ? ColorRGBA(.4f, .85f, .8f)
                                               : ColorRGBA(.9f, .78f, .4f));
            renderqueue::PopMatrix();
        }
    }
    for (const auto &tracer : state.tracers)
    {
        auto first = surface.Project(tracer.start), last = surface.Project(tracer.end);
        if (!first || !last)
        {
            continue;
        }
        Drawing::DrawLine(
            Drawing::WorldToScreen(first->x, first->y,
                                   height(tracer.start) * 44 + models::WorldScale::aimHeightPixels),
            Drawing::WorldToScreen(last->x, last->y,
                                   height(tracer.end) * 44 + models::WorldScale::aimHeightPixels),
            tracer.npcOwned ? ColorRGBA(.3f, .85f, 1, tracer.remaining / .12f)
                            : ColorRGBA(1, .74f, .3f, tracer.remaining / .12f),
            2);
    }
}
} // namespace
struct PlanetScene::Data
{
    struct Entry
    {
        std::shared_ptr<const world::SurfaceChunk> chunk;
        std::unique_ptr<models::Model> model;
        std::unique_ptr<models::Model> cutawayModel;
    };
    std::map<world::ChunkKey, Entry> meshes;
    std::unique_ptr<models::Model> fallback;
    std::unique_ptr<models::Model> frontierGround;
    world::TangentFrame fallbackFrame;
    double fallbackRadius = 0;
    std::uint64_t epoch = 0;
};
PlanetScene::PlanetScene() : data(std::make_unique<Data>())
{
}
PlanetScene::~PlanetScene() = default;
void PlanetScene::ResetResources()
{
    for (const auto &entry : data->meshes)
    {
        GameRenderer::Get().Backend().ReleaseModel(*entry.second.model);
        if (entry.second.cutawayModel)
        {
            GameRenderer::Get().Backend().ReleaseModel(*entry.second.cutawayModel);
        }
    }
    data->meshes.clear();
    if (data->frontierGround)
    {
        GameRenderer::Get().Backend().ReleaseModel(*data->frontierGround);
        data->frontierGround.reset();
    }
    if (data->fallback)
    {
        GameRenderer::Get().Backend().ReleaseModel(*data->fallback);
        data->fallback.reset();
    }
    data->epoch = 0;
}
// Shared geometry for the planet projection and the two sealed interiors.
// Evaluate the basis once per ring instead of querying terrain height at every vertex.
template <typename Project>
static void DrawSagaField(const Project &project)
{
    const auto &arc = story::StoryArc::Get();
    const auto &s = arc.State();
    using T = story::SagaTask;
    const auto task = arc.ActiveTask();
    if (task == T::None) return;
    const auto sites = arc.FieldSites();
    const auto &f = s.field;
    const ColorRGBA mint{.23f, 1.f, .83f, .98f}, gold{1.f, .77f, .33f, .94f};
    const ColorRGBA red{1.f, .32f, .19f, .94f}, blue{.39f, .8f, 1.f, .9f};
    const float pi = 3.14159265f;
    if (task == T::Manifests && arc.PatrolAvailable())
    {
        for (int i = 0; i < 2; ++i)
        {
            const Vector2 origin = arc.WatchOrigin(i);
            const auto base = project(origin);
            if (!base) continue;
            const auto light = f.hint > 0.f ? mint : f.exposure > 0.f || f.alert ? red : gold;
            const auto reach = [](Vector2 c, float a, float d) {
                return Vector2{c.x + std::cos(a) * d, c.y + std::sin(a) * d};
            };
            Drawing::DrawGlow(*base, 24.f, light);
            auto prev = base;
            for (int r = 0; r <= 16; ++r)
            {
                const float a = arc.WatchAngle(i) + (float(r) / 8.f - 1.f) * arc.kWatchHalfAngle;
                float lo = 0.f, hi = arc.kWatchRange;
                for (int j = 0; j < 7; ++j)
                {
                    const float mid = (lo + hi) * .5f;
                    if (arc.HasLineOfSight(origin, reach(origin, a, mid))) lo = mid;
                    else hi = mid;
                }
                const auto edge = project(reach(origin, a, lo));
                if (edge && prev)
                {
                    if (r && f.hint <= 0.f)
                        Drawing::DrawPolygon({*base, *prev, *edge}, {light.r, light.g, light.b, .2f});
                    Drawing::DrawLine(*prev, *edge, light, 1.4f);
                    if (r == 16) Drawing::DrawLine(*edge, *base, light, 1.4f);
                }
                prev = edge;
            }
        }
    }
    if (task == T::Pumps && arc.SurgeX() >= 0.f)
    {
        const float x = arc.SurgeX();
        for (int i = 2; i < 34; ++i)
        {
            const auto a = project({x, float(i)}), b = project({x, float(i + 1)});
            if (!a || !b) continue;
            const bool safe = f.hint > 0.f || !arc.HasLineOfSight({45.f, i + .5f}, {x, i + .5f});
            Drawing::DrawLine(*a, *b, safe ? ColorRGBA(.2f, .9f, .85f, .38f) : red, safe ? 2.f : 4.f);
            if (!safe) Drawing::DrawGlow(*a, 17.f, {.24f, .74f, 1.f, .38f});
        }
    }
    if (task == T::Escort)
        for (size_t i = 1; i < sites.size(); ++i)
        {
            const auto a = project(sites[i - 1].point), b = project(sites[i].point);
            if (a && b) Drawing::DrawLine(*a, *b, gold, 2.f);
        }
    if (task == T::Bearings && s.saga.bearings)
    {
        const auto p = s.saga.firstBearing;
        const float len = Game::Distance(p, {22, 15});
        const Vector2 end{p.x + (22 - p.x) * 19.f / len, p.y + (15 - p.y) * 19.f / len};
        const auto a = project(p), b = project(end);
        if (a && b)
        {
            Drawing::DrawLine(*a, *b, blue, 3.f);
            Drawing::DrawGlow(*a, 22.f, blue);
        }
    }
    const auto hint = task == T::Constellation && f.hint > 0.f ? arc.FieldTarget({}) : std::nullopt;
    for (size_t i = 0; i < sites.size(); ++i)
    {
        const auto &site = sites[i];
        if (site.complete && task == T::Drift) continue;
        const auto p = site.point;
        const auto center = project(p), east = project({p.x + 1.f, p.y}), north = project({p.x, p.y + 1.f});
        if (!center || !east || !north) continue;
        const bool marked = hint && Game::Distance(*hint, p) < .1f;
        const bool focused = f.focus == int(i);
        const ColorRGBA tint = site.complete ? ColorRGBA(.39f, .68f, .63f, .42f) :
            marked || focused ? mint : task == T::Escort && !i ? (f.lost > 0.f ? red : blue) : gold;
        const auto offset = [&](float x, float y) {
            return Vector2{center->x + x * (east->x - center->x) + y * (north->x - center->x),
                           center->y + x * (east->y - center->y) + y * (north->y - center->y)};
        };
        const auto edge = [&](float angle) {
            return offset(site.radius * std::cos(angle), site.radius * std::sin(angle));
        };
        if (task == T::Drift)
        {
            const bool predict = f.hint > 0.f;
            for (int j = 1; j <= 12; ++j)
            {
                const auto trail = arc.DriftPosition(int(i), j * (predict ? .32f : -.18f));
                const auto dot = offset(trail.x - p.x, trail.y - p.y);
                Drawing::DrawGlow(dot, predict ? 9.f : 6.f, {.24f, .94f, 1.f, .94f - .055f * j});
            }
        }
        for (int j = 0; j < 32; ++j)
        {
            const float a = float(j) * pi / 16.f;
            const bool filled = focused && j < f.hold * 32.f;
            Drawing::DrawLine(edge(a), edge(a + pi / 16.f), filled ? ColorRGBA(.94f, 1.f, 1.f) : tint,
                              filled || marked ? 4.f : 1.8f);
        }
        if (site.complete) continue;
        const float size = 16.f + 4.f * std::sin(f.clock * 5.f);
        Drawing::DrawGlow(*center, size * (marked || task == T::Escort ? 1.9f : 1.f), tint);
        if (*site.name)
            Drawing::DrawWorldNameplate({center->x, center->y - 20.f}, site.name, tint);
    }
}

void PlanetScene::Draw()
{
    auto started = std::chrono::steady_clock::now();
    const auto session = Game::Get().Surface();
    if (!session || !session->Ready())
    {
        return;
    }
    WorldView view;
    auto snapshot = session->Stream().Snapshot();
    {
        rendering::SceneLighting light;
        const std::string_view planetId = session->Planet().id;
        if (planetId == "nereus")
        {
            // Luminous oceanic archipelago: crisp marine sun, turquoise sky bounce, glistening sea haze.
            light.keyDirection = {-.34f, -.42f, .84f};
            light.keyColor = {1.14f, 1.10f, 1.00f};
            light.keyIntensity = 1.28f;
            light.skyColor = {.48f, .86f, .96f};
            light.groundColor = {.38f, .54f, .56f};
            light.ambientIntensity = .88f;
            light.rimColor = {.38f, .94f, .98f};
            light.rimIntensity = .38f;
            light.exposure = 1.25f;
            light.shadowStrength = .34f;
            light.atmosphereColor = {.40f, .78f, .86f};
            light.atmosphereStrength = .16f;
            light.shadowTint = {.025f, .072f, .125f};
            light.bloomIntensity = .48f;
            light.colorGrade = {.97f, 1.025f, 1.045f};
            light.saturation = 1.11f;
        }
        else if (planetId == "arka")
        {
            // Orbital twilight & obsidian monoliths: silver-violet sun, deep indigo sky, high-contrast neon rim.
            light.keyDirection = {-.48f, -.36f, .74f};
            light.keyColor = {1.06f, .96f, 1.14f};
            light.keyIntensity = 1.18f;
            light.skyColor = {.42f, .50f, .86f};
            light.groundColor = {.30f, .28f, .40f};
            light.ambientIntensity = .78f;
            light.rimColor = {.56f, .84f, 1.02f};
            light.rimIntensity = .44f;
            light.exposure = 1.22f;
            light.shadowStrength = .38f;
            light.atmosphereColor = {.34f, .38f, .66f};
            light.atmosphereStrength = .19f;
            light.shadowTint = {.030f, .028f, .095f};
            light.bloomIntensity = .58f;
            light.colorGrade = {.98f, .985f, 1.06f};
            light.saturation = 1.12f;
        }
        else if (planetId == "seira")
        {
            // Sun-baked arid canyon frontier: golden-amber sun, warm terracotta bounce, dusty ochre atmosphere.
            light.keyDirection = {-.44f, -.38f, .76f};
            light.keyColor = {1.20f, .96f, .78f};
            light.keyIntensity = 1.28f;
            light.skyColor = {.74f, .68f, .72f};
            light.groundColor = {.64f, .44f, .32f};
            light.ambientIntensity = .84f;
            light.rimColor = {1.00f, .74f, .48f};
            light.rimIntensity = .34f;
            light.exposure = 1.22f;
            light.shadowStrength = .36f;
            light.atmosphereColor = {.78f, .62f, .48f};
            light.atmosphereStrength = .17f;
            light.shadowTint = {.075f, .042f, .048f};
            light.bloomIntensity = .42f;
            light.colorGrade = {1.04f, .995f, .96f};
            light.saturation = 1.09f;
        }
        else if (planetId == "orren")
        {
            // High-gravity cryo-alpine world: pale glacial sun, vivid arctic sky, frosty rim.
            light.keyDirection = {-.32f, -.46f, .82f};
            light.keyColor = {1.08f, 1.12f, 1.18f};
            light.keyIntensity = 1.24f;
            light.skyColor = {.54f, .76f, 1.00f};
            light.groundColor = {.58f, .68f, .78f};
            light.ambientIntensity = .88f;
            light.rimColor = {.70f, .92f, 1.02f};
            light.rimIntensity = .38f;
            light.exposure = 1.22f;
            light.shadowStrength = .33f;
            light.atmosphereColor = {.58f, .76f, .92f};
            light.atmosphereStrength = .15f;
            light.shadowTint = {.035f, .062f, .135f};
            light.bloomIntensity = .44f;
            light.colorGrade = {.97f, 1.01f, 1.055f};
            light.saturation = 1.07f;
        }
        else
        {
            // Erma temperate frontier colony: warm sunlit ivory key, crisp cerulean sky, clean cyan rim.
            light.keyDirection = {-.36f, -.44f, .80f};
            light.keyColor = {1.14f, 1.07f, .96f};
            light.keyIntensity = 1.26f;
            light.skyColor = {.58f, .80f, .98f};
            light.groundColor = {.48f, .46f, .42f};
            light.ambientIntensity = .86f;
            light.rimColor = {.54f, .86f, .98f};
            light.rimIntensity = .35f;
            light.exposure = 1.24f;
            light.shadowStrength = .34f;
            light.atmosphereColor = {.50f, .74f, .88f};
            light.atmosphereStrength = .13f;
            light.shadowTint = {.035f, .060f, .115f};
            light.bloomIntensity = .46f;
            light.colorGrade = {.995f, 1.015f, 1.035f};
            light.saturation = 1.09f;
        }
        const auto loc = Game::Get().PlanetLocation().value_or(session->Location());
        if (loc.regionId != "overworld" && snapshot->planet)
        {
            const auto kind = snapshot->planet->Region(loc.regionId).definition.kind;
            if (kind == world::RegionKind::AncientRuins)
            {
                light.keyDirection = {-.42f, -.38f, .78f};
                light.keyColor = {.96f, 1.00f, 1.12f};
                light.skyColor = {.52f, .64f, .92f};
                light.groundColor = {.38f, .38f, .50f};
                light.rimColor = {.56f, .84f, 1.04f};
                light.rimIntensity = .42f;
                light.bloomIntensity = (std::max)(light.bloomIntensity, .54f);
            }
            else if (kind == world::RegionKind::Outlaw)
            {
                light.keyDirection = {-.50f, -.34f, .74f};
                light.keyColor = {1.16f, .94f, .78f};
                light.skyColor = {.66f, .66f, .74f};
                light.groundColor = {.56f, .44f, .34f};
                light.rimColor = {.98f, .64f, .40f};
                light.rimIntensity = .34f;
            }
            else if (kind == world::RegionKind::Mine)
            {
                light.keyDirection = {-.44f, -.40f, .78f};
                light.keyColor = {1.12f, 1.00f, .84f};
                light.skyColor = {.62f, .72f, .84f};
                light.groundColor = {.54f, .46f, .36f};
            }
        }
        const auto &arc = story::StoryArc::Get().State();
        if (Game::Get().SurfaceCities() && Game::Get().SurfaceCities()->ActiveCity() == 0)
        {
            if (arc.cityPhase == story::CityPhase::Uneasy)
            {
                light.keyColor = {.92f, .96f, 1.06f};
                light.groundColor = {.36f, .40f, .48f};
                light.atmosphereColor = {.42f, .54f, .70f};
                light.atmosphereStrength = .16f;
            }
            else if (arc.cityPhase == story::CityPhase::Evacuation)
            {
                light.keyColor = {1.12f, .74f, .60f};
                light.skyColor = {.50f, .40f, .64f};
                light.groundColor = {.36f, .26f, .34f};
                light.rimColor = {1.00f, .56f, .42f};
                light.rimIntensity = .44f;
                light.atmosphereColor = {.64f, .34f, .38f};
                light.atmosphereStrength = .20f;
                light.shadowTint = {.075f, .025f, .055f};
                light.bloomIntensity = .58f;
            }
            else if (arc.cityPhase == story::CityPhase::Recovery)
            {
                light.keyColor = {.96f, .98f, 1.04f};
                light.skyColor = {.58f, .72f, .84f};
                light.groundColor = {.44f, .48f, .52f};
            }
        }
        GameRenderer::Get().Backend().SetLighting(light);
    }
    const auto terrainView = Game::Get().SurfaceTerrainView();
    auto &d = *data;
    if (d.epoch != snapshot->statistics.epoch)
    {
        ResetResources();
        d.epoch = snapshot->statistics.epoch;
    }
    std::vector<std::shared_ptr<const world::SurfaceChunk>> visible;
    for (const auto &chunk : snapshot->chunks)
    {
        if (world::SurfaceGeometry::Distance(session->Planet().radiusMeters, terrainView.center,
                                             chunk->frame.origin) <
            chunk->radiusMeters + terrainView.radiusMeters)
        {
            visible.push_back(chunk);
        }
    }
    std::sort(visible.begin(), visible.end(), [&](const auto &a, const auto &b) {
        return world::SurfaceGeometry::Dot(a->frame.origin.normal, terrainView.center.normal) >
               world::SurfaceGeometry::Dot(b->frame.origin.normal, terrainView.center.normal);
    });
    if (visible.size() > 32)
    {
        visible.resize(32);
    }
    for (auto it = d.meshes.begin(); it != d.meshes.end();)
    {
        const bool keep = std::any_of(visible.begin(), visible.end(),
                                      [&](const auto &chunk) { return chunk->key == it->first; });
        if (!keep)
        {
            GameRenderer::Get().Backend().ReleaseModel(*it->second.model);
            if (it->second.cutawayModel)
            {
                GameRenderer::Get().Backend().ReleaseModel(*it->second.cutawayModel);
            }
            it = d.meshes.erase(it);
        }
        else
        {
            ++it;
        }
    }
    unsigned uploads = 0;
    // Small, bounded safety patch is always available while CPU chunks or GPU uploads catch up.
    const double fallbackRecenter = (std::max)(48., terrainView.radiusMeters * .30);
    if (!d.fallback ||
        world::SurfaceGeometry::Distance(session->Planet().radiusMeters, d.fallbackFrame.origin,
                                         terrainView.center) > fallbackRecenter ||
        std::abs(d.fallbackRadius - terrainView.radiusMeters) > (std::max)(2., terrainView.radiusMeters * .08))
    {
        world::SurfaceChunk coarse;
        coarse.key.planetId = session->Planet().id;
        coarse.frame = world::SurfaceGeometry::Frame(terrainView.center);
        coarse.cells = 16;
        const double step = terrainView.radiusMeters / 8;
        for (unsigned y = 0; y <= coarse.cells; ++y)
        {
            for (unsigned x = 0; x <= coarse.cells; ++x)
            {
                auto point =
                    world::SurfaceGeometry::Advance(coarse.frame, (double(x) - 8) * step,
                                                    (double(y) - 8) * step, session->Planet().radiusMeters)
                        .origin;
                point.altitudeMeters = snapshot->planet->terrain.Height(point);
                auto biome = snapshot->planet->terrain.Environment(point, point.altitudeMeters, 0).biome;
                coarse.vertices.push_back({point, point.normal, biome});
            }
        }
        if (d.fallback)
        {
            GameRenderer::Get().Backend().ReleaseModel(*d.fallback);
        }
        d.fallback = SurfaceModel(coarse, session->Planet().radiusMeters, false);
        d.fallbackFrame = coarse.frame;
        d.fallbackRadius = terrainView.radiusMeters;
        ++uploads;
    }
    for (const auto &chunk : visible)
    {
        if (uploads >= 2 || std::chrono::steady_clock::now() - started > std::chrono::milliseconds(2))
        {
            break;
        }
        if (d.meshes.count(chunk->key))
        {
            continue;
        }
        auto model = SurfaceModel(*chunk, session->Planet().radiusMeters, true);
        d.meshes.emplace(chunk->key, Data::Entry{chunk, std::move(model)});
        ++uploads;
    }
    const auto frustum = ScreenFrustum::Current();
    const auto &w = Game::Get().GetState();
    const bool underpassCutaway = w.underpassBlend > .08f;
    const auto playerScreen =
        Drawing::WorldToScreen(w.playerPosition.x, w.playerPosition.y,
                               float(session->Local(session->Pose().origin).z / 2) * WorldCamera::IsoZScale());
    auto &backend = GameRenderer::Get().Backend();
    backend.BeginModels();
    DrawSurfaceModel(*d.fallback, d.fallbackFrame, *session, underpassCutaway ? -3.8f : -3.4f);
    for (const auto &chunk : visible)
    {
        auto it = d.meshes.find(chunk->key);
        if (it == d.meshes.end())
        {
            continue;
        }
        const auto cp = SurfaceProjection(chunk->frame.origin, session->Origin(), session->Planet().radiusMeters);
        const auto cscr =
            Drawing::WorldToScreen(float(cp.x / 2), float(cp.y / 2), float(cp.z / 2) * WorldCamera::IsoZScale());
        const float cpadH = float(chunk->radiusMeters) * 28.f + 260.f;
        const float cpadV = float(chunk->radiusMeters) * WorldCamera::IsoYScale() + 480.f;
        if (frustum.Visible(cscr, cpadH, cpadH, cpadV, cpadV))
        {
            const models::Model *drawMod = it->second.model.get();
            if (underpassCutaway)
            {
                const bool hasUnderpass = std::any_of(
                    chunk->contactRoads.begin(), chunk->contactRoads.end(), [](const auto &cr) {
                        return cr.layered &&
                               (cr.kind == world::StreetKind::Underpass || cr.kind == world::StreetKind::UnderpassRamp);
                    });
                if (hasUnderpass)
                {
                    if (!it->second.cutawayModel)
                    {
                        it->second.cutawayModel =
                            SurfaceModel(*chunk, session->Planet().radiusMeters, true, true);
                    }
                    drawMod = it->second.cutawayModel.get();
                }
            }
            DrawSurfaceModel(*drawMod, it->second.chunk->frame, *session);
        }
    }
    // CQ-04B: Render delivered v4 3D road segments, intersection roundabouts, 4-aspect signal gantries,
    // pedestrian signal poles, streetscape props, and grade-separated cutaway guides for active surface chunks.
    {
        const double planetRadius = session->Planet().radiusMeters;
        const int urgentAxis = (CivicJustice::State().wanted >= 2) ? 0 : -1;
        const bool flashPhase = std::fmod(w.animationTimeSeconds * 2.5f, 1.f) < .5f;
        const std::array<const models::Model *, 5> signalModels{
            models::ModelLibrary::Cq04b("signal_gantry_4aspect_red"),
            models::ModelLibrary::Cq04b("signal_gantry_4aspect_amber"),
            models::ModelLibrary::Cq04b("signal_gantry_4aspect_green"),
            models::ModelLibrary::Cq04b("signal_gantry_4aspect_left"),
            models::ModelLibrary::Cq04b("signal_gantry_4aspect_green_left")};
        const std::array<const models::Model *, 3> pedestrianModels{
            models::ModelLibrary::Cq04b("signal_pedestrian_pole_stop"),
            models::ModelLibrary::Cq04b("signal_pedestrian_pole_walk"),
            models::ModelLibrary::Cq04b("signal_pedestrian_pole_flash")};
        const auto *mYield = models::ModelLibrary::Cq04b("sign_roundabout_yield");
        const auto *mLight = models::ModelLibrary::Cq04b("prop_streetlight_modern");
        const auto *mPlanter = models::ModelLibrary::Cq04b("prop_plaza_planter");
        const auto *mShelter = models::ModelLibrary::Cq04b("prop_transit_shelter");
        const auto *mBench = models::ModelLibrary::Cq04b("prop_bench");
        const auto *mBollard = models::ModelLibrary::Cq04b("prop_bollard");
        const auto *mRoadLocal = models::ModelLibrary::Cq04b("road_local_2lane_16m");
        const auto *mRoadCollector = models::ModelLibrary::Cq04b("road_collector_4lane_16m");
        const auto *mRoadArterial = models::ModelLibrary::Cq04b("road_arterial_6lane_16m");
        const auto *mRoadRing = models::ModelLibrary::Cq04b("road_ring_4lane_16m");
        const auto *mRoadHighway = models::ModelLibrary::Cq04b("road_highway_regional_16m_guardrail");
        const auto *mTaper6to4 = models::ModelLibrary::Cq04b("road_taper_6to4_32m");
        const auto *mTaper4to2 = models::ModelLibrary::Cq04b("road_taper_4to2_24m");
        const auto *mTaper6to2 = models::ModelLibrary::Cq04b("road_taper_6to2_32m");
        const auto *mViaduct = models::ModelLibrary::Cq04b("elevated_viaduct_4lane_16m");
        const auto *mBridge4 = models::ModelLibrary::Cq04b("bridge_4lane_32m");
        const auto *mBridge2 = models::ModelLibrary::Cq04b("bridge_2lane_32m");
        const auto *mPlaza = models::ModelLibrary::Cq04b("plaza_tile_8m");
        const auto *mRound1 = models::ModelLibrary::ColonyV4("Roundabout_Modular_v4_1Lane")
                                  ? models::ModelLibrary::ColonyV4("Roundabout_Modular_v4_1Lane")
                                  : models::ModelLibrary::Cq04b("junc_roundabout_1lane");
        const auto *mRound2 = models::ModelLibrary::ColonyV4("Roundabout_Modular_v4_2Lane")
                                  ? models::ModelLibrary::ColonyV4("Roundabout_Modular_v4_2Lane")
                                  : models::ModelLibrary::Cq04b("junc_roundabout_2lane");
        const auto *mUnderpassPortal =
            models::ModelLibrary::ColonyV4(underpassCutaway ? "Underpass_Portal_v4_Cutaway" : "Underpass_Portal_v4");
        const auto *mUnderpassWall =
            models::ModelLibrary::ColonyV4(underpassCutaway ? "Underpass_TunnelWall_v4_Cutaway"
                                                            : "Underpass_TunnelWall_v4");
        const auto *mElevGirder = models::ModelLibrary::ColonyV4("Elevated_GirderPier_v4");
        const auto *mElevParapet = models::ModelLibrary::ColonyV4("Elevated_Parapet_v4");
        const auto *mElevRampParapet = models::ModelLibrary::ColonyV4("Elevated_Parapet_v4_RampEnd");
        const auto *mFrontierRoadCap = models::ModelLibrary::ColonyV4("Frontier_RoadEndCap_v4");
        const auto playerWorld = session->Pose().origin;
        auto lightCol = [](TrafficLight l) {
            return l == TrafficLight::Green   ? ColorRGBA(.18f, 1.f, .76f)
                   : l == TrafficLight::Amber ? ColorRGBA(1.f, .72f, .16f)
                                              : ColorRGBA(.96f, .22f, .28f);
        };
        for (const auto &chunk : visible)
        {
            if (chunk->roads.empty() && chunk->intersections.empty())
            {
                continue;
            }
            const auto cp = SurfaceProjection(chunk->frame.origin, session->Origin(), planetRadius);
            const auto cscr =
                Drawing::WorldToScreen(float(cp.x * .5), float(cp.y * .5), float(cp.z * .5) * WorldCamera::IsoZScale());
            const float cpadH = float(chunk->radiusMeters) * 28.f + 260.f;
            const float cpadV = float(chunk->radiusMeters) * WorldCamera::IsoYScale() + 480.f;
            if (!frustum.Visible(cscr, cpadH, cpadH, cpadV, cpadV))
            {
                continue;
            }
            struct ProjectedInter
            {
                float x, y, z, rW;
            };
            std::vector<ProjectedInter> projInters;
            projInters.reserve(chunk->intersections.size());
            for (const auto &inter : chunk->intersections)
            {
                const auto ip = SurfaceProjection(inter.center, session->Origin(), planetRadius);
                projInters.push_back(
                    {float(ip.x * 0.5), float(ip.y * 0.5), float(ip.z * 0.5), float(inter.radiusMeters * 0.5)});
            }
            auto clearOfIntersections = [&](Vector2 posW, float extraPadW) -> bool {
                for (const auto &pi : projInters)
                {
                    if (std::hypot(posW.x - pi.x, posW.y - pi.y) < pi.rW + extraPadW)
                    {
                        return false;
                    }
                }
                return true;
            };
            // 1) CQ-04B 3D road segments & modern streetscape along city streets near the camera.
            for (size_t rIdx = 0; rIdx < chunk->roads.size(); ++rIdx)
            {
                const auto &road = chunk->roads[rIdx];
                if (road.points.size() < 2)
                {
                    continue;
                }
                auto sampleGround = [&](const world::SurfacePoint &pt) -> double {
                    const auto uv = world::CubeSphere::Coordinates(chunk->key, pt);
                    if (uv[0] >= 0. && uv[0] <= 1. && uv[1] >= 0. && uv[1] <= 1.)
                    {
                        return chunk->TerrainContact(pt).heightMeters;
                    }
                    return snapshot->planet->terrain.Sample(pt).elevationMeters;
                };
                if (road.kind == world::StreetKind::Underpass || road.kind == world::StreetKind::UnderpassRamp)
                {
                    // Place authored Stage 4 Underpass_Portal_v4 / Underpass_TunnelWall_v4 (and Cutaway variants)
                    // directly along the buried tunnel & portal transitions, then fall through to render the
                    // real 3D CQ-04B road_collector_4lane_16m driving deck along the entire ramp & tunnel floor.
                    if (mUnderpassPortal || mUnderpassWall)
                    {
                        for (size_t i = 1; i < road.points.size(); ++i)
                        {
                            const auto &pA = road.points[i - 1];
                            const auto &pB = road.points[i];
                            const double gA = sampleGround(pA);
                            const double gB = sampleGround(pB);
                            const double dA = gA - pA.altitudeMeters;
                            const double dB = gB - pB.altitudeMeters;
                            const double midD = (dA + dB) * .5;
                            if (midD < 2.9)
                            {
                                continue;
                            }
                            const auto pa = SurfaceProjection(pA, session->Origin(), planetRadius);
                            const auto pb = SurfaceProjection(pB, session->Origin(), planetRadius);
                            const float ax = float(pa.x * .5), ay = float(pa.y * .5), az = float(pa.z * .5);
                            const float bx = float(pb.x * .5), by = float(pb.y * .5), bz = float(pb.z * .5);
                            const float segLenW = std::hypot(bx - ax, by - ay);
                            if (segLenW < 0.1f)
                            {
                                continue;
                            }
                            const float mx = (ax + bx) * .5f, my = (ay + by) * .5f;
                            const float gMidZ = float(((gA + gB) * .5 - session->Origin().origin.altitudeMeters) * .5);
                            const auto mScr = Drawing::WorldToScreen(mx, my, ((az + bz) * .5f) * WorldCamera::IsoZScale());
                            if (!frustum.Visible(mScr, 480.f, 480.f, 380.f, 380.f))
                            {
                                continue;
                            }
                            const bool isPortalSeg = (dA < 3.6 && dB >= 3.1) || (dB < 3.6 && dA >= 3.1);
                            const models::Model *uMod = (isPortalSeg && mUnderpassPortal) ? mUnderpassPortal : mUnderpassWall;
                            if (!uMod || !uMod->resourceId)
                            {
                                continue;
                            }
                            const float yaw = std::atan2(by - ay, bx - ax) + ((isPortalSeg && dB < dA) ? kPi : 0.f);
                            const auto &uRes = models::ResourceAssets::Get(uMod->resourceId);
                            const float uSpanX = (std::max)(0.5f, uRes.maximum.x - uRes.minimum.x);
                            const float uMidX = (uRes.minimum.x + uRes.maximum.x) * .5f;
                            const float sX = segLenW / uSpanX;
                            const float fx = std::cos(yaw), fy = std::sin(yaw);
                            const float ux = mx - fx * (uMidX * sX);
                            const float uy = my - fy * (uMidX * sX);
                            models::Transform3D tr;
                            tr.yaw = yaw;
                            tr.position.z = gMidZ;
                            Drawing::DrawModel3D(*uMod, Drawing::WorldToScreen(ux, uy), {sX, 1.f, 1.f}, tr,
                                                 (ux + uy) * 36.f, {});
                        }
                    }
                }
                if (road.surface != world::RoadSurface::Paved)
                {
                    // Unpaved outer dirt/gravel roads are textured directly via triplanar PBR in SurfaceModel
                    // without asphalt GLB overlays, guardrails, or urban streetlights.
                    continue;
                }
                // Render width-transition Taper streets with authored CQ-04B road_taper_{6to4,4to2,6to2} models
                // (plus wide/narrow straight street extensions when the edge exceeds the canonical taper length).
                if (road.kind == world::StreetKind::Taper && road.startWidthMeters > 0.1)
                {
                    const int startLanes = JunctionLanes(road.startWidthMeters);
                    const int endLanes = JunctionLanes(road.widthMeters);
                    if (startLanes != endLanes)
                    {
                        const int wideLanes = (std::max)(startLanes, endLanes);
                        const int narrowLanes = (std::min)(startLanes, endLanes);
                        const bool reversed = startLanes < endLanes;
                        const models::Model *taperMod =
                            (wideLanes == 6 && narrowLanes == 2)   ? mTaper6to2
                            : (wideLanes == 6 && narrowLanes == 4) ? mTaper6to4
                                                                   : mTaper4to2;
                        if (taperMod && taperMod->resourceId)
                        {
                            const auto &pStart = reversed ? road.points.back() : road.points.front();
                            const auto &pEnd = reversed ? road.points.front() : road.points.back();
                            const auto pa = SurfaceProjection(pStart, session->Origin(), planetRadius);
                            const auto pb = SurfaceProjection(pEnd, session->Origin(), planetRadius);
                            const float ax = float(pa.x * .5), ay = float(pa.y * .5), az = float(pa.z * .5);
                            const float bx = float(pb.x * .5), by = float(pb.y * .5), bz = float(pb.z * .5);
                            const float fullLenW = std::hypot(bx - ax, by - ay);
                            const float isoZNow = WorldCamera::IsoZScale();
                            const auto mScr = Drawing::WorldToScreen((ax + bx) * .5f, (ay + by) * .5f,
                                                                     ((az + bz) * .5f) * isoZNow);
                            if (fullLenW >= 0.2f && frustum.Visible(mScr, 760.f, 760.f, 560.f, 560.f))
                            {
                                const float dx = (bx - ax) / fullLenW, dy = (by - ay) / fullLenW;
                                const float yaw = std::atan2(dy, dx);
                                const float pitch = -std::atan2(bz - az, fullLenW);
                                const float wideWidthM = reversed ? float(road.widthMeters) : float(road.startWidthMeters);
                                const float narrowWidthM = reversed ? float(road.startWidthMeters) : float(road.widthMeters);
                                const float wideTargetW = float((wideWidthM + road.sidewalkMeters * 2.) * .5);
                                const float narrowTargetW = float((narrowWidthM + road.sidewalkMeters * 2.) * .5);
                                const auto &tRes = models::ResourceAssets::Get(taperMod->resourceId);
                                const float tSpanX = (std::max)(0.5f, tRes.maximum.x - tRes.minimum.x);
                                const float tSpanY = (std::max)(0.5f, tRes.maximum.y - tRes.minimum.y);
                                auto drawSpan = [&](const models::Model *mod, float d0, float d1, float targetW) {
                                    if (!mod || !mod->resourceId || d1 <= d0 + 0.05f)
                                        return;
                                    const auto &res = models::ResourceAssets::Get(mod->resourceId);
                                    const float spX = (std::max)(0.5f, res.maximum.x - res.minimum.x);
                                    const float spY = (std::max)(0.5f, res.maximum.y - res.minimum.y);
                                    const float minX = res.minimum.x;
                                    const float midY = (res.minimum.y + res.maximum.y) * .5f;
                                    const float segW = (d1 - d0) + 0.08f;
                                    const int tiles = (mod == taperMod) ? 1 : (std::max)(1, int(std::round(segW / spX)));
                                    const float step = segW / float(tiles);
                                    const float sX = step / (spX * std::cos(pitch));
                                    const float sY = targetW / spY;
                                    const float nx = -dy, ny = dx;
                                    for (int t = 0; t < tiles; ++t)
                                    {
                                        const float dStart = (d0 - 0.04f) + float(t) * step;
                                        const float frac = std::clamp(dStart / fullLenW, 0.f, 1.f);
                                        const float zStart = az + (bz - az) * frac + 0.002f;
                                        const float shiftX = -minX * sX;
                                        const float shiftY = -midY * sY;
                                        const Vector2 pos{ax + dx * (dStart + shiftX) + nx * shiftY,
                                                          ay + dy * (dStart + shiftX) + ny * shiftY};
                                        models::Transform3D tr;
                                        tr.yaw = yaw;
                                        tr.pitch = pitch;
                                        tr.position.z = zStart;
                                        Drawing::DrawModel3D(*mod, Drawing::WorldToScreen(pos.x, pos.y),
                                                             {sX, sY, 1.f}, tr, (pos.x + pos.y) * 36.f, {});
                                    }
                                };
                                if (fullLenW > tSpanX + 2.0f)
                                {
                                    const float ext = (fullLenW - tSpanX) * .5f;
                                    drawSpan(JunctionStreet(wideLanes), 0.f, ext, wideTargetW);
                                    drawSpan(taperMod, ext, ext + tSpanX, wideTargetW);
                                    drawSpan(JunctionStreet(narrowLanes), ext + tSpanX, fullLenW, narrowTargetW);
                                }
                                else
                                {
                                    drawSpan(taperMod, 0.f, fullLenW, wideTargetW);
                                }
                                // Keep genuine dead-end check for Taper endpoints too (handled below if needed).
                                if (road.startDeadEnd)
                                {
                                    const auto p0 = SurfaceProjection(road.points.front(), session->Origin(), planetRadius);
                                    const auto p1 = SurfaceProjection(road.points[1], session->Origin(), planetRadius);
                                    const float eyaw = std::atan2(float(p1.y - p0.y), float(p1.x - p0.x)) + kPi;
                                    const float capScale = std::clamp(float(road.startWidthMeters) / 7.5f, .78f, 1.75f);
                                    if (mFrontierRoadCap)
                                    {
                                        models::Transform3D cTr;
                                        cTr.yaw = eyaw;
                                        cTr.position.z = float(p0.z * .5) + 0.01f;
                                        Drawing::DrawModel3D(*mFrontierRoadCap,
                                                             Drawing::WorldToScreen(float(p0.x * .5), float(p0.y * .5)),
                                                             {1.f, capScale, 1.f}, cTr,
                                                             float(p0.x * .5 + p0.y * .5) * 36.f, {});
                                    }
                                }
                                if (road.endDeadEnd)
                                {
                                    const auto p0 = SurfaceProjection(road.points[road.points.size() - 2], session->Origin(), planetRadius);
                                    const auto p1 = SurfaceProjection(road.points.back(), session->Origin(), planetRadius);
                                    const float eyaw = std::atan2(float(p1.y - p0.y), float(p1.x - p0.x));
                                    const float capScale = std::clamp(float(road.widthMeters) / 7.5f, .78f, 1.75f);
                                    if (mFrontierRoadCap)
                                    {
                                        models::Transform3D cTr;
                                        cTr.yaw = eyaw;
                                        cTr.position.z = float(p1.z * .5) + 0.01f;
                                        Drawing::DrawModel3D(*mFrontierRoadCap,
                                                             Drawing::WorldToScreen(float(p1.x * .5), float(p1.y * .5)),
                                                             {1.f, capScale, 1.f}, cTr,
                                                             float(p1.x * .5 + p1.y * .5) * 36.f, {});
                                    }
                                }
                            }
                            continue;
                        }
                    }
                }
                const models::Model *roadMod = nullptr;
                if (road.kind == world::StreetKind::PedestrianPlaza)
                {
                    roadMod = mPlaza;
                }
                else if (road.kind == world::StreetKind::Elevated || road.kind == world::StreetKind::ElevatedRamp ||
                         road.kind == world::StreetKind::Underpass || road.kind == world::StreetKind::UnderpassRamp)
                {
                    // Use flush-origin 4-lane road deck (z = 0) so ramps join surface intersections seamlessly
                    // and underpass/elevated spans carry full PBR asphalt & lane markings without procedural strips.
                    roadMod = mRoadCollector ? mRoadCollector : mViaduct;
                }
                else if (road.kind == world::StreetKind::Bridge)
                {
                    roadMod = (road.lanes <= 2 && road.widthMeters < 9.5 && mBridge2) ? mBridge2 : mBridge4;
                }
                else if (road.kind == world::StreetKind::RingRoad)
                {
                    roadMod = mRoadRing;
                }
                else if (road.sidewalkMeters <= 0. || (road.sidewalkMeters <= 1.2 && road.widthMeters < 9.5))
                {
                    roadMod = mRoadHighway;
                }
                else if (road.widthMeters >= 14.5)
                {
                    roadMod = mRoadArterial;
                }
                else if (road.widthMeters >= 9.5)
                {
                    roadMod = mRoadCollector;
                }
                else
                {
                    roadMod = mRoadLocal;
                }
                if (!roadMod || !roadMod->resourceId)
                {
                    continue;
                }
                const auto &rRes = models::ResourceAssets::Get(roadMod->resourceId);
                const float spanX = (std::max)(0.5f, rRes.maximum.x - rRes.minimum.x);
                const float spanY = (std::max)(0.5f, rRes.maximum.y - rRes.minimum.y);
                const float localMinX = rRes.minimum.x;
                const float localMidY = (rRes.minimum.y + rRes.maximum.y) * .5f;
                const bool gradeSep = road.kind == world::StreetKind::Elevated ||
                                      road.kind == world::StreetKind::ElevatedRamp ||
                                      road.kind == world::StreetKind::Underpass ||
                                      road.kind == world::StreetKind::UnderpassRamp;
                const bool urbanStreet =
                    road.surface == world::RoadSurface::Paved && road.sidewalkMeters >= 1.5 &&
                    road.kind != world::StreetKind::PedestrianPlaza && !gradeSep;
                const float isoZNow = WorldCamera::IsoZScale();
                auto zAbovePalette = [&](double objAlt, const world::SurfacePoint &objPt, Vector2 objScr,
                                         float halfSpanPx) -> models::Palette {
                    models::Palette pal{};
                    if (objAlt <= playerWorld.altitudeMeters + 1.4)
                    {
                        return pal;
                    }
                    const double distM = world::SurfaceGeometry::Distance(planetRadius, playerWorld, objPt);
                    const float zShiftPx = float((objAlt - playerWorld.altitudeMeters) * .5) * isoZNow;
                    const bool overPlayer =
                        distM < 26.0 ||
                        (objScr.y + zShiftPx > playerScreen.y - 48.f && objScr.y < playerScreen.y + 84.f &&
                         std::fabs(objScr.x - playerScreen.x) < halfSpanPx + 115.f);
                    if (!overPlayer)
                    {
                        return pal;
                    }
                    const float depthFactor =
                        Game::Clamp(float((objAlt - playerWorld.altitudeMeters - 1.4) / 2.2), 0.f, 1.f);
                    const float proxFactor = Game::Clamp(float((38.0 - distM) / 14.0), 0.35f, 1.f);
                    const float blend = (std::max)(w.underpassBlend, depthFactor * proxFactor);
                    const float alpha = 1.f + (.22f - 1.f) * blend;
                    pal.body[3] = pal.accent[3] = pal.emission[3] = alpha;
                    return pal;
                };
                for (size_t i = 1; i < road.points.size(); ++i)
                {
                    const auto &pA = road.points[i - 1];
                    const auto &pB = road.points[i];
                    const double midAlt = (pA.altitudeMeters + pB.altitudeMeters) * .5;
                    const world::SurfacePoint midPt{
                        world::SurfaceGeometry::Unit({pA.normal.x + pB.normal.x, pA.normal.y + pB.normal.y,
                                                      pA.normal.z + pB.normal.z}),
                        midAlt};
                    if (story::StoryArc::Get().HasActiveLossZone())
                    {
                        if (story::StoryArc::Get().PointInLossZone(*snapshot->planet, midPt, 2.0))
                        {
                            continue;
                        }
                    }
                    const auto pa = SurfaceProjection(pA, session->Origin(), planetRadius);
                    const auto pb = SurfaceProjection(pB, session->Origin(), planetRadius);
                    const float ax = float(pa.x * .5), ay = float(pa.y * .5), az = float(pa.z * .5);
                    const float bx = float(pb.x * .5), by = float(pb.y * .5), bz = float(pb.z * .5);
                    const float mx = (ax + bx) * .5f, my = (ay + by) * .5f, mz = (az + bz) * .5f;
                    const float segLenW = std::hypot(bx - ax, by - ay);
                    if (segLenW < 0.02f || std::fabs(bz - az) > segLenW * 1.15f)
                    {
                        continue;
                    }
                    const auto mScr = Drawing::WorldToScreen(mx, my, mz * isoZNow);
                    if (!frustum.Visible(mScr, 540.f, 540.f, 420.f, 420.f))
                    {
                        continue;
                    }
                    const auto segPal = zAbovePalette(midAlt, midPt, mScr, segLenW * 28.f + 60.f);
                    const float yaw = std::atan2(by - ay, bx - ax);
                    const float pitch = -std::atan2(bz - az, segLenW);
                    const float dx = (bx - ax) / segLenW;
                    const float dy = (by - ay) / segLenW;
                    const float nx = -dy, ny = dx;
                    const float segFrac = road.points.size() > 1
                                              ? (float(i) - 0.5f) / float(road.points.size() - 1)
                                              : 0.5f;
                    const double segRoadW = (road.kind == world::StreetKind::Taper && road.startWidthMeters > 0.1)
                                                ? (road.startWidthMeters +
                                                   (road.widthMeters - road.startWidthMeters) * double(segFrac))
                                                : road.widthMeters;
                    const float targetW = float((segRoadW + road.sidewalkMeters * 2.) * .5);
                    if (road.kind == world::StreetKind::PedestrianPlaza)
                    {
                        // Tile plaza_tile_8m cleanly in a centered 2D grid (compensating for its off-center Y bounds)
                        // so plaza slabs never stretch 4x or spill sideways over adjacent carriageways/underpasses!
                        const int tilesX = (std::max)(1, int(std::round(segLenW / spanX)));
                        const int tilesY = (std::max)(1, int(std::round(targetW / spanY)));
                        const float stepX = segLenW / float(tilesX);
                        const float stepY = targetW / float(tilesY);
                        const float sX = stepX / (spanX * std::cos(pitch));
                        const float sY = stepY / spanY;
                        for (int tx = 0; tx < tilesX; ++tx)
                        {
                            const float dStart = float(tx) * stepX;
                            const float frac = dStart / segLenW;
                            const float zStart = az + (bz - az) * frac + 0.002f;
                            for (int ty = 0; ty < tilesY; ++ty)
                            {
                                const float latCenter = -targetW * .5f + (float(ty) + .5f) * stepY;
                                const float shiftX = -localMinX * sX;
                                const float shiftY = latCenter - localMidY * sY;
                                const Vector2 pos{ax + dx * (dStart + shiftX) + nx * shiftY,
                                                  ay + dy * (dStart + shiftX) + ny * shiftY};
                                models::Transform3D tr;
                                tr.yaw = yaw;
                                tr.pitch = pitch;
                                tr.position.z = zStart;
                                Drawing::DrawModel3D(*roadMod, Drawing::WorldToScreen(pos.x, pos.y), {sX, sY, 1.f},
                                                     tr, (pos.x + pos.y) * 36.f, segPal);
                            }
                        }
                        continue;
                    }
                    const float scaleY = targetW / spanY;
                    // Keep road endpoint pad minimal (0.04 world units = 8cm) so 1:1 junction
                    // ports and guardrails mate flush without poking into crosswalks or roundabouts.
                    const float padEnd = (i == 1 || i + 1 == road.points.size()) ? 0.04f : 0.06f;
                    const float totalLen = segLenW + padEnd * 2.f;
                    const int tiles = (std::max)(1, int(std::round(totalLen / spanX)));
                    const float stepW = totalLen / float(tiles);
                    const float scaleX = stepW / (spanX * std::cos(pitch));
                    for (int t = 0; t < tiles; ++t)
                    {
                        const float dStart = -padEnd + float(t) * stepW;
                        const float frac = dStart / segLenW;
                        const float zStart = az + (bz - az) * frac + 0.002f;
                        const float shiftX = -localMinX * scaleX;
                        const float shiftY = -localMidY * scaleY;
                        const Vector2 pos{ax + dx * (dStart + shiftX) + nx * shiftY,
                                          ay + dy * (dStart + shiftX) + ny * shiftY};
                        models::Transform3D tr;
                        tr.yaw = yaw;
                        tr.pitch = pitch;
                        tr.position.z = zStart;
                        Drawing::DrawModel3D(*roadMod, Drawing::WorldToScreen(pos.x, pos.y), {scaleX, scaleY, 1.f},
                                             tr, (pos.x + pos.y) * 36.f, segPal);
                    }
                    // Stage 4 authored Elevated viaduct piers/girders & parapets aligned to exact segment origin!
                    if (road.kind == world::StreetKind::Elevated && (mElevGirder || mElevParapet))
                    {
                        const double gMid = sampleGround(pA);
                        const double elevClear = midAlt - gMid;
                        if (elevClear > 3.5)
                        {
                            // Anchor authored viaduct parts to the deck height (model deck sits at Z = +8.4m = +4.2 WU).
                            const float deckBaseZ = mz - 4.2f;
                            if (mElevParapet && mElevParapet->resourceId)
                            {
                                const auto &pRes = models::ResourceAssets::Get(mElevParapet->resourceId);
                                const float pSpanX = (std::max)(0.5f, pRes.maximum.x - pRes.minimum.x);
                                const float pSX = (segLenW + 0.08f) / pSpanX;
                                const float shiftX = -0.04f - pRes.minimum.x * pSX;
                                const float pxE = ax + dx * shiftX, pyE = ay + dy * shiftX;
                                models::Transform3D eTr;
                                eTr.yaw = yaw;
                                eTr.position.z = deckBaseZ;
                                Drawing::DrawModel3D(*mElevParapet, Drawing::WorldToScreen(pxE, pyE),
                                                     {pSX, 1.f, 1.f}, eTr, (pxE + pyE) * 36.f, segPal);
                            }
                            if (mElevGirder && mElevGirder->resourceId)
                            {
                                const auto &gRes = models::ResourceAssets::Get(mElevGirder->resourceId);
                                const float gSpanX = (std::max)(0.5f, gRes.maximum.x - gRes.minimum.x);
                                const float gSX = segLenW / gSpanX;
                                const float shiftX = -gRes.minimum.x * gSX;
                                const float gxE = ax + dx * shiftX, gyE = ay + dy * shiftX;
                                if ((i % 2 == 1) && clearOfIntersections({mx, my}, 3.5f))
                                {
                                    models::Transform3D eTr;
                                    eTr.yaw = yaw;
                                    eTr.position.z = deckBaseZ;
                                    Drawing::DrawModel3D(*mElevGirder, Drawing::WorldToScreen(gxE, gyE),
                                                         {gSX, 1.f, 1.f}, eTr, (gxE + gyE) * 36.f, segPal);
                                }
                            }
                        }
                    }
                    else if (road.kind == world::StreetKind::ElevatedRamp && mElevRampParapet &&
                             mElevRampParapet->resourceId && (i == 1 || i + 1 == road.points.size()))
                    {
                        const double gMid = sampleGround(pA);
                        const double elevClear = midAlt - gMid;
                        if (elevClear > 6.5)
                        {
                            const auto &rpRes = models::ResourceAssets::Get(mElevRampParapet->resourceId);
                            const float rpSpanX = (std::max)(0.5f, rpRes.maximum.x - rpRes.minimum.x);
                            const float rpSX = segLenW / rpSpanX;
                            const bool desc = bz < az;
                            const float rYaw = yaw + (desc ? kPi : 0.f);
                            const float rDx = std::cos(rYaw), rDy = std::sin(rYaw);
                            const float sxE = (desc ? bx : ax) - rDx * (rpRes.minimum.x * rpSX);
                            const float syE = (desc ? by : ay) - rDy * (rpRes.minimum.x * rpSX);
                            models::Transform3D rTr;
                            rTr.yaw = rYaw;
                            rTr.position.z = (std::max)(az, bz) - 4.2f;
                            Drawing::DrawModel3D(*mElevRampParapet, Drawing::WorldToScreen(sxE, syE),
                                                 {rpSX, 1.f, 1.f}, rTr, (sxE + syE) * 36.f, segPal);
                        }
                    }
                    else if ((road.kind == world::StreetKind::Surface || road.kind == world::StreetKind::RingRoad ||
                              road.kind == world::StreetKind::Taper) &&
                             (i == 1 || i + 1 == road.points.size()))
                    {
                        // Close any genuine paved dead-end with a physical road end-cap + hazard bollards so
                        // urban streets never terminate abruptly into blank grass.
                        auto drawDeadEndBarrier = [&](float ex, float ey, float ez, float eyaw) {
                            // Use Frontier_RoadEndCap_v4 only on narrow 2-lane dirt-edge stubs (never stretched
                            // across wide 4/6-lane urban avenues where its side blocks float out into grass).
                            if (mFrontierRoadCap && road.widthMeters <= 7.5)
                            {
                                const float capScale = std::clamp(float(road.widthMeters) / 6.0f, .85f, 1.15f);
                                models::Transform3D cTr;
                                cTr.yaw = eyaw;
                                cTr.position.z = ez + 0.01f;
                                Drawing::DrawModel3D(*mFrontierRoadCap, Drawing::WorldToScreen(ex, ey),
                                                     {1.f, capScale, 1.f}, cTr, (ex + ey) * 36.f, segPal);
                            }
                            if (mBollard)
                            {
                                const float halfSpan = float(road.widthMeters * .22);
                                const float bnx = -std::sin(eyaw), bny = std::cos(eyaw);
                                const int count = road.widthMeters >= 15. ? 5 : road.widthMeters >= 9.5 ? 4 : 3;
                                for (int bi = 0; bi < count; ++bi)
                                {
                                    const float frac = -0.82f + 1.64f * float(bi) / float(count - 1);
                                    Drawing::DrawProp(*mBollard, {ex + bnx * halfSpan * frac, ey + bny * halfSpan * frac},
                                                      {1.f, 1.f, 1.f}, segPal, eyaw, ez + 0.04f);
                                }
                            }
                        };
                        if (i == 1 && road.startDeadEnd)
                        {
                            drawDeadEndBarrier(ax, ay, az, yaw + kPi);
                        }
                        if (i + 1 == road.points.size() && road.endDeadEnd)
                        {
                            drawDeadEndBarrier(bx, by, bz, yaw);
                        }
                    }
                    // Place CQ04B modern streetlights, shelters, benches & bollards cleanly outside intersections at true terrain Z.
                    if (urbanStreet && i > 1 && i + 1 < road.points.size() &&
                        world::SurfaceGeometry::Distance(planetRadius, playerWorld, road.points[i]) < 95.)
                    {
                        const float curbOffset = float(road.widthMeters * .25 + road.sidewalkMeters * .35);
                        if (mLight && segLenW >= 2.6f && ((rIdx + i) % 3 == 0))
                        {
                            const float side = ((rIdx + i) % 6 == 0) ? 1.f : -1.f;
                            const Vector2 lp{mx + nx * curbOffset * side, my + ny * curbOffset * side};
                            if (clearOfIntersections(lp, 2.8f))
                            {
                                Drawing::DrawProp(*mLight, lp, {1.f, 1.f, 1.f}, segPal,
                                                  yaw + (side > 0 ? -kPi * .5f : kPi * .5f), mz + 0.04f);
                                const double lampDist =
                                    world::SurfaceGeometry::Distance(planetRadius, playerWorld, road.points[i]);
                                if (lampDist < 54.)
                                {
                                    const Vector2 lampBase = Drawing::WorldToScreen(lp.x, lp.y, mz * WorldCamera::IsoZScale());
                                    const Vector2 lampHead =
                                        Drawing::WorldToScreen(lp.x, lp.y, (mz + 2.55f) * WorldCamera::IsoZScale());
                                    const bool warmLamp = session->Planet().id == "seira";
                                    const float lr = warmLamp ? 1.0f : .64f;
                                    const float lg = warmLamp ? .84f : .94f;
                                    const float lb = warmLamp ? .56f : 1.0f;
                                    GameRenderer::Get().Backend().AddPointLight(
                                        {lampBase.x, lampBase.y, mz + 2.55f, 6.2f, lr, lg, lb, .72f});
                                    GameRenderer::Get().Backend().DeferOverlay([lampHead, lr, lg, lb]() {
                                        Drawing::DrawGlow(lampHead, 22.f, {lr, lg, lb, .28f});
                                        Drawing::DrawGlow(lampHead, 8.f, {1.f, 1.f, 1.f, .46f});
                                    });
                                }
                            }
                        }
                        if (road.widthMeters >= 11.5 && segLenW >= 2.8f && ((rIdx + i) % 7 == 0))
                        {
                            const Vector2 sp{mx + nx * (curbOffset + .35f), my + ny * (curbOffset + .35f)};
                            if (mShelter && clearOfIntersections(sp, 4.2f))
                            {
                                Drawing::DrawProp(*mShelter, sp, {1.f, 1.f, 1.f}, segPal, yaw + kPi, mz + .075f);
                            }
                            const float benchOffset = float(road.widthMeters * .25 + road.sidewalkMeters * .40);
                            const Vector2 bp{mx - nx * benchOffset, my - ny * benchOffset};
                            if (mBench && clearOfIntersections(bp, 3.6f))
                            {
                                Drawing::DrawProp(*mBench, bp, {1.f, 1.f, 1.f}, segPal, yaw, mz + .075f);
                            }
                        }
                        if (mBollard && road.widthMeters >= 9.5 && segLenW >= 2.4f && ((rIdx + i) % 5 == 0))
                        {
                            const Vector2 blp{mx + nx * curbOffset, my + ny * curbOffset};
                            if (clearOfIntersections(blp, 2.8f))
                            {
                                Drawing::DrawProp(*mBollard, blp, {1.f, 1.f, 1.f}, segPal, yaw, mz + 0.04f);
                            }
                        }
                    }
                }
            }
            // 2) CQ-04B Intersections: single 3D junc_cross_*/junc_tee_*/junc_roundabout_* module + 4-aspect signals.
            for (size_t interIdx = 0; interIdx < chunk->intersections.size(); ++interIdx)
            {
                const auto &inter = chunk->intersections[interIdx];
                if (story::StoryArc::Get().HasActiveLossZone() &&
                    story::StoryArc::Get().PointInLossZone(*snapshot->planet, inter.center, inter.radiusMeters * .45))
                {
                    continue;
                }
                const auto &pi = projInters[interIdx];
                if (underpassCutaway && inter.center.altitudeMeters > playerWorld.altitudeMeters + 1.8 &&
                    world::SurfaceGeometry::Distance(planetRadius, playerWorld, inter.center) < 38.0)
                {
                    // Fade/omit surface intersection deck directly overhead when inside underpass cutaway.
                    continue;
                }
                const float px = pi.x, py = pi.y, pz = pi.z, rW = pi.rW;
                const auto scr = Drawing::WorldToScreen(px, py, pz * WorldCamera::IsoZScale());
                if (!frustum.Visible(scr, 280, 280, 240, 240))
                {
                    continue;
                }
                if (inter.control == world::IntersectionControl::Roundabout)
                {
                    using G = world::SurfaceGeometry;
                    const auto rbAxis = G::TransformDirection(
                        {std::cos(inter.mainAxisYaw), std::sin(inter.mainAxisYaw), 0}, inter.frame, session->Origin());
                    const float rbYaw = float(std::atan2(rbAxis.y, rbAxis.x));
                    const bool isRuralRoundabout = inter.id.find("hwy.inter.") != std::string::npos;
                    if (!isRuralRoundabout)
                    {
                        // Draw urban CQ-04B roundabout modules at exact 1:1 scale so 2-lane (26.0m port, 12.8m road)
                        // and 1-lane (18.5m port, 6.0m road) entry arms mate flush with connecting roads.
                        // Built-in central island lighting pole is part of the model (no duplicate mPlanter).
                        const auto *rb = (inter.radiusMeters >= 15. && mRound2) ? mRound2 : mRound1;
                        if (rb && rb->resourceId)
                        {
                            Drawing::DrawProp(*rb, {px, py}, {1.f, 1.f, 1.f}, {}, rbYaw, pz + 0.002f);
                        }
                    }
                    else if (mPlanter && inter.islandRadiusMeters > 1.5)
                    {
                        // Rural armless circular roundabout: clean central planter on procedural circular island.
                        Drawing::DrawProp(*mPlanter, {px, py}, {1.f, 1.f, 1.f}, {}, rbYaw, pz + 0.04f);
                    }
                    if (mYield && !isRuralRoundabout)
                    {
                        const float yieldDist = (inter.radiusMeters >= 15.f ? 26.0f : 18.5f) * .5f;
                        for (int arm = 0; arm < 4; arm += 2)
                        {
                            const float ang = rbYaw + float(arm) * (kPi * .5f);
                            const Vector2 yp{px + std::cos(ang) * yieldDist, py + std::sin(ang) * yieldDist};
                            Drawing::DrawProp(*mYield, yp, {1.f, 1.f, 1.f}, {}, ang + kPi, pz + 0.04f);
                        }
                    }
                }
                else if (inter.control == world::IntersectionControl::GradeSeparated)
                {
                    const double distToPlayer =
                        world::SurfaceGeometry::Distance(planetRadius, playerWorld, inter.center);
                    if (inter.underpassBelow && distToPlayer < inter.radiusMeters + 24.)
                    {
                        // Subtle recessed portal illumination beneath the bridge overhang (no floating hologram lines on top of surface road).
                        Drawing::AddPointLight({px, py}, pz - 1.6f, rW * 1.4f, {.30f, .86f, .96f}, .95f);
                    }
                }
                else
                {
                    const auto art = JunctionArtFor(inter);
                    if (!art.model || !art.model->resourceId) continue;
                    using G = world::SurfaceGeometry;
                    const double localYaw = inter.mainAxisYaw + art.firstArm * kPi * .5;
                    const auto axis = G::TransformDirection({std::cos(localYaw), std::sin(localYaw), 0},
                                                            inter.frame, session->Origin());
                    const float yaw = float(std::atan2(axis.y, axis.x));
                    const float sx = art.sx, sy = art.sy;
                    const int lanesX = art.lanesX, lanesY = art.lanesY;
                    const Vector2 artOrigin{px + float(axis.x * art.startMeters * .5),
                                            py + float(axis.y * art.startMeters * .5)};
                    // Street decks are generated 8cm above ground (4cm in render units).
                    const float deckZ = pz + .042f;
                    if (art.straight)
                    {
                        const auto &mesh = models::ResourceAssets::Get(art.model->resourceId);
                        const float spanX = mesh.maximum.x-mesh.minimum.x;
                        const int endArm=art.firstArm, startArm=(endArm+2)%4;
                        const float roadLength=spanX*sx;
                        const auto sample=[&](int arm) { return inter.approachSegmentMeters[size_t(arm)]; };
                        const double segA=sample(startArm), segB=sample(endArm);
                        const float tileLength=float(.5*(segA>0. && segB>0. ? (segA+segB)*.5 :
                                                           segA>0. ? segA : segB>0. ? segB : 8.));
                        const int tiles=art.taper ? 1 : (std::max)(1, int(std::round(roadLength/(std::max)(tileLength,1.f))));
                        const float step=roadLength/float(tiles);
                        const auto zAt=[&](int arm) {
                            return sample(arm)>0. ? pz+float((inter.approachDeckAltitudes[size_t(arm)]-
                                                            inter.center.altitudeMeters)*.5)+.002f : deckZ;
                        };
                        const float za=zAt(startArm), zb=zAt(endArm);
                        const float pitch=-std::atan2(zb-za,roadLength);
                        for (int i=0; i<tiles; ++i)
                        {
                            constexpr float pad=.045f;
                            const float offset=i*step-pad;
                            const float scaleX=(step+2*pad)/(spanX*std::cos(pitch));
                            const float shift=offset-mesh.minimum.x*scaleX;
                            const Vector2 pos{artOrigin.x+float(axis.x)*shift,artOrigin.y+float(axis.y)*shift};
                            models::Transform3D tr;
                            tr.yaw=yaw;
                            tr.pitch=pitch;
                            tr.position.z=za+(zb-za)*offset/roadLength;
                            Drawing::DrawModel3D(*art.model, Drawing::WorldToScreen(pos.x,pos.y), {scaleX,sy,1.f},
                                                 tr,(pos.x+pos.y)*36.f,{});
                        }
                        continue;
                    }
                    Drawing::DrawProp(*art.model, artOrigin, {sx, sy, 1.f}, {}, yaw, deckZ);
                    // Core streets and cardinal gateways can stop farther out than a canonical junction port.
                    // Cover the intervening length with the same asphalt, median and sidewalk as the approach.
                    for (int arm = 0; arm < 4; ++arm)
                    {
                        const int actual = (art.firstArm + arm) % 4;
                        const double width = inter.approachWidths[size_t(actual)];
                        if (width <= 0.) continue;
                        const double outer = arm % 2 == 0 ? art.portX : art.portY;
                        const double gap = ApproachPort(inter, actual) - outer;
                        if (gap <= .08) continue;
                        const int lanes = JunctionLanes(width);
                        const auto *street = JunctionStreet(lanes);
                        if (!street || !street->resourceId) continue;
                        const auto &mesh = models::ResourceAssets::Get(street->resourceId);
                        const float a = yaw + arm * kPi * .5f;
                        const Vector2 pos{px + std::cos(a) * float(outer * .5), py + std::sin(a) * float(outer * .5)};
                        const float length = float(gap * .5 / (mesh.maximum.x - mesh.minimum.x));
                        const float lateral = float(ApproachTotalWidth(inter, actual) / JunctionTotalWidth(lanes));
                        Drawing::DrawProp(*street, pos, {length, lateral, 1.f}, {}, a, deckZ);
                    }
                    if (inter.arms < 3) continue;
                    const auto half = [](int lanes) { return lanes == 6 ? 9.7f : lanes == 4 ? 6.4f : 3.f; };
                    auto place = [&](Vector2 d, Vector2 n, float along, float across) {
                        return Vector2{px + d.x * along + n.x * across, py + d.y * along + n.x * 0.f + n.y * across};
                    };
                    if (inter.control != world::IntersectionControl::Signalized)
                    {
                        // Place physical yield/stop signage and amber caution stop-line strips on unsignalized 2x2
                        // residential crosswalk intersections so no intersection ever appears bare or uncontrolled.
                        const ColorRGBA cautionCol =
                            flashPhase ? ColorRGBA(1.f, .76f, .20f, .88f) : ColorRGBA(.92f, .52f, .14f, .55f);
                        for (int arm = 0; arm < 4; ++arm)
                        {
                            if (inter.arms == 3 && arm == 3)
                            {
                                continue;
                            }
                            const bool alongX = arm % 2 == 0;
                            const float ang = yaw + arm * kPi * .5f;
                            const Vector2 d{std::cos(ang), std::sin(ang)}, n{-d.y, d.x};
                            const float alongScale = (alongX ? sx : sy) * .5f;
                            const float acrossScale = (alongX ? sy : sx) * .5f;
                            const float approachHalf = half(alongX ? lanesX : lanesY);
                            const float radialEnd = std::clamp(half(alongX ? lanesY : lanesX) + 4.4f, 6.9f, 14.f);
                            const float outer = radialEnd * alongScale;
                            const float laneHalf = approachHalf * acrossScale;
                            const float stop = (radialEnd - .70f) * alongScale;
                            renderqueue::PushMatrix();
                            renderqueue::Translate(0, -pz * WorldCamera::IsoZScale(), pz * (1296.f / 44.f));
                            Drawing::DrawHologramStrip(place(d, n, stop, -laneHalf * .96f),
                                                       place(d, n, stop, -laneHalf * .02f), .075f, cautionCol, .024f);
                            renderqueue::PopMatrix();
                            if (mYield)
                            {
                                const Vector2 signPos = place(d, n, outer + .18f, -laneHalf - .38f);
                                Drawing::DrawProp(*mYield, signPos, {1.f, 1.f, 1.f}, {}, ang + kPi, pz + .075f);
                            }
                        }
                        continue;
                    }
                    const auto sig = IntersectionSignalController::Evaluate(
                        inter, double(w.animationTimeSeconds), true, true, true, urgentAxis);
                    for (int arm = 0; arm < 4; ++arm)
                    {
                        if (inter.arms == 3 && arm == 3)
                            continue;
                        const bool alongX = arm % 2 == 0;
                        const bool isMain = (arm + art.firstArm) % 2 == 0;
                        const float ang = yaw + arm * kPi * .5f;
                        const Vector2 d{std::cos(ang), std::sin(ang)}, n{-d.y, d.x};
                        const float alongScale = (alongX ? sx : sy) * .5f;
                        const float acrossScale = (alongX ? sy : sx) * .5f;
                        const float approachHalf = half(alongX ? lanesX : lanesY);
                        const float radialEnd = std::clamp(half(alongX ? lanesY : lanesX) + 4.4f, 6.9f, 14.f);
                        const float outer = radialEnd * alongScale;
                        const float crosswalk = (radialEnd - 2.42f) * alongScale;
                        const float crosswalkEdge = (std::floor(approachHalf / .87f) * .87f + .195f) * acrossScale;
                        const float laneHalf = approachHalf * acrossScale;
                        const float stop = (radialEnd - .70f) * alongScale;
                        // Crosswalk on arm runs across that arm's roadway (parallel to the perpendicular axis),
                        // so walk green must pair with the perpendicular vehicle straight phase (!isMain).
                        const bool walk = !isMain ? sig.mainWalkGreen : sig.sideWalkGreen;
                        const bool flash = !isMain ? sig.mainWalkFlashing : sig.sideWalkFlashing;
                        const bool flashOff = flash && !flashPhase;
                        const ColorRGBA walkCol = !walk ? ColorRGBA(.95f, .21f, .28f)
                                                  : flashOff ? ColorRGBA(1, .74f, .18f)
                                                             : ColorRGBA(.15f, 1.f, .78f);
                        const auto through = isMain ? sig.mainThrough : sig.sideThrough;
                        const bool left = (isMain ? sig.mainLeft : sig.sideLeft) == TrafficLight::Green;
                        const auto stopCol = left ? ColorRGBA(.2f, 1.f, .76f) : lightCol(through);
                        renderqueue::PushMatrix();
                        renderqueue::Translate(0, -pz * WorldCamera::IsoZScale(), pz * (1296.f / 44.f));
                        for (float offset : {-1.f, 1.f})
                        {
                            const float edge = crosswalk + offset * 1.01f * alongScale;
                            Drawing::DrawHologramStrip(place(d,n,edge,-crosswalkEdge), place(d,n,edge,crosswalkEdge),
                                                       .055f, walkCol, .022f);
                        }
                        Drawing::DrawHologramStrip(place(d,n,stop,-laneHalf * .96f), place(d,n,stop,-laneHalf * .02f),
                                                   .075f, stopCol, .024f);
                        renderqueue::PopMatrix();
                        const auto *gantry = signalModels[left ? (through == TrafficLight::Green ? 4 : 3)
                                                              : unsigned(through)];
                        const auto *ped = pedestrianModels[!walk ? 0 : flashOff ? 2 : 1];
                        const float curbHeight = pz + .075f;
                        models::Palette lamps;
                        lamps.emission = {1, 1, 1, 1};
                        if (gantry)
                        {
                            const Vector2 pole = place(d, n, outer + .22f, -laneHalf - .42f);
                            Drawing::DrawProp(*gantry, pole, {1.f, (laneHalf + .6f) / 2.8f, 1.f}, lamps,
                                              ang + kPi, curbHeight);
                        }
                        if (ped)
                            for (float side : {-1.f, 1.f})
                                Drawing::DrawProp(*ped, place(d,n,crosswalk,(laneHalf + .33f) * side),
                                                  {1,1,1}, lamps, ang + side * kPi * .5f, curbHeight);
                    }
                }
            }
        }
    }
    {
        static std::unordered_set<std::string_view> drawnStructureIds;
        struct ClearOnExit
        {
            std::unordered_set<std::string_view> &set;
            ~ClearOnExit()
            {
                set.clear();
            }
        } clearDrawnStructureIds{drawnStructureIds};
        drawnStructureIds.clear();
        const double planetRadius = session->Planet().radiusMeters;
        auto submitStructure = [&](const world::SurfaceStructure &structure) {
            if (!drawnStructureIds.insert(structure.id).second)
            {
                return;
            }
            if (!Game::ShouldRenderAndCollideStructure(*snapshot->planet, structure))
            {
                return;
            }
            const double maxDist =
                terrainView.radiusMeters + std::hypot(structure.sizeMeters.x, structure.sizeMeters.y) * .5;
            const double limit = maxDist / planetRadius;
            if (limit < 2.)
            {
                const double dx = terrainView.center.normal.x - structure.frame.origin.normal.x;
                const double dy = terrainView.center.normal.y - structure.frame.origin.normal.y;
                const double dz = terrainView.center.normal.z - structure.frame.origin.normal.z;
                if (dx * dx + dy * dy + dz * dz > limit * limit)
                {
                    return;
                }
            }
            if (world::SurfaceGeometry::Distance(planetRadius, terrainView.center, structure.frame.origin) <
                maxDist)
            {
                DrawSurfaceStructure(structure, *session, frustum, playerScreen);
            }
        };
        for (const auto &chunk : visible)
        {
            for (const auto &structure : chunk->structures)
            {
                submitStructure(structure);
            }
        }
        // Collision's bounded neighbourhood is also the object fallback during chunk publication.
        for (auto structure : session->NearbyStructures())
        {
            submitStructure(*structure);
        }
    }
    if (Game::Get().IsStoryWorld())
    {
        const auto &frontier = snapshot->planet->Region("frontier");
        if (snapshot->planet->cityCores && snapshot->planet->cityCores->Find("frontier") &&
            world::SurfaceGeometry::Distance(session->Planet().radiusMeters, session->Pose().origin,
                                             frontier.access.position) < 260)
        {
            if (!d.frontierGround)
            {
                d.frontierGround = FrontierGround(*snapshot->planet);
            }
            DrawSurfaceModel(*d.frontierGround, frontier.frame, *session);
            DrawSurfaceFrontier(*session);
        }
        // Permanent N-0 Outskirts Old Waterway architecture (ALWAYS present on Erma's surface from minute 0
        // until Act 4 Loss Zone shears N-0 away — never pops in/out with quest stage!).
        if (!story::StoryArc::Get().HasActiveLossZone())
        {
            const world::GeneratedRegion *n0Perm = nullptr;
            for (const auto &reg : snapshot->planet->regions)
            {
                if (reg.definition.id == "n0_outskirts" && reg.center.space == world::SpaceKind::Surface)
                {
                    n0Perm = &reg;
                    break;
                }
            }
            if (n0Perm && world::SurfaceGeometry::Distance(session->Planet().radiusMeters, session->Pose().origin,
                                                           n0Perm->access.position) < 260.)
            {
                const float animT = w.animationTimeSeconds;
                const double planetR = session->Planet().radiusMeters;
                auto wwProj = [&](Vector2 zp, Vector2 &outXY, float &outZ) -> bool {
                    auto pt = story::StoryArc::Get().SurfacePointFor(zp, story::OperationZone::Waterway);
                    if (!pt)
                    {
                        return false;
                    }
                    const auto loc = SurfaceProjection(*pt, session->Origin(), planetR);
                    outXY = {float(loc.x * .5), float(loc.y * .5)};
                    outZ = float(loc.z * .5);
                    return true;
                };
                auto wwScrZ = [&](Vector2 zp, float liftPx = 0.f) -> std::optional<Vector2> {
                    Vector2 xy;
                    float z = 0.f;
                    if (!wwProj(zp, xy, z))
                    {
                        return std::nullopt;
                    }
                    return Drawing::WorldToScreen(xy.x, xy.y, z * WorldCamera::IsoZScale() + liftPx);
                };
                auto drawWwQuad = [&](Vector2 a, Vector2 b, Vector2 c, Vector2 d, ColorRGBA col, float liftPx = 1.f) {
                    std::vector<Vector2> poly;
                    poly.reserve(4);
                    for (Vector2 corner : {a, b, c, d})
                    {
                        if (auto sp = wwScrZ(corner, liftPx))
                        {
                            poly.push_back(*sp);
                        }
                    }
                    if (poly.size() == 4)
                    {
                        Drawing::DrawPolygon(poly, col);
                    }
                };
                const float wave = .02f * std::sin(animT * 2.4f);
                auto drawCurrent = [&](float x0, float y0, float x1, float y1) {
                    const Vector2 corners[]{{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}};
                    RenderPoint quad[4];
                    for (size_t i = 0; i < 4; ++i)
                    {
                        Vector2 xy;
                        float height;
                        if (!wwProj(corners[i], xy, height))
                        {
                            return false;
                        }
                        quad[i] = SurfaceEffectPoint(xy, height + 2.2f / WorldCamera::IsoZScale());
                    }
                    return GameRenderer::Get().Backend().DrawWorldSurfaceEffect(quad, SurfaceEffect::WaterwayCurrent, animT);
                };
                const auto *v4Bridge = models::ModelLibrary::ColonyV4("Waterway_Footbridge_v4");
                if (v4Bridge)
                {
                    // Leave the two bridge spans open so the 3D Waterway_Footbridge_v4 mesh is never overpainted by 2D quads.
                    drawWwQuad({4.5f, 18.0f}, {16.6f, 18.0f}, {16.6f, 26.0f}, {4.5f, 26.0f}, {.29f, .34f, .37f, .90f}, .6f);
                    drawWwQuad({22.9f, 18.0f}, {33.6f, 18.0f}, {33.6f, 26.0f}, {22.9f, 26.0f}, {.29f, .34f, .37f, .90f}, .6f);
                    drawWwQuad({39.9f, 18.0f}, {48.5f, 18.0f}, {48.5f, 26.0f}, {39.9f, 26.0f}, {.29f, .34f, .37f, .90f}, .6f);
                }
                else
                {
                    drawWwQuad({4.5f, 18.0f}, {48.5f, 18.0f}, {48.5f, 26.0f}, {4.5f, 26.0f}, {.29f, .34f, .37f, .90f}, .6f);
                }
                drawWwQuad({23.0f, 6.2f}, {33.5f, 6.2f}, {33.5f, 36.2f}, {23.0f, 36.2f}, {.26f, .31f, .34f, .82f}, .5f);
                drawWwQuad({39.8f, 16.0f}, {47.2f, 16.0f}, {47.2f, 28.0f}, {39.8f, 28.0f}, {.23f, .28f, .32f, .88f}, .7f);
                const std::array<std::array<float, 4>, 4> waterRects = {{
                    {17.0f, 4.0f, 22.5f, 17.5f},
                    {17.0f, 26.5f, 22.5f, 40.0f},
                    {34.0f, 4.0f, 39.5f, 17.5f},
                    {34.0f, 26.5f, 39.5f, 40.0f},
                }};
                for (const auto &wr : waterRects)
                {
                    const float x0 = wr[0], y0 = wr[1], x1 = wr[2], y1 = wr[3];
                    drawWwQuad({x0 - .65f, y0 - .45f}, {x1 + .65f, y0 - .45f}, {x1 + .65f, y1 + .45f},
                               {x0 - .65f, y1 + .45f}, {.42f, .47f, .50f, .96f}, 1.2f);
                    drawWwQuad({x0 - .15f, y0 - .10f}, {x1 + .15f, y0 - .10f}, {x1 + .15f, y1 + .10f},
                               {x0 - .15f, y1 + .10f}, {.16f, .21f, .25f, .98f}, 1.4f);
                    drawWwQuad({x0 + .18f, y0 + .15f}, {x1 - .18f, y0 + .15f}, {x1 - .18f, y1 - .15f},
                               {x0 + .18f, y1 - .15f}, {.06f + wave, .25f + wave, .35f + wave, .95f}, 1.6f);
                    if (!drawCurrent(x0 + .28f, y0 + .24f, x1 - .28f, y1 - .24f))
                    {
                        const float flowOff = std::fmod(animT * 1.4f, 3.0f);
                        for (float ry = y0 + 1.0f + flowOff; ry < y1 - .8f; ry += 3.0f)
                        {
                            auto rA = wwScrZ({x0 + 1.2f, ry}, 2.2f);
                            auto rB = wwScrZ({x1 - 1.2f, ry + .55f}, 2.2f);
                            if (rA && rB)
                            {
                                Drawing::DrawLine(*rA, *rB, {.58f, .90f, .98f, .44f}, 1.5f);
                            }
                        }
                    }
                    if (const auto *canalWall = models::ModelLibrary::ColonyV4("Waterway_CanalWall_v4"))
                    {
                        for (float cy = y0 + 2.0f; cy < y1 - 1.5f; cy += 4.0f)
                        {
                            for (int side = 0; side < 2; ++side)
                            {
                                Vector2 xy;
                                float z = 0.f;
                                if (wwProj({side == 0 ? (x0 - .35f) : (x1 + .35f), cy}, xy, z))
                                {
                                    renderqueue::PushMatrix();
                                    renderqueue::Translate(0, -z * WorldCamera::IsoZScale(), z * (1296.f / 44.f));
                                    Drawing::DrawProp(*canalWall, xy, {1.f, 1.f, 1.f}, {},
                                                      side == 0 ? (kPi * .5f) : (-kPi * .5f));
                                    renderqueue::PopMatrix();
                                }
                            }
                        }
                    }
                    if (y0 < 10.f)
                    {
                        if (const auto *sluice = models::ModelLibrary::ColonyV4("Waterway_SluiceGate_v4"))
                        {
                            Vector2 xy;
                            float z = 0.f;
                            if (wwProj({(x0 + x1) * .5f, y0 + .6f}, xy, z))
                            {
                                renderqueue::PushMatrix();
                                renderqueue::Translate(0, -z * WorldCamera::IsoZScale(), z * (1296.f / 44.f));
                                Drawing::DrawProp(*sluice, xy, {1.f, 1.f, 1.f}, {}, 0.f);
                                renderqueue::PopMatrix();
                            }
                        }
                    }
                }
                for (float bx0 : {16.4f, 33.4f})
                {
                    const float bx1 = bx0 + 6.7f;
                    if (v4Bridge)
                    {
                        Vector2 xy;
                        float z = 0.f;
                        if (wwProj({(bx0 + bx1) * .5f, 22.0f}, xy, z))
                        {
                            renderqueue::PushMatrix();
                            renderqueue::Translate(0, -z * WorldCamera::IsoZScale(), z * (1296.f / 44.f));
                            Drawing::DrawProp(*v4Bridge, xy, {1.38f, 1.55f, 1.f}, {}, 0.f, 0.02f);
                            renderqueue::PopMatrix();
                        }
                    }
                    else
                    {
                        drawWwQuad({bx0, 17.4f}, {bx1, 17.4f}, {bx1, 26.6f}, {bx0, 26.6f}, {.48f, .54f, .57f, .98f}, 2.4f);
                        drawWwQuad({bx0 + .4f, 18.0f}, {bx1 - .4f, 18.0f}, {bx1 - .4f, 26.0f}, {bx0 + .4f, 26.0f},
                                   {.34f, .39f, .42f, .98f}, 2.8f);
                    }
                }
            }
        }
    }
    const auto &storyArc = story::StoryArc::Get();
    float districtYaw = 0.f;
    const auto &districts = session->Stream().Snapshot()->planet->terrain.Districts();
    if ((session->Planet().storyPlanet && !storyArc.HasActiveLossZone()) || !districts.empty())
    {
        const auto drawFixedStructures = [&](story::OperationZone zone, const auto &structures) {
            const auto center = storyArc.SurfacePointFor({26.f, 21.f}, zone);
            if (!center || world::SurfaceGeometry::Distance(session->Planet().radiusMeters,
                                                            *center, session->Pose().origin) >= 230.)
            {
                return;
            }
            const bool waterway = zone == story::OperationZone::Waterway;
            const bool district = zone >= story::OperationZone::BrinaHarbor;
            const auto *conduit = waterway || district ? nullptr : models::ModelLibrary::ColonyV4("Cutoff_PowerConduit_v4");
            for (size_t i = 0; i < structures.size(); ++i)
            {
                const auto &structure = structures[i];
                const Vector2 position{(structure.min.x + structure.max.x) * .5f,
                                       (structure.min.y + structure.max.y) * .5f};
                if (const auto point = storyArc.SurfacePointFor(position, zone))
                {
                    const auto local = SurfaceProjection(*point, session->Origin(), session->Planet().radiusMeters);
                    const float lengthX = structure.max.x - structure.min.x;
                    const float lengthY = structure.max.y - structure.min.y;
                    const float length = (std::max)(lengthX, lengthY);
                    using Type = models::SceneryType;
                    const auto scenery = district            ? structure.scenery
                                         : !waterway           ? Type::Transformer
                                         : length >= 6.f    ? Type::CargoContainer
                                         : structure.height >= 2.2f ? Type::FracturedArch
                                         : i % 2            ? Type::CrashBarrier
                                                            : Type::FieldShelter;
                    const bool shuttle = district && scenery == Type::LandingPad;
                    const auto &model = shuttle ? models::ModelLibrary::Aircraft(models::AircraftType::Skycrane)
                                                : conduit ? *conduit : models::ModelLibrary::Scenery(scenery);
                    const auto size = models::ResourceAssets::Get(model.resourceId).physicalSize;
                    const models::Point scale{
                        length / (std::max)(.01f, size.x),
                        (std::min)(lengthX, lengthY) / (std::max)(.01f, size.y),
                        structure.height / (std::max)(.01f, size.z)};
                    const float z = float(local.z * .5);
                    renderqueue::PushMatrix();
                    renderqueue::Translate(0, -z * WorldCamera::IsoZScale(), z * (1296.f / 44.f));
                    Drawing::DrawProp(model, {float(local.x * .5), float(local.y * .5)}, scale, {},
                                      (district ? districtYaw : 0.f) + (lengthX >= lengthY ? 0.f : kPi * .5f));
                    renderqueue::PopMatrix();
                }
            }
        };
        if (session->Planet().storyPlanet)
        {
            drawFixedStructures(story::OperationZone::Waterway, story::StoryArc::WaterwayStructures());
            drawFixedStructures(story::OperationZone::CutoffFacility, story::StoryArc::CutoffStructures());
        }
        for (const auto &site : districts)
        {
            using Zone = story::OperationZone;
            const auto zone = story::StoryArc::DistrictZone(site.regionId);
            const double radius = session->Planet().radiusMeters;
            const double distance = world::SurfaceGeometry::Distance(radius, session->Pose().origin, site.frame.origin);
            const double maxApproachSpan =
                site.approach.empty()
                    ? site.radiusMeters
                    : (std::max)(site.radiusMeters,
                                 world::SurfaceGeometry::Distance(radius, session->Pose().origin, site.approach.front()) < 140.
                                     ? distance + 200.
                                     : world::SurfaceGeometry::Distance(radius, site.frame.origin, site.approach.front()));
            if (distance <= maxApproachSpan + 140. && site.approach.size() >= 2)
            {
                // Keep the access road legible all the way from the parent town/road to the site entrance.
                for (size_t i = 1; i < site.approach.size(); ++i)
                {
                    const auto &pa = site.approach[i - 1];
                    const auto &pb = site.approach[i];
                    if (world::SurfaceGeometry::Distance(radius, session->Pose().origin, pb) > 125.) continue;
                    const auto fa = world::SurfaceGeometry::Frame(pa);
                    const auto delta = world::SurfaceGeometry::ToLocal(fa, pb, radius);
                    const double segLen = std::hypot(delta.x, delta.y);
                    if (segLen < .05) continue;
                    const double rx = delta.y / segLen, ry = -delta.x / segLen;
                    auto lanePt = [&](const world::SurfacePoint &base, double side) {
                        auto pt = world::SurfaceGeometry::Advance(world::SurfaceGeometry::Frame(base), rx * side,
                                                                  ry * side, radius)
                                      .origin;
                        pt.altitudeMeters = session->Stream().Contact(pt).heightMeters;
                        const auto p = SurfaceProjection(pt, session->Origin(), radius);
                        return Drawing::WorldToScreen(float(p.x * .5), float(p.y * .5),
                                                       float(p.z * .5) * WorldCamera::IsoZScale() + 1.f);
                    };
                    const auto a = lanePt(pa, -3.1), b = lanePt(pa, 3.1);
                    const auto c = lanePt(pb, 3.1), d = lanePt(pb, -3.1);
                    Drawing::DrawPolygon({a, b, c, d}, {.20f, .24f, .26f, .78f});
                    Drawing::DrawLine(a, d, {.84f, .76f, .43f, .92f}, 1.6f);
                    Drawing::DrawLine(b, c, {.84f, .76f, .43f, .92f}, 1.6f);
                    if ((i & 1) == 0)
                    {
                        Drawing::DrawGlow(c, 10.f, {.32f, .88f, 1.f, .85f});
                        Drawing::DrawGlow(d, 10.f, {.32f, .88f, 1.f, .85f});
                    }
                }
            }
            if (distance > 235.) continue;
            const auto right = world::SurfaceGeometry::TransformDirection({1, 0, 0}, site.frame, session->Origin());
            districtYaw = float(std::atan2(right.y, right.x));
            // Permanent ground markings use the same local frame and sampled height as the fixtures.
            const auto screen = [&](Vector2 point) {
                const auto pt = storyArc.SurfacePointFor(point, zone);
                if (!pt) return Vector2{};
                const auto v = SurfaceProjection(*pt, session->Origin(), session->Planet().radiusMeters);
                return Drawing::WorldToScreen(float(v.x * .5), float(v.y * .5),
                                               float(v.z * .5) * WorldCamera::IsoZScale() + 1.f);
            };
            const auto strip = [&](float x, float y, float width, float depth, ColorRGBA color) {
                Drawing::DrawPolygon({screen({x, y}), screen({x + width, y}),
                                      screen({x + width, y + depth}), screen({x, y + depth})}, color);
            };
            const ColorRGBA deck{.14f, .22f, .25f, .87f}, edge{.96f, .74f, .28f, .86f};
            if (zone == Zone::BrinaHarbor)
            {
                strip(6, 18, 36, 5, deck);
                for (float x : {8.f, 32.f})
                {
                    strip(x, 23, 8, 9.5f, deck);
                    for (float y = 24; y < 32; y += 1.f)
                        strip(x, y, 8, .08f, {.47f, .63f, .66f, .65f});
                    for (float side : {x, x + 7.8f}) strip(side, 23, .2f, 9.5f, edge);
                }
                // Trace the repaired relay cable from the first jetty to the second.
                const ColorRGBA cable = storyArc.State().ch2BuoyRepaired ? ColorRGBA(.2f, 1.f, .94f) : edge;
                strip(12, 22, .13f, 8, cable);
                strip(12, 22, 25, .13f, cable);
                strip(37, 22, .13f, 6, cable);
            }
            else if (zone == Zone::N4HaloReef)
            {
                strip(9, 17, 16, 5, {.22f, .26f, .28f, .76f});
                for (int i = 0; i < 6; ++i)
                    strip(13.f + i, 17.5f, .52f, 4, {.92f, .91f, .76f, .77f});
            }
            else if (zone == Zone::SolisPort)
            {
                strip(34, 25, 11, 8, deck);
                for (float x : {34.f, 44.7f}) strip(x, 25, .3f, 8, edge);
                for (int i = 0; i < 8; ++i) strip(12.f + 3.f * i, 21, 1.3f, .18f, edge);
            }
            else if (zone == Zone::UnnamedN00)
            {
                for (int i = 0; i < 24; ++i)
                {
                    const auto orbit = [&](int k) {
                        const float a = k * kPi / 12.f;
                        return screen({23.f + 13.f * std::cos(a), 20.f + 10.f * std::sin(a)});
                    };
                    Drawing::DrawLine(orbit(i), orbit(i + 1), {.51f, .73f, .94f, .58f}, 1.8f);
                }
            }
            auto addDistrictLight = [&](Vector2 zp, float heightU, float radU, ColorRGBA col, float intensity) {
                const auto pt = storyArc.SurfacePointFor(zp, zone);
                if (!pt) return;
                const auto lv = SurfaceProjection(*pt, session->Origin(), session->Planet().radiusMeters);
                const float lx = float(lv.x * .5), ly = float(lv.y * .5), lz = float(lv.z * .5);
                const Vector2 baseS = Drawing::WorldToScreen(lx, ly, lz * WorldCamera::IsoZScale());
                const Vector2 glowS = Drawing::WorldToScreen(lx, ly, (lz + heightU) * WorldCamera::IsoZScale());
                GameRenderer::Get().Backend().AddPointLight(
                    {baseS.x, baseS.y, lz + heightU, radU, col.r, col.g, col.b, intensity});
                GameRenderer::Get().Backend().DeferOverlay([glowS, col]() {
                    Drawing::DrawGlow(glowS, 24.f, {col.r, col.g, col.b, .30f});
                    Drawing::DrawGlow(glowS, 9.f, {1.f, 1.f, 1.f, .52f});
                });
            };
            if (zone == Zone::BrinaHarbor)
            {
                addDistrictLight({11.75f, 31.75f}, 2.4f, 9.5f, {.30f, .96f, 1.f}, 1.05f);
                addDistrictLight({37.f, 32.f}, 2.8f, 9.5f, {1.f, .82f, .44f}, 1.05f);
                addDistrictLight({28.5f, 22.5f}, 2.6f, 8.f,
                                 storyArc.State().ch2BuoyRepaired ? ColorRGBA(.24f, 1.f, .94f) : ColorRGBA(1.f, .78f, .36f),
                                 .92f);
            }
            else if (zone == Zone::N4HaloReef)
            {
                addDistrictLight({22.f, 16.5f}, 2.9f, 8.5f, {.98f, .86f, .56f}, .95f);
                addDistrictLight({38.5f, 30.f}, 3.6f, 12.f, {.28f, .92f, 1.f}, 1.25f);
            }
            else if (zone == Zone::SolisPort)
            {
                addDistrictLight({32.f, 32.5f}, 4.8f, 11.f, {.42f, .86f, 1.f}, 1.10f);
                addDistrictLight({39.5f, 29.f}, 2.6f, 10.f, {1.f, .78f, .42f}, .98f);
            }
            else if (zone == Zone::UnnamedN00)
            {
                addDistrictLight({24.f, 21.f}, 2.8f, 10.f, {.52f, .78f, 1.f}, 1.15f);
                addDistrictLight({40.5f, 32.f}, 4.2f, 13.f, {.44f, .72f, 1.f}, 1.35f);
            }
            drawFixedStructures(zone, story::StoryArc::DistrictStructures(zone));
        }
    }
    // Open-world mounted outdoor StoryArc operations (Erma Acts 2-3, Nereus Ch 2, Arka Ch 3):
    // render tactical cover props, busbars, anomalies, nodes, animated enemies, NPCs & tracers
    // directly onto true 3D planet terrain!
    if (story::StoryArc::Get().IsOutdoorSurfaceActive())
        {
            const auto &arc = story::StoryArc::Get().State();
            const float animT = w.animationTimeSeconds;
            const double planetR = session->Planet().radiusMeters;
            auto zoneProj = [&](Vector2 zp, Vector2 &outXY, float &outZ) -> bool {
                auto pt = story::StoryArc::Get().SurfacePointFor(zp, arc.activeZone);
                if (!pt)
                {
                    return false;
                }
                const auto loc = SurfaceProjection(*pt, session->Origin(), planetR);
                outXY = {float(loc.x * .5), float(loc.y * .5)};
                outZ = float(loc.z * .5);
                return true;
            };
            auto toScrZ = [&](Vector2 zp, float liftPx = 0.f) -> std::optional<Vector2> {
                Vector2 xy;
                float z = 0.f;
                if (!zoneProj(zp, xy, z))
                {
                    return std::nullopt;
                }
                return Drawing::WorldToScreen(xy.x, xy.y, z * WorldCamera::IsoZScale() + liftPx);
            };
            if (arc.activeZone == story::OperationZone::CutoffFacility)
            {
                if (auto breakerScr = toScrZ({41.f, 21.f}, 6.f))
                {
                    for (const auto &n : arc.nodes)
                    {
                        if (n.kind == story::OpNodeKind::CutoffActuator)
                        {
                            if (auto ns = toScrZ(n.position, 6.f))
                            {
                                const ColorRGBA busCol = n.completed ? ColorRGBA(.28f, .88f, .66f, .55f)
                                                                     : ColorRGBA(1.f, .54f, .22f, .88f);
                                Drawing::DrawLine(*ns, *breakerScr, busCol, 3.f);
                            }
                        }
                    }
                }
            }
            // Anomalies & scanner pulse ring
            for (const auto &a : arc.anomalies)
            {
                if (!a.monolith)
                {
                    if (auto sp = toScrZ(a.position, 3.f))
                    {
                        const float pulse = .84f + .16f * std::sin(animT * 3.8f + a.position.x);
                        const ColorRGBA col =
                            a.stabilized ? ColorRGBA(.32f, .92f, .76f, .32f) : ColorRGBA(.62f, .36f, 1.f, .58f);
                        Drawing::DrawEllipse(sp->x, sp->y, a.radius * 22.f * pulse, a.radius * 11.f * pulse,
                                             {col.r, col.g, col.b, .26f});
                        Drawing::DrawGlow(*sp, a.radius * 18.f * pulse, col);
                    }
                }
            }
            if (arc.scannerPulseRadius > 0.f)
            {
                const int segs = 32;
                for (int k = 0; k < segs; ++k)
                {
                    const float a0 = float(k) * (2.f * kPi / segs);
                    const float a1 = float(k + 1) * (2.f * kPi / segs);
                    auto p0 = toScrZ({arc.scannerOrigin.x + std::cos(a0) * arc.scannerPulseRadius,
                                      arc.scannerOrigin.y + std::sin(a0) * arc.scannerPulseRadius}, 4.f);
                    auto p1 = toScrZ({arc.scannerOrigin.x + std::cos(a1) * arc.scannerPulseRadius,
                                      arc.scannerOrigin.y + std::sin(a1) * arc.scannerPulseRadius}, 4.f);
                    if (p0 && p1)
                    {
                        Drawing::DrawLine(*p0, *p1, {.34f, .96f, 1.f, .86f}, 2.4f);
                    }
                }
            }
            // 3D Tactical cover props & obstacles — aligned 1:1 with each obstacle's collision AABB & orientation!
            for (size_t oi = 0; oi < arc.obstacles.size(); ++oi)
            {
                if (arc.activeZone >= story::OperationZone::BrinaHarbor ||
                    arc.activeZone == story::OperationZone::CutoffFacility ||
                    arc.activeZone == story::OperationZone::Waterway)
                {
                    break; // These facilities already use the permanent surface layout.
                }
                const auto &obs = arc.obstacles[oi];
                const float ow = obs.max.x - obs.min.x;
                const float od = obs.max.y - obs.min.y;
                const bool longX = ow >= od;
                const float major = longX ? ow : od;
                const float minor = longX ? od : ow;
                const float yaw = longX ? 0.f : (kPi * .5f);
                const bool tall = obs.height >= 2.2f;
                const models::SceneryType st =
                    arc.activeZone == story::OperationZone::HaloEvacuation
                        ? (major >= 4.5f ? models::SceneryType::CargoContainer : models::SceneryType::CrashBarrier)
                        : (tall ? models::SceneryType::FieldShelter : models::SceneryType::SolarArray);
                const int reps = major >= 6.5f ? (std::min)(3, int(std::round(major / 3.6f))) : 1;
                const float spanPerRep = major / float(reps);
                for (int r = 0; r < reps; ++r)
                {
                    const float frac = (float(r) + .5f) / float(reps);
                    const Vector2 samplePt{longX ? (obs.min.x + ow * frac) : ((obs.min.x + obs.max.x) * .5f),
                                           longX ? ((obs.min.y + obs.max.y) * .5f) : (obs.min.y + od * frac)};
                    Vector2 xy;
                    float z = 0.f;
                    if (!zoneProj(samplePt, xy, z))
                    {
                        continue;
                    }
                    const float sx = Game::Clamp(spanPerRep / 3.4f, .72f, 1.35f);
                    const float sy = Game::Clamp(minor / 2.2f, .72f, 1.25f);
                    const models::Model *v4Obs = nullptr;
                    if (arc.activeZone == story::OperationZone::OuterControl && tall && oi == 0)
                    {
                        v4Obs = models::ModelLibrary::ColonyV4("N0_ControlStation_v4");
                    }
                    renderqueue::PushMatrix();
                    renderqueue::Translate(0, -z * WorldCamera::IsoZScale(), z * (1296.f / 44.f));
                    if (v4Obs)
                    {
                        Drawing::DrawProp(*v4Obs, xy, {1.f, 1.f, 1.f}, {}, yaw);
                    }
                    else
                    {
                        Drawing::DrawProp(models::ModelLibrary::Scenery(st), xy, {sx, sy, tall ? 1.05f : .88f}, {}, yaw);
                    }
                    renderqueue::PopMatrix();
                }
            }
            const auto task = storyArc.ActiveTask();
            if (task != story::SagaTask::None)
            {
                const auto local = storyArc.SurfaceLocalFrom(session->Pose().origin, arc.activeZone);
                if (local && Game::Distance(*local, {24, 20}) < 70.f)
                {
                    const bool drift = task == story::SagaTask::Drift;
                    if (drift)
                    {
                        const auto prop = models::SceneryType::AirfieldBeacon;
                        for (const auto &site : storyArc.FieldSites())
                        {
                            Vector2 xy;
                            float z = 0.f;
                            const auto afloat = story::StoryArc::FloatPosition(site.point);
                            if (site.complete || !zoneProj(afloat, xy, z)) continue;
                            const auto hook = toScrZ(site.point, 2.f), buoy = toScrZ(afloat, 7.f);
                            if (hook && buoy)
                                Drawing::DrawLine(*hook, *buoy, {.98f, .82f, .42f, .8f}, 1.6f);
                            z += .18f + .12f * std::sin(arc.field.clock * 3.3f + site.point.x);
                            models::Palette palette;
                            palette.emission = {1.f, .75f, .24f, 1.f};
                            const float scale = .72f;
                            renderqueue::PushMatrix();
                            renderqueue::Translate(0, -z * WorldCamera::IsoZScale(), z * (1296.f / 44.f));
                            Drawing::DrawProp(models::ModelLibrary::Scenery(prop), xy, {scale, scale, scale}, palette, 0.f);
                            renderqueue::PopMatrix();
                        }
                    }
                    DrawSagaField(toScrZ);
                }
            }
            // Interactive objective nodes + floating markers
            for (const auto &n : arc.nodes)
            {
                if (!n.visible)
                {
                    continue;
                }
                Vector2 xy;
                float z = 0.f;
                if (!zoneProj(n.position, xy, z))
                {
                    continue;
                }
                models::SceneryType nodeProp = models::SceneryType::SurveyTripod;
                switch (n.kind)
                {
                case story::OpNodeKind::ReturnGate:
                case story::OpNodeKind::GateThresholdPortal:
                    nodeProp = models::SceneryType::FracturedArch;
                    break;
                case story::OpNodeKind::DistortionPylon:
                    nodeProp = models::SceneryType::ObserverMonolith;
                    break;
                case story::OpNodeKind::SurveyTerminal:
                case story::OpNodeKind::VeilVaultTerminal:
                case story::OpNodeKind::BackupPowerConsole:
                case story::OpNodeKind::OuterControlPrep:
                    nodeProp = models::SceneryType::CommRelay;
                    break;
                case story::OpNodeKind::RelaySwitch:
                case story::OpNodeKind::CutoffActuator:
                case story::OpNodeKind::MainPowerBreaker:
                    nodeProp = models::SceneryType::Transformer;
                    break;
                case story::OpNodeKind::EvacDebrisBarricade:
                    nodeProp = models::SceneryType::CrashBarrier;
                    break;
                case story::OpNodeKind::WaterwayBeacon:
                    nodeProp = models::SceneryType::AirfieldBeacon;
                    break;
                default:
                    break;
                }
                const ColorRGBA ec = n.completed ? ColorRGBA(.34f, .92f, .68f, 1.f) : n.glow;
                models::Palette npal;
                npal.emission = {ec.r, ec.g, ec.b, ec.a};
                renderqueue::PushMatrix();
                renderqueue::Translate(0, -z * WorldCamera::IsoZScale(), z * (1296.f / 44.f));
                if (arc.activeZone < story::OperationZone::BrinaHarbor)
                    Drawing::DrawProp(models::ModelLibrary::Scenery(nodeProp), xy, {.82f, .82f, .82f}, npal, 0.f);
                const Vector2 sp = Drawing::WorldToScreen(xy.x, xy.y, 10.f);
                Drawing::DrawGlow(sp, n.completed ? 16.f : 28.f, {ec.r, ec.g, ec.b, .42f});
                if (!n.completed || Game::Distance(w.playerPosition, xy) < 5.f)
                {
                    const bool cable = n.kind == story::OpNodeKind::SubseaCableScan;
                    Drawing::DrawInteractionMarker(xy, n.label + (n.completed ? " (완료)" : cable ? " [F]" : " [E]"), ec);
                }
                renderqueue::PopMatrix();
            }
            // Outdoor StoryArc Enemies (full animations + HP bars)
            for (const auto &e : arc.enemies)
            {
                const bool isCreature = e.kind == story::OpEnemyKind::ObservatoryDrone ||
                                        e.kind == story::OpEnemyKind::RuinStalker ||
                                        e.kind == story::OpEnemyKind::VoidSentinel;
                const bool dyingHuman = e.health <= 0 && !isCreature && e.kind != story::OpEnemyKind::CoreCoupling &&
                                        e.impact.ragdoll && (animT - e.damagedAt) >= 0.f && (animT - e.damagedAt) < 4.5f;
                const bool dying = e.health <= 0 && isCreature &&
                                   (animT - e.damagedAt) >= 0.f && (animT - e.damagedAt) < 1.15f;
                if ((!e.active || e.health <= 0) && !dying && !dyingHuman)
                {
                    continue;
                }
                Vector2 xy;
                float z = 0.f;
                if (!zoneProj(e.position, xy, z))
                {
                    continue;
                }
                renderqueue::PushMatrix();
                renderqueue::Translate(0, -z * WorldCamera::IsoZScale(), z * (1296.f / 44.f));
                if (e.kind == story::OpEnemyKind::ObservatoryDrone ||
                    e.kind == story::OpEnemyKind::RuinStalker ||
                    e.kind == story::OpEnemyKind::VoidSentinel)
                {
                    encounters::EncounterEnemy vis;
                    vis.id = e.id;
                    vis.kind = e.kind == story::OpEnemyKind::ObservatoryDrone
                                   ? encounters::EncounterEnemyKind::Drone
                                   : encounters::EncounterEnemyKind::Alien;
                    vis.isBoss = e.kind == story::OpEnemyKind::VoidSentinel;
                    vis.meleeOnly = e.kind == story::OpEnemyKind::RuinStalker;
                    vis.yaw = e.yaw + districtYaw;
                    vis.health = e.health;
                    vis.moving = e.walking;
                    vis.alertSeconds = e.alertSeconds;
                    vis.fireCooldown = e.fireCooldown;
                    vis.attackedAt = e.attackedAt;
                    vis.damagedAt = e.damagedAt;
                    const ColorRGBA tint = e.hitFlash > .1f                             ? ColorRGBA(1.f, .94f, .80f)
                                           : e.kind == story::OpEnemyKind::VoidSentinel ? ColorRGBA(.56f, .40f, .88f)
                                           : e.kind == story::OpEnemyKind::RuinStalker  ? ColorRGBA(.78f, .34f, .28f)
                                                                                        : ColorRGBA(.42f, .66f, .84f);
                    DrawFieldCombatant(vis, xy, tint);
                }
                else
                {
                    const ColorRGBA col = e.hitFlash > .1f ? ColorRGBA(1.f, .94f, .80f) : ColorRGBA(.30f, .46f, .64f);
                    const float recoil = Game::Clamp(1.f - (animT - e.attackedAt) / .22f, 0.f, 1.f);
                    const bool dead = e.health <= 0;
                    Drawing::DrawPerson(xy, col, false, models::CharacterType::HeavyCombat, !dead && e.walking,
                                        e.yaw + districtYaw, models::Gender::Male, models::HairStyle::Buzz, !dead,
                                        dead ? 0.f : recoil, dead, 2.1f, -1, nullptr, nullptr, 0,
                                        AppearanceSeed("operation-guard", unsigned(e.id)), &e.impact);
                }
                if (e.active && e.health > 0)
                {
                    const Vector2 sp = Drawing::WorldToScreen(xy.x, xy.y);
                    const float ratio = Game::Clamp(float(e.health) / float((std::max)(1, e.maxHealth)), 0.f, 1.f);
                    Drawing::DrawRectangle(sp.x - 22.f, sp.y - 56.f, 44.f, 5.f, {.05f, .08f, .10f, .85f});
                    Drawing::DrawRectangle(sp.x - 21.f, sp.y - 55.f, 42.f * ratio, 3.f, {.96f, .34f, .32f});
                }
                renderqueue::PopMatrix();
            }
            // Outdoor StoryArc non-companion NPCs (Director, Mara, Trapped Residents, Support Tech; companions rendered by PlanetParty)
            for (const auto &npc : arc.npcs)
            {
                if (!npc.visible || npc.isCompanion)
                {
                    continue;
                }
                Vector2 xy;
                float z = 0.f;
                if (!zoneProj(npc.position, xy, z))
                {
                    continue;
                }
                renderqueue::PushMatrix();
                renderqueue::Translate(0, -z * WorldCamera::IsoZScale(), z * (1296.f / 44.f));
                Drawing::DrawPerson(xy, npc.coat, false, npc.type, npc.walking, npc.yaw + districtYaw, npc.gender, npc.hair, false,
                                    0.f, false, 2.1f, -1, nullptr, nullptr, 0, StoryNpcAppearance(npc));
                const Vector2 sp = Drawing::WorldToScreen(xy.x, xy.y);
                Drawing::DrawLabel(sp.x - 24.f, sp.y - 58.f, npc.name, {.88f, .96f, 1.f, .92f});
                renderqueue::PopMatrix();
            }
            // Crisp bullet tracers
            for (const auto &tr : arc.tracers)
            {
                auto a = toScrZ(tr.from, models::WorldScale::aimHeightPixels);
                auto b = toScrZ(tr.to, models::WorldScale::aimHeightPixels);
                if (a && b)
                {
                    const float fade = Game::Clamp(tr.life / .08f, 0.f, 1.f);
                    Drawing::DrawLine(*a, *b, {tr.color.r, tr.color.g, tr.color.b, fade}, 2.f);
                }
            }
        }
    DrawSurfaceCities(*session);
    DrawPlanetCommunity(*session);
    {
        const auto &we = encounters::WorldEncounters::Get();
        for (const auto &enc : we.State().live)
        {
            const bool relay = enc.archetype == encounters::Archetype::RelayDefenseHold ||
                               enc.archetype == encounters::Archetype::SignalRelayRepair;
            const bool complete = enc.phase == encounters::Phase::Completed;
            if (!enc.surfaceSpace || !enc.activeInRange || (complete && !enc.IsTradingPost() && !relay))
                continue;
            auto toWorld = [&](Vector2 offMeters) {
                const auto sp = we.ToSurfaceWorld(enc, offMeters);
                const auto loc = session->Local(sp);
                return Vector2{float(loc.x * .5), float(loc.y * .5)};
            };
            auto onGround = [&](Vector2 offset) {
                const auto point = we.ToSurfaceWorld(enc, offset);
                const float height = float(session->Local(point).z * .5);
                renderqueue::PushMatrix();
                renderqueue::Translate(0, -height * WorldCamera::IsoZScale(), height * (1296.f / 44));
            };
            const Vector2 basePos = toWorld({0.f, 0.f});
            const ColorRGBA accent = complete ? ColorRGBA(.35f, 1.f, .74f) : ColorRGBA(1.f, .78f, .36f);
            Drawing::AddPointLight(basePos, 1.2f, 7.f, accent, .95f);
            if (relay || enc.archetype == encounters::Archetype::FieldCampTrade)
            {
                const Vector2 landmark{-4.f, -3.f};
                onGround(landmark);
                models::Palette palette;
                palette.emission = {accent.r, accent.g, accent.b, 1.f};
                Drawing::DrawProp(models::ModelLibrary::Scenery(relay ? models::SceneryType::CommRelay
                                                                     : models::SceneryType::FieldShelter),
                                  toWorld(landmark), {.85f, .85f, .85f}, palette, 0.f);
                renderqueue::PopMatrix();
                if (complete && relay) continue;
                if (enc.IsTradingPost())
                {
                    onGround({});
                    Drawing::DrawInteractionMarker(basePos, "야영지 보급 · 교환 [E]", accent);
                    renderqueue::PopMatrix();
                }
            }
            for (const auto &n : enc.nodes)
            {
                if (!n.revealed)
                {
                    continue;
                }
                const bool usable =
                    (n.requiredStage == 0 &&
                     (enc.phase == encounters::Phase::Dormant || enc.phase == encounters::Phase::Stage4)) ||
                    (n.requiredStage == int(enc.phase));
                const bool nest = enc.archetype == encounters::Archetype::NestContainment && n.requiredStage == 2;
                // Keep the physical site in view before acceptance and after individual tasks.
                const bool fixture = n.requiredStage == 2 && !complete;
                if ((!usable || n.completed) && !nest && !fixture)
                    continue;
                const Vector2 wp = toWorld(n.offset);
                onGround(n.offset);
                if (nest)
                    DrawResonanceNest(enc, n, wp);
                else if (fixture)
                {
                    models::Palette palette;
                    const auto tint = n.completed ? ColorRGBA(.28f, .96f, .58f) : n.glow;
                    palette.emission = {tint.r, tint.g, tint.b, 1.f};
                    Drawing::DrawProp(models::ModelLibrary::Scenery(FieldProp(enc.archetype, n.index)),
                                      wp, {.64f, .64f, .64f}, palette, float(n.index) * .65f);
                }
                else if (enc.npcs.empty() || n.requiredStage == 4)
                    Drawing::DrawProp(models::ModelLibrary::Get().console, wp, {.75f, .75f, .75f});
                if (usable && !n.completed)
                {
                    Drawing::DrawGlow(Drawing::WorldToScreen(wp.x, wp.y), 26.f, {n.glow.r, n.glow.g, n.glow.b, .38f});
                    Drawing::DrawInteractionMarker(wp, n.label + (nest ? " [공격]" : " [E]"), n.glow);
                }
                renderqueue::PopMatrix();
            }
            for (const auto &npc : enc.npcs)
            {
                const bool searching = enc.phase < encounters::Phase::Stage3 &&
                    (enc.archetype == encounters::Archetype::MissingPatrol ||
                     enc.archetype == encounters::Archetype::MineCollapseRescue);
                if (!npc.visible || (searching && &npc != &enc.npcs.front()))
                    continue;
                const Vector2 wp = toWorld(npc.offset);
                onGround(npc.offset);
                Drawing::DrawPerson(wp, npc.coat, false, npc.type, npc.escorting, npc.yaw, npc.gender, npc.hair,
                                    false, 0, false, 2.1f, -1, nullptr, nullptr, 0,
                                    AppearanceSeed(enc.id, &npc - enc.npcs.data()));
                if (npc.type == models::CharacterType::Researcher ||
                    enc.archetype == encounters::Archetype::RuinsResonance)
                {
                    if (const auto *pack = models::ModelLibrary::ColonyV4("RuinsSurvey_MeasurementPack_v4"))
                    {
                        const Vector2 backPos{wp.x - std::cos(npc.yaw) * 0.14f, wp.y - std::sin(npc.yaw) * 0.14f};
                        Drawing::DrawProp(*pack, backPos, {1.f, 1.f, 1.f}, {}, npc.yaw, 0.56f);
                    }
                }
                const Vector2 sp = Drawing::WorldToScreen(wp.x, wp.y, 58.f);
                Drawing::DrawWorldNameplate(sp, npc.name, {.92f, .96f, 1.f});
                renderqueue::PopMatrix();
            }
            for (const auto &e : enc.enemies)
            {
                const float death = w.animationTimeSeconds - e.damagedAt;
                const float maxDeath = e.kind == encounters::EncounterEnemyKind::Human ? 4.5f : 1.15f;
                if ((!e.active || e.health <= 0) && (e.health > 0 || death < 0.f || death > maxDeath))
                {
                    continue;
                }
                const Vector2 wp = toWorld(e.offset);
                onGround(e.offset);
                const ColorRGBA col = e.hitFlash > .1f ? ColorRGBA(1.f, .94f, .78f)
                                      : e.isBoss       ? ColorRGBA(.88f, .24f, .22f)
                                                       : ColorRGBA(.58f, .28f, .26f);
                DrawFieldCombatant(e, wp, col, AppearanceSeed(enc.id, unsigned(e.id)));
                if (e.health > 0)
                {
                    const Vector2 sp = Drawing::WorldToScreen(wp.x, wp.y, 62.f);
                    const float ratio = Game::Clamp(float(e.health) / float((std::max)(1, e.maxHealth)), 0.f, 1.f);
                    Drawing::DrawRectangle(sp.x - 22.f, sp.y, 44.f, 5.f, {.05f, .08f, .10f, .85f});
                    Drawing::DrawRectangle(sp.x - 21.f, sp.y + 1.f, 42.f * ratio, 3.f,
                                           e.isBoss ? ColorRGBA(1.f, .64f, .22f) : ColorRGBA(.96f, .32f, .30f));
                }
                renderqueue::PopMatrix();
            }
            for (const auto &bullet : enc.bullets)
            {
                if (bullet.life <= 0.f || bullet.playerOwned) continue;
                const Vector2 wp = toWorld(bullet.offset);
                onGround(bullet.offset);
                const auto screen = Drawing::WorldToScreen(wp.x, wp.y, 18.f);
                Drawing::DrawGlow(screen, 9.f, {1.f, .31f, .14f, .76f});
                Drawing::DrawEllipse(screen.x, screen.y, 2.5f, 2.5f, {1.f, .85f, .46f});
                renderqueue::PopMatrix();
            }
            for (const auto &tr : enc.tracers)
            {
                const Vector2 a = toWorld(tr.from);
                const Vector2 b = toWorld(tr.to);
                Drawing::DrawLine(Drawing::WorldToScreen(a.x, a.y, 18.f), Drawing::WorldToScreen(b.x, b.y, 18.f),
                                  {tr.color.r, tr.color.g, tr.color.b, tr.life * 6.f}, 2.f);
            }
        }
    }
    DrawPlanetParty(*session);
    DrawPlanetTraffic(*session);
    CivicPresentation::DrawWorld();
    for (const auto &relay : snapshot->planet->relays)
    {
        if (world::SurfaceGeometry::Distance(session->Planet().radiusMeters, session->Pose().origin,
                                             relay.Position()) > 100)
        {
            continue;
        }
        auto local = session->Local(relay.Position());
        Vector2 position{float(local.x / 2), float(local.y / 2)};
        bool registered = w.relayNetwork.Registered(relay.id);
        renderqueue::PushMatrix();
        renderqueue::Translate(0, -float(local.z / 2) * WorldCamera::IsoZScale(), float(local.z / 2) * (1296.f / 44));
        // Keep the delivered central traversal passage open at its authored origin.
        if (const auto *station = models::ModelLibrary::ColonyV4("Warp_Station_v4"))
        {
            models::Palette palette;
            palette.emission = registered ? std::array<float, 4>{.25f, 1.f, .85f, 1.f}
                                          : std::array<float, 4>{.5f, .7f, .85f, .55f};
            const auto frame = world::SurfaceGeometry::Frame(relay.Position());
            const float yaw = float(std::atan2(world::SurfaceGeometry::Dot(frame.right,session->Origin().forward),
                                               world::SurfaceGeometry::Dot(frame.right,session->Origin().right)));
            Drawing::DrawProp(*station, position, {1, 1, 1}, palette, yaw);
        }
        auto center = Drawing::WorldToScreen(position.x, position.y, 10);
        auto color = registered ? ColorRGBA(.25f, 1, .85f, .75f) : ColorRGBA(.5f, .7f, .85f, .7f);
        const float fxAge = w.animationTimeSeconds - w.relayFxStarted;
        if (w.relayPreparing && relay.id == w.relaySource)
        {
            const float size = 4.5f + .45f * std::sin(w.relayElapsed * 8.f);
            EncounterGround(EncounterEffect::WarpRing, position, size, size, {.28f,1.f,.90f,.9f},
                            w.relayElapsed * .65f, .12f);
        }
        else if (relay.id == w.relayFxStation && fxAge >= 0.f && fxAge < (w.relayFxArrival ? .65f : .22f))
        {
            const float span = w.relayFxArrival ? .65f : .22f;
            const float size = 4.1f + fxAge * 5.f;
            EncounterGround(w.relayFxArrival ? EncounterEffect::WarpArrival : EncounterEffect::WarpRing,
                            position, size, size, {.30f,1.f,.90f,1.f-fxAge/span}, fxAge * 1.8f, .12f);
        }
        Drawing::DrawGlow(center, 24, color);
        Drawing::DrawEllipse(center.x, center.y, 20, 10, color);
        if (world::SurfaceGeometry::Distance(session->Planet().radiusMeters, session->Pose().origin,
                                             relay.Position()) < 6)
        {
            Drawing::DrawLabel(center.x - 54, center.y - 34,
                               registered ? "워프 스테이션 · E" : "워프 스테이션 등록 · E", color);
        }
        renderqueue::PopMatrix();
    }
    if (Game::Get().IsStoryWorld())
    {
        const auto &mineEntrance = snapshot->planet->Region("mq00_mine").access.position;
        if (world::SurfaceGeometry::Distance(session->Planet().radiusMeters, session->Pose().origin,
                                             mineEntrance) < 100)
        {
            auto local = session->Local(mineEntrance);
            renderqueue::PushMatrix();
            renderqueue::Translate(0, -float(local.z / 2) * WorldCamera::IsoZScale(), float(local.z / 2) * (1296.f / 44));
            if (const auto *entrance = models::ModelLibrary::ColonyV4("Ordine_Mine_Entrance_v4"))
            {
                const auto frame = world::SurfaceGeometry::Frame(mineEntrance);
                const float yaw = float(std::atan2(world::SurfaceGeometry::Dot(frame.right,session->Origin().forward),
                                                   world::SurfaceGeometry::Dot(frame.right,session->Origin().right)));
                Drawing::DrawProp(*entrance, {float(local.x / 2), float(local.y / 2)}, {1, 1, 1}, {}, yaw);
            }
            Drawing::DrawInteractionMarker({float(local.x / 2), float(local.y / 2)},
                                           "오르딘 광산 / 하차 후 E 입장", {.4f, .9f, 1});
            renderqueue::PopMatrix();
        }
        const world::GeneratedRegion *n0Reg = nullptr;
        for (const auto &reg : snapshot->planet->regions)
        {
            if (reg.definition.id == "n0_outskirts")
            {
                n0Reg = &reg;
                break;
            }
        }
        if (n0Reg)
        {
            const auto &n0Portal = n0Reg->access.position;
            if (world::SurfaceGeometry::Distance(session->Planet().radiusMeters, session->Pose().origin,
                                                 n0Portal) < 160)
            {
                const double planetR = session->Planet().radiusMeters;
                const auto frame = world::SurfaceGeometry::Frame(n0Portal);
                const float yaw = float(std::atan2(world::SurfaceGeometry::Dot(frame.right, session->Origin().forward),
                                                   world::SurfaceGeometry::Dot(frame.right, session->Origin().right)));
                // Per-prop terrain contact helper prevents planet-curvature height drift and terrain Z-fighting.
                auto propLocal = [&](float ox, float oy) -> world::Vector3d {
                    auto pt = world::SurfaceGeometry::FromLocal(frame, {double(ox) * 2., double(oy) * 2., 0.}, planetR);
                    pt.altitudeMeters = session->Stream().Contact(pt).heightMeters;
                    return SurfaceProjection(pt, session->Origin(), planetR);
                };
                auto drawN0Prop = [&](const models::Model &m, float ox, float oy, models::Point scale,
                                      float localYaw, float extraLift = 0.f) {
                    const auto lp = propLocal(ox, oy);
                    const float groundZ = float(lp.z * .5);
                    renderqueue::PushMatrix();
                    renderqueue::Translate(0, -groundZ * WorldCamera::IsoZScale(), groundZ * (1296.f / 44.f));
                    Drawing::DrawProp(m, {float(lp.x * .5), float(lp.y * .5)}, scale, {}, localYaw, extraLift);
                    renderqueue::PopMatrix();
                };
                // Dedicated N-0 Outskirts Stage 4 Public_AircraftPad_v4 boarding pad
                const auto *v4Pad = models::ModelLibrary::ColonyV4("Public_AircraftPad_v4");
                const auto &padModel = v4Pad ? *v4Pad : models::ModelLibrary::Scenery(models::SceneryType::LandingPad);
                const auto &padAsset = models::ResourceAssets::Get(padModel.resourceId);
                const auto padCenter = propLocal(-7.5f, 3.0f);
                double padMaxZ = padCenter.z;
                for (float sx : {-4.2f, 4.2f})
                {
                    for (float sy : {-4.2f, 4.2f})
                    {
                        padMaxZ = (std::max)(padMaxZ, propLocal(-7.5f + sx, 3.0f + sy).z);
                    }
                }
                const float padBaseZ = float(padMaxZ * .5);
                const float padLift = (padAsset.minimum.z < 0.f ? -padAsset.minimum.z : 0.f) + 0.045f;
                const Vector2 padPos{float(padCenter.x * .5), float(padCenter.y * .5)};
                {
                    renderqueue::PushMatrix();
                    renderqueue::Translate(0, -padBaseZ * WorldCamera::IsoZScale(), padBaseZ * (1296.f / 44.f));
                    Drawing::DrawProp(padModel, padPos, v4Pad ? models::Point{1.f, 1.f, 1.f} : models::Point{1.15f, 1.15f, 1.f},
                                      {}, yaw, padLift);
                    renderqueue::PopMatrix();
                }
                if (!v4Pad)
                {
                    for (float sx : {-3.6f, 3.6f})
                    {
                        for (float sy : {-3.6f, 3.6f})
                        {
                            const auto bp = propLocal(-7.5f + sx, 3.0f + sy);
                            renderqueue::PushMatrix();
                            renderqueue::Translate(0, -padBaseZ * WorldCamera::IsoZScale(), padBaseZ * (1296.f / 44.f));
                            Drawing::DrawProp(models::ModelLibrary::Scenery(models::SceneryType::AirfieldBeacon),
                                              {float(bp.x * .5), float(bp.y * .5)}, {.85f, .85f, .85f}, {}, yaw,
                                              padLift + 0.01f);
                            renderqueue::PopMatrix();
                        }
                    }
                }
                Drawing::AddPointLight(padPos, padBaseZ + 1.5f, 7.5f, {.28f, .88f, 1.f}, .95f);
                // Permanent N-0 Outskirts Gate Threshold & Forward Control Station Complex (always present on Erma until Act 4 Loss Zone).
                if (!story::StoryArc::Get().State().sectorLossTriggered)
                {
                    // Authored Stage 4 N-0 Outskirts Gate Threshold & Forward Control Station Complex
                    if (const auto *gateArch = models::ModelLibrary::ColonyV4("N0_GateThreshold_v4"))
                    {
                        drawN0Prop(*gateArch, 0.f, -2.6f, {1.f, 1.f, 1.f}, yaw);
                    }
                    else
                    {
                        drawN0Prop(models::ModelLibrary::Scenery(models::SceneryType::FracturedArch),
                                   0.f, -2.6f, {1.35f, 1.35f, 1.35f}, yaw);
                    }
                    if (const auto *ctrlBunker = models::ModelLibrary::ColonyV4("N0_ControlStation_v4"))
                    {
                        drawN0Prop(*ctrlBunker, 9.5f, -6.2f, {1.f, 1.f, 1.f}, yaw - kPi * .5f);
                    }
                    else
                    {
                        drawN0Prop(models::ModelLibrary::Scenery(models::SceneryType::FieldShelter),
                                   6.2f, 2.5f, {1.f, 1.f, 1.f}, yaw - kPi * .5f);
                    }
                    if (const auto *monolith = models::ModelLibrary::ColonyV4("GateN0_AnomalyMonolith_v4"))
                    {
                        drawN0Prop(*monolith, -3.8f, -3.2f, {.85f, .85f, .9f}, yaw + .25f);
                        drawN0Prop(*monolith, 3.8f, -3.2f, {.85f, .85f, .9f}, yaw - .25f);
                    }
                    else
                    {
                        drawN0Prop(models::ModelLibrary::Scenery(models::SceneryType::ObserverMonolith),
                                   -3.8f, -3.2f, {1.f, 1.f, 1.1f}, yaw + .25f);
                        drawN0Prop(models::ModelLibrary::Scenery(models::SceneryType::ObserverMonolith),
                                   3.8f, -3.2f, {1.f, 1.f, 1.1f}, yaw - .25f);
                    }
                    if (const auto *relayTower = models::ModelLibrary::ColonyV4("Frontier_RelayTower_v4"))
                    {
                        drawN0Prop(*relayTower, 6.8f, -3.4f, {1.f, 1.f, 1.f}, yaw);
                    }
                    else
                    {
                        drawN0Prop(models::ModelLibrary::Scenery(models::SceneryType::CommRelay),
                                   6.8f, -3.4f, {1.f, 1.f, 1.f}, yaw);
                    }
                    drawN0Prop(models::ModelLibrary::Scenery(models::SceneryType::SurveyTripod),
                               -3.2f, 2.2f, {1.f, 1.f, 1.f}, yaw + .6f);
                    drawN0Prop(models::ModelLibrary::Scenery(models::SceneryType::CrashBarrier),
                               -3.2f, 5.2f, {1.f, 1.f, 1.f}, yaw);
                    drawN0Prop(models::ModelLibrary::Scenery(models::SceneryType::CrashBarrier),
                               3.2f, 5.2f, {1.f, 1.f, 1.f}, yaw);
                    if (story::StoryArc::Get().IsActTwoUnlocked() && !story::StoryArc::Get().IsOutdoorSurfaceActive())
                    {
                        const auto portalLoc = propLocal(0.f, 0.f);
                        const Vector2 p{float(portalLoc.x * .5), float(portalLoc.y * .5)};
                        const float pZ = float(portalLoc.z * .5);
                        renderqueue::PushMatrix();
                        renderqueue::Translate(0, -pZ * WorldCamera::IsoZScale(), pZ * (1296.f / 44.f));
                        const float pulse = .75f + .25f * std::sin(w.animationTimeSeconds * 3.5f);
                        const auto portalScr = Drawing::WorldToScreen(p.x, p.y, 12.f);
                        Drawing::DrawEllipse(portalScr.x, portalScr.y, 34.f * pulse, 17.f * pulse, {.22f, .86f, 1.f, .28f});
                        Drawing::DrawGlow(portalScr, 28.f * pulse, {.34f, .92f, 1.f, .55f});
                        Drawing::AddPointLight(p, 1.6f, 8.5f, {.34f, .92f, 1.f}, 1.35f);
                        const auto &st = story::StoryArc::Get().State();
                        const char *portalLabel =
                            st.allSurvivorsReceived                            ? "N-0 외곽 · 관문 핵심부 진입 [E]"
                            : st.gateEntryReached                              ? "N-0 외곽 · 관문 내부 진입 [E]"
                            : st.haloEvacuationComplete                        ? "N-0 외곽 · 외부 제어소 작전 [E]"
                            : (st.cutoffEchoTriggered && !st.haloEvacuationComplete)
                                ? "헤일로 07 대피 진행 중 · 헤일로로 복귀"
                            : st.chapter2Reported                              ? "N-0 외곽 · 차단 설비 작전 [E]"
                                                                               : "N-0 외곽 · 외곽 수로 작전 [E]";
                        Drawing::DrawInteractionMarker(p, portalLabel, {.34f, .92f, 1.f});
                        renderqueue::PopMatrix();
                    }
                }
                else if (story::StoryArc::Get().HasActiveLossZone())
                {
                    // Dramatic N-0 Outskirts Void Chasm ("소실 구역"): massive 124m sheared spatial rift
                    // where Outer Control & the Waterway vanished after Act 4 core shutdown.
                    const float t = w.animationTimeSeconds;
                    const auto rimCenter = propLocal(33.f, 0.f);
                    const float baseZ = float(rimCenter.z * .5);
                    renderqueue::PushMatrix();
                    renderqueue::Translate(0, -baseZ * WorldCamera::IsoZScale(), baseZ * (1296.f / 44.f));
                    for (int layer = 0; layer < 4; ++layer)
                    {
                        const float shrink = 1.f - float(layer) * .16f;
                        const float dropPx = float(layer) * 26.f;
                        std::vector<Vector2> poly;
                        poly.reserve(24);
                        for (int k = 0; k < 24; ++k)
                        {
                            const float ang = float(k) * (2.f * kPi / 24.f);
                            const float jag = 1.f + .055f * std::sin(float(k) * 3.7f + float(layer) * 1.1f);
                            const auto lp = propLocal(33.f + std::cos(ang) * 31.f * shrink * jag,
                                                      std::sin(ang) * 31.f * shrink * jag);
                            poly.push_back(Drawing::WorldToScreen(float(lp.x * .5), float(lp.y * .5), -dropPx));
                        }
                        const float dark = .05f - float(layer) * .012f;
                        Drawing::DrawPolygon(poly, {dark, dark * .7f, .10f - float(layer) * .02f, .94f});
                        if (layer == 0)
                        {
                            const float glow = .72f + .28f * std::sin(t * 3.2f);
                            for (size_t k = 0; k < poly.size(); ++k)
                            {
                                Drawing::DrawLine(poly[k], poly[(k + 1) % poly.size()],
                                                  {.92f, .28f, .62f, .88f * glow}, 3.f);
                            }
                        }
                    }
                    // Rising fractured void shards & shear lightning arcs along the western rim
                    for (int k = 0; k < 12; ++k)
                    {
                        const float ang = float(k) * (2.f * kPi / 12.f) + t * .18f;
                        const float rise = std::fmod(t * 14.f + float(k) * 7.3f, 48.f);
                        const auto mp = propLocal(33.f + std::cos(ang) * 28.f, std::sin(ang) * 28.f);
                        const auto scr = Drawing::WorldToScreen(float(mp.x * .5), float(mp.y * .5), rise);
                        Drawing::DrawGlow(scr, 14.f * (1.f - rise / 52.f), {.86f, .34f, .98f, .55f * (1.f - rise / 48.f)});
                    }
                    Drawing::AddPointLight({float(rimCenter.x * .5), float(rimCenter.y * .5)}, 2.4f, 38.f,
                                           {.88f, .26f, .62f}, 1.45f);
                    renderqueue::PopMatrix();
                    if (GameRenderer::Get().Backend().LossZoneDistortionTexture())
                    {
                        auto rim = [&](int index, float r) {
                            const float angle = float(index) * (2.f * kPi / 24.f);
                            const float jag = 1.f + .055f * std::sin(float(index % 24) * 3.7f);
                            const auto p = propLocal(33.f + r * jag * std::cos(angle), r * jag * std::sin(angle));
                            return SurfaceEffectPoint({float(p.x * .5), float(p.y * .5)}, float(p.z * .5) + .08f);
                        };
                        for (int i = 0; i < 24; i += 2)
                        {
                            const RenderPoint band[]{rim(i, 31.f), rim(i + 2, 31.f),
                                                     rim(i + 2, 26.f), rim(i, 26.f)};
                            GameRenderer::Get().Backend().DrawWorldSurfaceEffect(band, SurfaceEffect::LossZoneShear, t);
                        }
                    }
                    // Western perimeter Stage 4 LossZone_VoidEdge_v4 + LossZone_SensorBeacon_v4 outside chasm rim
                    const auto *voidEdge = models::ModelLibrary::ColonyV4("LossZone_VoidEdge_v4");
                    const auto *sensorBeacon = models::ModelLibrary::ColonyV4("LossZone_SensorBeacon_v4");
                    for (float sy = -10.f; sy <= 10.f; sy += 4.f)
                    {
                        if (voidEdge)
                        {
                            drawN0Prop(*voidEdge, 1.6f, sy, {1.f, 1.f, 1.f}, yaw + kPi * .5f);
                        }
                        drawN0Prop(models::ModelLibrary::Scenery(models::SceneryType::CrashBarrier), -1.5f, sy,
                                   {.9f, .9f, .9f}, yaw + kPi * .5f);
                    }
                    const auto &beaconMod = sensorBeacon ? *sensorBeacon
                                                         : models::ModelLibrary::Scenery(models::SceneryType::AirfieldBeacon);
                    drawN0Prop(beaconMod, -2.5f, -6.f, {1.f, 1.f, 1.f}, yaw);
                    drawN0Prop(beaconMod, -2.5f, 6.f, {1.f, 1.f, 1.f}, yaw);
                }
            }
        }
        const auto &arc = story::StoryArc::Get().State();
        if (const auto *cities = Game::Get().SurfaceCities(); cities && cities->ActiveCity() == 0)
        {
            auto haloLocal = [&](Vector2 legacyPt) -> std::optional<world::Vector3d> {
                auto pt = cities->Point(*session, 0, legacyPt);
                return pt ? std::optional<world::Vector3d>(session->Local(*pt)) : std::nullopt;
            };
            if (arc.sectorLossTriggered)
            {
                // Enlarged Halo East Void Zone ("소실 구역"): 108m x 112m (legacy x=25..79, y=-22..34)
                // multi-depth sheared abyss with pulsing crimson-violet rift arcs, rising distortion motes,
                // and a full western perimeter safety cordon.
                const float t = w.animationTimeSeconds;
                auto pA = haloLocal({25.f, -22.f}), pB = haloLocal({25.f, 34.f}),
                     pC = haloLocal({79.f, 34.f}), pD = haloLocal({79.f, -22.f});
                if (pA && pB && pC && pD)
                {
                    const float h = float(pA->z / 2);
                    renderqueue::PushMatrix();
                    renderqueue::Translate(0, -h * WorldCamera::IsoZScale(), h * (1296.f / 44));
                    for (int layer = 0; layer < 4; ++layer)
                    {
                        const float inset = float(layer) * 4.5f;
                        const float dropPx = float(layer) * 28.f;
                        auto lA = haloLocal({25.f + inset, -22.f + inset});
                        auto lB = haloLocal({25.f + inset, 34.f - inset});
                        auto lC = haloLocal({79.f - inset, 34.f - inset});
                        auto lD = haloLocal({79.f - inset, -22.f + inset});
                        if (lA && lB && lC && lD)
                        {
                            const Vector2 a = Drawing::WorldToScreen(float(lA->x / 2), float(lA->y / 2), -dropPx);
                            const Vector2 b = Drawing::WorldToScreen(float(lB->x / 2), float(lB->y / 2), -dropPx);
                            const Vector2 c = Drawing::WorldToScreen(float(lC->x / 2), float(lC->y / 2), -dropPx);
                            const Vector2 d = Drawing::WorldToScreen(float(lD->x / 2), float(lD->y / 2), -dropPx);
                            const float shade = .055f - float(layer) * .014f;
                            Drawing::DrawPolygon({a, b, c, d},
                                                 {shade, shade * .65f, .10f - float(layer) * .02f, .95f});
                            if (layer == 0)
                            {
                                const float pulse = .75f + .25f * std::sin(t * 3.4f);
                                const ColorRGBA riftCol{.98f, .30f, .44f, .92f * pulse};
                                Drawing::DrawLine(a, b, riftCol, 3.2f);
                                Drawing::DrawLine(b, c, riftCol, 2.4f);
                                Drawing::DrawLine(c, d, riftCol, 2.4f);
                                Drawing::DrawLine(d, a, riftCol, 2.4f);
                                // Secondary violet spatial-shear energy line pulsing along the western cut
                                const Vector2 a2 = Drawing::WorldToScreen(float(lA->x / 2), float(lA->y / 2), 8.f);
                                const Vector2 b2 = Drawing::WorldToScreen(float(lB->x / 2), float(lB->y / 2), 8.f);
                                Drawing::DrawLine(a2, b2, {.74f, .32f, 1.f, .62f * pulse}, 2.f);
                            }
                        }
                    }
                    renderqueue::PopMatrix();
                    auto shearPoint = [&](const world::Vector3d &p, float inset) {
                        return SurfaceEffectPoint({float(p.x * .5), float(p.y * .5)}, float(p.z * .5) + inset);
                    };
                    auto innerA = haloLocal({29.f, -22.f}), innerB = haloLocal({29.f, 34.f});
                    if (innerA && innerB)
                    {
                        const RenderPoint band[]{shearPoint(*pA, .07f), shearPoint(*pB, .07f),
                                                 shearPoint(*innerB, .07f), shearPoint(*innerA, .07f)};
                        GameRenderer::Get().Backend().DrawWorldSurfaceEffect(band, SurfaceEffect::LossZoneShear, t);
                    }
                    renderqueue::PushMatrix();
                    renderqueue::Translate(0, -h * WorldCamera::IsoZScale(), h * (1296.f / 44));
                    // Rising distortion motes & fracture sparks along the sheared western edge
                    for (int m = 0; m < 16; ++m)
                    {
                        const float sy = -18.f + float(m) * 3.2f;
                        const float rise = std::fmod(t * 16.f + float(m) * 5.7f, 54.f);
                        if (auto mp = haloLocal({25.4f + .8f * std::sin(t * 2.f + float(m)), sy}))
                        {
                            const float alpha = (1.f - rise / 54.f) * .62f;
                            const auto scr = Drawing::WorldToScreen(float(mp->x / 2), float(mp->y / 2), rise);
                            Drawing::DrawGlow(scr, 15.f * (1.f - rise / 60.f),
                                              m % 2 == 0 ? ColorRGBA(.98f, .34f, .44f, alpha)
                                                         : ColorRGBA(.70f, .36f, 1.f, alpha));
                        }
                    }
                    // Full western safety cordon with Stage 4 LossZone_VoidEdge_v4, CrashBarriers, and LossZone_SensorBeacon_v4
                    const auto *haloVoidEdge = models::ModelLibrary::ColonyV4("LossZone_VoidEdge_v4");
                    const auto *haloSensor = models::ModelLibrary::ColonyV4("LossZone_SensorBeacon_v4");
                    for (float sy = -18.f; sy <= 30.f; sy += 4.f)
                    {
                        if (haloVoidEdge)
                        {
                            if (auto ep = haloLocal({25.0f, sy}))
                            {
                                Drawing::DrawProp(*haloVoidEdge, {float(ep->x / 2), float(ep->y / 2)},
                                                  {1.f, 1.f, 1.f}, {}, kPi * .5f);
                            }
                        }
                        if (sy >= -16.f && sy <= 28.f)
                        {
                            if (auto bp = haloLocal({24.2f, sy}))
                            {
                                const Vector2 bpos{float(bp->x / 2), float(bp->y / 2)};
                                Drawing::DrawProp(models::ModelLibrary::Scenery(models::SceneryType::CrashBarrier),
                                                  bpos, {.9f, .9f, .9f}, {}, kPi * .5f);
                                if (int(std::round(sy)) % 8 == 0)
                                {
                                    if (haloSensor)
                                    {
                                        Drawing::DrawProp(*haloSensor, {bpos.x - .55f, bpos.y}, {1.f, 1.f, 1.f}, {}, 0.f);
                                    }
                                    else
                                    {
                                        Drawing::DrawProp(models::ModelLibrary::Scenery(models::SceneryType::AirfieldBeacon),
                                                          {bpos.x - .4f, bpos.y}, {.85f, .85f, .85f}, {}, 0.f);
                                    }
                                    Drawing::AddPointLight(bpos, 1.8f, 12.f, {.98f, .32f, .42f}, .95f);
                                }
                                Drawing::DrawGlow(Drawing::WorldToScreen(bpos.x, bpos.y, 18.f), 14.f,
                                                  {.98f, .38f, .36f, .48f});
                            }
                        }
                    }
                    renderqueue::PopMatrix();
                }
                if (!arc.chapter4Complete)
                {
                    if (auto sp = haloLocal({24.f, 7.f}))
                    {
                        const float h = float(sp->z / 2);
                        renderqueue::PushMatrix();
                        renderqueue::Translate(0, -h * WorldCamera::IsoZScale(), h * (1296.f / 44));
                        Drawing::DrawInteractionMarker({float(sp->x / 2), float(sp->y / 2)},
                                                       "소실 구역 안전선 확인 [E]", {.98f, .52f, .38f});
                        renderqueue::PopMatrix();
                    }
                }
            }
            if (arc.chapter4Complete)
            {
                if (auto cp = haloLocal({11.f, -2.f}))
                {
                    const float h = float(cp->z / 2);
                    const Vector2 base{float(cp->x / 2), float(cp->y / 2)};
                    renderqueue::PushMatrix();
                    renderqueue::Translate(0, -h * WorldCamera::IsoZScale(), h * (1296.f / 44));
                    Drawing::DrawProp(models::ModelLibrary::Scenery(models::SceneryType::FieldShelter),
                                      {base.x - 1.6f, base.y - 1.4f}, {.85f, .85f, .85f}, {}, .4f);
                    Drawing::DrawPerson({base.x - .6f, base.y}, {.36f, .76f, .72f}, false,
                                        models::CharacterType::Researcher, false, .6f, models::Gender::Female,
                                        models::HairStyle::Ponytail);
                    Drawing::DrawPerson({base.x + .5f, base.y - .4f}, {.44f, .64f, .78f}, false,
                                        models::CharacterType::Engineer, false, 1.2f, models::Gender::Male,
                                        models::HairStyle::SidePart);
                    Drawing::DrawPerson({base.x + .3f, base.y + .6f}, {.58f, .62f, .46f}, false,
                                        models::CharacterType::Engineer, false, -.8f, models::Gender::Male,
                                        models::HairStyle::Buzz);
                    if (!arc.epilogueClinicVisited)
                    {
                        Drawing::DrawInteractionMarker(base, "임시 의료소 · 구조 탐사대 3명 [E]", {.38f, .94f, .76f});
                    }
                    renderqueue::PopMatrix();
                }
                if (auto wp = haloLocal({19.f, 2.f}))
                {
                    const float h = float(wp->z / 2);
                    const Vector2 base{float(wp->x / 2), float(wp->y / 2)};
                    renderqueue::PushMatrix();
                    renderqueue::Translate(0, -h * WorldCamera::IsoZScale(), h * (1296.f / 44));
                    Drawing::DrawProp(models::ModelLibrary::Scenery(models::SceneryType::CargoContainer),
                                      {base.x + 1.8f, base.y - 1.2f}, {.72f, .72f, .72f}, {}, .2f);
                    Drawing::DrawProp(models::ModelLibrary::Scenery(models::SceneryType::SurveyTripod),
                                      {base.x - 1.1f, base.y - .7f}, {.9f, .9f, .9f}, {}, .9f);
                    bool kainAlreadyNearby = false;
                    if (const auto *party = Game::Get().SurfaceParty())
                    {
                        const auto &km = party->State().members[1];
                        if (km.joined && km.place == CompanionPlace::Surface)
                        {
                            const auto kl = session->Local(km.position);
                            kainAlreadyNearby = Game::Distance(base, {float(kl.x / 2), float(kl.y / 2)}) < 14.f;
                        }
                    }
                    if (!kainAlreadyNearby)
                    {
                        Drawing::DrawPerson(base, {.38f, .53f, .66f}, false, models::CharacterType::Guard, false, .7854f,
                                            models::Gender::Male, models::HairStyle::Buzz);
                    }
                    if (!arc.epilogueWorkshopVisited)
                    {
                        Drawing::DrawInteractionMarker(base, "정비소 · 카인 · 복구팀 [E]", {1.f, .78f, .36f});
                    }
                    renderqueue::PopMatrix();
                }
                {
                    const bool lampRepaired = GameLevels::Chapter().GetState().portableLightRepaired;
                    if (auto lp = haloLocal({kMaraPosition.x + 1.6f, kMaraPosition.y}))
                    {
                        const float h = float(lp->z / 2);
                        const Vector2 base{float(lp->x / 2), float(lp->y / 2)};
                        renderqueue::PushMatrix();
                        renderqueue::Translate(0, -h * WorldCamera::IsoZScale(), h * (1296.f / 44));
                        Drawing::DrawProp(models::ModelLibrary::Scenery(models::SceneryType::ChargePost),
                                          base, {.7f, .7f, .7f}, {}, 0.f);
                        if (lampRepaired && arc.shelterLampOn)
                        {
                            Drawing::AddPointLight(base, 0.9f, 4.5f, {1.f, .86f, .46f}, 1.15f);
                            Drawing::DrawGlow(Drawing::WorldToScreen(base.x, base.y, 24.f), 18.f,
                                              {1.f, .88f, .46f, .62f});
                        }
                        const char *lampPrompt = !lampRepaired      ? "대피소 비상 조명 수리 [E]"
                                                 : arc.shelterLampOn ? "대피소 휴대 조명 (켜짐) [E]"
                                                                     : "대피소 휴대 조명 (꺼짐) [E]";
                        const ColorRGBA lampColor = !lampRepaired      ? ColorRGBA(1.f, .78f, .36f)
                                                    : arc.shelterLampOn ? ColorRGBA(1.f, .88f, .46f)
                                                                        : ColorRGBA(.56f, .64f, .70f);
                        Drawing::DrawInteractionMarker(base, lampPrompt, lampColor);
                        renderqueue::PopMatrix();
                    }
                }
            }
        }
    }
    if (w.car.position && world::SurfaceGeometry::Distance(session->Planet().radiusMeters, *w.car.position,
                                                           session->Pose().origin) < 180)
    {
        const auto local = session->Local(*w.car.position);
        const Vector2 p{float(local.x / 2), float(local.y / 2)};
        models::Palette palette;
        palette.body = {.16f, .46f, .52f, 1};
        if (w.car.health <= 0)
        {
            palette = VehicleWreck::Appearance(VehicleWreck::Opacity(w.car.wreckSeconds, true));
        }
        const float height = float(local.z / 2) + w.car.suspensionOffset;
        renderqueue::PushMatrix();
        renderqueue::Translate(0, -height * WorldCamera::IsoZScale(), height * (1296.f / 44));
        Drawing::DrawWorldVehicle(
            p, 0, 1, models::VehicleType::Coupe, palette, std::abs(w.car.speed) / 16.5f,
            w.car.Yaw(session->Origin()), w.car.health <= 0, w.car.mounted,
            1.f - float((std::max)(0, w.car.health)) / float(GroundVehicle::MaxHealth),
            w.car.pitch, w.car.roll);
        renderqueue::PopMatrix();
    }
    float aircraftAglMeters = 0.f;
    float aircraftYaw = 0.f;
    float aircraftBank = 0.f;
    float aircraftPitch = 0.f;
    Vector2 aircraftScreenCenter{WorldCamera::LogicalWidth() * .5f, kCanvasHeight * .57f};
    if (w.aircraft.position &&
        (w.aircraft.mounted ||
         world::SurfaceGeometry::Distance(session->Planet().radiusMeters, *w.aircraft.position,
                                          session->Pose().origin) < 300))
    {
        auto ground = *w.aircraft.position;
        ground.altitudeMeters =
            (std::max)(world::PlanetTerrain::SeaLevelMeters, session->Stream().Contact(ground).heightMeters);
        const auto local = session->Local(ground);
        const float height = float(local.z / 2);
        const float aglMeters = float((std::max)(0., w.aircraft.position->altitudeMeters - ground.altitudeMeters));
        const float aglWorld = (std::max)(0.f, aglMeters * .5f + w.aircraft.landingCompression);
        const float ax = float(local.x / 2), ay = float(local.y / 2);
        aircraftYaw = w.aircraft.Yaw(session->Origin());
        aircraftBank = w.aircraft.bank;
        aircraftPitch = w.aircraft.pitch;
        const float horizSpeed = float(std::hypot(w.aircraft.velocity.x, w.aircraft.velocity.y));
        const float vertSpeed = std::fabs(float(w.aircraft.velocity.z));
        const float aircraftThrottle =
            (!w.aircraft.mounted || (w.aircraft.grounded && horizSpeed < 1.f && vertSpeed < 0.5f))
                ? 0.f
                : Game::Clamp(horizSpeed / 60.f + vertSpeed / 22.f, 0.f, 1.f);
        if (w.aircraft.mounted)
        {
            aircraftAglMeters = aglMeters;
            aircraftScreenCenter = Drawing::WorldToScreen(ax, ay, (height + aglWorld) * WorldCamera::IsoZScale());
            const float blurAmount = Game::Clamp((aglMeters - 8.f) / 130.f, 0.f, 1.f);
            const float focusDepth = (ax + ay) * 36.f + (height + aglWorld * .55f) * (1296.f / 44.f);
            const float focusDepth01 = 0.5f - focusDepth / 131072.f;
            backend.SetAltitudeEffects(blurAmount, focusDepth01);
        }
        renderqueue::PushMatrix();
        renderqueue::Translate(0, -height * WorldCamera::IsoZScale(), height * (1296.f / 44));
        Drawing::DrawWorldAircraft(
            {ax, ay}, aglWorld, models::AircraftType::Courier, false, aircraftYaw, aircraftBank,
            w.aircraft.health <= 0, VehicleWreck::Opacity(w.aircraft.wreckSeconds, w.aircraft.grounded),
            1.f - float((std::max)(0, w.aircraft.health)) / float(PlayerAircraft::MaxHealth), aircraftThrottle,
            w.aircraft.mounted, aircraftPitch);
        if (!w.Mounted() && w.aircraft.health > 0 && w.aircraft.grounded)
        {
            Drawing::DrawInteractionMarker({ax, ay}, "공용 비행체 / E 탑승", {.4f, .9f, 1});
        }
        renderqueue::PopMatrix();
    }
    if (Game::Distance(w.bikePosition, w.playerPosition) < 80)
    {
        Drawing::DrawWorldBike(w.bikePosition, w.bikeYaw, std::fabs(w.bikeSpeed) / 12.8f, w.isBikeMounted);
    }
    if (!w.Mounted())
    {
        float elevation = float(session->Local(session->Pose().origin).z / 2);
        renderqueue::PushMatrix();
        renderqueue::Translate(0, -elevation * WorldCamera::IsoZScale(), elevation * (1296.f / 44));
        Drawing::DrawPerson(w.playerPosition, {.55f, .68f, .72f}, true);
        renderqueue::PopMatrix();
    }
    // Genshin-style [N] 3D world-space glowing path guidance ribbon from player to tracked objective / quest giver.
    if (w.guidanceSecondsRemaining > 0.f && snapshot && snapshot->planet)
    {
        if (auto target = ActivityJournal::GuidanceTarget())
        {
            using G = world::SurfaceGeometry;
            const double R = session->Planet().radiusMeters;
            const auto start = session->Pose().origin;
            const double dot = G::Dot(start.normal, target->normal);
            if (dot > -1.0 + 1e-12)
            {
                const double totalDist = G::Distance(R, start, *target);
                const float duration = (std::max)(1.f, w.guidanceDurationSeconds);
                const float elapsed = duration - w.guidanceSecondsRemaining;
                const float fadeIn = Game::Clamp(elapsed / .45f, 0.f, 1.f);
                const float fadeOut = Game::Clamp(w.guidanceSecondsRemaining / 1.1f, 0.f, 1.f);
                const float alphaEnv = fadeIn * fadeOut;
                const auto pFrame = session->Pose();
                if (totalDist > 2.5)
                {
                    const world::Vector3d tang = G::Unit({target->normal.x - start.normal.x * dot,
                                                          target->normal.y - start.normal.y * dot,
                                                          target->normal.z - start.normal.z * dot});
                    const double dirR = G::Dot(tang, pFrame.right);
                    const double dirF = G::Dot(tang, pFrame.forward);
                    const double rightR = -dirF;
                    const double rightF = dirR;
                    const double maxMeters = (std::min)(totalDist, 44.0);
                    const int segs = (std::max)(4, int(std::ceil(maxMeters / 2.2)));
                    const float headFrac = std::fmod(elapsed * .62f, 1.35f);
                    std::vector<Vector2> pts;
                    std::vector<float> zs;
                    pts.reserve(size_t(segs + 1));
                    zs.reserve(size_t(segs + 1));
                    for (int i = 0; i <= segs; ++i)
                    {
                        const float frac = float(i) / float(segs);
                        const double d = 1.6 + (maxMeters - 1.6) * double(frac);
                        const double swayEnv = std::sin(frac * kPi);
                        const double sway = std::sin(d * 0.34 - double(w.animationTimeSeconds) * 4.8) * 0.42 * swayEnv;
                        auto pt = G::Advance(pFrame, dirR * d + rightR * sway, dirF * d + rightF * sway, R).origin;
                        pt.altitudeMeters = (std::max)(world::PlanetTerrain::SeaLevelMeters,
                                                       session->Stream().Contact(*snapshot, pt).heightMeters);
                        const auto loc = session->Local(pt);
                        pts.push_back({float(loc.x * .5), float(loc.y * .5)});
                        zs.push_back(float(loc.z * .5));
                    }
                    for (int i = 0; i < segs; ++i)
                    {
                        const float frac = (float(i) + .5f) / float(segs);
                        const float headDist = std::fabs(frac - headFrac);
                        const float headBoost = Game::Clamp(1.f - headDist * 3.8f, 0.f, 1.f);
                        const float wave = .55f + .45f * std::sin(frac * 12.f - w.animationTimeSeconds * 7.5f);
                        const float edgeFade = Game::Clamp((1.f - frac) * 4.f, 0.f, 1.f);
                        const float a = alphaEnv * edgeFade * (.38f + .56f * (wave * .5f + headBoost * .5f));
                        const float avgZ = (zs[size_t(i)] + zs[size_t(i + 1)]) * .5f;
                        const ColorRGBA col{
                            .32f + .66f * headBoost,
                            .92f + .08f * headBoost,
                            .96f - .38f * headBoost,
                            a};
                        renderqueue::PushMatrix();
                        renderqueue::Translate(0, -avgZ * WorldCamera::IsoZScale(), avgZ * (1296.f / 44.f));
                        Drawing::DrawHologramStrip(pts[size_t(i)], pts[size_t(i + 1)], .20f + .14f * headBoost, col,
                                                   .24f);
                        renderqueue::PopMatrix();
                        if (headBoost > .65f || (i % 4 == 2))
                        {
                            const Vector2 mid{(pts[size_t(i)].x + pts[size_t(i + 1)].x) * .5f,
                                              (pts[size_t(i)].y + pts[size_t(i + 1)].y) * .5f};
                            const auto scr = Drawing::WorldToScreen(mid.x, mid.y, (avgZ + .3f) * WorldCamera::IsoZScale());
                            Drawing::DrawGlow(scr, 14.f + 16.f * headBoost, col);
                            if (headBoost > .82f)
                            {
                                Drawing::AddPointLight(mid, avgZ + .7f, 4.5f, col, 1.0f * alphaEnv);
                            }
                        }
                    }
                }
                if (totalDist < 120.0)
                {
                    auto tPt = *target;
                    tPt.altitudeMeters = (std::max)(world::PlanetTerrain::SeaLevelMeters,
                                                    session->Stream().Contact(*snapshot, tPt).heightMeters);
                    const auto tLoc = session->Local(tPt);
                    const Vector2 tp{float(tLoc.x * .5), float(tLoc.y * .5)};
                    const float tz = float(tLoc.z * .5);
                    const auto scrBase = Drawing::WorldToScreen(tp.x, tp.y, (tz + .4f) * WorldCamera::IsoZScale());
                    const auto scrTop = Drawing::WorldToScreen(tp.x, tp.y, (tz + 3.2f) * WorldCamera::IsoZScale());
                    Drawing::DrawLine(scrBase, scrTop, {1.f, .92f, .46f, .82f * alphaEnv}, 3.f);
                    Drawing::DrawGlow(scrBase, 26.f, {.42f, .96f, 1.f, .85f * alphaEnv});
                    Drawing::AddPointLight(tp, tz + 1.2f, 5.5f, {1.f, .9f, .48f}, 1.1f * alphaEnv);
                }
            }
        }
    }
    backend.EndModels();

    // Sparse, non-repeating high-altitude wind gusts & velocity-aligned wingtip trails (never shown when stopped).
    if (w.aircraft.mounted && w.aircraft.position && !w.aircraft.grounded)
    {
        const float speed = float(std::hypot(w.aircraft.velocity.x, w.aircraft.velocity.y));
        const float altFactor = Game::Clamp((aircraftAglMeters - 12.f) / 70.f, 0.f, 1.f);
        const float speedFactor = Game::Clamp((speed - 8.f) / 100.f, 0.f, 1.f);
        const float windStrength = Game::Clamp(altFactor * .62f + speedFactor * .58f, 0.f, 1.f);
        if (windStrength > .04f)
        {
            const float isoY = WorldCamera::IsoYScale();
            const float isoZ = WorldCamera::IsoZScale();
            Vector2 flow{-0.82f, -0.57f};
            if (speed > 4.f)
            {
                const float vx = float(-w.aircraft.velocity.x * .5);
                const float vy = float(-w.aircraft.velocity.y * .5);
                const float sx = (vx - vy) * 36.f;
                const float sy = (vx + vy) * isoY;
                const float sl = std::hypot(sx, sy);
                if (sl > .01f)
                {
                    flow = {sx / sl, sy / sl};
                }
            }
            const Vector2 perp{-flow.y, flow.x};
            const float invZoom = 1.f / (std::max)(.5f, WorldCamera::zoom);
            const float spanX = (WorldCamera::LogicalWidth() * .52f) * invZoom;
            const float spanY = 390.f * invZoom;
            const float clock = w.animationTimeSeconds;
            auto hash01 = [](float a, float b) {
                const float s = std::sin(a * 127.1f + b * 311.7f) * 43758.5453f;
                return s - std::floor(s);
            };
            const int streakCount = 4 + int(windStrength * 8.f);
            // High-altitude dual-layer volumetric cloud wisps (above 42 m AGL):
            // 1) World-anchored to spherical lon/lat tangent coordinates transformed into session->Origin()
            //    and projected with the exact WorldToScreen isometric basis so clouds scroll strictly opposite
            //    to aircraft travel in ALL directions (N/S/E/W + diagonals) with gentle crosswind drift.
            // 2) Wide 7x7 cell window + smooth radial screen-perimeter fade + smooth altitude fade so clouds
            //    enter and exit smoothly with zero popping. (Ready to swap DrawGlow puffs for cloud texture later.)
            if (aircraftAglMeters > 42.f)
            {
                auto smooth01 = [](float t) {
                    t = Game::Clamp(t, 0.f, 1.f);
                    return t * t * (3.f - 2.f * t);
                };
                const float altIn = smooth01((aircraftAglMeters - 42.f) / 48.f);
                const float altHighSoften = 1.f - 0.25f * smooth01((aircraftAglMeters - 200.f) / 80.f);
                const float baseAlpha = altIn * altHighSoften * 0.145f;
                const auto camPos = session->Pose().origin;
                const auto camFrame = world::SurfaceGeometry::Frame(camPos);
                const auto &originFrame = session->Origin();
                const double pRadius = session->Planet().radiusMeters;
                // Integrate continuous spherical tangent displacement so flying North/South never shears
                // via lon*d(cosLat) and crossing the +/-180 deg antimeridian never pops clouds.
                static bool hasCloudPrev = false;
                static world::SurfacePoint cloudPrevPos{};
                static double cloudEastAccum = 0.;
                static double cloudNorthAccum = 0.;
                if (!hasCloudPrev ||
                    world::SurfaceGeometry::Distance(pRadius, cloudPrevPos, camPos) > 4000.)
                {
                    cloudPrevPos = camPos;
                    hasCloudPrev = true;
                }
                else
                {
                    const auto stepLocal = world::SurfaceGeometry::ToLocal(camFrame, cloudPrevPos, pRadius);
                    cloudEastAccum -= stepLocal.x;
                    cloudNorthAccum -= stepLocal.y;
                    cloudPrevPos = camPos;
                }
                const double eastBase = cloudEastAccum;
                const double northBase = cloudNorthAccum;
                const float viewHalfW = WorldCamera::LogicalWidth() * 0.56f * invZoom;
                const float viewHalfH = (float(kCanvasHeight) * 0.58f) * invZoom;
                const float fadeStart = (std::max)(viewHalfW, viewHalfH) * 0.72f;
                const float fadeEnd = (std::max)(viewHalfW, viewHalfH) * 1.18f;
                struct CloudLayerSpec
                {
                    float cellMeters;
                    float parallax;
                    float windE;
                    float windN;
                    float alphaScale;
                    float sizeScale;
                    float seedOffset;
                };
                // Layer 0: lower mist bank (slower parallax below cruise altitude); Layer 1: upper cumulus deck.
                constexpr CloudLayerSpec kLayers[2] = {
                    {190.f, 0.68f, 3.2f, 1.4f, 0.62f, 0.92f, 0.0f},
                    {155.f, 1.12f, 5.4f, 2.2f, 0.95f, 1.15f, 37.7f}};
                for (const auto &layer : kLayers)
                {
                    const double driftE = eastBase - double(clock * layer.windE);
                    const double driftN = northBase - double(clock * layer.windN);
                    const double baseCellE = std::floor(driftE / double(layer.cellMeters));
                    const double baseCellN = std::floor(driftN / double(layer.cellMeters));
                    for (int ci = -3; ci <= 3; ++ci)
                    {
                        for (int cj = -3; cj <= 3; ++cj)
                        {
                            const double cellE = baseCellE + double(ci);
                            const double cellN = baseCellN + double(cj);
                            const float hKeyA = float(cellE) + layer.seedOffset;
                            const float hKeyB = float(cellN) - layer.seedOffset * 0.5f;
                            // Skip ~35% of cells so clouds form natural drifting clusters rather than a grid.
                            if (hash01(hKeyA * 1.73f, hKeyB * 2.41f) < 0.36f)
                            {
                                continue;
                            }
                            const double jE = (double(hash01(hKeyA, hKeyB)) - 0.5) * 0.68;
                            const double jN = (double(hash01(hKeyB + 7.3f, hKeyA - 3.1f)) - 0.5) * 0.68;
                            const double dE = (cellE + 0.5 + jE) * double(layer.cellMeters) - driftE;
                            const double dN = (cellN + 0.5 + jN) * double(layer.cellMeters) - driftN;
                            // Transform geo-(East, North) offset into session->Origin() and project via WorldToScreen basis.
                            const auto localM = world::SurfaceGeometry::TransformDirection({dE, dN, 0.}, camFrame,
                                                                                           originFrame);
                            const float wx = float(localM.x * 0.5) * layer.parallax;
                            const float wy = float(localM.y * 0.5) * layer.parallax;
                            const float offX = (wx - wy) * 36.f;
                            const float offY = (wx + wy) * isoY;
                            const float scrDist = std::hypot(offX, offY * 1.35f);
                            const float edgeFade = 1.f - smooth01((scrDist - fadeStart) / (std::max)(1.f, fadeEnd - fadeStart));
                            if (edgeFade <= 0.01f)
                            {
                                continue;
                            }
                            const float breath = 0.78f + 0.22f * std::sin(clock * 0.28f + hash01(hKeyA * 3.1f, hKeyB) * 6.283f);
                            const float alpha = baseAlpha * layer.alphaScale * edgeFade * breath;
                            if (alpha <= 0.003f)
                            {
                                continue;
                            }
                            const Vector2 cScr{aircraftScreenCenter.x + offX, aircraftScreenCenter.y + offY};
                            const float rBase = (62.f + hash01(hKeyA * 2.1f, hKeyB * 1.3f) * 52.f) * layer.sizeScale * invZoom;
                            const unsigned int cloudTex =
                                (&layer == &kLayers[0]) ? backend.CloudWispsTexture() : backend.CloudCumulusTexture();
                            if (cloudTex != 0u)
                            {
                                // Sample one of the 2x2 authored Stage 4 cloud atlas tiles (inset inside transparent gutter).
                                const int tileIdx = int(hash01(hKeyA * 4.3f, hKeyB * 5.7f) * 4.f) & 3;
                                const float u0 = (tileIdx & 1) ? 0.53f : 0.03f;
                                const float u1 = (tileIdx & 1) ? 0.97f : 0.47f;
                                const float v0 = (tileIdx & 2) ? 0.53f : 0.03f;
                                const float v1 = (tileIdx & 2) ? 0.97f : 0.47f;
                                const float hw = rBase * 1.65f;
                                const float hh = rBase * 1.15f;
                                const auto &plt = GameRenderer::Get().Backend().GetLighting();
                                const ColorRGBA cloudLit{
                                    std::clamp(.52f + plt.keyColor[0] * .44f, 0.f, 1.f),
                                    std::clamp(.52f + plt.keyColor[1] * .44f, 0.f, 1.f),
                                    std::clamp(.54f + plt.keyColor[2] * .44f, 0.f, 1.f),
                                    (std::min)(.78f, alpha * 3.2f)};
                                renderqueue::Texture(cloudTex);
                                Drawing::SetColor(cloudLit);
                                renderqueue::Begin(GL_QUADS);
                                renderqueue::TexCoord(u0, v0);
                                renderqueue::Vertex(cScr.x - hw, cScr.y - hh);
                                renderqueue::TexCoord(u1, v0);
                                renderqueue::Vertex(cScr.x + hw, cScr.y - hh);
                                renderqueue::TexCoord(u1, v1);
                                renderqueue::Vertex(cScr.x + hw, cScr.y + hh);
                                renderqueue::TexCoord(u0, v1);
                                renderqueue::Vertex(cScr.x - hw, cScr.y + hh);
                                renderqueue::End();
                                renderqueue::Texture(0);
                            }
                            else
                            {
                                // Fallback procedural puff cluster if cloud texture isn't present.
                                Drawing::DrawGlow({cScr.x + rBase * 0.14f, cScr.y + rBase * 0.14f}, rBase * 1.15f,
                                                  {.66f, .78f, .88f, alpha * 0.65f});
                                Drawing::DrawGlow(cScr, rBase * 1.10f, {.90f, .96f, 1.f, alpha});
                                Drawing::DrawGlow({cScr.x - rBase * 0.42f, cScr.y + rBase * 0.06f}, rBase * 0.78f,
                                                  {.88f, .95f, 1.f, alpha * 0.85f});
                                Drawing::DrawGlow({cScr.x + rBase * 0.44f, cScr.y - rBase * 0.05f}, rBase * 0.82f,
                                                  {.92f, .97f, 1.f, alpha * 0.88f});
                            }
                        }
                    }
                }
            }
            for (int i = 0; i < streakCount; ++i)
            {
                const float fi = float(i + 1);
                const float basePhase = hash01(fi, 1.37f);
                const float rate = (0.42f + hash01(fi, 4.91f) * 0.48f) * (0.65f + windStrength * 1.05f + speedFactor * 0.9f);
                const float t = clock * rate + basePhase;
                const float cycle = std::floor(t);
                const float phase = t - cycle;
                // Quiet gap between gusts so streaks feel intermittent and never form repeating lanes.
                if (phase > 0.54f)
                {
                    continue;
                }
                const float normPhase = phase / 0.54f;
                const float rLat = hash01(fi * 3.1f + cycle * 17.3f, 2.71f);
                const float rLen = hash01(fi * 5.7f + cycle * 23.9f, 8.13f);
                const float rAng = (hash01(fi * 7.3f + cycle * 11.1f, 5.47f) - 0.5f) * 0.14f;
                const float ca = std::cos(rAng), sa = std::sin(rAng);
                const Vector2 dir{flow.x * ca - flow.y * sa, flow.x * sa + flow.y * ca};
                const float along = (normPhase - 0.5f) * (spanX * 2.15f);
                const float lateral = (rLat - 0.5f) * (spanY * 2.0f);
                const float len = (36.f + windStrength * 74.f + speedFactor * 52.f) * (0.55f + 0.70f * rLen) * invZoom;
                const Vector2 head{aircraftScreenCenter.x + dir.x * along + perp.x * lateral,
                                   aircraftScreenCenter.y + dir.y * along + perp.y * lateral};
                const Vector2 tail{head.x - dir.x * len, head.y - dir.y * len};
                const float envelope = std::sin(normPhase * kPi);
                const float alpha = envelope * windStrength * (0.10f + 0.16f * rLen);
                Drawing::DrawLine(tail, head, ColorRGBA(.84f, .94f, 1.f, alpha), (0.9f + rLen * 1.1f) * invZoom);
            }
            // Wingtip contrails ONLY while cruising forward (speed > 18 m/s), anchored to rotated wingtips & -velocity.
            if (speed > 18.f)
            {
                const float trailFactor = Game::Clamp((speed - 18.f) / 48.f, 0.f, 1.f);
                const float ribbonAlpha = trailFactor * (0.14f + 0.20f * altFactor);
                const float ribbonLen = (48.f + trailFactor * 96.f) * invZoom;
                models::Transform3D wingXform;
                wingXform.yaw = aircraftYaw;
                wingXform.pitch = aircraftPitch;
                wingXform.roll = aircraftBank;
                for (float side : {-1.f, 1.f})
                {
                    const auto tip = wingXform.Apply({-0.38f, side * 1.15f, 0.04f});
                    const Vector2 start{aircraftScreenCenter.x + (tip.x - tip.y) * 36.f,
                                        aircraftScreenCenter.y + (tip.x + tip.y) * isoY - tip.z * isoZ};
                    const Vector2 end{start.x + flow.x * ribbonLen, start.y + flow.y * ribbonLen};
                    Drawing::DrawLine(start, end, ColorRGBA(.80f, .95f, 1.f, ribbonAlpha), 1.6f * invZoom);
                }
            }
        }
    }
}

void StoryOperationScene::Draw()
{
    WorldView view;
    const auto &w = Game::Get().GetState();
    const auto &arc = story::StoryArc::Get().State();
    auto &backend = GameRenderer::Get().Backend();

    // Zone-specific atmospheric R5 lighting & palette
    rendering::SceneLighting light{};
    ColorRGBA groundBase{.22f, .27f, .26f, 1.f};
    ColorRGBA pathCol{.30f, .34f, .35f, 1.f};
    ColorRGBA accentCol{.30f, .58f, .62f, .45f};
    switch (arc.activeZone)
    {
    case story::OperationZone::Waterway:
        light.keyColor = {.88f, .96f, 1.04f};
        light.skyColor = {.50f, .68f, .76f};
        light.groundColor = {.24f, .34f, .30f};
        groundBase = {.25f, .33f, .27f, 1.f};
        pathCol = {.34f, .37f, .35f, 1.f};
        accentCol = {.24f, .62f, .72f, .55f};
        break;
    case story::OperationZone::CutoffFacility:
        light.keyColor = {1.06f, .78f, .60f};
        light.skyColor = {.54f, .46f, .50f};
        light.groundColor = {.26f, .24f, .24f};
        groundBase = {.22f, .23f, .25f, 1.f};
        pathCol = {.28f, .29f, .31f, 1.f};
        accentCol = {.92f, .56f, .24f, .60f};
        break;
    case story::OperationZone::HaloEvacuation:
        light.keyColor = {1.04f, .74f, .64f};
        light.skyColor = {.54f, .42f, .66f};
        light.groundColor = {.28f, .26f, .30f};
        groundBase = {.26f, .28f, .31f, 1.f};
        pathCol = {.19f, .22f, .26f, 1.f};
        accentCol = {.88f, .36f, .42f, .52f};
        break;
    case story::OperationZone::OuterControl:
        light.keyColor = {.92f, 1.00f, 1.04f};
        light.skyColor = {.58f, .74f, .84f};
        light.groundColor = {.26f, .32f, .34f};
        groundBase = {.25f, .30f, .30f, 1.f};
        pathCol = {.30f, .34f, .37f, 1.f};
        accentCol = {.34f, .78f, .86f, .55f};
        break;
    case story::OperationZone::GateInterior:
        light.keyColor = {.78f, .86f, 1.12f};
        light.skyColor = {.40f, .46f, .78f};
        light.groundColor = {.22f, .24f, .40f};
        groundBase = {.11f, .13f, .21f, 1.f};
        pathCol = {.20f, .23f, .34f, 1.f};
        accentCol = {.38f, .62f, .96f, .62f};
        break;
    case story::OperationZone::GateCore:
        light.keyColor = {1.08f, .74f, .68f};
        light.skyColor = {.52f, .40f, .66f};
        light.groundColor = {.26f, .20f, .30f};
        groundBase = {.12f, .12f, .18f, 1.f};
        pathCol = {.22f, .20f, .28f, 1.f};
        accentCol = {.92f, .36f, .40f, .65f};
        break;
    case story::OperationZone::N4SubmergedCore:
        light.keyColor = {.56f, .92f, 1.08f};
        light.skyColor = {.18f, .44f, .68f};
        light.groundColor = {.10f, .24f, .34f};
        groundBase = {.08f, .18f, .26f, 1.f};
        pathCol = {.16f, .28f, .36f, 1.f};
        accentCol = {.28f, .86f, 1.f, .68f};
        break;
    case story::OperationZone::N00OriginDome:
        light.keyColor = {1.02f, .92f, .76f};
        light.skyColor = {.24f, .26f, .48f};
        light.groundColor = {.14f, .16f, .26f};
        groundBase = {.09f, .10f, .17f, 1.f};
        pathCol = {.18f, .20f, .30f, 1.f};
        accentCol = {.96f, .82f, .44f, .72f};
        break;
    default:
        break;
    }
    backend.SetLighting(light);
    for (const auto &n : arc.nodes)
    {
        if (n.visible)
        {
            Drawing::AddPointLight(n.position, 1.2f, 6.2f, n.completed ? ColorRGBA(.34f, .92f, .68f) : n.glow,
                                   n.completed ? .60f : 1.15f);
        }
    }

    auto toScreen = [](Vector2 p, float h = 0.f) { return Drawing::WorldToScreen(p.x, p.y, h); };
    auto drawQuad = [&](float x0, float y0, float x1, float y1, ColorRGBA col) {
        Drawing::DrawPolygon({toScreen({x0, y0}), toScreen({x1, y0}), toScreen({x1, y1}), toScreen({x0, y1})}, col);
    };

    // 1) Zone-authentic organic terrain / concrete deck / causeway (replaces bare debug checkerboard!)
    const float maxX = arc.worldSize.x;
    const float maxY = arc.worldSize.y;
    const float animT = w.animationTimeSeconds;
    drawQuad(-12.f, -12.f, maxX + 12.f, maxY + 12.f,
             {groundBase.r * .62f, groundBase.g * .62f, groundBase.b * .68f, 1.f});
    drawQuad(0.f, 0.f, maxX, maxY, groundBase);

    // Subtle organic surface patches (no jarring checkerboard grid!)
    for (int y = 0; y < int(maxY); y += 4)
    {
        for (int x = 0; x < int(maxX); x += 4)
        {
            const float n = std::sin(float(x) * .47f + float(y) * .31f) * std::cos(float(x) * .23f - float(y) * .53f);
            const float tint = 1.f + n * .075f;
            drawQuad(float(x), float(y), (std::min)(maxX, float(x + 4)), (std::min)(maxY, float(y + 4)),
                     {std::clamp(groundBase.r * tint, 0.f, 1.f), std::clamp(groundBase.g * tint, 0.f, 1.f),
                      std::clamp(groundBase.b * tint, 0.f, 1.f), 1.f});
        }
    }

    if (arc.activeZone == story::OperationZone::Waterway)
    {
        // Sunken old canal basin + shimmering water stream + broken stone embankment & central ford path.
        drawQuad(14.f, 2.f, 44.f, maxY - 2.f, {.16f, .24f, .24f, 1.f});
        const float wave = .02f * std::sin(animT * 2.4f);
        drawQuad(17.f, 2.f, 22.5f, 17.5f, {.10f + wave, .32f + wave, .40f + wave, .94f});
        drawQuad(17.f, 26.5f, 22.5f, maxY - 2.f, {.10f + wave, .32f + wave, .40f + wave, .94f});
        drawQuad(34.f, 2.f, 39.5f, 17.5f, {.10f + wave, .32f + wave, .40f + wave, .94f});
        drawQuad(34.f, 26.5f, 39.5f, maxY - 2.f, {.10f + wave, .32f + wave, .40f + wave, .94f});
        // Stone culvert causeway & north/south inspection trails
        drawQuad(2.f, 19.f, maxX - 3.f, 25.f, pathCol);
        drawQuad(24.f, 6.f, 31.f, maxY - 6.f, {.31f, .35f, .33f, 1.f});
        Drawing::DrawLine(toScreen({2.f, 19.f}), toScreen({maxX - 3.f, 19.f}), {.48f, .54f, .50f, .65f}, 2.f);
        Drawing::DrawLine(toScreen({2.f, 25.f}), toScreen({maxX - 3.f, 25.f}), {.48f, .54f, .50f, .65f}, 2.f);
    }
    else if (arc.activeZone == story::OperationZone::CutoffFacility)
    {
        // Substation concrete apron, service roadway, and glowing power busbars from 3 actuators -> main breaker
        drawQuad(2.f, 18.f, maxX - 4.f, 26.f, pathCol);
        drawQuad(10.f, 6.f, maxX - 6.f, maxY - 6.f, {.20f, .21f, .24f, .65f});
        const Vector2 breakerPos{42.f, 22.f};
        for (const auto &n : arc.nodes)
        {
            if (n.kind == story::OpNodeKind::CutoffActuator)
            {
                const ColorRGBA busCol = n.completed ? ColorRGBA(.28f, .86f, .64f, .55f)
                                                     : ColorRGBA(1.f, .54f, .22f, .85f);
                Drawing::DrawLine(toScreen(n.position), toScreen({n.position.x, 22.f}), busCol, 3.2f);
                Drawing::DrawLine(toScreen({n.position.x, 22.f}), toScreen(breakerPos), busCol, 3.2f);
            }
        }
    }
    else if (arc.activeZone == story::OperationZone::HaloEvacuation)
    {
        // Halo 07 evacuation plaza + avenues + spatial rift distortion scars
        drawQuad(3.f, 14.f, 18.f, 29.f, {.32f, .35f, .38f, 1.f}); // Central evacuation plaza
        drawQuad(18.f, 18.5f, maxX - 3.f, 25.5f, pathCol);        // Main east evacuation road
        drawQuad(22.f, 4.f, 29.f, maxY - 4.f, pathCol);           // Cross street
        Drawing::DrawLine(toScreen({18.f, 22.f}), toScreen({maxX - 4.f, 22.f}), {.92f, .80f, .30f, .55f}, 1.8f);
    }
    else if (arc.activeZone == story::OperationZone::OuterControl)
    {
        // Forward ops landing tarmac + armored approach deck to N-0 Gate threshold
        drawQuad(4.f, 12.f, 20.f, 32.f, {.23f, .27f, .30f, 1.f});
        drawQuad(20.f, 17.f, maxX - 4.f, 27.f, pathCol);
        Drawing::DrawLine(toScreen({20.f, 22.f}), toScreen({maxX - 6.f, 22.f}), accentCol, 2.6f);
    }
    else if (arc.activeZone == story::OperationZone::GateInterior ||
             arc.activeZone == story::OperationZone::GateCore)
    {
        // Obsidian void causeway slabs + geometric astral conduits
        drawQuad(3.f, 16.f, maxX - 4.f, 28.f, pathCol);
        drawQuad(18.f, 6.f, 38.f, maxY - 6.f, {.16f, .18f, .28f, .88f});
        Drawing::DrawLine(toScreen({3.f, 16.f}), toScreen({maxX - 4.f, 16.f}), accentCol, 2.f);
        Drawing::DrawLine(toScreen({3.f, 28.f}), toScreen({maxX - 4.f, 28.f}), accentCol, 2.f);
        if (arc.activeZone == story::OperationZone::GateCore)
        {
            // Shield tether beams from Control Points A & B to each live CoreCoupling
            for (const auto &cp : arc.nodes)
            {
                if (cp.kind != story::OpNodeKind::CoreControlPoint || cp.completed)
                {
                    continue;
                }
                for (const auto &e : arc.enemies)
                {
                    if (e.active && e.health > 0 && e.kind == story::OpEnemyKind::CoreCoupling)
                    {
                        Drawing::DrawLine(toScreen(cp.position, 28.f), toScreen(e.position, 44.f),
                                          {.42f, .82f, 1.f, .55f}, 2.4f);
                    }
                }
            }
            // High-visibility Green Return Line beacons
            const ColorRGBA lineCol =
                arc.coreStopped ? ColorRGBA(.34f, 1.f, .64f, .95f) : ColorRGBA(.24f, .86f, .54f, .68f);
            Drawing::DrawLine(toScreen({7.5f, 22.f}), toScreen({29.f, 22.f}), lineCol, 3.6f);
            for (float x = 10.f; x <= 28.f; x += 4.5f)
            {
                Drawing::DrawGlow(toScreen({x, 22.f}), 20.f, lineCol);
            }
        }
    }
    else if (arc.activeZone == story::OperationZone::N4SubmergedCore)
    {
        // Submerged ocean dome causeway, refracted abyssal water caustics, and Halo street echo strips
        const float wave = .025f * std::sin(animT * 2.1f);
        drawQuad(2.f, 2.f, maxX - 2.f, 12.f, {.05f + wave, .22f + wave, .34f + wave, .86f});
        drawQuad(2.f, 24.f, maxX - 2.f, maxY - 2.f, {.05f + wave, .22f + wave, .34f + wave, .86f});
        drawQuad(3.f, 13.f, maxX - 3.f, 23.f, pathCol);
        Drawing::DrawLine(toScreen({3.f, 18.f}), toScreen({maxX - 3.f, 18.f}), {.32f, .92f, 1.f, .52f}, 2.4f);
        for (float x = 10.f; x <= 40.f; x += 6.f)
        {
            Drawing::DrawGlow(toScreen({x, 13.5f}), 14.f, {.34f, .88f, 1.f, .42f});
            Drawing::DrawGlow(toScreen({x, 22.5f}), 14.f, {.34f, .88f, 1.f, .42f});
        }
    }
    else if (arc.activeZone == story::OperationZone::N00OriginDome)
    {
        // Grand Origin Gate N-00 Astronomical Dome + S90-S91 Constellation = City Street Map Climax!
        drawQuad(3.f, 16.f, maxX - 3.f, 26.f, pathCol);
        drawQuad(18.f, 6.f, 44.f, maxY - 6.f, {.12f, .14f, .24f, .92f});
        const float starAlpha = arc.ch3SkyClimaxSeen ? .88f : .34f;
        const ColorRGBA starCol{.98f, .86f, .48f, starAlpha};
        const ColorRGBA cyanCol{.44f, .92f, 1.f, starAlpha * .78f};
        // Constellation street grid lines (Halo 07 + Brina + Solis overlaid onto astronomical star lines)
        const Vector2 stars[] = {{10.f, 10.f}, {18.f, 14.f}, {27.f, 12.f}, {36.f, 14.f}, {44.f, 10.f},
                                 {14.f, 21.f}, {27.f, 21.f}, {40.f, 21.f},
                                 {10.f, 32.f}, {18.f, 28.f}, {27.f, 30.f}, {36.f, 28.f}, {44.f, 32.f}};
        for (size_t i = 0; i + 1 < std::size(stars); ++i)
        {
            Drawing::DrawLine(toScreen(stars[i], 4.f), toScreen(stars[i + 1], 4.f),
                              (i % 2 == 0) ? starCol : cyanCol, arc.ch3SkyClimaxSeen ? 2.2f : 1.2f);
        }
        for (const auto &sp : stars)
        {
            Drawing::DrawGlow(toScreen(sp, 6.f), arc.ch3SkyClimaxSeen ? 22.f : 12.f, starCol);
        }
        Drawing::DrawLine(toScreen({6.f, 21.f}), toScreen({42.f, 21.f}), starCol, 2.6f);
    }

    // Perimeter framing border
    Drawing::DrawLine(toScreen({0.f, 0.f}), toScreen({maxX, 0.f}), accentCol, 2.f);
    Drawing::DrawLine(toScreen({maxX, 0.f}), toScreen({maxX, maxY}), accentCol, 2.f);
    Drawing::DrawLine(toScreen({maxX, maxY}), toScreen({0.f, maxY}), accentCol, 2.f);
    Drawing::DrawLine(toScreen({0.f, maxY}), toScreen({0.f, 0.f}), accentCol, 2.f);

    // 2) Anomalies (distortion shimmer rings)
    for (const auto &a : arc.anomalies)
    {
        const Vector2 sp = toScreen(a.position);
        if (!a.monolith)
        {
            const float pulse = .82f + .18f * std::sin(animT * 3.8f + a.position.x);
            const ColorRGBA col =
                a.stabilized ? ColorRGBA(.32f, .92f, .76f, .35f) : ColorRGBA(.62f, .36f, 1.f, .58f);
            Drawing::DrawEllipse(sp.x, sp.y, a.radius * 22.f * pulse, a.radius * 11.f * pulse,
                                 {col.r, col.g, col.b, .24f});
            Drawing::DrawGlow(sp, a.radius * 20.f * pulse, col);
        }
    }

    DrawSagaField([&](Vector2 point) -> std::optional<Vector2> { return toScreen(point, 3.f); });
    // Scanner & GateCore Phase Pulse rings
    if (arc.scannerPulseRadius > 0.f)
    {
        const int segs = 36;
        for (int i = 0; i < segs; ++i)
        {
            const float a0 = float(i) * (2.f * kPi / segs);
            const float a1 = float(i + 1) * (2.f * kPi / segs);
            Drawing::DrawLine(
                toScreen({arc.scannerOrigin.x + std::cos(a0) * arc.scannerPulseRadius,
                          arc.scannerOrigin.y + std::sin(a0) * arc.scannerPulseRadius}),
                toScreen({arc.scannerOrigin.x + std::cos(a1) * arc.scannerPulseRadius,
                          arc.scannerOrigin.y + std::sin(a1) * arc.scannerPulseRadius}),
                {.34f, .96f, 1.f, .85f}, 2.2f);
        }
    }
    DrawLocalGuidance();
    if (arc.PulseActive() && story::StoryArcState::kPulsePeriod - arc.pulseWaveTimer <= 1.2f)
    {
        const float charge = 1.f - (story::StoryArcState::kPulsePeriod - arc.pulseWaveTimer) / 1.2f;
        Drawing::DrawGlow(toScreen(arc.PulseCenter()), 25.f + charge * 45.f,
                          arc.CanCounterPulse() ? ColorRGBA(.24f, 1.f, .92f, .85f) : ColorRGBA(1.f, .37f, .16f, .85f));
    }
    if (arc.pulseWaveRadius > 0.f)
    {
        const int segs = 40;
        for (int i = 0; i < segs; ++i)
        {
            const float a0 = float(i) * (2.f * kPi / segs);
            const float a1 = float(i + 1) * (2.f * kPi / segs);
            Drawing::DrawLine(
                toScreen({arc.PulseCenter().x + std::cos(a0) * arc.pulseWaveRadius,
                          arc.PulseCenter().y + std::sin(a0) * arc.pulseWaveRadius}),
                toScreen({arc.PulseCenter().x + std::cos(a1) * arc.pulseWaveRadius,
                          arc.PulseCenter().y + std::sin(a1) * arc.pulseWaveRadius}),
                {1.f, .34f, .32f, .92f}, 3.2f);
        }
    }

    // 3) Interactive node floor glows
    for (const auto &n : arc.nodes)
    {
        if (!n.visible)
        {
            continue;
        }
        const Vector2 sp = toScreen(n.position);
        const ColorRGBA col = n.completed ? ColorRGBA(.38f, .86f, .64f, .75f) : n.glow;
        Drawing::DrawGlow(sp, n.completed ? 16.f : 30.f, {col.r, col.g, col.b, .36f});
    }

    // 4) 3D Obstacles (with corrected 44px/unit height + Stage 4 v4 models), Floor Slabs, Nodes, Monoliths, Enemies, NPCs, Player
    renderqueue::Flush();
    backend.BeginModels();
    if (arc.activeZone == story::OperationZone::GateInterior || arc.activeZone == story::OperationZone::GateCore)
    {
        if (const auto *floorSlab = models::ModelLibrary::ColonyV4("GateN0_InteriorFloor_v4"))
        {
            for (float fy = 16.f; fy <= 28.f; fy += 2.f)
            {
                for (float fx = 4.f; fx <= maxX - 4.f; fx += 2.f)
                {
                    Drawing::DrawProp(*floorSlab, {fx, fy}, {1.f, 1.f, 1.f}, {}, 0.f, -0.02f);
                }
            }
            for (float fy = 6.f; fy <= maxY - 6.f; fy += 2.f)
            {
                for (float fx = 18.f; fx <= 38.f; fx += 2.f)
                {
                    if (fy >= 16.f && fy <= 28.f)
                    {
                        continue;
                    }
                    Drawing::DrawProp(*floorSlab, {fx, fy}, {1.f, 1.f, 1.f}, {}, 0.f, -0.02f);
                }
            }
        }
        if (arc.activeZone == story::OperationZone::GateCore)
        {
            if (const auto *corePylon = models::ModelLibrary::ColonyV4("GateN0_CorePylon_v4"))
            {
                models::Palette corePal;
                corePal.emission = arc.coreStopped ? std::array<float, 4>{.30f, .92f, .78f, 1.f}
                                                   : std::array<float, 4>{1.f, .34f, .28f, 1.f};
                Drawing::DrawProp(*corePylon, {32.f, 22.f}, {1.35f, 1.35f, 1.25f}, corePal, 0.f);
            }
        }
    }
    for (size_t oi = 0; oi < arc.obstacles.size(); ++oi)
    {
        const auto &obs = arc.obstacles[oi];
        const float sx = obs.max.x - obs.min.x;
        const float sy = obs.max.y - obs.min.y;
        const Vector2 center{(obs.min.x + obs.max.x) * .5f, (obs.min.y + obs.max.y) * .5f};
        // In GateCore, the central core block is represented directly by GateN0_CorePylon_v4 (no duplicate DrawBox!).
        if (arc.activeZone == story::OperationZone::GateCore && std::fabs(center.x - 32.f) < 4.5f &&
            std::fabs(center.y - 22.f) < 4.5f && models::ModelLibrary::ColonyV4("GateN0_CorePylon_v4"))
        {
            continue;
        }
        // Fix 44x height-unit bug: Drawing::DrawBox expects height in pixels (44 px = 1 world unit = 2m).
        Drawing::DrawBox(obs.min.x, obs.min.y, sx, sy, obs.height * 44.f, obs.color);
        // Crown major structural footprints with zone-authentic 3D props for rich depth & silhouette.
        if (arc.activeZone == story::OperationZone::Waterway)
        {
            if (oi % 3 == 0)
            {
                Drawing::DrawProp(models::ModelLibrary::Scenery(models::SceneryType::FracturedArch), center,
                                  {.85f, .85f, .85f}, {}, oi % 2 ? 0.f : kPi * .5f, obs.height * .45f);
            }
            else if (oi % 3 == 1)
            {
                Drawing::DrawProp(models::ModelLibrary::Get().rock, center, {.95f, .95f, .95f}, {}, float(oi));
            }
        }
        else if (arc.activeZone == story::OperationZone::CutoffFacility)
        {
            Drawing::DrawProp(
                models::ModelLibrary::Scenery(oi % 2 == 0 ? models::SceneryType::Transformer
                                                          : models::SceneryType::PipeRack),
                center, {.85f, .85f, .85f}, {}, oi % 2 ? 0.f : kPi * .5f, obs.height * .35f);
        }
        else if (arc.activeZone == story::OperationZone::HaloEvacuation)
        {
            if (sx >= 3.f && sy >= 3.f)
            {
                Drawing::DrawProp(
                    models::ModelLibrary::Scenery(oi % 2 == 0 ? models::SceneryType::CargoContainer
                                                              : models::SceneryType::TransitShelter),
                    center, {.9f, .9f, .9f}, {}, 0.f, obs.height * .3f);
            }
        }
        else if (arc.activeZone == story::OperationZone::OuterControl)
        {
            Drawing::DrawProp(
                models::ModelLibrary::Scenery(oi % 2 == 0 ? models::SceneryType::FieldShelter
                                                          : models::SceneryType::SolarArray),
                center, {.85f, .85f, .85f}, {}, 0.f, obs.height * .3f);
        }
        else
        {
            Drawing::DrawProp(models::ModelLibrary::Scenery(models::SceneryType::ObserverMonolith), center,
                              {.85f, .85f, 1.05f}, {}, float(oi) * .7f, obs.height * .35f);
        }
    }
    // Perimeter environmental set-dressing props (trees/rocks in Waterway, streetlights in HaloEvacuation, monoliths in Gate)
    if (arc.activeZone == story::OperationZone::Waterway)
    {
        for (const Vector2 tp : {Vector2{6.f, 7.f}, Vector2{12.f, 36.f}, Vector2{46.f, 8.f}, Vector2{48.f, 34.f}})
        {
            Drawing::DrawProp(models::ModelLibrary::Scenery(models::SceneryType::SailTree), tp, {1.f, 1.f, 1.f}, {},
                              tp.x);
        }
        Drawing::DrawProp(models::ModelLibrary::Scenery(models::SceneryType::FieldShelter), {24.5f, 36.5f},
                          {1.f, 1.f, 1.f}, {}, 0.f);
        Drawing::DrawProp(models::ModelLibrary::Scenery(models::SceneryType::CommRelay), {26.5f, 7.5f},
                          {1.f, 1.f, 1.f}, {}, 0.f);
    }
    else if (arc.activeZone == story::OperationZone::HaloEvacuation)
    {
        for (const Vector2 lp : {Vector2{14.f, 14.f}, Vector2{14.f, 29.f}, Vector2{32.f, 18.f}, Vector2{32.f, 26.f}})
        {
            Drawing::DrawProp(models::ModelLibrary::Scenery(models::SceneryType::Streetlight), lp, {1.f, 1.f, 1.f}, {},
                              0.f);
        }
    }
    else if (arc.activeZone == story::OperationZone::OuterControl)
    {
        const auto *v4Pad = models::ModelLibrary::ColonyV4("Public_AircraftPad_v4");
        Drawing::DrawProp(v4Pad ? *v4Pad : models::ModelLibrary::Scenery(models::SceneryType::LandingPad),
                          {10.f, 22.f}, v4Pad ? models::Point{1.f, 1.f, 1.f} : models::Point{1.2f, 1.2f, 1.f}, {},
                          0.f, 0.14f);
    }
    // 3D prop models for every interactive OpNode so objectives are physical world objects!
    for (const auto &n : arc.nodes)
    {
        if (!n.visible)
        {
            continue;
        }
        models::SceneryType nodeProp = models::SceneryType::SurveyTripod;
        switch (n.kind)
        {
        case story::OpNodeKind::ReturnGate:
        case story::OpNodeKind::GateThresholdPortal:
        case story::OpNodeKind::AdvanceToCore:
        case story::OpNodeKind::N4OrinLockdown:
            nodeProp = models::SceneryType::FracturedArch;
            break;
        case story::OpNodeKind::N00OrinConfront:
            continue; // Orin is the interaction target.
        case story::OpNodeKind::DistortionPylon:
        case story::OpNodeKind::CoreControlPoint:
            nodeProp = models::SceneryType::ObserverMonolith;
            break;
        case story::OpNodeKind::SurveyTerminal:
        case story::OpNodeKind::VeilVaultTerminal:
        case story::OpNodeKind::BackupPowerConsole:
        case story::OpNodeKind::OuterControlPrep:
        case story::OpNodeKind::BoundaryTestConsole:
        case story::OpNodeKind::N4VoiceTerminal:
        case story::OpNodeKind::N4SyncOverride:
        case story::OpNodeKind::N00EndingConsole:
            nodeProp = models::SceneryType::CommRelay;
            break;
        case story::OpNodeKind::RelaySwitch:
        case story::OpNodeKind::CutoffActuator:
        case story::OpNodeKind::MainPowerBreaker:
            nodeProp = models::SceneryType::Transformer;
            break;
        case story::OpNodeKind::EvacDebrisBarricade:
            nodeProp = models::SceneryType::CrashBarrier;
            break;
        case story::OpNodeKind::WaterwayBeacon:
        case story::OpNodeKind::CoreReturnLine:
            nodeProp = models::SceneryType::AirfieldBeacon;
            break;
        default:
            nodeProp = models::SceneryType::SurveyTripod;
            break;
        }
        models::Palette npal;
        const ColorRGBA ec = n.completed ? ColorRGBA(.34f, .92f, .68f, 1.f) : n.glow;
        npal.emission = {ec.r, ec.g, ec.b, ec.a};
        const char *sagaProp = n.kind == story::OpNodeKind::N4SyncOverride ? "N4_TidalAnchor_v4"
                               : n.kind == story::OpNodeKind::N00EndingConsole ? "N00_OriginCore_v4" : nullptr;
        const auto *authored = sagaProp ? models::ModelLibrary::ColonyV4(sagaProp) : nullptr;
        Drawing::DrawProp(authored ? *authored : models::ModelLibrary::Scenery(nodeProp), n.position,
                          authored ? models::Point{1.f, 1.f, 1.f} : models::Point{.72f, .72f, .72f}, npal, 0.f);
    }
    for (const auto &a : arc.anomalies)
    {
        if (a.monolith)
        {
            models::Transform3D tr;
            tr.yaw = a.yaw;
            models::Palette pal;
            pal.body = {.22f, .26f, .38f, 1.f};
            pal.emission = {.48f, .76f, 1.f, 1.f};
            const char *monolith = arc.activeZone == story::OperationZone::N4SubmergedCore ? "N4_TidalAnchor_v4"
                                   : arc.activeZone == story::OperationZone::N00OriginDome ? "N00_OriginCore_v4"
                                   : "GateN0_AnomalyMonolith_v4";
            if (const auto *v4Mono = models::ModelLibrary::ColonyV4(monolith))
            {
                Drawing::DrawProp(*v4Mono, a.position, {1.f, 1.f, 1.f}, pal, a.yaw);
            }
            else
            {
                Drawing::DrawModel3D(models::ModelLibrary::Get().relief, toScreen(a.position), {1.35f, 1.35f, 1.35f}, tr,
                                     0.f, pal);
            }
        }
    }
    for (const auto &e : arc.enemies)
    {
        if (e.kind == story::OpEnemyKind::CoreCoupling && e.health <= 0)
        {
            if (const auto *brokenNode = models::ModelLibrary::ColonyV4("GateN0_CouplingNode_v4_Broken"))
            {
                Drawing::DrawProp(*brokenNode, e.position, {1.f, 1.f, 1.f}, {}, 0.f);
            }
            continue;
        }
        const bool isCreature = e.kind == story::OpEnemyKind::ObservatoryDrone ||
                                e.kind == story::OpEnemyKind::RuinStalker ||
                                e.kind == story::OpEnemyKind::VoidSentinel;
        const bool dyingHuman = e.health <= 0 && !isCreature && e.kind != story::OpEnemyKind::CoreCoupling &&
                                e.impact.ragdoll && (animT - e.damagedAt) >= 0.f && (animT - e.damagedAt) < 4.5f;
        const bool dyingCreature = e.health <= 0 && isCreature &&
                                   (animT - e.damagedAt) >= 0.f && (animT - e.damagedAt) < 1.15f;
        if ((!e.active || e.health <= 0) && !dyingCreature && !dyingHuman)
        {
            continue;
        }
        if (e.kind == story::OpEnemyKind::CoreCoupling)
        {
            const bool unlocked = arc.controlPointsDisabled[0] && arc.controlPointsDisabled[1];
            models::Palette cpal;
            cpal.emission = unlocked ? std::array<float, 4>{1.f, .44f, .22f, 1.f}
                                     : std::array<float, 4>{.34f, .78f, 1.f, 1.f};
            if (const auto *v4Coupling = models::ModelLibrary::ColonyV4("GateN0_CouplingNode_v4"))
            {
                Drawing::DrawProp(*v4Coupling, e.position, {1.f, 1.f, 1.f}, cpal, animT * .35f);
            }
            else
            {
                const ColorRGBA body = e.hitFlash > .1f ? ColorRGBA(1.f, .92f, .72f)
                                       : unlocked       ? ColorRGBA(.96f, .40f, .28f)
                                                        : ColorRGBA(.42f, .46f, .54f);
                Drawing::DrawBox(e.position.x - .62f, e.position.y - .62f, 1.24f, 1.24f, 2.4f * 44.f, body);
                Drawing::DrawProp(models::ModelLibrary::Scenery(models::SceneryType::ObserverMonolith), e.position,
                                  {.65f, .65f, .85f}, cpal, animT * .6f, 1.6f);
            }
        }
        else if (e.kind == story::OpEnemyKind::ObservatoryDrone ||
                 e.kind == story::OpEnemyKind::RuinStalker ||
                 e.kind == story::OpEnemyKind::VoidSentinel)
        {
            encounters::EncounterEnemy vis;
            vis.id = e.id;
            vis.kind = e.kind == story::OpEnemyKind::ObservatoryDrone ? encounters::EncounterEnemyKind::Drone
                                                                      : encounters::EncounterEnemyKind::Alien;
            vis.isBoss = e.kind == story::OpEnemyKind::VoidSentinel;
            vis.meleeOnly = e.kind == story::OpEnemyKind::RuinStalker;
            vis.wave = e.kind == story::OpEnemyKind::VoidSentinel ? 2 : 1;
            vis.yaw = e.yaw;
            vis.health = e.health;
            vis.moving = e.walking;
            vis.alertSeconds = e.alertSeconds;
            vis.fireCooldown = e.fireCooldown;
            vis.attackedAt = e.attackedAt;
            vis.damagedAt = e.damagedAt;
            const ColorRGBA tint = e.hitFlash > .1f                             ? ColorRGBA(1.f, .94f, .80f)
                                   : e.kind == story::OpEnemyKind::VoidSentinel ? ColorRGBA(.56f, .40f, .88f)
                                   : e.kind == story::OpEnemyKind::RuinStalker  ? ColorRGBA(.78f, .34f, .28f)
                                                                                : ColorRGBA(.42f, .66f, .84f);
            DrawFieldCombatant(vis, e.position, tint);
        }
        else
        {
            const ColorRGBA col = e.hitFlash > .1f ? ColorRGBA(1.f, .94f, .80f) : ColorRGBA(.30f, .46f, .64f);
            const float recoil = Game::Clamp(1.f - (animT - e.attackedAt) / .22f, 0.f, 1.f);
            const bool dead = e.health <= 0;
            Drawing::DrawPerson(e.position, col, false, models::CharacterType::HeavyCombat, !dead && e.walking, e.yaw,
                                models::Gender::Male, models::HairStyle::Buzz, !dead, dead ? 0.f : recoil, dead,
                                2.1f, -1, nullptr, nullptr, 0, AppearanceSeed("operation-guard", unsigned(e.id)),
                                &e.impact);
        }
    }
    for (const auto &npc : arc.npcs)
    {
        if (!npc.visible)
        {
            continue;
        }
        Drawing::DrawPerson(npc.position, npc.coat, false, npc.type, npc.walking, npc.yaw,
                            npc.gender, npc.hair, npc.isCompanion, 0.f, false, 2.1f, -1,
                            nullptr, nullptr, 0, StoryNpcAppearance(npc));
    }
    Drawing::DrawPerson(w.playerPosition, {.32f, .62f, .76f}, true, models::CharacterType::Explorer,
                        w.movementSpeed > .1f, w.facingYaw, w.playerGender, w.playerHair);
    backend.EndModels();

    // Floating interaction markers: show closest active node and nearby incomplete objectives cleanly without piling up
    const story::OpNode *nearestNode = nullptr;
    float nearestNodeDist = 1.e9f;
    for (const auto &n : arc.nodes)
    {
        if (!n.visible || n.completed)
        {
            continue;
        }
        const float d = Game::Distance(w.playerPosition, n.position);
        if (d < nearestNodeDist)
        {
            nearestNodeDist = d;
            nearestNode = &n;
        }
    }
    for (const auto &n : arc.nodes)
    {
        if (!n.visible)
        {
            continue;
        }
        const float d = Game::Distance(w.playerPosition, n.position);
        if (n.completed && d > 3.2f)
        {
            continue;
        }
        if (!n.completed && &n != nearestNode && d > 11.f)
        {
            continue;
        }
        const ColorRGBA col = n.completed ? ColorRGBA(.38f, .86f, .64f, .75f) : n.glow;
        Drawing::DrawInteractionMarker(n.position, n.completed ? (n.label + " (완료)") : (n.label + " [E]"), col);
    }

    // 5) Enemy HP bars, NPC nameplates, bullets & tracers
    for (const auto &e : arc.enemies)
    {
        if (!e.active || e.health <= 0)
        {
            continue;
        }
        const Vector2 sp = toScreen(e.position);
        const float ratio = Game::Clamp(float(e.health) / float((std::max)(1, e.maxHealth)), 0.f, 1.f);
        Drawing::DrawRectangle(sp.x - 22.f, sp.y - 56.f, 44.f, 5.f, {.05f, .08f, .10f, .85f});
        Drawing::DrawRectangle(sp.x - 21.f, sp.y - 55.f, 42.f * ratio, 3.f,
                               e.kind == story::OpEnemyKind::CoreCoupling ? ColorRGBA(1.f, .62f, .26f)
                                                                          : ColorRGBA(.96f, .34f, .32f));
    }
    for (const auto &npc : arc.npcs)
    {
        if (!npc.visible)
        {
            continue;
        }
        const Vector2 sp = toScreen(npc.position);
        Drawing::DrawLabel(sp.x - 24.f, sp.y - 58.f, npc.name, {.88f, .96f, 1.f, .92f});
    }
    for (const auto &tr : arc.tracers)
    {
        Vector2 a = toScreen(tr.from);
        Vector2 b = toScreen(tr.to);
        a.y -= models::WorldScale::aimHeightPixels;
        b.y -= models::WorldScale::aimHeightPixels;
        const float fade = Game::Clamp(tr.life / .08f, 0.f, 1.f);
        Drawing::DrawLine(a, b, {tr.color.r, tr.color.g, tr.color.b, fade}, 2.f);
    }
}

// ============================================================================
// SceneManager — active-scene selection and resource retirement
// ============================================================================
Scene &SceneManager::Get(SceneKind kind)
{
    static auto scenes = []() {
        std::array<std::unique_ptr<Scene>, static_cast<size_t>(SceneKind::Count)> result;
        result[size_t(SceneKind::Interior)] = std::make_unique<InteriorScene>();
        result[size_t(SceneKind::Exterior)] = std::make_unique<CityScene>();
        result[size_t(SceneKind::Observatory)] = std::make_unique<ObservatoryScene>();
        result[size_t(SceneKind::FacilityInterior)] = std::make_unique<FacilityInteriorScene>();
        result[size_t(SceneKind::Mine)] = std::make_unique<MineScene>();
        result[size_t(SceneKind::Frontier)] = std::make_unique<FrontierScene>();
        result[size_t(SceneKind::Planet)] = std::make_unique<PlanetScene>();
        result[size_t(SceneKind::StoryOperation)] = std::make_unique<StoryOperationScene>();
        result[size_t(SceneKind::Background)] = std::make_unique<BackgroundScene>();
        result[size_t(SceneKind::Hud)] = std::make_unique<HudScene>();
        return result;
    }();
    return *scenes.at(size_t(kind));
}
SceneKind SceneManager::Current()
{
    switch (Game::Get().Mode())
    {
    case WorldMode::StoryOperation:
        return SceneKind::StoryOperation;
    case WorldMode::SurfaceMine:
    case WorldMode::LegacyMine:
        return SceneKind::Mine;
    case WorldMode::SurfaceInterior:
    case WorldMode::LegacyInterior:
        return SceneKind::Interior;
    case WorldMode::SurfaceObservatory:
    case WorldMode::LegacyObservatory:
        return SceneKind::Observatory;
    case WorldMode::SurfaceFacility:
        return SceneKind::FacilityInterior;
    case WorldMode::SurfaceExterior:
        return SceneKind::Planet;
    case WorldMode::LegacyFrontier:
        return SceneKind::Frontier;
    case WorldMode::LegacyCity:
    default:
        return SceneKind::Exterior;
    }
}
void SceneManager::Reset()
{
    for (size_t i = 0; i < size_t(SceneKind::Count); ++i)
    {
        auto &scene = Get(SceneKind(i));
        scene.ResetResources();
        scene.BeginPlacement();
        scene.EndPlacement();
        scene.GetGraph().Clear();
    }
}
void SceneManager::Update(float deltaSeconds)
{
    profiling::Scope timer(profiling::Timer::SceneUpdate);
    Get(Current()).GetGraph().Update(deltaSeconds);
    Get(SceneKind::Background).GetGraph().Update(deltaSeconds);
    Get(SceneKind::Hud).GetGraph().Update(deltaSeconds);
}
} // namespace game
