#include "stdafx.h"
#include "Drawing.h"
#include "Civic.h"
#include "Level.h"
#include "Overworld.h"
#include "TransitLayout.h"
#include "ResourceAssets.h"
#pragma comment(lib, "opengl32.lib")
#include "RenderAssets.h"
#include "RenderCache.h"
#include "RenderQueue.h"
#include "WorldPromptLayout.h"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace tutorial
{
ColorRGBA::ColorRGBA(float red, float green, float blue, float alpha) : r(red), g(green), b(blue), a(alpha)
{
}

// ============================================================================
// Drawing — basic geometry
// ============================================================================
void Drawing::SetColor(ColorRGBA color)
{
    renderqueue::Color(color.r, color.g, color.b, color.a);
}
void Drawing::DrawPolygon(std::initializer_list<Vector2> vertices, ColorRGBA color)
{
    SetColor(color);
    renderqueue::Begin(GL_POLYGON);
    for (auto vertex : vertices)
    {
        renderqueue::Vertex(vertex.x, vertex.y);
    }
    renderqueue::End();
}
void Drawing::DrawPolygon(const std::vector<Vector2> &vertices, ColorRGBA color)
{
    if (vertices.size() < 3)
    {
        return;
    }
    SetColor(color);
    renderqueue::Begin(GL_POLYGON);
    for (const auto &vertex : vertices)
    {
        renderqueue::Vertex(vertex.x, vertex.y);
    }
    renderqueue::End();
}
void Drawing::DrawLine(Vector2 start, Vector2 end, ColorRGBA color, float lineWidth)
{
    SetColor(color);
    renderqueue::LineWidth(lineWidth);
    renderqueue::Begin(GL_LINES);
    renderqueue::Vertex(start.x, start.y);
    renderqueue::Vertex(end.x, end.y);
    renderqueue::End();
}
void Drawing::DrawRectangle(float x, float y, float width, float height, ColorRGBA color)
{
    SetColor(color);
    renderqueue::Begin(GL_QUADS);
    for (int i = 0; i < 4; ++i)
    {
        const auto &point = models::ModelLibrary::Get().cube[i];
        renderqueue::Vertex(x + point.x * width, y + point.y * height);
    }
    renderqueue::End();
}
void Drawing::DrawLabel(float x, float y, const std::string &text, ColorRGBA color, LabelFont font)
{
    if (GameRenderer::Get().Backend().DeferOverlay([=]() { DrawLabel(x, y, text, color, font); }))
    {
        return;
    }
    SetColor(color);
    const int size = static_cast<int>(font);
    GameRenderer::Get().Backend().DrawUtf8Text(x, y, text, size);
}
void Drawing::DrawEllipse(float x, float y, float radiusX, float radiusY, ColorRGBA color)
{
    SetColor(color);
    renderqueue::Begin(GL_TRIANGLE_FAN);
    renderqueue::Vertex(x, y);
    for (const auto &point : models::ModelLibrary::Get().circle)
    {
        renderqueue::Vertex(x + point.x * radiusX, y + point.y * radiusY);
    }
    renderqueue::End();
}
Vector2 Drawing::WorldToScreen(float x, float y, float height)
{
    auto &world = Game::Get().GetState();
    const float isoY = WorldCamera::IsoYScale();
    const float isoZ = WorldCamera::IsoZScale();
    return {WorldCamera::LogicalWidth() * .5f + (x - y - world.cameraPosition.x + world.cameraPosition.y) * 36,
            kCanvasHeight * .57f + (x + y - world.cameraPosition.x - world.cameraPosition.y) * isoY - height +
                (world.surfaceExploration ? world.surfaceCameraHeight * isoZ : 0)};
}
void Drawing::DrawTile(float x, float y, float width, float depth, ColorRGBA color)
{
    SetColor(color);
    renderqueue::Begin(GL_QUADS);
    for (int i = 0; i < 4; ++i)
    {
        const auto &point = models::ModelLibrary::Get().cube[i];
        Vector2 screen = WorldToScreen(x + point.x * width, y + point.y * depth);
        renderqueue::Vertex(screen.x, screen.y);
    }
    renderqueue::End();
}
void Drawing::DrawBox(float x, float y, float width, float depth, float height, ColorRGBA color)
{
    models::Palette palette;
    palette.body = {color.r, color.g, color.b, color.a};
    DrawModel3D(models::ModelLibrary::Get().box, WorldToScreen(x, y), {width, depth, height / 44}, {},
                (x + y) * 36, palette);
}
void Drawing::DrawGlow(Vector2 position, float size, ColorRGBA color)
{
    if (GameRenderer::Get().Backend().DeferOverlay([=]() { DrawGlow(position, size, color); }))
    {
        return;
    }
    SetColor(color);
    GameRenderer::Get().Backend().DrawGlow(position.x, position.y, size);
}
void Drawing::AddPointLight(Vector2 worldPosition, float heightUnits, float radiusUnits, ColorRGBA color,
                            float intensity)
{
    const auto screen = WorldToScreen(worldPosition.x, worldPosition.y, 0.f);
    const auto offset = renderqueue::GetTranslation();
    GameRenderer::Get().Backend().AddPointLight({screen.x + offset[0], screen.y + offset[1], heightUnits,
                                                 radiusUnits, color.r, color.g, color.b, intensity});
}
void Drawing::DrawMaterialQuad(Vector2 a, Vector2 b, Vector2 c, Vector2 d, SurfaceMaterial material,
                               ColorRGBA color)
{
    const RenderPoint vertices[] = {{a.x, a.y}, {b.x, b.y}, {c.x, c.y}, {d.x, d.y}};
    SetColor(color);
    GameRenderer::Get().Backend().DrawMaterial(vertices, material);
}
void Drawing::DrawMaterialTile(float x, float y, SurfaceMaterial material, ColorRGBA color)
{
    models::Palette palette;
    palette.body = {color.r, color.g, color.b, color.a};
    DrawModel3D(models::ModelLibrary::Get().grounds[size_t(material)], WorldToScreen(x, y), {1, 1, 1}, {},
                (x + y) * 36, palette);
}
void Drawing::DrawGroundStrip(Vector2 start, Vector2 end, float width, ColorRGBA color, float elevation,
                              SurfaceMaterial material)
{
    float dx = end.x - start.x, dy = end.y - start.y;
    float length = std::sqrt(dx * dx + dy * dy);
    if (length < .001f)
    {
        return;
    }
    Vector2 origin = {start.x + dy / length * width * .5f, start.y - dx / length * width * .5f};
    models::Transform3D transform;
    transform.yaw = std::atan2(dy, dx);
    transform.position.z = elevation;
    models::Palette palette;
    palette.body = {color.r, color.g, color.b, color.a};
    // Shared ground meshes retain instancing and participate in normal scene depth testing.
    static const auto hologram = [] {
        auto model = std::make_unique<models::Model>();
        model->space = models::CoordinateSpace::World;
        model->ground = true;
        model->count = 1;
        model->parts.resize(1);
        auto &part = model->parts[0];
        part.count = 4;
        part.points[0] = {0, 0, 0};
        part.points[1] = {1, 0, 0};
        part.points[2] = {1, 1, 0};
        part.points[3] = {0, 1, 0};
        part.color = {1, 1, 1, 1};
        part.palette = models::PaletteSlot::Body;
        part.surface = models::Surface::Emissive;
        return model;
    }();
    const auto &model = material == SurfaceMaterial::Glass ? *hologram
                        : material == SurfaceMaterial::Concrete
                            ? CityPlan::Ground(DistrictGround::Pavement)
                            : models::ModelLibrary::Get().grounds[size_t(material)];
    DrawModel3D(model, WorldToScreen(origin.x, origin.y), {length + .015f, width + .015f, 1}, transform,
                (origin.x + origin.y) * 36, palette);
}
void Drawing::DrawHologramStrip(Vector2 start, Vector2 end, float width, ColorRGBA color, float elevation)
{
    Drawing::DrawGroundStrip(start, end, width * 2.4f, {color.r, color.g, color.b, .12f}, elevation - .004f,
                             SurfaceMaterial::Glass);
    Drawing::DrawGroundStrip(start, end, width, color, elevation, SurfaceMaterial::Glass);
}
void Drawing::DrawScannerPulse(Vector2 origin, float radius, float opacity)
{
    if (radius <= .015f || opacity <= 0)
    {
        return;
    }
    // Cached annuli follow world-space perspective and depth, including walls and actors.
    static const auto pulse = [] {
        auto model = std::make_unique<models::Model>();
        model->space = models::CoordinateSpace::World;
        model->ground = true;
        constexpr int segments = 128;
        model->parts.resize(segments * 2);
        for (int layer = 0; layer < 2; ++layer)
        {
            const float width = layer ? .006f : .024f;
            for (int i = 0; i < segments; ++i)
            {
                const float a = i * kPi * 2 / segments, b = (i + 1) * kPi * 2 / segments;
                auto &part = model->parts[model->count++];
                part.count = 4;
                part.points[0] = {std::cos(a) * (1 - width), std::sin(a) * (1 - width), 0};
                part.points[1] = {std::cos(a) * (1 + width), std::sin(a) * (1 + width), 0};
                part.points[2] = {std::cos(b) * (1 + width), std::sin(b) * (1 + width), 0};
                part.points[3] = {std::cos(b) * (1 - width), std::sin(b) * (1 - width), 0};
                part.color = {.16f, 1, .78f, layer ? .92f : .15f};
                part.palette = models::PaletteSlot::Body;
                part.surface = models::Surface::Emissive;
            }
        }
        return model;
    }();
    models::Transform3D transform;
    transform.position.z = .055f;
    models::Palette palette;
    palette.body = {1, 1, 1, opacity};
    DrawModel3D(*pulse, WorldToScreen(origin.x, origin.y), {radius, radius, 1}, transform,
                (origin.x + origin.y) * 36, palette);
}
void Drawing::DrawSoftShadow(Vector2 center, float radiusX, float radiusY, float opacity)
{
    renderqueue::Begin(GL_TRIANGLE_FAN);
    renderqueue::Color(.005f, .01f, .025f, opacity);
    renderqueue::Vertex(center.x, center.y);
    renderqueue::Color(.005f, .01f, .025f, 0);
    for (const auto &point : models::ModelLibrary::Get().softCircle)
    {
        renderqueue::Vertex(center.x + point.x * radiusX, center.y + point.y * radiusY);
    }
    renderqueue::End();
}
void Drawing::DrawEffectRectangle(Vector2 topLeft, float width, float height, SurfaceEffect effect)
{
    auto &world = Game::Get().GetState();
    const RenderPoint points[] = {{topLeft.x, topLeft.y},
                                  {topLeft.x + width, topLeft.y},
                                  {topLeft.x + width, topLeft.y + height},
                                  {topLeft.x, topLeft.y + height}};
    GameRenderer::Get().Backend().DrawEffect(points, effect, world.animationTimeSeconds);
}

// ============================================================================
// Drawing — environment
// ============================================================================
void Drawing::DrawBackdrop()
{
    auto &world = Game::Get().GetState();
    const float canvasW = WorldCamera::LogicalWidth();
    DrawRectangle(0, 0, canvasW, (float)kCanvasHeight, ColorRGBA(.025f, .045f, .085f));
    auto &backend = GameRenderer::Get().Backend();
    backend.DrawBackdropLayer("stars");
    float gateX = canvasW * .76f, gateY = kCanvasHeight * .27f;
    backend.DrawBackdropLayer("gate_rings");
    for (int i = 0; i < 12; i++)
    {
        float angle = i * 2 * kPi / 12 + world.animationTimeSeconds * .015f;
        DrawRectangle(gateX + std::cos(angle) * 115 - 5, gateY + std::sin(angle) * 145 - 7, 10, 14,
                      ColorRGBA(.5f, .9f, .92f));
    }
    if (world.isComplete)
    {
        DrawLine({gateX - 65, gateY}, {gateX + 65, gateY}, ColorRGBA(.85f, .38f, .53f, .6f), 2);
        DrawEllipse(gateX, gateY, 8, 38, ColorRGBA(.9f, .65f, .8f, .6f));
    }
    backend.DrawBackdropLayer("distant_skyline");
    DrawLabel(gateX - 63, gateY + 163, "N - 0 / 관문망", ColorRGBA(.3f, .6f, .69f));
    float railY = kCanvasHeight * .4f;
    backend.DrawBackdropLayer("rail");
    for (int i = 0; i < 4; i++)
    {
        float x = std::fmod(world.animationTimeSeconds * 115 + i * 360.f, canvasW + 300.f) - 150,
              y = railY - x * 55 / canvasW - 12;
        models::Palette palette;
        palette.body = {.38f + i * .09f, .54f, .7f - i * .08f, 1};
        palette.emission =
            i % 2 ? std::array<float, 4>{1, .55f, .22f, 1} : std::array<float, 4>{.25f, .8f, 1, 1};
        DrawVehicle({x, y}, .65f, models::VehicleType(i % 4), palette, .8f);
    }
}
namespace
{
worldprompt::Layout worldPromptLayout;
}
void Drawing::BeginWorldPromptFrame()
{
    const auto mode = Game::Get().Mode();
    worldPromptLayout.Reset(WorldCamera::LogicalWidth(), float(kCanvasHeight),
                            mode == WorldMode::LegacyCity || mode == WorldMode::SurfaceExterior);
}
void Drawing::DrawWorldNameplate(Vector2 projectedAnchor, const std::string &name, ColorRGBA color)
{
    if (GameRenderer::Get().Backend().DeferOverlay([=]() { DrawWorldNameplate(projectedAnchor, name, color); }))
    {
        return;
    }
    const auto offset = renderqueue::GetTranslation();
    const auto anchor = WorldCamera::ToViewport({projectedAnchor.x + offset[0], projectedAnchor.y + offset[1]});
    const float canvasW = WorldCamera::LogicalWidth();
    if (anchor.x < 0.f || anchor.x > canvasW || anchor.y < 0.f || anchor.y > float(kCanvasHeight))
    {
        return;
    }
    const float zoom = WorldCamera::zoom;
    const float width = float(RenderAssets::MeasureUtf8(name, int(LabelFont::Normal))) + 2.f;
    constexpr float height = 20.f;
    const auto placed = worldPromptLayout.Place({anchor.x - width * zoom * .5f, anchor.y - 16.f * zoom,
                                                  width * zoom, height * zoom});
    if (!placed)
    {
        return;
    }
    const auto draw = WorldCamera::FromViewport({placed->x, placed->y});
    DrawLabel(draw.x - offset[0] + 1.f, draw.y - offset[1] + 16.f, name, color);
}
void Drawing::DrawInteractionMarker(Vector2 worldPosition, const std::string &label, ColorRGBA color)
{
    if (GameRenderer::Get().Backend().DeferOverlay(
            [=]() { DrawInteractionMarker(worldPosition, label, color); }))
    {
        return;
    }
    auto &world = Game::Get().GetState();
    auto &backend = GameRenderer::Get().Backend();
    const Vector2 sp =
        WorldToScreen(worldPosition.x, worldPosition.y, 49 + std::sin(world.animationTimeSeconds * 2) * 3);
    // World prompts are drawn in the zoomed WorldView and may carry a surface elevation translation.
    // Only onscreen anchors get an edge fit; do not collect hidden/offscreen prompts into an edge stack.
    const auto offset = renderqueue::GetTranslation();
    const float canvasW = WorldCamera::LogicalWidth();
    const auto viewAnchor = WorldCamera::ToViewport({sp.x + offset[0], sp.y + offset[1]});
    if (viewAnchor.x < 0.f || viewAnchor.x > canvasW || viewAnchor.y < 0.f ||
        viewAnchor.y > float(kCanvasHeight))
    {
        return;
    }
    std::string text = CivicCombat::LandmarkDown(worldPosition) ? "의료 지원 중 / 잠시 후 복귀" : label;
    bool hasKeyE = false;
    if (text.size() >= 3 && text.compare(text.size() - 3, 3, "[E]") == 0)
    {
        hasKeyE = true;
        text.erase(text.size() - 3);
        while (!text.empty() && text.back() == ' ')
        {
            text.pop_back();
        }
    }
    // UI-26 delivered world interaction prompt: choose semantic icon + 9-slice world_prompt_pill + world_keycap_e.
    auto hasAny = [&](std::initializer_list<const char *> keys) {
        for (const char *k : keys)
        {
            if (text.find(k) != std::string::npos)
            {
                return true;
            }
        }
        return false;
    };
    const char *iconName = hasAny({"대화", "카인", "리아", "마라", "이야기", "약탈자"}) ? "Icons/interact_talk"
                           : hasAny({"단말", "차단", "회로", "수신", "측량", "고립", "교란", "발전"})
                               ? "Icons/interact_hack"
                           : hasAny({"채굴", "보급", "적재", "장부", "수리", "광맥", "보관"})
                               ? "Icons/interact_salvage"
                           : hasAny({"출입", "입장", "귀환", "거처", "전망대", "광산", "상점", "의료", "정비", "행정"})
                               ? "Icons/interact_door"
                           : hasAny({"탑승", "차량", "바이크", "비행", "공용"}) ? "Icons/interact_vehicle"
                                                                                : "Icons/interact_quest";
    const float textW = float(RenderAssets::MeasureUtf8(text, int(LabelFont::Normal)));
    const float keyExtra = hasKeyE ? 28.f : 0.f;
    const float pillW = std::round(42.f + textW + keyExtra);
    const float pillH = 28.f;
    const auto viewMin = WorldCamera::FromViewport({4.f, 4.f});
    const auto viewMax = WorldCamera::FromViewport({canvasW - 4.f, float(kCanvasHeight) - 4.f});
    // Retain the original size/placement unless the pill would clip. At extreme zoom, fit the
    // entire oversized pill (including its text and keycap) rather than truncating the text.
    const float fit = (std::min)({1.f, (viewMax.x - viewMin.x) / pillW, (viewMax.y - viewMin.y) / pillH});
    const auto preferred = WorldCamera::ToViewport({std::round(sp.x - pillW * fit * .5f) + offset[0],
                                                    std::round(sp.y - 16.f * fit) + offset[1]});
    const auto placed = worldPromptLayout.Place({preferred.x, preferred.y, pillW * fit * WorldCamera::zoom,
                                                  pillH * fit * WorldCamera::zoom});
    if (!placed)
    {
        return;
    }
    const auto draw = WorldCamera::FromViewport({placed->x, placed->y});
    const float drawX = draw.x - offset[0], drawY = draw.y - offset[1];
    renderqueue::PushMatrix();
    renderqueue::Translate(drawX, drawY, 0.f);
    renderqueue::Scale(fit, fit, 1.f);
    const float pillX = 0.f, pillY = 0.f;
    SetColor({1.f, 1.f, 1.f, .96f});
    if (!backend.DrawUiSprite("Components/world_prompt_pill", pillX, pillY, pillW, pillH, 1.f, true))
    {
        DrawRectangle(pillX, pillY, pillW, pillH, {.024f, .052f, .072f, .86f});
        DrawRectangle(pillX, pillY, pillW, 1.f, {color.r, color.g, color.b, .62f});
    }
    DrawRectangle(pillX + 3.f, pillY + 5.f, 3.f, pillH - 10.f, {color.r, color.g, color.b, .95f});
    SetColor(color);
    if (!backend.DrawUiSprite(iconName, pillX + 10.f, pillY + 6.f, 16.f, 16.f, 1.f, false))
    {
        DrawPolygon({{pillX + 18.f, pillY + 20.f},
                     {pillX + 13.f, pillY + 14.f},
                     {pillX + 18.f, pillY + 8.f},
                     {pillX + 23.f, pillY + 14.f}},
                    color);
    }
    DrawLabel(pillX + 31.f, pillY + 19.f, text, {.92f, .97f, .98f});
    if (hasKeyE)
    {
        const float kx = pillX + pillW - 26.f;
        const float ky = pillY + 4.f;
        SetColor({1.f, 1.f, 1.f, 1.f});
        if (!backend.DrawUiSprite("Components/world_keycap_e", kx, ky, 20.f, 20.f, 1.f, false))
        {
            DrawRectangle(kx, ky, 19.f, 19.f, {color.r * .25f, color.g * .30f, color.b * .32f, .94f});
            DrawLabel(kx + 5.f, ky + 14.f, "E", color);
        }
    }
    renderqueue::PopMatrix();
}

// ============================================================================
// Drawing — model instances
// ============================================================================
// ============================================================================
// Drawing — orthographic 3D mesh pass (same camera basis for every model)
// ============================================================================
void Drawing::DrawModel3D(const models::Model &model, Vector2 screen, models::Point scale,
                          const models::Transform3D &transform, float depth, const models::Palette &palette,
                          const models::CharacterPose *pose, float shadowGroundZ, float damage,
                          int *sharedSkinSlot, std::uint8_t visibilityMask, bool forceLod0)
{
    if (GameRenderer::Get().Backend().SubmitModel(model, {screen.x, screen.y}, scale, transform, depth,
                                                  palette, pose, shadowGroundZ, damage, sharedSkinSlot,
                                                  visibilityMask, forceLod0))
    {
        return;
    }
    if (model.resourceId)
    {
        const auto &resource = models::ResourceAssets::Get(model.resourceId);
        models::SkinMatrices matrices;
        models::ResourceAssets::Sample(model.resourceId, pose, matrices);
        renderqueue::Depth(true);
        renderqueue::Begin(GL_TRIANGLES);
        const size_t indexCount = resource.LodIndexCount();
        for (size_t triangle = 0; triangle < indexCount; triangle += 3)
        {
            const auto v0 = models::ResourceAssets::TriangleVertex(resource, triangle);
            if (v0.visibility == 1 && (!pose || !pose->armed))
            {
                continue;
            }
            const models::ResourceVertex tri[3] = {
                v0, models::ResourceAssets::TriangleVertex(resource, triangle + 1),
                models::ResourceAssets::TriangleVertex(resource, triangle + 2)};
            models::Point positions[3];
            for (size_t j = 0; j < 3; ++j)
            {
                auto p = models::ResourceAssets::SkinPoint(tri[j], matrices);
                positions[j] = transform.Apply({p.x * scale.x, p.y * scale.y, p.z * scale.z});
            }
            auto a = positions[0], b = positions[1], c = positions[2];
            models::Point n = {(b.y - a.y) * (c.z - a.z) - (b.z - a.z) * (c.y - a.y),
                               (b.z - a.z) * (c.x - a.x) - (b.x - a.x) * (c.z - a.z),
                               (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x)};
            float length = std::sqrt(n.x * n.x + n.y * n.y + n.z * n.z);
            float light = length > 1.e-8f
                              ? RenderStyle::Shade((-.35f * n.x - .45f * n.y + .82f * n.z) / length,
                                                   GameRenderer::Get().Backend().GetStyle().cartoon)
                              : 1;
            for (size_t j = 0; j < 3; ++j)
            {
                const auto &v = tri[j];
                const auto &tint = v.palette == 1   ? palette.body
                                   : v.palette == 2 ? palette.accent
                                                    : palette.emission;
                float shade = v.palette == 3 ? 1 : light;
                renderqueue::Color(v.r * (v.palette ? tint[0] : 1) * shade,
                                   v.g * (v.palette ? tint[1] : 1) * shade,
                                   v.b * (v.palette ? tint[2] : 1) * shade, v.a * palette.body[3]);
                const auto &p = positions[j];
                renderqueue::Vertex(screen.x + (p.x - p.y) * 36,
                                    screen.y + (p.x + p.y) * WorldCamera::IsoYScale() - p.z * WorldCamera::IsoZScale(),
                                    depth + (p.x + p.y) * 36 + p.z * (1296.f / 44));
            }
        }
        renderqueue::End();
        renderqueue::Depth(false);
        return;
    }
    renderqueue::Depth(true);
    auto transformed = [&](models::Point p, models::Joint joint) {
        if (pose)
        {
            p = pose->Apply(p, joint);
        }
        p = {p.x * scale.x, p.y * scale.y, p.z * scale.z};
        return transform.Apply(p);
    };
    for (size_t i = 0; i < model.count; ++i)
    {
        const auto &part = model.parts[i];
        if (part.joint == models::Joint::Weapon && (!pose || !pose->armed))
        {
            continue;
        }
        models::Point v[8];
        for (size_t k = 0; k < part.count; ++k)
        {
            v[k] = transformed(part.points[k], part.joint);
        }
        auto color = part.color;
        const auto &tint = part.palette == models::PaletteSlot::Body     ? palette.body
                           : part.palette == models::PaletteSlot::Accent ? palette.accent
                                                                         : palette.emission;
        for (int k = 0; k < 4; ++k)
        {
            color[k] *= part.palette == models::PaletteSlot::Fixed ? (k == 3 ? palette.body[3] : 1) : tint[k];
        }
        float light = 1;
        if (part.count >= 3 && part.palette != models::PaletteSlot::Emission)
        {
            auto a = v[0], b = v[1], c = v[2];
            models::Point u = {b.x - a.x, b.y - a.y, b.z - a.z}, w = {c.x - a.x, c.y - a.y, c.z - a.z};
            models::Point n = {u.y * w.z - u.z * w.y, u.z * w.x - u.x * w.z, u.x * w.y - u.y * w.x};
            float length = std::sqrt(n.x * n.x + n.y * n.y + n.z * n.z);
            if (length > .000001f)
            {
                light = RenderStyle::Shade((-.35f * n.x - .45f * n.y + .82f * n.z) / length,
                                           GameRenderer::Get().Backend().GetStyle().cartoon);
            }
        }
        SetColor({color[0] * light, color[1] * light, color[2] * light, color[3]});
        renderqueue::LineWidth(part.width);
        renderqueue::Begin(part.kind == models::PartKind::Line ? GL_LINES : GL_POLYGON);
        for (size_t k = 0; k < part.count; ++k)
        {
            const auto &p = v[k];
            // Orthographic camera: yaw 45 degrees, elevation transitions smoothly when airborne.
            // The third coordinate is camera depth, used by the GPU z buffer.
            renderqueue::Vertex(screen.x + (p.x - p.y) * 36,
                                screen.y + (p.x + p.y) * WorldCamera::IsoYScale() - p.z * WorldCamera::IsoZScale(),
                                depth + (p.x + p.y) * 36 + p.z * (1296.f / 44));
        }
        renderqueue::End();
    }
    renderqueue::Depth(false);
}
void Drawing::DrawPerson(Vector2 position, ColorRGBA coat, bool isPlayer, models::CharacterType type,
                         bool walking, float facingYaw, models::Gender gender, models::HairStyle hair,
                         bool npcArmed, float npcFlash, bool downed, float locomotionSpeed,
                         float reloadProgress, const MovementFacing *motion, const ai::SupportState *support,
                         float npcMeleeSeconds, std::uint64_t appearanceSeed, const BodyImpact *bodyImpact)
{
    auto &world = Game::Get().GetState();
    Vector2 screen = WorldToScreen(position.x, position.y);

    if (isPlayer)
    {
        DrawEllipse(screen.x, screen.y, 16, 6, {.25f, .95f, .9f, .17f});
    }
    const bool carryingSupply =
        !isPlayer && !downed && support && support->task == ai::SupportTask::Supply;
    const bool performingSupport =
        !isPlayer && !downed && support && support->performing &&
        (support->task == ai::SupportTask::Aid || support->task == ai::SupportTask::Inspect);
    bool armed =
        ((isPlayer && Game::Get().Loadout().IsFirearmEquipped() &&
          (game::GameLevels::IsCombatActive() || CivicJustice::IsExterior()) && !world.isBikeMounted) ||
         npcArmed) &&
        !carryingSupply && !performingSupport;
    float yaw = isPlayer ? world.facingYaw : facingYaw;
    if (isPlayer)
    {
        gender = world.playerGender;
        hair = world.playerHair;
        type = Game::Get().EquippedOutfit();
        coat = PlayerCoatColor(world.playerCoatColor);
    }
    float melee = !isPlayer                             ? npcMeleeSeconds
                  : game::GameLevels::Mine().IsActive() ? game::GameLevels::Mine().GetState().meleeSeconds
                  : game::GameLevels::Chapter().IsActive()
                      ? game::GameLevels::Chapter().GetState().meleeSeconds
                  : CivicJustice::IsExterior() ? CivicJustice::State().meleeSeconds
                                               : 0;
    float flash = isPlayer ? (CivicCombat::Available() ? CivicJustice::State().muzzleFlash
                                                       : game::GameLevels::MuzzleFlash())
                           : npcFlash;
    if (isPlayer && CivicJustice::IsExterior())
    {
        downed |= CivicJustice::State().playerImpact.response == BodyResponse::Knockdown ||
                  HospitalRecovery::Active();
    }
    if (downed)
    {
        walking = false;
        armed = false;
        flash = 0.f;
        melee = 0.f;
        locomotionSpeed = 0.f;
        reloadProgress = -1.f;
    }
    models::CharacterPose pose;
    if (isPlayer)
    {
        pose = downed ? models::ModelRig::Pose(0.f, false, false, 0.f, false, gender)
                      : Game::Get().PlayerPose(armed ? flash / .055f : 0);

    }
    else
    {
        pose = models::ModelRig::Pose(downed ? 0.f : world.animationTimeSeconds * 10, walking, armed,
                                      armed ? flash / .055f : 0, false, gender);
        pose.meleeSeconds = melee;
        pose.locomotionSpeed = locomotionSpeed;
        pose.reloadProgress = reloadProgress;
        if (motion && !downed)
        {
            motion->ApplyMotion(pose);
        }
        if (performingSupport && support->task == ai::SupportTask::Aid)
        {
            const float t = support->progressSeconds;
            const float dur = ai::Support::kAidSeconds;
            if (t < .80f)
            {
                pose.supportClip = 0; // Support_Treat_Enter
                pose.supportPhase = std::clamp(t / .80f, 0.f, 1.f);
            }
            else if (t > dur - .70f)
            {
                pose.supportClip = 2; // Support_Treat_Exit
                pose.supportPhase = std::clamp((t - (dur - .70f)) / .70f, 0.f, 1.f);
            }
            else
            {
                pose.supportClip = 1; // Support_Treat_Loop
                pose.supportPhase = std::fmod((t - .80f) / 1.20f, 1.f);
            }
            pose.supportWeight = std::clamp(t / .16f, 0.f, 1.f) * std::clamp((dur - t) / .16f, 0.f, 1.f);
        }
        else if (performingSupport && support->task == ai::SupportTask::Inspect)
        {
            const float t = support->progressSeconds;
            const float dur = ai::Support::kInspectSeconds;
            if (t < .50f)
            {
                pose.supportClip = 3; // Support_Inspect_Enter
                pose.supportPhase = std::clamp(t / .50f, 0.f, 1.f);
            }
            else if (t > dur - .50f)
            {
                pose.supportClip = 5; // Support_Inspect_Exit
                pose.supportPhase = std::clamp((t - (dur - .50f)) / .50f, 0.f, 1.f);
            }
            else
            {
                pose.supportClip = 4; // Support_Inspect_Loop
                pose.supportPhase = std::fmod((t - .50f) / 1.40f, 1.f);
            }
            pose.supportWeight = std::clamp(t / .15f, 0.f, 1.f) * std::clamp((dur - t) / .15f, 0.f, 1.f);
        }
        else if (carryingSupply)
        {
            pose.supportClip = walking ? 7 : 6; // Support_Carry_Walk / Support_Carry_Idle
            pose.supportPhase =
                walking ? (pose.blended ? pose.locomotionPhase : std::fmod(pose.animationPhase / 10 * 1.5f, 1.f))
                        : std::fmod(world.animationTimeSeconds / 2.f, 1.f);
            pose.supportWeight = 1.f;
        }
    }
    models::Palette palette;
    palette.body = {coat.r, coat.g, coat.b, coat.a};
    models::Transform3D rotation;
    rotation.yaw = yaw;
    const BodyImpact *activeImpact =
        bodyImpact ? bodyImpact : (isPlayer ? &CivicJustice::State().playerImpact : nullptr);
    if (activeImpact && activeImpact->ragdoll)
    {
        // Full ballistic ragdoll flight & tumble: airborne height, dynamic 3-axis tumble, and limp limbs.
        rotation.yaw = yaw + activeImpact->ragdollYawOffset;
        rotation.pitch = activeImpact->ragdollPitch;
        rotation.roll = activeImpact->ragdollRoll;
        const float sinP = std::sin(activeImpact->ragdollPitch);
        const float cosP = std::cos(activeImpact->ragdollPitch);
        // Keep torso centered during tumble so the ragdoll never clips half-underground on impact.
        const float pivot = -.42f * sinP;
        rotation.position.x = std::cos(rotation.yaw) * pivot;
        rotation.position.y = std::sin(rotation.yaw) * pivot;
        const float groundFloor = .15f * std::fabs(sinP) + .04f * (1.f - std::fabs(cosP));
        rotation.position.z = groundFloor + activeImpact->height;
        pose.ragdollWeight = 1.f;
        pose.ragdollAirborne =
            Game::Clamp(activeImpact->height * 2.4f + std::fabs(activeImpact->verticalVelocity) * .38f, 0.f, 1.f);
        pose.ragdollPhase = activeImpact->ragdollAge;
        pose.ragdollSeed = activeImpact->ragdollSeed;
    }
    else if (downed)
    {
        float fallFrac = 1.f;
        float hopZ = 0.f;
        if (activeImpact && activeImpact->response == BodyResponse::Knockdown && activeImpact->seconds > 0.f)
        {
            // Smooth fall-down (0.60 -> 0.46), supine impact, and get-up recovery (0.16 -> 0.0).
            const float elapsed = Game::Clamp(.6f - activeImpact->seconds, 0.f, .6f);
            if (elapsed < .14f)
            {
                const float u = elapsed / .14f;
                fallFrac = u * u * (3.f - 2.f * u);
                hopZ = std::sin(u * kPi) * .22f;
            }
            else if (activeImpact->seconds < .16f)
            {
                const float u = activeImpact->seconds / .16f;
                fallFrac = u * u * (3.f - 2.f * u);
            }
        }
        rotation.pitch = -1.35f * fallFrac;
        // Offset along local forward so the supine body rests around its torso center rather than ankle origin.
        const float pivot = .42f * fallFrac;
        rotation.position.x = std::cos(yaw) * pivot;
        rotation.position.y = std::sin(yaw) * pivot;
        rotation.position.z = .16f * fallFrac + hopZ;
    }
    else if (activeImpact && activeImpact->response == BodyResponse::Stagger && activeImpact->seconds > 0.f)
    {
        const float s = Game::Clamp(activeImpact->seconds / .6f, 0.f, 1.f);
        const float cy = std::cos(yaw), sy = std::sin(yaw);
        const float vFwd = activeImpact->velocity.x * cy + activeImpact->velocity.y * sy;
        const float vSide = -activeImpact->velocity.x * sy + activeImpact->velocity.y * cy;
        rotation.pitch = Game::Clamp(vFwd * .085f * s, -.28f, .28f);
        rotation.roll = Game::Clamp(-vSide * .085f * s, -.28f, .28f);
    }
    constexpr float bodyScale = models::WorldScale::characterScale;
    const models::Point scale{bodyScale, bodyScale, bodyScale};
    const float depth = (position.x + position.y) * 36;
    if (isPlayer)
    {
        DrawPlayerModel(screen, scale, rotation, depth, palette, pose);
    }
    else
    {
        const auto appearance = models::ModelLibrary::CharacterForNpc(type, gender, hair, appearanceSeed);
        int skinSlot = -1;
        DrawModel3D(appearance.model, screen, scale, rotation, depth, palette, &pose, 0, 0, &skinSlot);
        DrawHair(screen, scale, rotation, depth, pose, type, gender, appearance.hair, &skinSlot);
        if (pose.armed)
        {
            models::Palette weaponPalette;
            weaponPalette.emission = type == models::CharacterType::HeavyCombat
                                         ? std::array<float, 4>{1.f, .62f, .24f, 1.f}
                                         : std::array<float, 4>{.24f, .88f, 1.f, 1.f};
            DrawModel3D(models::ModelLibrary::CoilPistol(), screen, scale, rotation, depth, weaponPalette, &pose, 0,
                        0, &skinSlot);
        }
        if (carryingSupply && appearance.model.resourceId)
        {
            const auto hand = models::ResourceAssets::HandR(appearance.model.resourceId, pose);
            auto propTransform = rotation;
            propTransform.position = rotation.Apply({hand.x * bodyScale, hand.y * bodyScale, hand.z * bodyScale});
            DrawModel3D(models::ModelLibrary::Get().recoveryKit, screen, {.85f, .85f, .85f}, propTransform,
                        depth + 1.f, models::Palette{});
        }
    }
    if (armed && flash > 0)
    {
        auto muzzle = models::ModelRig::Muzzle(pose);
        muzzle = rotation.Apply({muzzle.x * bodyScale, muzzle.y * bodyScale, muzzle.z * bodyScale});
        DrawGlow(WorldToScreen(position.x + muzzle.x, position.y + muzzle.y, muzzle.z * 44), 19,
                 {1, .85f, .4f});
        AddPointLight({position.x + muzzle.x, position.y + muzzle.y}, muzzle.z, 5.5f, {1.f, .82f, .42f},
                      1.85f * std::clamp(flash / .055f, .25f, 1.f));
    }
}
namespace
{
void DrawHairPart(const models::Model &model, Vector2 screen, models::Point scale, const models::Transform3D &rotation,
                  float depth, const models::CharacterPose &pose, models::HairStyle hair, int *slot, bool forceLod0)
{
    models::Palette palette;
    static constexpr float colors[][3] = {{.14f, .10f, .08f}, {.22f, .13f, .085f}, {.11f, .08f, .065f},
                                          {.34f, .18f, .10f}, {.13f, .09f, .075f}, {.23f, .16f, .12f}};
    const auto &color = colors[size_t(hair)];
    palette.body = {color[0], color[1], color[2], 1};
    Drawing::DrawModel3D(model, screen, scale, rotation, depth, palette, &pose, 0, 0, slot, 0, forceLod0);
}
} // namespace

void Drawing::DrawHair(Vector2 screen, models::Point scale, const models::Transform3D &rotation, float depth,
                       const models::CharacterPose &pose, models::CharacterType type, models::Gender gender,
                       models::HairStyle hair, int *sharedSkinSlot, bool forceLod0)
{
    if (type == models::CharacterType::Engineer && gender == models::Gender::Male)
        DrawHairPart(models::ModelLibrary::Hair(hair), screen, scale, rotation, depth, pose, hair,
                     sharedSkinSlot, forceLod0);
}

void Drawing::DrawPlayerModel(Vector2 screen, models::Point scale, const models::Transform3D &rotation,
                              float depth, const models::Palette &palette, const models::CharacterPose &pose,
                              bool forceLod0, bool previewHair)
{
    auto &game = Game::Get();
    const auto &world = game.GetState();
    const auto look = models::ModelLibrary::CharacterForPlayer(game.EquippedOutfit(), world.playerGender,
                                                              world.playerHair, previewHair);
    int slot = -1;
    DrawModel3D(look.body, screen, scale, rotation, depth, palette, &pose, 0, 0, &slot, 0, forceLod0);
    if (look.hair)
        DrawHairPart(*look.hair, screen, scale, rotation, depth, pose, world.playerHair, &slot, forceLod0);
    if (pose.armed)
    {
        models::Palette weaponPalette;
        weaponPalette.emission = game.Loadout().IsPrimaryEquipped()
                                     ? std::array<float, 4>{.34f, 1.f, .82f, 1.f}
                                     : std::array<float, 4>{.24f, .88f, 1.f, 1.f};
        DrawModel3D(models::ModelLibrary::CoilPistol(), screen, scale, rotation, depth, weaponPalette, &pose, 0, 0,
                    &slot, 0, forceLod0);
    }
}
void Drawing::DrawModularCharacter(const models::ModularCharacter &character, Vector2 worldPosition,
                                   float facingYaw, const models::CharacterPose &pose,
                                   const models::Palette &bodyPalette, float scaleMultiplier)
{
    const Vector2 screen = WorldToScreen(worldPosition.x, worldPosition.y);
    const float depth = (worldPosition.x + worldPosition.y) * 36.f;
    const float s = models::WorldScale::characterScale * scaleMultiplier;
    const models::Point charScale{s, s, s};
    models::Transform3D rotation;
    rotation.yaw = facingYaw;
    int skinSlot = -1;
    unsigned int rigSourceId = 0;

    // Tier 1: Base body (optional visibilityMask hides upper/lower/head when covered by outfits).
    if (character.body && character.body->resourceId)
    {
        rigSourceId = character.body->resourceId;
        DrawModel3D(*character.body, screen, charScale, rotation, depth, bodyPalette, &pose, 0, 0, &skinSlot,
                    character.bodyVisibilityMask);
    }

    // Tier 2: Skinned outfits sharing the exact same SSBO skinSlot.
    for (size_t i = 0; i < character.outfits.size(); ++i)
    {
        const auto *outfit = character.outfits[i];
        if (!outfit || !outfit->resourceId)
        {
            continue;
        }
        if (!rigSourceId)
        {
            rigSourceId = outfit->resourceId;
        }
        const models::Palette palette =
            i < character.outfitPalettes.size() ? character.outfitPalettes[i] : models::Palette{};
        DrawModel3D(*outfit, screen, charScale, rotation, depth, palette, &pose, 0, 0, &skinSlot);
    }

    // Tier 3: Additional parts (skinned parts reuse skinSlot; rigid parts attach to animated RigSockets).
    for (const auto &att : character.attachments)
    {
        if (!att.model || !att.model->resourceId)
        {
            continue;
        }
        if (att.skinned)
        {
            DrawModel3D(*att.model, screen, charScale, rotation, depth, att.palette, &pose, 0, 0, &skinSlot);
            continue;
        }
        models::Transform3D rigid = rotation;
        rigid.yaw += att.localRotation.yaw;
        rigid.pitch += att.localRotation.pitch;
        rigid.roll += att.localRotation.roll;
        models::Point localPos = att.localOffset;
        if (rigSourceId)
        {
            const auto sock = models::ResourceAssets::Socket(rigSourceId, pose, att.socket);
            localPos.x += sock.x * s;
            localPos.y += sock.y * s;
            localPos.z += sock.z * s;
        }
        rigid.position = rotation.Apply(localPos);
        const models::Point attScale{att.localScale.x * scaleMultiplier, att.localScale.y * scaleMultiplier,
                                     att.localScale.z * scaleMultiplier};
        DrawModel3D(*att.model, screen, attScale, rigid, depth + 0.5f, att.palette, nullptr, 0, 0, nullptr);
    }
}
ColorRGBA Drawing::PlayerCoatColor(int colorIndex)
{
    static const ColorRGBA kPalette[6] = {
        {.32f, .78f, .76f, 1.f}, // 0: 개척자 시안
        {.42f, .52f, .64f, 1.f}, // 1: 어반 슬레이트
        {.86f, .60f, .28f, 1.f}, // 2: 헤일로 앰버
        {.78f, .30f, .28f, 1.f}, // 3: 크림슨 가드
        {.30f, .72f, .48f, 1.f}, // 4: 에메랄드 메딕
        {.26f, .30f, .36f, 1.f}, // 5: 옵시디언 나이트
    };
    return kPalette[((colorIndex % 6) + 6) % 6];
}
void Drawing::DrawCharacterAppearance(Vector2 screen, ColorRGBA coat, models::CharacterType type, int frame,
                                      int direction)
{
    auto pose = models::ModelRig::Pose(frame * 6.2831853f / 8, frame != 0);
    models::Palette palette;
    palette.body = {coat.r, coat.g, coat.b, coat.a};
    models::Transform3D rotation;
    constexpr float yaw[] = {.78539816f, 2.3561945f, -.78539816f, -2.3561945f};
    rotation.yaw = yaw[(std::max)(0, (std::min)(3, direction))];
    int skinSlot = -1;
    DrawModel3D(models::ModelLibrary::Get().characters.at(size_t(type)), screen, {1, 1, 1}, rotation, 0,
                palette, &pose, 0, 0, &skinSlot);
    DrawHair(screen, {1, 1, 1}, rotation, 0, pose, type, models::Gender::Male, models::HairStyle::SidePart,
             &skinSlot);
}
namespace
{
void VehicleEffects(const std::array<models::Point, 2> &exhausts,
                    const std::array<models::Point, 2> &headlights, Vector2 screen, float scale,
                    const models::Transform3D &rotation, const models::Palette &palette, float throttle,
                    float baseDepth, const std::array<models::Point, 2> &exhaustAxes = {{{-1, 0, 0}, {-1, 0, 0}}})
{
    auto project = [&](models::Point p) {
        p = rotation.Apply({p.x * scale, p.y * scale, p.z * scale});
        return Vector2{screen.x + (p.x - p.y) * 36,
                       screen.y + (p.x + p.y) * WorldCamera::IsoYScale() - p.z * WorldCamera::IsoZScale()};
    };
    if (GameRenderer::Get().Backend().DeferOverlay([=]() {
            VehicleEffects(exhausts, headlights, screen, scale, rotation, palette, throttle, baseDepth, exhaustAxes);
        }))
    {
        return;
    }
    // Project sockets from the model, then expand camera-facing 2D quads.
    // Flame width never collapses when the vehicle banks or turns.
    // Alpha billboards test against the opaque scene, without writing depth themselves.
    renderqueue::Depth(true, false);
    auto depthAt = [&](models::Point p) {
        p = rotation.Apply({p.x * scale, p.y * scale, p.z * scale});
        return baseDepth + (p.x + p.y) * 36 + p.z * (1296.f / 44);
    };
    auto glowAt = [&](Vector2 point, float size, ColorRGBA color, float depth) {
        renderqueue::PushMatrix();
        renderqueue::Translate(0, 0, depth);
        Drawing::DrawGlow(point, size, color);
        renderqueue::PopMatrix();
    };
    ColorRGBA emission(palette.emission[0], palette.emission[1], palette.emission[2],
                       .86f * palette.emission[3]);
    float power = Game::Clamp(throttle, 0, 1);
    for (size_t i = 0; i < exhausts.size(); ++i)
    {
        if (power <= .001f)
        {
            continue;
        }
        const auto socket = exhausts[i];
        Vector2 nozzle = project(socket);
        const float nozzleDepth = depthAt(socket);
        const auto &axis = exhaustAxes[i];
        const models::Point back{socket.x + axis.x, socket.y + axis.y, socket.z + axis.z};
        auto projectedBack = project(back);
        float dx = projectedBack.x - nozzle.x, dy = projectedBack.y - nozzle.y;
        float magnitude = std::sqrt(dx * dx + dy * dy);
        if (magnitude < .001f)
        {
            dx = -1;
            dy = 0;
            magnitude = 1;
        }
        const float depthPerPixel = (depthAt(back) - nozzleDepth) / magnitude;
        dx /= magnitude;
        dy /= magnitude;
        float length = (22 + power * 72) * scale, halfWidth = (6 + power * 5) * scale;
        Vector2 tail = {nozzle.x + dx * length, nozzle.y + dy * length};
        Vector2 edge = {-dy * halfWidth, dx * halfWidth};
        const float tailDepth = nozzleDepth + depthPerPixel * length;
        const RenderPoint quad[] = {{nozzle.x + edge.x, nozzle.y + edge.y, nozzleDepth},
                                    {tail.x + edge.x, tail.y + edge.y, tailDepth},
                                    {tail.x - edge.x, tail.y - edge.y, tailDepth},
                                    {nozzle.x - edge.x, nozzle.y - edge.y, nozzleDepth}};
        Drawing::SetColor(emission);
        GameRenderer::Get().Backend().DrawEffect(quad, SurfaceEffect::JetExhaust,
                                                 Game::Get().GetState().animationTimeSeconds);
        glowAt(nozzle, (6 + power * 4) * scale, emission, nozzleDepth);
        // Sparks extend beyond the flame quad, but share its world depth.
        float clock = Game::Get().GetState().animationTimeSeconds;
        for (int i = 0; i < 10; ++i)
        {
            float life = std::fmod(clock * (1.6f + (i % 3) * .24f) + i * .103f, 1.f);
            float side = i % 2 ? -1.f : 1.f, spread = side * life * life * (18 + power * 17) * scale;
            Vector2 p = {nozzle.x + dx * life * length * 1.5f - dy * spread,
                         nozzle.y + dy * life * length * 1.5f + dx * spread};
            float opacity = (1 - life) * .95f * palette.emission[3];
            ColorRGBA spark(.64f, .97f, 1, opacity);
            float depth = nozzleDepth + depthPerPixel * life * length * 1.5f;
            renderqueue::PushMatrix();
            renderqueue::Translate(0, 0, depth);
            Drawing::DrawLine(p, {p.x - dx * (3 + life * 6) * scale, p.y - dy * (3 + life * 6) * scale},
                              spark, 1.6f * scale);
            renderqueue::PopMatrix();
            glowAt(p, 1.5f * scale, {emission.r, emission.g, emission.b, opacity * .6f}, depth);
        }
    }
    for (auto lamp : headlights)
    {
        if (lamp.x == 0 && lamp.y == 0 && lamp.z == 0)
        {
            continue;
        }
        const Vector2 lp = project(lamp);
        const float ld = depthAt(lamp);
        const models::Point ahead = {lamp.x + 1.35f, lamp.y, (std::max)(0.05f, lamp.z - 0.25f)};
        const Vector2 beamEnd = project(ahead);
        const float beamAlpha = .24f * palette.emission[3];
        glowAt(beamEnd, 14.f * scale, {1.f, .94f, .76f, beamAlpha}, ld + 6.f);
        glowAt({(lp.x + beamEnd.x) * .5f, (lp.y + beamEnd.y) * .5f}, 9.f * scale, {1.f, .95f, .80f, beamAlpha * 1.15f},
               ld + 3.f);
        glowAt(lp, 5.f * scale, {1.f, .94f, .74f, .78f * palette.emission[3]}, ld);
    }
    renderqueue::Depth(false);
}
} // namespace
void Drawing::DrawVehicle(Vector2 center, float scale, models::VehicleType type,
                          const models::Palette &palette, float throttle, float direction)
{
    const auto &vehicle = models::ModelLibrary::Get().vehicles.at(size_t(type));
    models::Transform3D rotation;
    rotation.yaw = -kPi / 4 + (direction < 0 ? kPi : 0);
    VehicleEffects(vehicle.exhausts, vehicle.headlights, center, scale, rotation, palette, throttle, 0);
    DrawModel3D(vehicle.body, center, {scale, scale, scale}, rotation, 0, palette);
}
namespace
{
models::Palette OcclusionPalette(const models::Model &model, Vector2 position, float elevation, float yaw,
                                 float roll, models::Palette palette, float scale = 1.f)
{
    if (!model.resourceId)
    {
        return palette;
    }
    const auto &world = Game::Get().GetState();
    const float isoY = WorldCamera::IsoYScale();
    const float isoZ = (std::max)(1.f, WorldCamera::IsoZScale());
    const float depthZScale = 72.f * isoY / isoZ;
    float playerZ = 0.f;
    if (world.surfaceExploration)
    {
        if (const auto *s = Game::Get().Surface())
        {
            playerZ = float(s->Local(s->Pose().origin).z * .5);
        }
    }
    const float playerAimZ = playerZ + models::WorldScale::aimHeightPixels * .65f / 44.f;
    auto player = Drawing::WorldToScreen(world.playerPosition.x, world.playerPosition.y, playerAimZ * isoZ);
    auto anchor = Drawing::WorldToScreen(position.x, position.y);
    const auto &mesh = models::ResourceAssets::Get(model.resourceId);
    models::Transform3D transform;
    transform.yaw = yaw;
    transform.roll = roll;
    transform.position.z = elevation;
    float minX = 1.e9f, minY = 1.e9f, maxX = -1.e9f, maxY = -1.e9f, front = -1.e9f;
    for (int corner = 0; corner < 8; ++corner)
    {
        auto p = transform.Apply({(corner & 1 ? mesh.maximum.x : mesh.minimum.x) * scale,
                                  (corner & 2 ? mesh.maximum.y : mesh.minimum.y) * scale,
                                  (corner & 4 ? mesh.maximum.z : mesh.minimum.z) * scale});
        float x = anchor.x + (p.x - p.y) * 36.f;
        float y = anchor.y + (p.x + p.y) * isoY - p.z * isoZ;
        minX = (std::min)(minX, x);
        maxX = (std::max)(maxX, x);
        minY = (std::min)(minY, y);
        maxY = (std::max)(maxY, y);
        front = (std::max)(front, (position.x + position.y + p.x + p.y) * 36.f + p.z * depthZScale);
    }
    float playerDepth = (world.playerPosition.x + world.playerPosition.y) * 36.f + playerAimZ * depthZScale;
    const bool overheadZ = elevation > playerZ + .75f;
    const float padX = overheadZ ? 24.f : 10.f;
    const float padY = overheadZ ? 22.f : 8.f;
    if ((front > playerDepth || overheadZ) && player.x >= minX - padX && player.x <= maxX + padX &&
        player.y >= minY - padY && player.y <= maxY + padY)
    {
        palette.body[3] *= .28f;
        palette.accent[3] *= .28f;
        palette.emission[3] *= .28f;
    }
    return palette;
}
} // namespace
void Drawing::DrawWorldVehicle(Vector2 position, float altitude, float scale, models::VehicleType type,
                               const models::Palette &palette, float throttle, float yaw, bool wreck,
                               bool playerDriven, float damage, float pitch, float roll)
{
    const auto &vehicle = models::ModelLibrary::Get().vehicles.at(size_t(type));
    const float isoY = WorldCamera::IsoYScale();
    const float isoZ = (std::max)(1.f, WorldCamera::IsoZScale());
    // Compute exact bounding clearance lift so pitched/rolled bumpers and rockers never clip into the ground.
    float groundLiftUnits = 0.f;
    if (std::fabs(pitch) > 1e-4f || std::fabs(roll) > 1e-4f)
    {
        const auto &mesh = models::ResourceAssets::Get(vehicle.body.resourceId);
        const float halfLen = (std::max)(std::fabs(mesh.minimum.x), std::fabs(mesh.maximum.x)) * scale;
        const float halfWid = (std::max)(std::fabs(mesh.minimum.y), std::fabs(mesh.maximum.y)) * scale;
        groundLiftUnits = halfLen * std::sin(std::fabs(pitch)) + halfWid * std::sin(std::fabs(roll));
    }
    const float effectiveAltitude = altitude + groundLiftUnits * isoZ;
    const float elevUnits = effectiveAltitude / isoZ;
    const float depthZ = elevUnits * (72.f * isoY / isoZ);
    auto screen = WorldToScreen(position.x, position.y, effectiveAltitude);
    models::Transform3D rotation;
    rotation.yaw = yaw;
    rotation.pitch = pitch;
    rotation.roll = roll;
    auto pose = models::ModelRig::Pose(Game::Get().GetState().animationTimeSeconds * 10, throttle > .2f);
    auto visiblePalette = playerDriven || type == models::VehicleType::JetBike
                              ? palette
                              : OcclusionPalette(vehicle.body, position, elevUnits, yaw, 0, palette, scale);
    if (!wreck)
    {
        VehicleEffects(vehicle.exhausts, vehicle.headlights, screen, scale, rotation, visiblePalette,
                       throttle, (position.x + position.y) * 36.f + depthZ);
    }
    DrawModel3D(vehicle.body, screen, {scale, scale, scale}, rotation,
                (position.x + position.y) * 36.f + depthZ, visiblePalette, &pose, 0,
                wreck ? 1.f : damage);
}
void Drawing::DrawProp(const models::Model &model, Vector2 position, models::Point scale,
                       const models::Palette &palette, float yaw, float elevation)
{
    models::Transform3D transform;
    transform.yaw = yaw;
    transform.position.z = elevation;
    auto visiblePalette = palette;
    if (model.resourceId && models::ResourceAssets::Get(model.resourceId).name.find("aircraft/") == 0)
    {
        visiblePalette = OcclusionPalette(model, position, elevation, yaw, 0, palette);
    }
    DrawModel3D(model, WorldToScreen(position.x, position.y), scale, transform,
                (position.x + position.y) * 36, visiblePalette);
}
void Drawing::DrawWorldAircraft(Vector2 position, float altitude, models::AircraftType type, bool alternate,
                                float yaw, float bank, bool destroyed, float wreckOpacity, float damage,
                                float throttle, bool playerDriven, float pitch)
{
    models::Transform3D transform;
    transform.yaw = yaw;
    transform.pitch = pitch;
    transform.roll = bank;
    transform.position.z = altitude;
    const float clampedThrottle = Game::Clamp(throttle, 0.f, 1.f);
    auto pose = models::ModelRig::Pose(Game::Get().GetState().animationTimeSeconds * 10, clampedThrottle > .05f);
    const auto &model = models::ModelLibrary::Aircraft(type, alternate);
    const auto appearance = destroyed ? VehicleWreck::Appearance(wreckOpacity) : models::Palette{};
    const auto palette = playerDriven ? appearance : OcclusionPalette(model, position, altitude, yaw, bank,
                                                                       appearance);
    if (!destroyed && clampedThrottle > .02f)
    {
        const auto &resource = models::ResourceAssets::Get(model.resourceId);
        std::array<models::Point, 2> exhausts = {resource.sockets[0], resource.sockets[1]};
        std::array<models::Point, 2> axes{};
        models::SkinMatrices matrices;
        models::ResourceAssets::Sample(model.resourceId, &pose, matrices);
        for (int side = 0; side < 2; ++side)
        {
            models::ResourceVertex attachment = {};
            attachment.x = exhausts[side].x;
            attachment.y = exhausts[side].y;
            attachment.z = exhausts[side].z;
            float joint = side ? resource.sockets[5].y : resource.sockets[5].x;
            attachment.joints = {joint, 31, 31, 31};
            attachment.weights = {1, 0, 0, 0};
            exhausts[side] = models::ResourceAssets::SkinPoint(attachment, matrices);
            attachment.x -= 1.f;
            const auto rear = models::ResourceAssets::SkinPoint(attachment, matrices);
            axes[side] = {rear.x - exhausts[side].x, rear.y - exhausts[side].y, rear.z - exhausts[side].z};
        }
        VehicleEffects(exhausts, {}, WorldToScreen(position.x, position.y), 1, transform, palette, clampedThrottle,
                       (position.x + position.y) * 36, axes);
    }
    Drawing::DrawModel3D(model, WorldToScreen(position.x, position.y), {1, 1, 1}, transform,
                         (position.x + position.y) * 36, palette, &pose, 0, destroyed ? 1.f : damage);
}
void Drawing::DrawWorldBike(Vector2 position, float yaw, float throttle, bool mounted)
{
    const auto &world = Game::Get().GetState();
    const float isoZ = WorldCamera::IsoZScale();
    const float pitch = mounted ? world.bikePitch : 0.f;
    const float roll = mounted ? world.bikeRoll : 0.f;
    const float suspPx = (mounted ? world.bikeSuspensionOffset : 0.f) * isoZ;
    const float altitude = 5.4f + isoZ * world.bikeElevation + suspPx;
    DrawWorldVehicle(position, altitude, 1, models::VehicleType::JetBike, Overworld::BikePalette(),
                     mounted ? throttle : 0, yaw, false, mounted, 0, pitch, roll);
    if (!mounted)
    {
        return;
    }
    const auto &vehicle = models::ModelLibrary::Get().vehicles[size_t(models::VehicleType::JetBike)];
    float groundLiftUnits = 0.f;
    if (std::fabs(pitch) > 1e-4f || std::fabs(roll) > 1e-4f)
    {
        const auto &mesh = models::ResourceAssets::Get(vehicle.body.resourceId);
        const float halfLen = (std::max)(std::fabs(mesh.minimum.x), std::fabs(mesh.maximum.x));
        const float halfWid = (std::max)(std::fabs(mesh.minimum.y), std::fabs(mesh.maximum.y));
        groundLiftUnits = halfLen * std::sin(std::fabs(pitch)) + halfWid * std::sin(std::fabs(roll));
    }
    const float effectiveAltitude = altitude + groundLiftUnits * isoZ;
    auto screen = WorldToScreen(position.x, position.y, effectiveAltitude);
    const float isoY = WorldCamera::IsoYScale();
    float depth = (position.x + position.y) * 36.f +
                  (effectiveAltitude / (std::max)(1.f, isoZ)) * (72.f * isoY / (std::max)(1.f, isoZ));
    constexpr float bodyScale = models::WorldScale::characterScale;
    models::Transform3D rotation;
    rotation.yaw = yaw;
    rotation.pitch = pitch * .90f;
    rotation.roll = roll * 1.05f;
    // Align Ride_Base pelvis onto JetBike's packed saddle (min.z normalized to 0), boots on footrest pegs,
    // and both hands onto the handlebars behind the windscreen.
    rotation.position = rotation.Apply({-.055f, 0.f, -.155f});
    const auto &impact = CivicJustice::State().playerImpact;
    const float brace = impact.seconds > 0.f ? Game::Clamp(impact.seconds / .5f, 0.f, 1.f) : 0.f;
    auto pose = models::ModelRig::Pose(0, false, false, brace, true, world.playerGender);
    pose.motionForwardLean = Game::Clamp(-pitch * .35f + throttle * .08f, -.14f, .16f);
    pose.motionSideLean = Game::Clamp(roll * .45f, -.18f, .18f);
    models::Palette clothing;
    clothing.body = {.55f, .68f, .72f, 1};
    DrawPlayerModel(screen, {bodyScale, bodyScale, bodyScale}, rotation, depth, clothing, pose);
}
void Drawing::DrawBuilding(Building building)
{
    auto &world = Game::Get().GetState();
    auto center = WorldToScreen(building.x + building.width * .5f, building.y + building.depth * .5f);
    auto player = WorldToScreen(world.playerPosition.x, world.playerPosition.y);
    auto palette = building.palette;
    const float heightPx = building.height * (WorldCamera::IsoZScale() / 44.f);
    if (building.x + building.y + building.width + building.depth >
            world.playerPosition.x + world.playerPosition.y &&
        std::fabs(center.x - player.x) < (building.width + building.depth) * 22 &&
        player.y > center.y - heightPx * 1.2f - 25 && player.y < center.y + 8)
    {
        palette.body[3] = palette.accent[3] = palette.emission[3] = .28f;
    }
    DrawModel3D(models::ModelLibrary::Get().buildings.at(size_t(building.type)),
                WorldToScreen(building.x, building.y), {building.width, building.depth, building.height / 44},
                {}, (building.x + building.y) * 36, palette);
}
} // namespace tutorial
