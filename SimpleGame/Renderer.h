#pragma once
#include <memory>
#include <string>
#include <functional>
#include <vector>
#include "ModelLibrary.h"
#include "Actor/Actor.h"

namespace rendering
{
struct Material
{
    models::Palette palette;
    float roughness = .7f;
    float metallic = .2f;
    float emission = 1;
    bool castsShadow = true;
};
class Mesh
{
  public:
    Mesh();
    ~Mesh();
    Mesh(const Mesh &) = delete;
    struct Data;
    std::unique_ptr<Data> data;
};
struct FrameStatistics
{
    unsigned int objects = 0, triangles = 0, shadowTriangles = 0, drawCalls = 0, instancedDraws = 0,
                 shadowDraws = 0, lod1Instances = 0, lod2Instances = 0, culledObjects = 0,
                 skinSlotReuses = 0, pointLights = 0;
};
constexpr unsigned int kMaxPointLights = 16;
struct PointLight
{
    float screenX = 0, screenY = 0;
    float heightUnits = .5f;
    float radiusUnits = 4.f;
    float r = 1.f, g = 1.f, b = 1.f;
    float intensity = 1.f;
};
struct SceneLighting
{
    std::array<float, 3> keyDirection = {-.36f, -.44f, .80f};
    std::array<float, 3> keyColor = {1.12f, 1.06f, .96f};
    float keyIntensity = 1.24f;
    std::array<float, 3> skyColor = {.60f, .80f, .96f};
    std::array<float, 3> groundColor = {.48f, .46f, .42f};
    float ambientIntensity = .86f;
    std::array<float, 3> rimColor = {.52f, .84f, .98f};
    float rimIntensity = .34f;
    float exposure = 1.24f;
    float shadowStrength = .34f;
    std::array<float, 3> atmosphereColor = {.48f, .72f, .86f};
    float atmosphereStrength = .12f;
    std::array<float, 3> shadowTint = {.035f, .060f, .115f};
    float bloomIntensity = .44f;
    std::array<float, 3> colorGrade = {.99f, 1.015f, 1.035f};
    float saturation = 1.08f;
};
} // namespace rendering

struct RenderPoint
{
    float x, y;
    float z = 0;
};
enum class SurfaceMaterial
{
    Concrete,
    Asphalt,
    Metal,
    Glass
};
struct PbrTextureBudget;
class RenderAssets;
namespace world
{
class GeneratedPlanet;
}

// ============================================================================
// RenderStyle — cartoon lighting and optional low-resolution world presentation
// ============================================================================
enum class WorldResolution
{
    Native = 1,
    Half = 2,
    Quarter = 4
};
struct RenderStyle
{
    bool cartoon = true;
    bool antialiasing = true;
    WorldResolution resolution = WorldResolution::Native;
    static float Shade(float diffuse, bool cartoon);
};
enum class SurfaceEffect
{
    Water,
    Flame,
    Pulse,
    JetExhaust,
    WaterwayCurrent,
    LossZoneShear
};
// Row-major order of the delivered encounter atlas.
enum class EncounterEffect
{
    ChargeLane, EnergyRadius, SafeRing, Muzzle, Projectile, Trail, Impact, AbsorbInflow,
    EnrageCore, SettleGlow, Dust, Fragments, Spark, NestWave, WarpRing, WarpArrival
};

// Owns GPU resources; lifetime must stay inside the current GL context.
class Renderer
{
  public:
    Renderer(int width, int height);
    ~Renderer();
    Renderer(const Renderer &) = delete;
    Renderer &operator=(const Renderer &) = delete;
    bool IsInitialized() const;
    bool HasPostProcessing() const;
    const RenderStyle &GetStyle() const;
    void SetStyle(RenderStyle style);
    int GetRenderWidth() const;
    int GetRenderHeight() const;
    void BeginScene(int viewportWidth, int viewportHeight);
    void EndScene(float seconds);
    void ResolveScene();
    int GetAntialiasingSamples() const;
    void DrawMaterial(const RenderPoint (&vertices)[4], SurfaceMaterial material);
    void DrawGlow(float x, float y, float size);
    void DrawEffect(const RenderPoint (&vertices)[4], SurfaceEffect effect, float seconds);
    bool DrawWorldSurfaceEffect(const RenderPoint (&vertices)[4], SurfaceEffect effect, float seconds);
    void DrawEncounterEffect(std::array<RenderPoint, 4> vertices, EncounterEffect effect,
                             std::array<float, 4> tint);
    bool HasEncounterEffects() const;
    void DrawUtf8Text(float x, float baselineY, const std::string &utf8, int fontSize);
    void DrawUiText(float x, float baselineY, const std::string &text, int size, bool outlined = false);
    bool DrawUiSprite(const std::string &name, float x, float y, float width, float height,
                      float fraction = 1, bool nineSlice = false);
    size_t UiSpriteCount() const;
    unsigned int PlanetAlbedoTexture(const std::string &planetId) const;
    unsigned int GeneratedPlanetAlbedoTexture(const world::GeneratedPlanet &planet) const;
    unsigned int PlanetCloudTexture(const std::string &planetId) const;
    unsigned int PlanetRingTexture(const std::string &planetId) const;
    unsigned int SpaceNebulaTexture() const;
    unsigned int CloudCumulusTexture() const;
    unsigned int CloudWispsTexture() const;
    unsigned int WaterwayRipplesTexture() const;
    unsigned int LossZoneDistortionTexture() const;
    bool DrawBackdropLayer(const std::string &name);
    void DrawSolidRect(float x, float y, float z, float size, float r, float g, float b, float a);
    bool SubmitModel(const models::Model &model, RenderPoint screen, models::Point scale,
                     const models::Transform3D &transform, float depth, const models::Palette &palette,
                     const models::CharacterPose *pose, float shadowGroundZ = 0, float damage = 0,
                     int *sharedSkinSlot = nullptr, std::uint8_t visibilityMask = 0, bool forceLod0 = false);
    void BeginModels();
    void EndModels();
    // Call between model passes on the GL thread, before a streamed Model is destroyed/reused.
    void ReleaseModel(const models::Model &model);
    void BindObject(std::vector<rendering::RenderObject> *objects);
    bool DeferOverlay(std::function<void()> draw);
    bool DrawMineDarkness();
    void SetLighting(const rendering::SceneLighting &lighting);
    const rendering::SceneLighting &GetLighting() const;
    void AddPointLight(const rendering::PointLight &light);
    void ClearPointLights();
    void SetProjectionBasis(float isoYScale, float isoZScale, bool portraitMode = false);
    void SetAltitudeEffects(float blurAmount, float focusDepth01);
    const rendering::FrameStatistics &GetFrameStatistics() const;
    const PbrTextureBudget &GetPbrTextureBudget() const;

  private:
    void CreatePostProcessing();
    unsigned int CompileProgram(const char *vertex, const char *fragment);
    void SetPresentationViewport();
    struct MeshData;
    std::unique_ptr<MeshData> m_meshes;
    void DrawModels();
    int m_width, m_height, m_viewportWidth, m_viewportHeight;
    int m_renderWidth, m_renderHeight;
    RenderStyle m_style;
    unsigned int m_sceneTexture = 0;
    unsigned int m_sceneFramebuffer = 0;
    unsigned int m_sceneDepth = 0;
    unsigned int m_msaaFramebuffer = 0, m_msaaColor = 0, m_msaaDepth = 0;
    int m_msaaSamples = 0;
    unsigned int m_postProgram = 0;
    unsigned int m_effectProgram = 0;
    bool m_authoredSurfaceEffects = false;
    std::unique_ptr<RenderAssets> m_assets;
};

namespace tutorial
{

// ============================================================================
// GameRenderer — frame passes and backend lifetime
// ============================================================================
class GameRenderer
{
  public:
    static GameRenderer &Get();
    Renderer &Backend();
    void Initialize();
    void Shutdown();
    void Draw();

  private:
    std::unique_ptr<Renderer> renderer;
};
} // namespace tutorial
