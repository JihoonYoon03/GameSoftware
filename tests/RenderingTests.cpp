#include "stdafx.h"
#include <windows.h>
#include "Drawing.h"
#include "Civic.h"
#include "Hud.h"
#include "Level.h"
#include "StoryArc.h"
#include "WorldEncounters.h"
#include "FieldMinigame.h"
#include "Monitoring/Monitor.h"
#include "Overworld.h"
#include "Profiler.h"
#include "RenderAssets.h"
#include "RenderQueue.h"
#include "ResidentAI.h"
#include "ResourceAssets.h"
#include "Scene.h"
#include <algorithm>
#include <cassert>
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <thread>
#include <vector>

// Hidden WGL surface: exercises the production mesh and FBO depth path without
// displaying a game window or changing the user's desktop.
namespace
{
using namespace tutorial;
bool useGlfwContext = false;
using namespace models;
float Distance3D(Point a, Point b)
{
    return std::sqrt((a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y) + (a.z - b.z) * (a.z - b.z));
}
void TestModelsAndRig()
{
    const auto &library = ModelLibrary::Get();
    for (const auto &model : library.aircraft)
    {
        assert(model.resourceId && ModelFactory::ValidateModel(model));
        const auto &resource = ResourceAssets::Get(model.resourceId);
        assert(resource.boneCount == 17 && resource.Clips().size() == 12);
        assert(resource.sockets[0].x < 0 && resource.sockets[1].x < 0);
        assert(resource.sockets[0].y > 0 && resource.sockets[1].y < 0);
        assert(resource.sockets[5].x >= 0 && resource.sockets[5].x < resource.boneCount);
        assert(resource.sockets[5].y >= 0 && resource.sockets[5].y < resource.boneCount);
        auto pose = ModelRig::Pose(10, true);
        SkinMatrices parked, cruising;
        ResourceAssets::Sample(model.resourceId, nullptr, parked);
        ResourceAssets::Sample(model.resourceId, &pose, cruising);
        assert(parked != cruising);
    }
    for (const auto &model : library.scenery)
    {
        assert(model.resourceId && ModelFactory::ValidateModel(model));
    }
    assert(ModelLibrary::TrafficSignal(0).resourceId != ModelLibrary::TrafficSignal(2).resourceId);
    for (const auto &vehicle : library.vehicles)
    {
        assert(vehicle.body.resourceId && ModelFactory::ValidateModel(vehicle.body));
        assert(ResourceAssets::Get(vehicle.body.resourceId).boneCount == 16);
        assert(vehicle.exhausts[0].x < 0 && vehicle.headlights[0].x > 0);
        assert(vehicle.seat.z > 0);
    }
    for (const auto &model : library.characters)
    {
        assert(model.resourceId && ModelFactory::ValidateModel(model));
        const auto &resource = ResourceAssets::Get(model.resourceId);
        assert(resource.boneCount == 23 && !resource.packedVertices.empty() && resource.LodIndexCount() > 300);
        auto standing = ModelRig::Pose(0, false);
        auto moving = ModelRig::Pose(2, true);
        SkinMatrices first, second;
        ResourceAssets::Sample(model.resourceId, &standing, first);
        ResourceAssets::Sample(model.resourceId, &moving, second);
        assert(first != second);
        for (const auto &vertex : resource.packedVertices)
        {
            unsigned sum = 0;
            for (size_t j = 0; j < 4; ++j)
            {
                assert(vertex.joints[j] <= 31);
                sum += vertex.weights[j];
            }
            assert(sum == 255);
            const auto p = ResourceAssets::SkinPoint(vertex, first);
            assert(std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z));
        }
    }
    auto aim = ModelRig::Pose(0, false, true);
    auto muzzle = ModelRig::Muzzle(aim);
    assert(muzzle.x > .4f && muzzle.z > .8f);
    assert(std::fabs(muzzle.z * WorldScale::characterScale * 44 - WorldScale::aimHeightPixels) < .01f);
    // An unarmed strike must animate both body types and their attached hair, while walking
    // retains its pelvis/leg track. The previous armed-only gate silently sampled idle instead.
    for (Gender gender : {Gender::Male, Gender::Female})
    {
        for (bool walking : {false, true})
        {
            auto idle = ModelRig::Pose(2.1f, walking, false, 0, false, gender);
            auto strike = idle;
            strike.meleeSeconds = .325f;
            for (const Model *model : {&ModelLibrary::Character(CharacterType::Explorer, gender),
                                       &ModelLibrary::Hair(HairStyle::SidePart)})
            {
                SkinMatrices base, melee, early;
                ResourceAssets::Sample(model->resourceId, &idle, base);
                ResourceAssets::Sample(model->resourceId, &strike, melee);
                assert(base != melee && !strike.armed);
                assert(std::equal(base.begin() + 17 * 16, base.begin() + 23 * 16, melee.begin() + 17 * 16));
                strike.meleeSeconds = .64f;
                ResourceAssets::Sample(model->resourceId, &strike, early);
                assert(early != melee);
                strike.meleeSeconds = .325f;
            }
        }
    }
}
void TestHairAndBodyShape()
{
    const auto &library = ModelLibrary::Get();
    for (size_t i = 0; i < library.hairs.size(); ++i)
    {
        assert(library.hairs[i].resourceId);
        assert(ModelFactory::ValidateModel(library.hairs[i]));
    }
    for (size_t role = 0; role < library.characters.size(); ++role)
    {
        const auto &male = ResourceAssets::Get(library.characters[role].resourceId);
        const auto &female = ResourceAssets::Get(library.femaleCharacters[role].resourceId);
        assert(male.name != female.name && male.boneCount == female.boneCount);
        assert(male.packedVertices.size() != female.packedVertices.size() ||
               std::memcmp(male.packedVertices.data(), female.packedVertices.data(),
                           male.packedVertices.size() * sizeof(PackedResourceVertex)) != 0);
    }
}
void TestAnimationBlending()
{
    auto id = ModelLibrary::Character(CharacterType::Explorer, Gender::Male).resourceId;
    const auto &mesh = ResourceAssets::Get(id);
    assert(mesh.rig && mesh.rig->samples.size() == 17 && mesh.rig->triangles.size() == 24);
    const auto &rig = *mesh.rig;
    assert(rig.carryIdle >= 0 && rig.carryWalk >= 0 && rig.carryRun >= 0 && rig.reload >= 0);
    assert(rig.handR >= 0);
    for (int clip : rig.supportClips)
    {
        assert(clip >= 0 && !mesh.Clips()[size_t(clip)].localFrames.empty());
    }
    for (int clip : rig.transitionClips)
    {
        assert(clip >= 0 && !mesh.Clips()[size_t(clip)].localFrames.empty());
    }
    for (unsigned i = 0; i < unsigned(MeasuredBuildingType::Count); ++i)
    {
        const auto &b = ModelLibrary::MeasuredBuilding(MeasuredBuildingType(i));
        assert(b.resourceId && ModelFactory::ValidateModel(b));
    }
    // Delivered carry/reload layers must leave the simulated lower body untouched.
    for (auto gender : {Gender::Male, Gender::Female})
    {
        auto character = ModelLibrary::Character(CharacterType::Explorer, gender).resourceId;
        for (float speed : {0.f, .6f, 1.08f, 1.8f, 2.46f})
        {
            auto carry = ModelRig::Pose(2, true, true, 0, false, gender);
            carry.blended = true;
            carry.moveForward = speed;
            carry.locomotionPhase = .31f;
            carry.aimWeight = 0;
            SkinMatrices carrying, unarmed, reloading;
            ResourceAssets::Sample(character, &carry, carrying);
            auto empty = carry;
            empty.armed = false;
            ResourceAssets::Sample(character, &empty, unarmed);
            float upperDifference = 0;
            for (size_t j = 2 * 16; j < 17 * 16; ++j)
            {
                upperDifference += std::fabs(carrying[j] - unarmed[j]);
            }
            assert(upperDifference > .05f);
            for (size_t bone = 0; bone < mesh.boneCount; ++bone)
            {
                if (bone < 2 || bone >= 17)
                {
                    for (size_t c = 0; c < 16; ++c)
                    {
                        assert(std::fabs(carrying[bone * 16 + c] - unarmed[bone * 16 + c]) < .0001f);
                    }
                }
            }
            for (float aim : {0.f, .5f, 1.f})
            {
                carry.aimWeight = aim;
                ResourceAssets::Sample(character, &carry, carrying);
                for (float progress : {0.f, .3f, .67f, .8f, 1.f})
                {
                    auto reload = carry;
                    reload.reloadProgress = progress;
                    ResourceAssets::Sample(character, &reload, reloading);
                    float difference = 0;
                    for (size_t bone = 0; bone < mesh.boneCount; ++bone)
                    {
                        for (size_t c = 0; c < 16; ++c)
                        {
                            float d = std::fabs(carrying[bone * 16 + c] - reloading[bone * 16 + c]);
                            assert(std::isfinite(reloading[bone * 16 + c]));
                            if (bone < 2 || bone >= 17 || progress == 0 || progress == 1)
                            {
                                assert(d < .0001f);
                            }
                            difference += d;
                        }
                    }
                    if (progress > 0 && progress < 1)
                    {
                        assert(difference > .05f);
                    }
                }
            }
        }
    }
    auto reference = ModelRig::Pose(0, false, true);
    SkinMatrices referenceSkin;
    ResourceAssets::Sample(id, &reference, referenceSkin);
    AnimationMatrix referenceMuzzle;
    std::copy_n(referenceSkin.begin() + rig.muzzle * 16, 16, referenceMuzzle.begin());
    referenceMuzzle = AnimationMath::Multiply(referenceMuzzle, rig.bind[size_t(rig.muzzle)]);
    auto q = AnimationMath::Slerp({0, 0, 0, 1}, {0, 0, 0, -1}, .5f);
    assert(std::fabs(q.w - 1) < .00001f); // Antipodal representations must not take a 360-degree detour.
    for (const auto &sample : rig.samples)
    {
        auto weights = AnimationBlendSpace::Evaluate(rig, sample.left, sample.forward);
        float x = 0, y = 0, sum = 0;
        for (size_t i = 0; i < 3; ++i)
        {
            assert(weights.weights[i] >= 0);
            sum += weights.weights[i];
            x += rig.samples[weights.samples[i]].left * weights.weights[i];
            y += rig.samples[weights.samples[i]].forward * weights.weights[i];
        }
        assert(std::fabs(sum - 1) < .00001f && std::hypot(x - sample.left, y - sample.forward) < .0001f);
    }
    for (int angle = 0; angle < 32; ++angle)
    {
        float a = angle * 6.2831853f / 32;
        for (float speed : {0.f, .45f, 1.2f, 2.f, 7.f})
        {
            auto weights = AnimationBlendSpace::Evaluate(rig, std::cos(a) * speed, std::sin(a) * speed);
            assert(std::fabs(weights.weights[0] + weights.weights[1] + weights.weights[2] - 1) < .0001f);
            auto pose = ModelRig::Pose(0, true, true);
            pose.blended = true;
            pose.aimWeight = 1;
            pose.locomotionPhase = .37f;
            pose.moveLeft = std::cos(a) * speed;
            pose.moveForward = std::sin(a) * speed;
            SkinMatrices palette, adjacent;
            ResourceAssets::Sample(id, &pose, palette);
            AnimationMatrix muzzle;
            std::copy_n(palette.begin() + rig.muzzle * 16, 16, muzzle.begin());
            muzzle = AnimationMath::Multiply(muzzle, rig.bind[size_t(rig.muzzle)]);
            for (size_t c = 0; c < 3; ++c)
            {
                for (size_t r = 0; r < 3; ++r)
                {
                    assert(std::fabs(muzzle[c * 4 + r] - referenceMuzzle[c * 4 + r]) < .001f);
                }
            }
            pose.locomotionPhase += .0001f;
            ResourceAssets::Sample(id, &pose, adjacent);
            for (const auto &sole : rig.soles)
            {
                const float *m = palette.data() + sole.bone * 16;
                float height =
                    m[2] * sole.position.x + m[6] * sole.position.y + m[10] * sole.position.z + m[14];
                assert(height >= -.0001f);
            }
            for (unsigned j = 0; j < mesh.boneCount; ++j)
            {
                for (unsigned c = 0; c < 3; ++c)
                {
                    const float *m = palette.data() + j * 16 + c * 4;
                    assert(std::fabs(m[0] * m[0] + m[1] * m[1] + m[2] * m[2] - 1) < .003f);
                }
                for (unsigned k = 0; k < 16; ++k)
                {
                    assert(std::fabs(palette[j * 16 + k] - adjacent[j * 16 + k]) < .03f);
                }
            }
        }
    }
    CharacterAnimation state;
    ResourcePoseSampler sampler;
    auto balanced = ModelRig::Pose(1, true, true);
    balanced.blended = true;
    balanced.aimWeight = 0;
    SkinMatrices beforeLean, afterLean, directLean;
    sampler.Sample(id, balanced, beforeLean);
    balanced.motionForwardLean = .07f;
    balanced.motionSideLean = -.04f;
    sampler.Sample(id, balanced, afterLean);
    ResourceAssets::Sample(id, &balanced, directLean);
    assert(afterLean == directLean && beforeLean != afterLean);
    for (size_t bone = 0; bone < mesh.boneCount; ++bone)
    {
        if (bone < 2 || bone >= 17)
        {
            for (size_t c = 0; c < 16; ++c)
            {
                assert(std::fabs(beforeLean[bone * 16 + c] - afterLean[bone * 16 + c]) < .0001f);
            }
        }
    }
    auto front = ModelRig::Pose(0, true, true);
    front.blended = true;
    front.aimWeight = 1;
    front.moveForward = 1.2f;
    front.locomotionPhase = .21f;
    auto back = front;
    back.moveForward = -1.2f;
    SkinMatrices forwardBones, backBones;
    ResourceAssets::Sample(id, &front, forwardBones);
    ResourceAssets::Sample(id, &back, backBones);
    float lowerDifference = 0;
    for (size_t j = 17 * 16; j < 23 * 16; ++j)
    {
        lowerDifference += (std::fabs(forwardBones[j] - backBones[j]));
    }
    assert(lowerDifference > .05f); // Real backward leg motion, not an actor rotation or a renamed clip.
    for (int frame = 0; frame < 60; ++frame)
    {
        state.Update(1.f / 60, {-.6f, 0, 0}, 0, true, false);
    }
    auto pose = ModelRig::Pose(0, true, true);
    state.Apply(pose);
    assert(pose.moveForward < -.9f && std::fabs(pose.moveLeft) < .0001f && pose.aimWeight > .99f);
    auto weights = AnimationBlendSpace::Evaluate(rig, pose.moveLeft, pose.moveForward);
    for (size_t i = 0; i < 3; ++i)
    {
        if (weights.weights[i] > .001f)
        {
            assert(rig.samples[weights.samples[i]].clip.find("Back") != std::string::npos);
        }
    }
    float phase = state.Phase();
    for (int frame = 0; frame < 60; ++frame)
    {
        state.Update(1.f / 60, {}, 0, false, false);
    }
    assert(state.Phase() == phase && state.AimWeight() < .001f);
    state.Fire();
    state.Apply(pose);
    assert(pose.fireSeconds > 0);
    state.Update(.05f, {}, 0, false, true);
    state.Apply(pose);
    assert(pose.fireSeconds == 0 && pose.aimWeight == 0);
}
void TestCityAndTravel()
{
    Game::Get().Reset();
    auto &world = Game::Get().GetState();
    assert(world.buildings.size() >= 15);
    bool observatory = false;
    for (const auto &b : world.buildings)
    {
        assert(!CityLayout::OverlapsRoad(b));
        observatory = observatory || b.type == BuildingType::Observatory;
    }
    assert(observatory);
    const auto &library = ModelLibrary::Get();
    const auto &network = RoadNetwork::Get();
    for (const auto &lane : network.lanes)
    {
        Vector2 p = {(lane.start.x + lane.end.x) * .5f, (lane.start.y + lane.end.y) * .5f};
        Transform3D transform;
        transform.yaw = std::atan2(lane.direction.y, lane.direction.x);
        auto nose = transform.Apply({1, 0, 0});
        assert(nose.x * lane.direction.x + nose.y * lane.direction.y > .999f);
        for (size_t car = 0; car < 4; ++car)
        {
            const auto &model = ResourceAssets::Get(library.vehicles[car].body.resourceId);
            for (size_t j = 0; j < model.packedVertices.size(); j += 3)
            {
                const auto &vertex = model.packedVertices[j];
                auto v = transform.Apply({vertex.x, vertex.y, vertex.z});
                float x = p.x + v.x, y = p.y + v.y;
                for (const auto &b : world.buildings)
                {
                    assert(!(x > b.x && x < b.x + b.width && y > b.y && y < b.y + b.depth));
                }
            }
        }
    }
    world.isInsideHome = false;
    world.bikePosition = {80, 0};
    world.bikeYaw = 0;
    Overworld::ToggleBike(world);
    assert(world.isBikeMounted);
    world.pressedKeys['w'] = true;
    for (int i = 0; i < 80; ++i)
    {
        Overworld::UpdateBike(world, .025f);
    }
    assert(world.bikeSpeed > 7 && world.bikeSpeed <= Overworld::kBikeCruiseSpeed &&
           world.playerPosition.x > 90);
    world.pressedKeys['w'] = false;
    for (int i = 0; i < 30; ++i)
    {
        Overworld::UpdateBike(world, .025f);
    }
    Overworld::ToggleBike(world);
    assert(!world.isBikeMounted && world.bikeSpeed == 0);
    game::GameLevels::Reset();
}

void TestScaleGenderAndDistrict()
{
    const auto &library = ModelLibrary::Get();
    for (const auto &building : library.buildings)
    {
        const auto &resource = ResourceAssets::Get(building.resourceId);
        assert(resource.minimum.x >= -.0001f && resource.minimum.y >= -.0001f);
        assert(resource.maximum.x <= 1.0001f && resource.maximum.y <= 1.0001f);
        assert(resource.physicalSize.x > 1 && resource.physicalSize.y > 1);
    }
    assert(library.bed.resourceId && library.console.resourceId && library.mineGround.resourceId);
    // Traffic now follows connected lanes; it has no wrapping render-time position function.
    assert(RoadNetwork::Get().lanes.size() > 100);
    assert(Overworld::Traffic().Vehicles().empty());
}

void TestScrolling()
{
    assert(RenderStyle::Shade(.1f, true) == RenderStyle::Shade(.2f, true));
    assert(RenderStyle::Shade(.3f, true) != RenderStyle::Shade(.9f, true));
    assert(RenderStyle::Shade(.3f, false) != RenderStyle::Shade(.4f, false));
}

struct OffscreenContext
{
    // A hidden own-DC surface lets the installed driver expose its real OpenGL
    // capabilities, including the same FBO depth attachment used by the game.
    HWND window = nullptr;
    HDC dc = nullptr;
    HGLRC context = nullptr;
    OffscreenContext()
    {
        if (useGlfwContext)
        {
            assert(platform::Initialize("GLFW rendering checks", kCanvasWidth, kCanvasHeight, false));
            // Permit hidden captures larger than the desktop's default tracking
            // limits; the test also validates 1920x1080 and 2560x1440 clients.
            glfwSetWindowSizeLimits(platform::Window(), GLFW_DONT_CARE, GLFW_DONT_CARE, 4096, 4096);
            return;
        }
        WNDCLASSW type = {};
        type.style = CS_OWNDC;
        type.lpfnWndProc = DefWindowProcW;
        type.hInstance = GetModuleHandleW(nullptr);
        type.lpszClassName = L"GameRenderChecks";
        assert(RegisterClassW(&type));
        window = CreateWindowExW(0, type.lpszClassName, L"", WS_POPUP, 0, 0, kCanvasWidth, kCanvasHeight,
                                 nullptr, nullptr, type.hInstance, nullptr);
        assert(window);
        dc = GetDC(window);
        PIXELFORMATDESCRIPTOR format = {};
        format.nSize = sizeof(format);
        format.nVersion = 1;
        format.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
        format.iPixelType = PFD_TYPE_RGBA;
        format.cColorBits = 32;
        format.cDepthBits = 24;
        int index = ChoosePixelFormat(dc, &format);
        assert(index && SetPixelFormat(dc, index, &format));
        context = wglCreateContext(dc);
        assert(context && wglMakeCurrent(dc, context));
        assert(glewInit() == GLEW_OK);
        while (glGetError() != GL_NO_ERROR)
        {
        }
        GLint bits = 0;
        glGetIntegerv(GL_DEPTH_BITS, &bits);
        assert(bits > 0);
        std::cout << "Offscreen renderer: " << glGetString(GL_RENDERER) << "; depth bits: " << bits
                  << std::endl;
    }
    ~OffscreenContext()
    {
        if (useGlfwContext)
        {
            platform::Shutdown();
            return;
        }
        wglMakeCurrent(nullptr, nullptr);
        wglDeleteContext(context);
        ReleaseDC(window, dc);
        DestroyWindow(window);
        UnregisterClassW(L"GameRenderChecks", GetModuleHandleW(nullptr));
    }
};

void Begin()
{
    renderqueue::BeginFrame();
    GameRenderer::Get().Backend().BeginScene(kCanvasWidth, kCanvasHeight);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glOrtho(0, kCanvasWidth, kCanvasHeight, 0, -65536, 65536);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
}
std::vector<unsigned char> Pixels(int width = kCanvasWidth, int height = kCanvasHeight)
{
    renderqueue::Flush();
    GameRenderer::Get().Backend().ResolveScene();
    glFinish();
    assert(glGetError() == GL_NO_ERROR);
    std::vector<unsigned char> pixels(size_t(width) * height * 4);
    glReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
    assert(glGetError() == GL_NO_ERROR);
    return pixels;
}
void Save(const std::filesystem::path &path, int width = kCanvasWidth, int height = kCanvasHeight)
{
    auto pixels = Pixels(width, height);
    for (size_t i = 0; i < pixels.size(); i += 4)
    {
        std::swap(pixels[i], pixels[i + 2]);
    }
    BITMAPFILEHEADER header = {};
    header.bfType = 0x4d42;
    header.bfOffBits = sizeof(header) + sizeof(BITMAPINFOHEADER);
    header.bfSize = header.bfOffBits + DWORD(pixels.size());
    BITMAPINFOHEADER info = {};
    info.biSize = sizeof(info);
    info.biWidth = width;
    info.biHeight = height;
    info.biPlanes = 1;
    info.biBitCount = 32;
    std::ofstream output(path, std::ios::binary);
    output.write(reinterpret_cast<char *>(&header), sizeof(header));
    output.write(reinterpret_cast<char *>(&info), sizeof(info));
    output.write(reinterpret_cast<char *>(pixels.data()), pixels.size());
    assert(output.good());
}
void TestBatchReuse()
{
    auto &renderer = GameRenderer::Get().Backend();
    auto draw = [&](int count, float tint) {
        Begin();
        renderer.BeginModels();
        Palette palette;
        palette.body = {tint, .5f, .7f, 1};
        for (int i = 0; i < count; ++i)
        {
            Drawing::DrawModel3D(ModelLibrary::Get().box, {640.f + i * 20, 400}, {1, 1, 1}, {}, 0, palette);
        }
        renderer.EndModels();
        assert(renderer.GetFrameStatistics().objects == unsigned(count));
        return Pixels();
    };
    auto baseline = draw(1, .3f);
    draw(64, .7f);
    assert(draw(1, .3f) == baseline); // Reused slots must not retain previous instances or palettes.
    draw(0, .2f);
    assert(draw(1, .3f) == baseline);
}

void TestR4PbrAndSkinSharing(const std::filesystem::path *output = nullptr)
{
    auto &renderer = GameRenderer::Get().Backend();
    const auto &budget = renderer.GetPbrTextureBudget();
    assert(budget.pilotLayers == 5);
    assert(budget.detailLayers == 14);
    assert(ResourceAssets::MaterialTextures().layers > 0);
    assert(budget.immutableStorage);
    assert(budget.residentBytes > 0 && budget.residentBytes <= budget.budgetBytes);
    assert(budget.anisotropy >= 1.f);

    // Character body + hair must share one skin matrix SSBO slot via DrawPerson.
    Game::Get().Reset();
    auto &world = Game::Get().GetState();
    world.cameraPosition = {0.f, 0.f};
    Begin();
    renderer.BeginModels();
    Drawing::DrawPerson({0.f, 0.f}, {.3f, .5f, .7f}, false, CharacterType::Engineer, true, 0.f, Gender::Male,
                        HairStyle::SidePart);
    renderer.EndModels();
    const auto stats = renderer.GetFrameStatistics();
    assert(stats.objects >= 2);
    assert(stats.skinSlotReuses >= 1);
    assert(glGetError() == GL_NO_ERROR);

    // Explicit visibilityMask + sharedSkinSlot passthrough must also execute cleanly without GL errors.
    Begin();
    renderer.BeginModels();
    int sharedSlot = -1;
    const auto &body = ModelLibrary::Character(CharacterType::Explorer, Gender::Female);
    const auto &hair = ModelLibrary::Hair(HairStyle::SidePart);
    CharacterPose pose = ModelRig::Pose(1.2f, true, false);
    Transform3D t;
    Drawing::DrawModel3D(body, {560.f, 400.f}, {1, 1, 1}, t, 0, {}, &pose, 0.f, 0.f, &sharedSlot, 0x7);
    assert(sharedSlot >= 0);
    const int beforeReuse = sharedSlot;
    Drawing::DrawModel3D(hair, {560.f, 400.f}, {1, 1, 1}, t, 0, {}, &pose, 0.f, 0.f, &sharedSlot, 0x0);
    assert(sharedSlot == beforeReuse);
    renderer.EndModels();
    assert(renderer.GetFrameStatistics().skinSlotReuses >= 1);
    assert(glGetError() == GL_NO_ERROR);

    // UI previews can request full detail independently of the current world zoom.
    Begin();
    const float zoomBeforePreview = WorldCamera::zoom;
    WorldCamera::zoom = .25f;
    renderer.BeginModels();
    Drawing::DrawModel3D(body, {360.f, 400.f}, {1, 1, 1}, t, 0, {}, &pose);
    Drawing::DrawModel3D(body, {760.f, 400.f}, {1, 1, 1}, t, 0, {}, &pose, 0.f, 0.f, nullptr, 0, true);
    renderer.EndModels();
    WorldCamera::zoom = zoomBeforePreview;
    const auto &previewMesh = ResourceAssets::Get(body.resourceId);
    const auto previewStats = renderer.GetFrameStatistics();
    assert(previewStats.lod1Instances == 0 && previewStats.lod2Instances == 1);
    assert(previewStats.triangles == previewMesh.TriangleCount() + previewMesh.TriangleCount(LodLevel::Lod2));

    // CQ-11 Mixamo 3-tier modular 4-part character render + skinSlot sharing + rigid socket attachment + visual capture.
    const Model *coat = ModelLibrary::ModularPart("modular/outfit/Field_Medic_Coat");
    const Model *pants = ModelLibrary::ModularPart("modular/outfit/Field_Medic_Cargo_Pants");
    const Model *boots = ModelLibrary::ModularPart("modular/outfit/Field_Medic_Boots");
    const Model *bunHair = ModelLibrary::ModularPart("modular/part/Field_Medic_Bun_Hair");
    assert(coat && coat->resourceId);
    assert(pants && pants->resourceId);
    assert(boots && boots->resourceId);
    assert(bunHair && bunHair->resourceId);
    assert(ModelLibrary::ModularPart("modular/nonexistent_part") == nullptr);
    ModularCharacter modular;
    modular.outfits = {coat, pants, boots};
    ModularAttachment hairAtt;
    hairAtt.model = bunHair;
    hairAtt.skinned = true;
    modular.attachments.push_back(hairAtt);
    ModularAttachment backKit;
    backKit.model = &ModelLibrary::Get().recoveryKit;
    backKit.socket = RigSocket::Back;
    backKit.skinned = false;
    backKit.localOffset = {-.12f, 0.f, 0.f};
    backKit.localScale = {.85f, .85f, .85f};
    modular.attachments.push_back(backKit);

    Begin();
    renderer.BeginModels();
    Drawing::DrawModularCharacter(modular, {0.f, 0.f}, .78539816f, pose);
    renderer.EndModels();
    const auto modStats = renderer.GetFrameStatistics();
    assert(modStats.objects >= 5);
    assert(modStats.skinSlotReuses >= 3); // All 4 skinned Mixamo parts (coat/pants/boots/hair) share one SSBO skinSlot.
    assert(glGetError() == GL_NO_ERROR);

    // R5 Lighting check: dynamic 3D point light physically illuminates nearby meshes + F7 continuous/cel PBR both pass.
    auto renderCoatWithLight = [&](bool withPointLight, bool continuousPbr) {
        auto savedStyle = renderer.GetStyle();
        auto st = savedStyle;
        st.cartoon = !continuousPbr;
        renderer.SetStyle(st);
        renderer.SetLighting(rendering::SceneLighting{});
        Begin();
        if (withPointLight)
        {
            renderer.AddPointLight({640.f, 440.f, 1.2f, 8.0f, 1.f, .62f, .22f, 2.4f});
        }
        renderer.BeginModels();
        CharacterPose restPose{};
        Transform3D rot;
        rot.yaw = .78539816f;
        const float s = WorldScale::characterScale * 3.2f;
        Drawing::DrawModel3D(*coat, {640.f, 520.f}, {s, s, s}, rot, 0.f, {}, &restPose);
        renderer.EndModels();
        const auto litStats = renderer.GetFrameStatistics();
        assert(withPointLight ? (litStats.pointLights >= 1) : (litStats.pointLights == 0));
        assert(glGetError() == GL_NO_ERROR);
        auto px = Pixels();
        renderer.SetStyle(savedStyle);
        return px;
    };
    const auto coatBase = renderCoatWithLight(false, false);
    const auto coatLit = renderCoatWithLight(true, false);
    const auto coatCont = renderCoatWithLight(false, true);
    assert(coatLit != coatBase);  // Dynamic 3D point light must visibly illuminate the 3D surface.
    assert(coatCont != coatBase); // Stylized PBR cel (F7 on) and continuous GGX PBR (F7 off) must differ.

    if (output)
    {
        // 1) Full 4-part Field Medic assembly turnaround (Hair + Coat + Cargo Pants + Boots) vs legacy Female Medic
        // (1.80 m height reference) on a neutral studio backdrop under R5 GGX PBR + hemisphere IBL + 3D rim lights.
        renderer.SetLighting(rendering::SceneLighting{});
        Begin();
        glClearColor(0.16f, 0.19f, 0.24f, 1.f);
        glClear(GL_COLOR_BUFFER_BIT);
        renderer.AddPointLight({500.f, 540.f, 1.4f, 7.0f, 1.f, .74f, .40f, 1.35f});
        renderer.AddPointLight({1080.f, 540.f, 1.4f, 7.0f, .34f, .86f, 1.f, 1.35f});
        renderer.BeginModels();
        CharacterPose restPose{};
        const float s = WorldScale::characterScale * 4.2f;
        Transform3D refRot;
        refRot.yaw = .78539816f;
        Palette medPal;
        medPal.body = {.82f, .86f, .88f, 1.f};
        Drawing::DrawModel3D(ModelLibrary::Character(CharacterType::Medic, Gender::Female), {190.f, 640.f},
                             {s, s, s}, refRot, 0.f, medPal, &restPose);
        const float yaws[3] = {.78539816f, 2.3561945f, -2.3561945f};
        const float xs[3] = {490.f, 790.f, 1080.f};
        for (int i = 0; i < 3; ++i)
        {
            Transform3D rot;
            rot.yaw = yaws[i];
            int slot = -1;
            Drawing::DrawModel3D(*coat, {xs[i], 640.f}, {s, s, s}, rot, 0.f, {}, &restPose, 0.f, 0.f, &slot);
            Drawing::DrawModel3D(*pants, {xs[i], 640.f}, {s, s, s}, rot, 0.f, {}, &restPose, 0.f, 0.f, &slot);
            Drawing::DrawModel3D(*boots, {xs[i], 640.f}, {s, s, s}, rot, 0.f, {}, &restPose, 0.f, 0.f, &slot);
            Drawing::DrawModel3D(*bunHair, {xs[i], 640.f}, {s, s, s}, rot, 0.f, {}, &restPose, 0.f, 0.f, &slot);
            if (i == 2)
            {
                const auto back = ResourceAssets::Socket(coat->resourceId, restPose, RigSocket::Back);
                Transform3D packRot = rot;
                packRot.position = rot.Apply({back.x * s - .34f, back.y * s, back.z * s});
                Drawing::DrawModel3D(ModelLibrary::Get().recoveryKit, {xs[i], 640.f}, {2.8f, 2.8f, 2.8f}, packRot,
                                     2.f, {});
            }
        }
        renderer.EndModels();
        renderer.EndScene(0.f);
        assert(glGetError() == GL_NO_ERROR);
        Save(*output / "cq11-field-medic-assembly.bmp");

        // 2) Ultra close-up (5.8x scale) Front + Rear in Continuous GGX PBR mode (F7 off) for seam & material audit.
        const auto savedStyle = renderer.GetStyle();
        auto pbrStyle = savedStyle;
        pbrStyle.cartoon = false;
        renderer.SetStyle(pbrStyle);
        renderer.SetLighting(rendering::SceneLighting{});
        Begin();
        glClearColor(0.15f, 0.18f, 0.23f, 1.f);
        glClear(GL_COLOR_BUFFER_BIT);
        renderer.AddPointLight({360.f, 520.f, 1.4f, 8.0f, 1.f, .76f, .44f, 1.45f});
        renderer.AddPointLight({920.f, 520.f, 1.4f, 8.0f, .36f, .86f, 1.f, 1.45f});
        renderer.BeginModels();
        const float bigS = WorldScale::characterScale * 5.8f;
        const float closeYaws[2] = {.78539816f, -2.3561945f};
        const float closeXs[2] = {420.f, 860.f};
        for (int i = 0; i < 2; ++i)
        {
            Transform3D rot;
            rot.yaw = closeYaws[i];
            int slot = -1;
            Drawing::DrawModel3D(*coat, {closeXs[i], 700.f}, {bigS, bigS, bigS}, rot, 0.f, {}, &restPose, 0.f, 0.f,
                                 &slot);
            Drawing::DrawModel3D(*pants, {closeXs[i], 700.f}, {bigS, bigS, bigS}, rot, 0.f, {}, &restPose, 0.f, 0.f,
                                 &slot);
            Drawing::DrawModel3D(*boots, {closeXs[i], 700.f}, {bigS, bigS, bigS}, rot, 0.f, {}, &restPose, 0.f, 0.f,
                                 &slot);
            Drawing::DrawModel3D(*bunHair, {closeXs[i], 700.f}, {bigS, bigS, bigS}, rot, 0.f, {}, &restPose, 0.f, 0.f,
                                 &slot);
        }
        renderer.EndModels();
        renderer.EndScene(0.f);
        renderer.SetStyle(savedStyle);
        assert(glGetError() == GL_NO_ERROR);
        Save(*output / "cq11-field-medic-closeup-pbr.bmp");

        // 3) Live Home Interior (5 real R5 3D point lights) with the assembled 4-part Field Medic at 1:1 gameplay scale.
        Game::Get().Reset();
        auto &w = Game::Get().GetState();
        w.isInsideHome = true;
        w.playerPosition = w.cameraPosition = {0.f, 0.f};
        Begin();
        game::SceneManager::Get(game::SceneKind::Interior).Draw();
        {
            renderqueue::Flush();
            const auto first = WorldCamera::FromViewport({0, 0}),
                       last = WorldCamera::FromViewport({float(kCanvasWidth), float(kCanvasHeight)});
            glMatrixMode(GL_PROJECTION);
            glPushMatrix();
            glLoadIdentity();
            glOrtho(first.x, last.x, last.y, first.y, -65536, 65536);
            glMatrixMode(GL_MODELVIEW);
            renderer.BeginModels();
            ModularCharacter ingameMedic;
            ingameMedic.outfits = {coat, pants, boots};
            ingameMedic.attachments.push_back(hairAtt);
            Drawing::DrawModularCharacter(ingameMedic, {-1.2f, 0.4f}, .78539816f, restPose);
            Drawing::DrawModularCharacter(ingameMedic, {1.3f, -0.3f}, -2.3561945f, restPose);
            renderer.EndModels();
            renderqueue::Flush();
            glMatrixMode(GL_PROJECTION);
            glPopMatrix();
            glMatrixMode(GL_MODELVIEW);
        }
        renderer.EndScene(0.f);
        assert(glGetError() == GL_NO_ERROR);
        Save(*output / "r5-interior.bmp");

        w.isInsideHome = false;
        w.playerPosition = w.cameraPosition = kLiaPosition;
        Begin();
        game::SceneManager::Get(game::SceneKind::Background).Draw();
        renderqueue::Flush();
        glDepthMask(GL_TRUE);
        glClear(GL_DEPTH_BUFFER_BIT);
        game::SceneManager::Get(game::SceneKind::Exterior).Draw();
        renderer.EndScene(0.f);
        assert(glGetError() == GL_NO_ERROR);
        Save(*output / "r5-city.bmp");

        // 4) Max camera zoom (+/- up to 4.75x: character fills ~1/3 screen height, LOD0 detail verified).
        WorldCamera::SetZoom(WorldCamera::kMaxZoom, true);
        assert(std::fabs(WorldCamera::zoom - WorldCamera::kMaxZoom) < 0.01f);
        w.isInsideHome = false;
        w.playerPosition = w.cameraPosition = kLiaPosition;
        Begin();
        game::SceneManager::Get(game::SceneKind::Background).Draw();
        renderqueue::Flush();
        glDepthMask(GL_TRUE);
        glClear(GL_DEPTH_BUFFER_BIT);
        game::SceneManager::Get(game::SceneKind::Exterior).Draw();
        renderer.EndScene(0.f);
        assert(glGetError() == GL_NO_ERROR);
        Save(*output / "feat-zoom-max.bmp");
        WorldCamera::Reset();

        // 5) Facility NPC 1st-person left upper-body close-up + right-side service list UI (16:9 widescreen).
        Game::Get().Reset();
        w.viewportWidth = 1280;
        w.viewportHeight = 720;
        w.surfaceExploration = true;
        w.facilityInterior.kind = UrbanFacilityKind::Market;
        w.facilityInterior.regionId = "halo_07";
        w.facilityInterior.regionName = "헤일로";
        w.facilityInterior.label = "상점 · 보급소";
        w.playerPosition = {-.2f, -.9f};
        assert(Game::Get().FindNearbyInteraction() == InteractionTarget::FacilityNpc);
        Game::Get().InteractWithNearbyTarget();
        assert(w.ui.screen == UiScreen::FacilityShop);
        assert(Game::Get().FacilityServices().size() == 3);
        const float shopAnim0 = w.animationTimeSeconds;
        for (int step = 0; step < 6; ++step)
        {
            Game::Get().Update(0.05f);
        }
        assert(w.animationTimeSeconds > shopAnim0 + 0.25f);
        glViewport(0, 0, kCanvasWidth, kCanvasHeight);
        glClearColor(0.f, 0.f, 0.f, 1.f);
        glClear(GL_COLOR_BUFFER_BIT);
        renderer.BeginScene(1280, 720);
        glMatrixMode(GL_PROJECTION);
        glLoadIdentity();
        glOrtho(0, WorldCamera::LogicalWidth(), kCanvasHeight, 0, -65536, 65536);
        glMatrixMode(GL_MODELVIEW);
        glLoadIdentity();
        game::SceneManager::Get(game::SceneKind::FacilityInterior).Draw();
        renderer.EndScene(0.f);
        Hud::Render();
        assert(glGetError() == GL_NO_ERROR);
        Save(*output / "feat-facility-npc-fp.bmp");

        // 6) Options menu showing 4K resolution selector & fullscreen toggle at 16:9 widescreen.
        Hud::OpenMenu(UiScreen::Options);
        w.displayPreferences.resolutionIndex = 4; // 3840x2160 (4K UHD)
        w.displayPreferences.fullscreen = true;
        glViewport(0, 0, kCanvasWidth, kCanvasHeight);
        glClearColor(0.f, 0.f, 0.f, 1.f);
        glClear(GL_COLOR_BUFFER_BIT);
        renderer.BeginScene(1280, 720);
        glMatrixMode(GL_PROJECTION);
        glLoadIdentity();
        glOrtho(0, WorldCamera::LogicalWidth(), kCanvasHeight, 0, -65536, 65536);
        glMatrixMode(GL_MODELVIEW);
        glLoadIdentity();
        renderer.EndScene(0.f);
        Hud::Render();
        assert(glGetError() == GL_NO_ERROR);
        Save(*output / "feat-options-4k.bmp");
        w.displayPreferences = {};

        // 7) 16:9 Exterior HUD anchoring + non-blocking passerby NPC face-to-face dialogue check.
        Game::Get().Reset();
        w.viewportWidth = 1280;
        w.viewportHeight = 720;
        w.isInsideHome = false;
        w.playerPosition = w.cameraPosition = kLiaPosition;
        if (!w.residents.empty())
        {
            w.residents[0].position = {w.playerPosition.x + 1.1f, w.playerPosition.y + 0.2f};
            w.residents[0].facing.yaw = 0.f;
            w.residents[0].activity = ResidentActivity::Walking;
            if (Game::Get().FindNearbyInteraction() == InteractionTarget::Resident)
            {
                Game::Get().InteractWithNearbyTarget();
                assert(Dialogue::Active() && !Dialogue::LocksWorld());
                for (int step = 0; step < 5; ++step)
                {
                    Game::Get().Update(0.05f);
                }
                assert(w.residents[0].activity == ResidentActivity::Talking);
            }
        }
        glViewport(0, 0, kCanvasWidth, kCanvasHeight);
        glClearColor(0.f, 0.f, 0.f, 1.f);
        glClear(GL_COLOR_BUFFER_BIT);
        renderer.BeginScene(1280, 720);
        glMatrixMode(GL_PROJECTION);
        glLoadIdentity();
        glOrtho(0, WorldCamera::LogicalWidth(), kCanvasHeight, 0, -65536, 65536);
        glMatrixMode(GL_MODELVIEW);
        glLoadIdentity();
        game::SceneManager::Get(game::SceneKind::Background).Draw();
        renderqueue::Flush();
        glDepthMask(GL_TRUE);
        glClear(GL_DEPTH_BUFFER_BIT);
        game::SceneManager::Get(game::SceneKind::Exterior).Draw();
        renderer.EndScene(0.f);
        Hud::Render();
        assert(glGetError() == GL_NO_ERROR);
        Save(*output / "feat-widescreen-hud-chat.bmp");
        w.viewportWidth = kCanvasWidth;
        w.viewportHeight = kCanvasHeight;

        // 8) Aircraft top-view projection + high-altitude ground blur/haze + sparse wind effect check.
        Game::Get().Reset();
        WorldCamera::topViewBlend = 1.f;
        assert(WorldCamera::IsoYScale() > 30.f && WorldCamera::IsoZScale() < 20.f);
        w.isInsideHome = false;
        w.playerPosition = w.cameraPosition = kLiaPosition;
        Begin();
        renderer.SetAltitudeEffects(0.75f, 0.499f);
        game::SceneManager::Get(game::SceneKind::Background).Draw();
        renderqueue::Flush();
        glDepthMask(GL_TRUE);
        glClear(GL_DEPTH_BUFFER_BIT);
        game::SceneManager::Get(game::SceneKind::Exterior).Draw();
        renderer.EndScene(0.f);
        assert(glGetError() == GL_NO_ERROR);
        Save(*output / "feat-topview-blur.bmp");

        // 9) Chapter 1 Arc GPU verification: Act 2 Waterway & Act 4 Gate Core scenes.
        Game::Get().EnterTestStage(TestStage::ActTwoWaterway);
        w.viewportWidth = 1280;
        w.viewportHeight = 720;
        glViewport(0, 0, kCanvasWidth, kCanvasHeight);
        glClearColor(0.f, 0.f, 0.f, 1.f);
        glClear(GL_COLOR_BUFFER_BIT);
        renderer.BeginScene(1280, 720);
        glMatrixMode(GL_PROJECTION);
        glLoadIdentity();
        glOrtho(0, WorldCamera::LogicalWidth(), kCanvasHeight, 0, -65536, 65536);
        glMatrixMode(GL_MODELVIEW);
        glLoadIdentity();
        game::SceneManager::Get(game::SceneKind::StoryOperation).Draw();
        renderer.EndScene(0.f);
        Hud::Render();
        assert(glGetError() == GL_NO_ERROR);
        Save(*output / "story-act2-waterway.bmp");

        Game::Get().EnterTestStage(TestStage::ActFourGateCore);
        w.viewportWidth = 1280;
        w.viewportHeight = 720;
        glViewport(0, 0, kCanvasWidth, kCanvasHeight);
        glClearColor(0.f, 0.f, 0.f, 1.f);
        glClear(GL_COLOR_BUFFER_BIT);
        renderer.BeginScene(1280, 720);
        glMatrixMode(GL_PROJECTION);
        glLoadIdentity();
        glOrtho(0, WorldCamera::LogicalWidth(), kCanvasHeight, 0, -65536, 65536);
        glMatrixMode(GL_MODELVIEW);
        glLoadIdentity();
        game::SceneManager::Get(game::SceneKind::StoryOperation).Draw();
        renderer.EndScene(0.f);
        Hud::Render();
        assert(glGetError() == GL_NO_ERROR);
        Save(*output / "story-act4-gatecore.bmp");

        // 10) Open-World 4-Stage Random Encounter GPU capture (ConvoyAmbush active combat + live HUD card).
        Game::Get().Reset();
        w.isInsideHome = false;
        w.viewportWidth = 1280;
        w.viewportHeight = 720;
        auto &we = encounters::WorldEncounters::Get();
        we.PopulateForCurrentWorld();
        if (!we.State().live.empty())
        {
            auto &enc = we.State().live[0];
            w.playerPosition = w.cameraPosition = enc.legacyAnchor;
            we.Update(0.05f);
            enc.phase = encounters::Phase::Stage1;
            we.State().activeEncounterId = enc.id;
            for (auto &e : enc.enemies)
            {
                if (e.wave == 1)
                {
                    e.active = true;
                }
            }
        }
        glViewport(0, 0, kCanvasWidth, kCanvasHeight);
        glClearColor(0.f, 0.f, 0.f, 1.f);
        glClear(GL_COLOR_BUFFER_BIT);
        renderer.BeginScene(1280, 720);
        glMatrixMode(GL_PROJECTION);
        glLoadIdentity();
        glOrtho(0, WorldCamera::LogicalWidth(), kCanvasHeight, 0, -65536, 65536);
        glMatrixMode(GL_MODELVIEW);
        glLoadIdentity();
        game::SceneManager::Get(game::SceneKind::Background).Draw();
        renderqueue::Flush();
        glDepthMask(GL_TRUE);
        glClear(GL_DEPTH_BUFFER_BIT);
        game::SceneManager::Get(game::SceneKind::Exterior).Draw();
        renderer.EndScene(0.f);
        Hud::Render();
        assert(glGetError() == GL_NO_ERROR);
        Save(*output / "encounter-convoy-ambush.bmp");

        // 11) Open-World Epilogue Halo GPU capture (PlanetScene + Recovery lighting + clinic/workshop/missing-sector).
        Game::Get().EnterTestStage(TestStage::EpilogueRecovery);
        w.viewportWidth = 1280;
        w.viewportHeight = 720;
        Game::Get().Update(0.016f);
        glViewport(0, 0, kCanvasWidth, kCanvasHeight);
        glClearColor(0.f, 0.f, 0.f, 1.f);
        glClear(GL_COLOR_BUFFER_BIT);
        renderer.BeginScene(1280, 720);
        glMatrixMode(GL_PROJECTION);
        glLoadIdentity();
        glOrtho(0, WorldCamera::LogicalWidth(), kCanvasHeight, 0, -65536, 65536);
        glMatrixMode(GL_MODELVIEW);
        glLoadIdentity();
        game::SceneManager::Get(game::SceneKind::Planet).Draw();
        renderer.EndScene(0.f);
        Hud::Render();
        assert(glGetError() == GL_NO_ERROR);
        Save(*output / "openworld-epilogue-halo.bmp");

        // 12) Part 1 GPU capture: Rev 5 Procedural Halo + Genshin-style [N] 3D Glowing Guidance Ribbon.
        Game::Get().EnterTestStage(TestStage::BikeUnlocked);
        w.isBikeMounted = false;
        w.viewportWidth = 1280;
        w.viewportHeight = 720;
        ActivityJournal::TriggerGuidance();
        Game::Get().Update(0.15f);
        glViewport(0, 0, kCanvasWidth, kCanvasHeight);
        glClearColor(0.f, 0.f, 0.f, 1.f);
        glClear(GL_COLOR_BUFFER_BIT);
        renderer.BeginScene(1280, 720);
        glMatrixMode(GL_PROJECTION);
        glLoadIdentity();
        glOrtho(0, WorldCamera::LogicalWidth(), kCanvasHeight, 0, -65536, 65536);
        glMatrixMode(GL_MODELVIEW);
        glLoadIdentity();
        game::SceneManager::Get(game::SceneKind::Planet).Draw();
        renderer.EndScene(0.f);
        Hud::Render();
        assert(glGetError() == GL_NO_ERROR);
        Save(*output / "openworld-halo-rev5-guidance.bmp");

        // 13) Part 2 GPU capture: Live 3D Wardrobe Studio with CQ-11 Mixamo Field Medic 13-part modular player.
        Game::Get().EnterTestStage(TestStage::Prologue);
        w.viewportWidth = 1280;
        w.viewportHeight = 720;
        w.ui.wardrobeYawOffset = -0.35f;
        w.ui.wardrobeAutoRotate = false;
        Hud::OpenMenu(UiScreen::Wardrobe);
        glViewport(0, 0, kCanvasWidth, kCanvasHeight);
        glClearColor(0.f, 0.f, 0.f, 1.f);
        glClear(GL_COLOR_BUFFER_BIT);
        renderer.BeginScene(1280, 720);
        glMatrixMode(GL_PROJECTION);
        glLoadIdentity();
        glOrtho(0, WorldCamera::LogicalWidth(), kCanvasHeight, 0, -65536, 65536);
        glMatrixMode(GL_MODELVIEW);
        glLoadIdentity();
        game::SceneManager::Get(game::SceneKind::Interior).Draw();
        renderer.EndScene(0.f);
        Hud::Render();
        assert(glGetError() == GL_NO_ERROR);
        Save(*output / "part2-wardrobe-3d.bmp");

        // Exercise the actual wardrobe action on a female base outfit at a fixed turntable angle.
        w.playerGender = Gender::Female;
        w.playerHair = HairStyle::Bob;
        const auto drawWardrobe = [&]() {
            Begin();
            game::SceneManager::Get(game::SceneKind::Interior).Draw();
            renderer.EndScene(0.f);
            Hud::Render();
        };
        drawWardrobe();
        const auto shortHair = Pixels();
        Save(*output / "wardrobe-hair-bob.bmp");
        const auto wardrobeControls = Hud::Controls();
        const auto hairControl = std::find_if(wardrobeControls.begin(), wardrobeControls.end(),
                                              [](const auto &c) { return c.action == UiAction::WardrobeHair; });
        assert(hairControl != wardrobeControls.end());
        w.ui.focus = int(hairControl - wardrobeControls.begin());
        assert(Hud::HandleKey(13));
        assert(w.playerHair == HairStyle::Ponytail && w.ui.wardrobePreviewHair);
        drawWardrobe();
        const auto longHair = Pixels();
        Save(*output / "wardrobe-hair-ponytail.bmp");
        unsigned changed = 0;
        for (unsigned y = 185; y < 300; ++y)
        {
            for (unsigned x = 570; x < 710; ++x)
            {
                const size_t i = 4 * ((kCanvasHeight - 1 - y) * kCanvasWidth + x);
                changed += shortHair[i] != longHair[i] || shortHair[i+1] != longHair[i+1] ||
                           shortHair[i+2] != longHair[i+2];
            }
        }
        assert(changed > 100);

        // 14) Part 2 GPU capture: Visual Home Storage with fixed 3/4 centered ColonyV4 3D props inside glass windows.
        Hud::OpenMenu(UiScreen::HomeStorage);
        glViewport(0, 0, kCanvasWidth, kCanvasHeight);
        glClearColor(0.f, 0.f, 0.f, 1.f);
        glClear(GL_COLOR_BUFFER_BIT);
        renderer.BeginScene(1280, 720);
        glMatrixMode(GL_PROJECTION);
        glLoadIdentity();
        glOrtho(0, WorldCamera::LogicalWidth(), kCanvasHeight, 0, -65536, 65536);
        glMatrixMode(GL_MODELVIEW);
        glLoadIdentity();
        game::SceneManager::Get(game::SceneKind::Interior).Draw();
        renderer.EndScene(0.f);
        Hud::Render();
        assert(glGetError() == GL_NO_ERROR);
        Save(*output / "part2-home-storage-cards.bmp");

        // 14B) Visual Home Workbench 4-card 3D showcase UI capture.
        Hud::OpenMenu(UiScreen::HomeWorkbench);
        glViewport(0, 0, kCanvasWidth, kCanvasHeight);
        glClearColor(0.f, 0.f, 0.f, 1.f);
        glClear(GL_COLOR_BUFFER_BIT);
        renderer.BeginScene(1280, 720);
        glMatrixMode(GL_PROJECTION);
        glLoadIdentity();
        glOrtho(0, WorldCamera::LogicalWidth(), kCanvasHeight, 0, -65536, 65536);
        glMatrixMode(GL_MODELVIEW);
        glLoadIdentity();
        game::SceneManager::Get(game::SceneKind::Interior).Draw();
        renderer.EndScene(0.f);
        Hud::Render();
        assert(glGetError() == GL_NO_ERROR);
        Save(*output / "part2-home-workbench-cards.bmp");

        // 15) Part 2 GPU capture: Visual Facility Shop (1st-person live NPC + 3D item cards).
        Hud::CloseMenu();
        w.facilityInterior.kind = UrbanFacilityKind::Market;
        w.facilityInterior.regionId = "halo_07";
        w.facilityInterior.regionName = "헤일로";
        w.facilityInterior.label = "보급 상점";
        w.facilityInterior.facilityId = "halo_market_test";
        Hud::OpenMenu(UiScreen::FacilityShop);
        glViewport(0, 0, kCanvasWidth, kCanvasHeight);
        glClearColor(0.f, 0.f, 0.f, 1.f);
        glClear(GL_COLOR_BUFFER_BIT);
        renderer.BeginScene(1280, 720);
        glMatrixMode(GL_PROJECTION);
        glLoadIdentity();
        glOrtho(0, WorldCamera::LogicalWidth(), kCanvasHeight, 0, -65536, 65536);
        glMatrixMode(GL_MODELVIEW);
        glLoadIdentity();
        game::SceneManager::Get(game::SceneKind::FacilityInterior).Draw();
        renderer.EndScene(0.f);
        Hud::Render();
        assert(glGetError() == GL_NO_ERROR);
        Save(*output / "part2-facility-shop-cards.bmp");

        // 16) Part 2 GPU capture: FieldMinigame SignalTuner dual-waveform oscilloscope overlay.
        Hud::CloseMenu();
        w.facilityInterior.Clear();
        Game::Get().EnterTestStage(TestStage::BikeUnlocked);
        w.viewportWidth = 1280;
        w.viewportHeight = 720;
        FieldMinigame::Begin(FieldMinigameKind::SignalTuner, "운송대 무전기 잔여 교신 동조",
                             "끊긴 무전기에서 흘러나오는 N-0/17 교신 주파수에 파형을 일치시키세요.", 0x5201u,
                             [](const FieldMinigameOutcome &) {});
        glViewport(0, 0, kCanvasWidth, kCanvasHeight);
        glClearColor(0.f, 0.f, 0.f, 1.f);
        glClear(GL_COLOR_BUFFER_BIT);
        renderer.BeginScene(1280, 720);
        glMatrixMode(GL_PROJECTION);
        glLoadIdentity();
        glOrtho(0, WorldCamera::LogicalWidth(), kCanvasHeight, 0, -65536, 65536);
        glMatrixMode(GL_MODELVIEW);
        glLoadIdentity();
        game::SceneManager::Get(game::SceneKind::Planet).Draw();
        renderer.EndScene(0.f);
        Hud::Render();
        assert(glGetError() == GL_NO_ERROR);
        Save(*output / "part2-minigame-tuner.bmp");
        FieldMinigame::Reset();

        // 17) Part 3 GPU capture: GPU-textured 3D Rotating Planet Globe Map (full globe view).
        w.mapVisible = true;
        w.planetMapSurface = true;
        w.mapSpaceMode = false;
        MapHud::HandleMapKey('p');
        glViewport(0, 0, kCanvasWidth, kCanvasHeight);
        glClearColor(0.f, 0.f, 0.f, 1.f);
        glClear(GL_COLOR_BUFFER_BIT);
        renderer.BeginScene(1280, 720);
        glMatrixMode(GL_PROJECTION);
        glLoadIdentity();
        glOrtho(0, WorldCamera::LogicalWidth(), kCanvasHeight, 0, -65536, 65536);
        glMatrixMode(GL_MODELVIEW);
        glLoadIdentity();
        game::SceneManager::Get(game::SceneKind::Planet).Draw();
        renderer.EndScene(0.f);
        Hud::Render();
        assert(glGetError() == GL_NO_ERROR);
        Save(*output / "part3-3d-globe-map.bmp");

        // 18) Part 3 GPU capture: Space / Star System Map view ([G] toggle).
        MapHud::HandleMapKey('g');
        w.mapTargetPlanetId = "orren";
        glViewport(0, 0, kCanvasWidth, kCanvasHeight);
        glClearColor(0.f, 0.f, 0.f, 1.f);
        glClear(GL_COLOR_BUFFER_BIT);
        renderer.BeginScene(1280, 720);
        glMatrixMode(GL_PROJECTION);
        glLoadIdentity();
        glOrtho(0, WorldCamera::LogicalWidth(), kCanvasHeight, 0, -65536, 65536);
        glMatrixMode(GL_MODELVIEW);
        glLoadIdentity();
        game::SceneManager::Get(game::SceneKind::Planet).Draw();
        renderer.EndScene(0.f);
        Hud::Render();
        assert(glGetError() == GL_NO_ERROR);
        Save(*output / "part3-space-system-map.bmp");
        w.mapVisible = false;
        w.mapSpaceMode = false;

        // 19) Frontier sunken 3D collapsed fault gorge + ColonyV4 pillars/wreck + Kain visibility capture.
        Game::Get().EnterTestStage(TestStage::ChapterOne);
        w.viewportWidth = 1280;
        w.viewportHeight = 720;
        if (auto &ch = game::GameLevels::Chapter(); ch.GetState().generated)
        {
            Game::Get().RelocateSurfaceSurvey(ch.Surface().Point({29.5f, 14.2f}));
            Game::Get().WaitForSurfaceLoaded();
            Game::Get().Update(0.15f);
        }
        glViewport(0, 0, kCanvasWidth, kCanvasHeight);
        glClearColor(0.f, 0.f, 0.f, 1.f);
        glClear(GL_COLOR_BUFFER_BIT);
        renderer.BeginScene(1280, 720);
        glMatrixMode(GL_PROJECTION);
        glLoadIdentity();
        glOrtho(0, WorldCamera::LogicalWidth(), kCanvasHeight, 0, -65536, 65536);
        glMatrixMode(GL_MODELVIEW);
        glLoadIdentity();
        game::SceneManager::Get(game::SceneKind::Planet).Draw();
        renderer.EndScene(0.f);
        Hud::Render();
        assert(glGetError() == GL_NO_ERROR);
        Save(*output / "frontier-collapsed-gorge.bmp");

        // 20) Mine HUD non-overlapping scanner + unified left-top status card capture.
        Game::Get().EnterTestStage(TestStage::Mine);
        w.viewportWidth = 1280;
        w.viewportHeight = 720;
        Game::Get().Update(0.05f);
        glViewport(0, 0, kCanvasWidth, kCanvasHeight);
        glClearColor(0.f, 0.f, 0.f, 1.f);
        glClear(GL_COLOR_BUFFER_BIT);
        renderer.BeginScene(1280, 720);
        glMatrixMode(GL_PROJECTION);
        glLoadIdentity();
        glOrtho(0, WorldCamera::LogicalWidth(), kCanvasHeight, 0, -65536, 65536);
        glMatrixMode(GL_MODELVIEW);
        glLoadIdentity();
        game::SceneManager::Get(game::SceneKind::Mine).Draw();
        renderer.EndScene(0.f);
        Hud::Render();
        assert(glGetError() == GL_NO_ERROR);
        Save(*output / "mine-hud-clean.bmp");

        w.viewportWidth = kCanvasWidth;
        w.viewportHeight = kCanvasHeight;
        Game::Get().Reset();
    }

    std::cout << "R4 PBR arrays (pilot=" << budget.pilotLayers << ", detail=" << budget.detailLayers
              << ", vram=" << (double(budget.residentBytes) / (1024.0 * 1024.0)) << " MiB, aniso="
              << budget.anisotropy
              << "x), R5 GGX/IBL/point-lights, skinSlot sharing and CQ-11 Mixamo modular coat checks passed.\n";
}

void TestAntialiasing()
{
    auto &renderer = GameRenderer::Get().Backend();
    renderer.SetStyle({});
    Begin();
    GLint samples = 0;
    glGetIntegerv(GL_SAMPLES, &samples);
    assert(renderer.GetAntialiasingSamples() == 4 && samples == 4 && glIsEnabled(GL_MULTISAMPLE));
    renderer.EndScene(0);
    auto style = renderer.GetStyle();
    style.antialiasing = false;
    renderer.SetStyle(style);
    Begin();
    glGetIntegerv(GL_SAMPLES, &samples);
    assert(samples == 0 && renderer.GetAntialiasingSamples() == 0);
    renderer.EndScene(0);
    renderer.SetStyle({});
}
void TestShadowGroundRebase()
{
    auto &renderer = GameRenderer::Get().Backend();
    auto draw = [&](float originOffset) {
        Begin();
        renderer.BeginModels();
        for (int i = 0; i < 2; ++i)
        {
            // Equivalent screen placement after rebasing, including distinct receiver planes
            // in the same instanced batch. Only the local origin height changes.
            const float ground = originOffset + i * 6.f;
            Transform3D transform;
            transform.position.z = ground;
            Drawing::DrawModel3D(ModelLibrary::Get().box, {480.f + i * 260, 500 + ground * 44}, {2, 2, 3},
                                 transform, -ground * (1296.f / 44), {}, nullptr, ground);
        }
        renderer.EndModels();
        assert(renderer.GetFrameStatistics().instancedDraws > 0 &&
               renderer.GetFrameStatistics().shadowDraws > 0);
        return Pixels();
    };
    const auto reference = draw(0);
    assert(draw(64) == reference);
    assert(draw(-64) == reference);
}
void TestDepth()
{
    auto draw = [](bool reverse) {
        Begin();
        GameRenderer::Get().Backend().BeginModels();
        for (int i = 0; i < 2; ++i)
        {
            int n = reverse ? 1 - i : i;
            Palette color;
            color.body = n ? std::array<float, 4>{.1f, .3f, 1, 1} : std::array<float, 4>{1, .2f, .1f, 1};
            Drawing::DrawModel3D(ModelLibrary::Get().box, {640, 440}, {2, 2, 2}, {}, n ? 300.f : 100.f,
                                 color);
        }
        GameRenderer::Get().Backend().EndModels();
        return Pixels();
    };
    const auto forward = draw(false);
    const auto backward = draw(true);
    size_t diffs = 0;
    int maxDiff = 0;
    for (size_t i = 0; i < forward.size(); i += 4)
    {
        const int m = (std::max)({std::abs(int(forward[i]) - int(backward[i])),
                                  std::abs(int(forward[i + 1]) - int(backward[i + 1])),
                                  std::abs(int(forward[i + 2]) - int(backward[i + 2])),
                                  std::abs(int(forward[i + 3]) - int(backward[i + 3]))});
        if (m > 0)
        {
            ++diffs;
            maxDiff = (std::max)(maxDiff, m);
        }
    }
    // 4x MSAA + PBR texture sampling + linear-to-sRGB encoding can introduce a 1-LSB rounding difference along
    // shared-seam silhouette pixels; any real depth-order error exceeds 100/255 across thousands of pixels.
    assert(maxDiff <= 1 && diffs <= 64);
    {
        auto &renderer = GameRenderer::Get().Backend();
        const auto saved = renderer.GetStyle();
        auto noAa = saved;
        noAa.antialiasing = false;
        renderer.SetStyle(noAa);
        assert(draw(false) == draw(true));
        renderer.SetStyle(saved);
    }
    auto overlay = [](bool translated) {
        Begin();
        auto &renderer = GameRenderer::Get().Backend();
        renderer.BeginModels();
        renderqueue::PushMatrix();
        if (translated)
        {
            renderqueue::Translate(140, 60, 0);
        }
        Drawing::DrawGlow(translated ? Vector2{400, 300} : Vector2{540, 360}, 50, {.2f, .8f, 1, 1});
        renderqueue::PopMatrix();
        renderer.EndModels();
        return Pixels();
    };
    assert(overlay(true) == overlay(false)); // Deferred effects retain their Actor's parent offset.
}
void TestEffectDepth()
{
    auto draw = [](int effect) {
        Begin();
        auto &renderer = GameRenderer::Get().Backend();
        renderer.BeginModels();
        Drawing::DrawModel3D(ModelLibrary::Get().box, {640, 500}, {4, 4, 3}, {}, 100, {});
        renderer.EndModels();
        if (effect)
        {
            float depth = effect < 0 ? -1000.f : 1000.f;
            const RenderPoint quad[] = {
                {625, 425, depth}, {655, 425, depth}, {655, 455, depth}, {625, 455, depth}};
            renderqueue::Depth(true, false);
            Drawing::SetColor({.2f, .8f, 1, 1});
            renderer.DrawEffect(quad, SurfaceEffect::JetExhaust, .7f);
            renderqueue::Flush();
            GLboolean writing = GL_TRUE;
            glGetBooleanv(GL_DEPTH_WRITEMASK, &writing);
            assert(!writing); // Alpha effects must not occlude one another via depth writes.
            renderqueue::Depth(false);
        }
        return Pixels();
    };
    const auto solid = draw(0);
    assert(draw(-1) == solid); // A mesh in front completely hides the same billboard.
    assert(draw(1) != solid);  // A billboard in front remains visible.
    auto coveredVehicle = [](bool effects) {
        Begin();
        auto &renderer = GameRenderer::Get().Backend();
        renderer.BeginModels();
        if (effects)
        {
            Drawing::DrawVehicle({640, 440}, 1.5f, VehicleType::JetBike, {}, 1);
        }
        else
        {
            Transform3D rotation;
            rotation.yaw = -kPi / 4;
            Drawing::DrawModel3D(ModelLibrary::Get().vehicles[size_t(VehicleType::JetBike)].body, {640, 440},
                                 {1.5f, 1.5f, 1.5f}, rotation, 0, {});
        }
        Drawing::DrawModel3D(ModelLibrary::Get().box, {640, 650}, {12, 12, 14}, {}, 1000, {});
        renderer.EndModels();
        return Pixels();
    };
    assert(coveredVehicle(true) == coveredVehicle(false)); // Production flame, glow and sparks all hide.
}
void TestCityCoverage(const std::filesystem::path &output)
{
    auto &game = Game::Get();
    game.Reset();
    auto &world = game.GetState();
    world.isInsideHome = false;
    assert(game.IsPositionBlocked({kWorldMaxX + .01f, 0}));
    assert(game.IsPositionBlocked({kWorldMinX - .01f, 0}));
    assert(game.IsPositionBlocked({0, kWorldMaxY + .01f}));
    assert(game.IsPositionBlocked({0, kWorldMinY - .01f}));
    int index = 0;
    for (Vector2 camera : {Vector2{kWorldMinX, kWorldMinY},
                           {kWorldMinX, kWorldMaxY},
                           {kWorldMaxX, kWorldMinY},
                           {kWorldMaxX, kWorldMaxY},
                           {0, kWorldMinY},
                           {0, kWorldMaxY},
                           {kWorldMinX, 0},
                           {kWorldMaxX, 0}})
    {
        world.cameraPosition = world.playerPosition = camera;
        Begin();
        game::SceneManager::Get(game::SceneKind::Background).Draw();
        assert(!game::SceneManager::Get(game::SceneKind::Background).GetGraph().Find("background"));
        game::SceneManager::Get(game::SceneKind::Exterior).Draw();
        renderqueue::Flush();
        GameRenderer::Get().Backend().ResolveScene();
        for (auto sample :
             {Vector2{1, 1}, {1278, 1}, {1, 798}, {1278, 798}, {640, 1}, {640, 798}, {1, 400}, {1278, 400}})
        {
            float depth = 1;
            glReadPixels(int(sample.x), int(sample.y), 1, 1, GL_DEPTH_COMPONENT, GL_FLOAT, &depth);
            assert(depth < .999f); // Every viewport edge has actual world geometry, not a backdrop.
        }
        GameRenderer::Get().Backend().EndScene(0);
        if (index++ < 4)
        {
            Save(output / ("city-edge-" + std::to_string(index) + ".bmp"));
        }
    }
}
void CaptureScenes(const std::filesystem::path &output)
{
    auto &world = Game::Get().GetState();
    Game::Get().Reset();
    world.isInsideHome = false;
    world.playerPosition = kLiaPosition;
    world.cameraPosition = kLiaPosition;
    Begin();
    game::SceneManager::Get(game::SceneKind::Background).Draw();
    renderqueue::Flush();
    glDepthMask(GL_TRUE);
    glClear(GL_DEPTH_BUFFER_BIT);
    game::SceneManager::Get(game::SceneKind::Exterior).Draw();
    GameRenderer::Get().Backend().EndScene(0);
    Save(output / "city.bmp");
    game::GameLevels::Mine().Enter(true);
    world.cameraPosition = world.playerPosition;
    world.cursorPosition = {920, 440};
    Begin();
    game::SceneManager::Get(game::SceneKind::Mine).Draw();
    GameRenderer::Get().Backend().EndScene(0);
    static_cast<game::MineScene &>(game::SceneManager::Get(game::SceneKind::Mine)).DrawDarkness();
    Save(output / "mine.bmp");
    game::GameLevels::Reset();
    auto &quest = game::GameLevels::Mine().GetState().quest;
    assert(quest.Advance(game::MineQuestStage::ShowRecord));
    assert(quest.Advance(game::MineQuestStage::CheckCityRelay));
    world.isBikeMounted = true;
    world.isInsideHome = false;
    world.bikePosition = world.playerPosition = world.cameraPosition = {128, 0};
    for (float yaw : {-kPi / 6, 0.f, kPi / 6})
    {
        world.bikeYaw = yaw;
        Begin();
        game::SceneManager::Get(game::SceneKind::Background).Draw();
        renderqueue::Flush();
        glDepthMask(GL_TRUE);
        glClear(GL_DEPTH_BUFFER_BIT);
        game::SceneManager::Get(game::SceneKind::Exterior).Draw();
        GameRenderer::Get().Backend().EndScene(0);
        Save(output / (yaw < 0 ? "bike-yaw-up.bmp" : yaw > 0 ? "bike-yaw-down.bmp" : "bike-neutral.bmp"));
    }
    Begin();
    for (int i = 0; i < 8; ++i)
    {
        auto pose = ModelRig::Pose(1.2f, true, true);
        Transform3D rotation;
        rotation.yaw = i * kPi / 4;
        Palette palette;
        palette.body = {.7f, .84f, .9f, 1};
        Drawing::DrawModel3D(ModelLibrary::Get().characters[0],
                             {140.f + (i % 4) * 300, 310.f + (i / 4) * 360}, {3, 3, 3}, rotation, 0, palette,
                             &pose);
    }
    Save(output / "aim-directions.bmp");
    // The same palette makes garment cuts and role-specific equipment easy to review.
    Begin();
    for (int i = 0; i < 5; ++i)
    {
        auto pose = ModelRig::Pose(.8f, true);
        Transform3D rotation;
        rotation.yaw = -.25f;
        Palette palette;
        palette.body = {.6f, .7f, .74f, 1};
        palette.accent = {.95f, .59f, .24f, 1};
        Drawing::DrawModel3D(ModelLibrary::Get().characters[i], {140.f + i * 245, 530}, {3.2f, 3.2f, 3.2f},
                             rotation, 0, palette, &pose);
        constexpr const char *names[] = {"탐험복", "정비 작업복", "경비 방호복", "의무복", "연구원 코트"};
        Drawing::DrawLabel(90.f + i * 245, 585, names[i]);
    }
    GameRenderer::Get().Backend().EndScene(0);
    Save(output / "wardrobes.bmp");
    // Capture two frames immediately across a former modulo boundary.
    std::vector<unsigned char> previousScroll;
    for (int frame = 0; frame < 2; ++frame)
    {
        world.bikePosition = world.playerPosition =
            world.cameraPosition = {128.f + (frame ? .001f : -.001f), 0};
        world.bikeYaw = 0;
        Begin();
        game::SceneManager::Get(game::SceneKind::Background).Draw();
        renderqueue::Flush();
        glDepthMask(GL_TRUE);
        glClear(GL_DEPTH_BUFFER_BIT);
        game::SceneManager::Get(game::SceneKind::Exterior).Draw();
        GameRenderer::Get().Backend().EndScene(0);
        auto currentScroll = Pixels();
        if (frame)
        {
            size_t changed = 0;
            for (size_t i = 0; i < currentScroll.size(); i += 4)
            {
                // MSAA changes fractional edge coverage by a few quantisation levels during
                // subpixel movement (amplified slightly by ACES Filmic exposure). Count visible
                // changes, retaining the same 2% pop limit.
                if (std::abs(int(currentScroll[i]) - int(previousScroll[i])) > 6 ||
                    std::abs(int(currentScroll[i + 1]) - int(previousScroll[i + 1])) > 6 ||
                    std::abs(int(currentScroll[i + 2]) - int(previousScroll[i + 2])) > 6)
                {
                    ++changed;
                }
            }
            Save(output / "scroll-after.bmp");
            std::cout << "Scroll changed pixels: " << changed << std::endl;
            assert(changed < kCanvasWidth * kCanvasHeight / 50);
        }
        previousScroll = std::move(currentScroll);
        Save(output / (frame ? "scroll-after.bmp" : "scroll-before.bmp"));
    }
    std::ofstream catalog(output / "models.json");
    catalog << monitoring::ModelCatalog::Build();
}
void CapturePlanetSurface(const std::filesystem::path &output)
{
    auto &g = Game::Get();
    auto &w = g.GetState();
    assert(g.EnterTestStage(TestStage::SurfaceSurvey));
    auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(15);
    while (g.Surface() && (!g.Surface()->Ready() || g.Surface()->Stream().Snapshot()->chunks.empty()) &&
           std::chrono::steady_clock::now() < deadline)
    {
        g.Update(0);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    assert(g.Surface() && g.Surface()->Ready() && !g.Surface()->Stream().Snapshot()->chunks.empty());
    assert(game::SceneManager::Current() == game::SceneKind::Planet);
    for (unsigned frame = 0; frame < 12; ++frame)
    {
        Begin();
        game::SceneManager::Get(game::SceneKind::Planet).Draw();
        GameRenderer::Get().Backend().EndScene(0);
    }
    Save(output / "planet-surface.bmp");
    w.mapVisible = true;
    Begin();
    Hud::Render();
    GameRenderer::Get().Backend().EndScene(0);
    Save(output / "planet-survey-map.bmp");
    w.mapVisible = false;
    // Cross at least one floating-origin threshold with the real bike motion code.
    // City blocks now have real contact; this movement-only regression uses the reserved flat exterior.
    assert(g.RelocateSurfaceSurvey(
        world::LegacyWorldAdapter::ErmaExterior().Locate("overworld", {1500, 1500, 0}).position));
    w.isBikeMounted = true;
    w.pressedKeys['w'] = w.pressedKeys[' '] = true;
    auto origin = g.Surface()->Origin().origin;
    for (unsigned i = 0; i < 420; ++i)
    {
        g.Update(1.f / 60);
        if (i % 16 == 0)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }
    assert(world::SurfaceGeometry::Distance(g.Surface()->Planet().radiusMeters, origin,
                                            g.Surface()->Origin().origin) > 100);
    assert(std::hypot(w.playerPosition.x, w.playerPosition.y) < 65);
    w.pressedKeys['w'] = w.pressedKeys[' '] = false;
    Begin();
    game::SceneManager::Get(game::SceneKind::Planet).Draw();
    GameRenderer::Get().Backend().EndScene(0);
    Save(output / "planet-bike-rebased.bmp");
    // Capture Nereus Brina Harbor on the real ocean coast & Arka Solis Port with per-planet lighting and HUD.
    for (auto [stage, id, file] :
         std::array<std::tuple<TestStage, const char *, const char *>, 2>{
             {{TestStage::ChapterTwoNereus, "brina", "nereus-brina-harbor.bmp"},
              {TestStage::ChapterThreeArka, "solis", "arka-solis-port.bmp"}}})
    {
        if (g.EnterTestStage(stage) && g.Surface() && g.Surface()->Ready())
        {
            const auto &arc = story::StoryArc::Get();
            const auto zone = story::StoryArc::DistrictZone(id);
            const Vector2 viewPos = zone == story::OperationZone::BrinaHarbor ? Vector2{22.f, 24.f} : Vector2{24.f, 18.f};
            if (auto pt = arc.SurfacePointFor(viewPos, zone))
            {
                g.RelocateSurfaceSurvey(*pt);
                story::StoryArc::Get().RefreshSurfaceOperation();
                w.planetDestination.reset();
                ActivityJournal::TriggerGuidance();
                for (unsigned f = 0; f < 16; ++f)
                {
                    g.Update(1.f / 60.f);
                    Begin();
                    game::SceneManager::Get(game::SceneKind::Planet).Draw();
                    GameRenderer::Get().Backend().EndScene(w.animationTimeSeconds);
                }
                game::SceneManager::Get(game::SceneKind::Hud).Draw();
                renderqueue::Flush();
                Save(output / file);
            }
        }
    }
    g.Reset();
    assert(!g.Surface() && !w.surfaceExploration);

    // Reuse the exact same Model address after eviction: stale GPU geometry must not survive.
    Model dynamic;
    dynamic.space = CoordinateSpace::World;
    dynamic.ground = true;
    dynamic.count = 1;
    dynamic.parts.resize(1);
    dynamic.parts[0].count = 3;
    dynamic.parts[0].points[0] = {-1, -1, 0};
    dynamic.parts[0].points[1] = {1, -1, 0};
    dynamic.parts[0].points[2] = {0, 1, 0};
    dynamic.parts[0].color = {1, .05f, .05f, 1};
    auto render = [&] {
        Begin();
        Drawing::DrawModel3D(dynamic, {640, 400}, {2, 2, 1}, {}, 0, {});
        GameRenderer::Get().Backend().EndScene(0);
        return Pixels();
    };
    auto red = render();
    GameRenderer::Get().Backend().ReleaseModel(dynamic);
    dynamic.parts[0].color = {.05f, 1, .05f, 1};
    auto green = render();
    assert(red != green);
    GameRenderer::Get().Backend().ReleaseModel(dynamic);
}

void TestPixelPresentation(const std::filesystem::path &output)
{
    auto &renderer = GameRenderer::Get().Backend();
    auto &world = Game::Get().GetState();
    game::GameLevels::Reset();
    world.isBikeMounted = false;
    world.isInsideHome = false;
    world.playerPosition = kLiaPosition;
    world.cameraPosition = kLiaPosition;
    for (auto resolution : {WorldResolution::Half, WorldResolution::Quarter})
    {
        RenderStyle style;
        style.resolution = resolution;
        renderer.SetStyle(style);
        assert(renderer.GetRenderWidth() == kCanvasWidth / int(resolution));
        assert(renderer.GetRenderHeight() == kCanvasHeight / int(resolution));
        Begin();
        game::SceneManager::Get(game::SceneKind::Exterior).Draw();
        renderer.EndScene(0);
        auto pixels = Pixels();
        int block = int(resolution);
        // Nearest enlargement has identical RGB values throughout each source texel.
        for (int y = 0; y < kCanvasHeight; y += block)
        {
            for (int x = 0; x < kCanvasWidth; x += block)
            {
                for (int dy = 0; dy < block; ++dy)
                {
                    for (int dx = 0; dx < block; ++dx)
                    {
                        for (int c = 0; c < 3; ++c)
                        {
                            assert(pixels[((y + dy) * kCanvasWidth + x + dx) * 4 + c] ==
                                   pixels[(y * kCanvasWidth + x) * 4 + c]);
                        }
                    }
                }
            }
        }
        Save(output / (resolution == WorldResolution::Half ? "city-640.bmp" : "city-320.bmp"));
        auto cursor = world.cursorPosition;
        Game::Get().MouseMotion(900, 400);
        assert(std::fabs(world.cursorPosition.x - 900) < .001 &&
               std::fabs(world.cursorPosition.y - 400) < .001);
        world.cursorPosition = cursor;
    }
    renderer.SetStyle({});
    assert(renderer.GetRenderWidth() == kCanvasWidth);
    Game::Get().SpecialKeyDown(GLFW_KEY_F7, 0, 0);
    assert(!renderer.GetStyle().cartoon);
    Game::Get().SpecialKeyDown(GLFW_KEY_F8, 0, 0);
    assert(renderer.GetStyle().resolution == WorldResolution::Half);
    renderer.SetStyle({});
}
void TestQuestAndResources()
{
    auto &game = Game::Get();
    game.Reset();
    auto &world = game.GetState();
    world.isInsideHome = false;
    world.gateSignalHeard = true;
    world.hasDescendedObservatory = true;
    world.mainQuestStage = MainQuestStage::MountJetBike;
    world.playerPosition = kLiaPosition;
    world.cameraPosition = kLiaPosition;
    auto &quest = game::GameLevels::Mine().GetState().quest;
    auto draw = [&]() {
        Begin();
        game::SceneManager::Get(game::SceneKind::Exterior).Draw();
        GameRenderer::Get().Backend().EndScene(0);
    };
    auto &graph = game::SceneManager::Get(game::SceneKind::Exterior).GetGraph();
    assert(game.IsQuestInteraction(InteractionTarget::Lia));
    assert(!game.IsQuestInteraction(InteractionTarget::JetBike));
    draw();
    assert(graph.Find("marker/lia") && !graph.Find("marker/jet-bike") && !graph.Find("marker/city-receiver"));
    // Shared vehicle resources are independent of whether off-screen traffic has arrived yet.
    std::vector<rendering::RenderObject> carA, carB;
    auto &backend = GameRenderer::Get().Backend();
    backend.BeginModels();
    backend.BindObject(&carA);
    Drawing::DrawWorldVehicle({-1, 0}, 3.3f, 1, VehicleType::Coupe, {}, .2f, 0);
    backend.BindObject(&carB);
    Drawing::DrawWorldVehicle({1, 0}, 3.3f, 1, VehicleType::Coupe, {}, .2f, 0);
    backend.EndModels();
    assert(!carA.empty() && !carB.empty() && carA[0].mesh == carB[0].mesh);
    assert(carA[0].material && carB[0].material);
    auto statistics = GameRenderer::Get().Backend().GetFrameStatistics();
    assert(statistics.instancedDraws > 0 && statistics.shadowDraws > 0 && statistics.objects > 100);
    // Legacy text/effect UV arrays alias generic attributes. Leaked instance divisors
    // would silently erase those overlays after a model draw, despite GL_NO_ERROR.
    for (unsigned int attribute = 0; attribute < 12; ++attribute)
    {
        GLint divisor = -1;
        glGetVertexAttribiv(attribute, GL_VERTEX_ATTRIB_ARRAY_DIVISOR, &divisor);
        assert(divisor == 0);
    }
    assert(quest.Advance(game::MineQuestStage::ShowRecord));
    draw();
    assert(graph.Find("marker/lia") && !graph.Find("marker/jet-bike") && !graph.Find("marker/city-receiver"));
    assert(quest.Advance(game::MineQuestStage::CheckCityRelay));
    draw();
    assert(graph.Find("marker/jet-bike") && !graph.Find("marker/city-receiver"));
}
void TestTrafficOcclusion(const std::filesystem::path &output)
{
    auto &world = Game::Get().GetState();
    Game::Get().Reset();
    world.isInsideHome = false;
    world.cameraPosition = world.playerPosition = {0, 0};
    auto &renderer = GameRenderer::Get().Backend();
    const auto &model = ModelLibrary::Aircraft(AircraftType::AirTaxi, false);
    const auto &mesh = ResourceAssets::Get(model.resourceId);
    const float altitude = 12;
    Point center = {(mesh.minimum.x + mesh.maximum.x) * .5f, (mesh.minimum.y + mesh.maximum.y) * .5f,
                    (mesh.minimum.z + mesh.maximum.z) * .5f};
    // Align the projected hull with the player's torso at its real flight altitude.
    float sum = ((altitude + center.z) * 44 - WorldScale::aimHeightPixels * .65f) / 18 - center.x - center.y;
    Vector2 position = {sum * .5f - (center.x - center.y) * .5f, sum * .5f + (center.x - center.y) * .5f};
    static const auto playerMarker = [] {
        auto marker = std::make_unique<Model>();
        marker->space = CoordinateSpace::World;
        marker->count = 1;
        marker->parts.resize(1);
        auto &part = marker->parts[0];
        part.count = 4;
        part.points[0] = {-.25f, .25f, 0};
        part.points[1] = {.25f, -.25f, 0};
        part.points[2] = {.25f, -.25f, .8f};
        part.points[3] = {-.25f, .25f, .8f};
        part.color = {1, .01f, .01f, 1};
        part.surface = Surface::Emissive;
        return marker;
    }();
    auto draw = [&](bool faded, bool reverse) {
        Begin();
        renderer.BeginModels();
        std::vector<rendering::RenderObject> aircraft;
        auto plane = [&]() {
            renderer.BindObject(&aircraft);
            if (faded)
            {
                Drawing::DrawWorldAircraft(position, altitude, AircraftType::AirTaxi, false, 0, 0);
            }
            else
            {
                Transform3D transform;
                transform.position.z = altitude;
                auto pose = ModelRig::Pose(world.animationTimeSeconds * 10, true);
                Drawing::DrawModel3D(model, Drawing::WorldToScreen(position.x, position.y), {1, 1, 1},
                                     transform, (position.x + position.y) * 36, {}, &pose);
            }
            renderer.BindObject(nullptr);
        };
        if (reverse)
        {
            plane();
        }
        Drawing::DrawModel3D(*playerMarker, Drawing::WorldToScreen(0, 0), {1, 1, 1}, {}, 0, {});
        if (!reverse)
        {
            plane();
        }
        renderer.EndModels();
        if (faded)
        {
            assert(aircraft.front().material->palette.body[3] < .5f);
        }
        else
        {
            assert(aircraft.front().material->palette.body[3] == 1);
        }
        auto pixels = Pixels();
        Save(output / (faded ? "aircraft-faded.bmp" : "aircraft-opaque.bmp"));
        int red = 0;
        for (int y = 320; y < 400; ++y)
        {
            for (int x = 615; x < 665; ++x)
            {
                size_t at = size_t(y * kCanvasWidth + x) * 4;
                red += pixels[at] > pixels[at + 1] * 2 && pixels[at] > pixels[at + 2] * 2;
            }
        }
        return red;
    };
    int opaque = draw(false, false), translucent = draw(true, false);
    std::cout << "Occlusion red pixels " << opaque << " -> " << translucent << std::endl;
    assert(translucent > opaque + 50);
    assert(draw(true, true) == translucent); // The player remains visible in either batching order.
    Save(output / "aircraft-player-occlusion.bmp");
    // A nearby ground car fades too; a car well away from the player keeps its material.
    for (float offset : {0.f, 20.f})
    {
        Begin();
        renderer.BeginModels();
        std::vector<rendering::RenderObject> car;
        renderer.BindObject(&car);
        Drawing::DrawWorldVehicle({offset, offset}, 3.3f, 1, VehicleType::Coupe, {}, 0, 0);
        renderer.EndModels();
        assert((car.front().material->palette.body[3] < .5f) == (offset == 0));
    }
}
void CaptureCrossingSignals(const std::filesystem::path &output)
{
    auto &world = Game::Get().GetState();
    const auto &net = RoadNetwork::Get();
    for (int lanes : {2, 4})
    {
        Game::Get().Reset();
        world.isInsideHome = false;
        int junction = -1, arm = -1;
        for (size_t j = 0; j < net.junctions.size(); ++j)
        {
            if (!net.IsSignalized(int(j)))
            {
                continue;
            }
            for (int out : net.junctions[j].outgoing)
            {
                if (net.roads[net.lanes[out].road].lanes == lanes)
                {
                    junction = int(j);
                    arm = out;
                    break;
                }
            }
            if (junction >= 0)
            {
                break;
            }
        }
        assert(junction >= 0);
        auto direction = net.lanes[arm].direction, normal = RoadNetwork::RightOf(direction);
        const auto &j = net.junctions[junction];
        world.cameraPosition = j.position;
        world.playerPosition = {j.position.x + direction.x * (j.radius + 1) + normal.x * (lanes * .75f + 1),
                                j.position.y + direction.y * (j.radius + 1) + normal.y * (lanes * .75f + 1)};
        for (int frame = 0; frame < 7200 && !Overworld::Traffic().PedestrianGreen(junction); ++frame)
        {
            Overworld::Traffic().Update(world, 1.f / 60);
        }
        assert(Overworld::Traffic().PedestrianGreen(junction));
        Begin();
        game::SceneManager::Get(game::SceneKind::Exterior).Draw();
        GameRenderer::Get().Backend().EndScene(0);
        Save(output / ("crosswalk-" + std::to_string(lanes) + "lane.bmp"));
    }
}
void CaptureRoadDelivery(const std::filesystem::path &output)
{
    Game::Get().Reset();
    auto &world = Game::Get().GetState();
    world.isInsideHome = false;
    world.playerPosition = {-30, -10};
    constexpr Vector2 cameras[] = {{-32, -17}, {60, -17}, {48, -17}, {48, -85}};
    constexpr const char *names[] = {"roads-junction.bmp", "roads-transition.bmp", "roads-overpass.bmp",
                                     "roads-ramp.bmp"};
    for (size_t i = 0; i < std::size(cameras); ++i)
    {
        world.cameraPosition = cameras[i];
        Begin();
        game::SceneManager::Get(game::SceneKind::Exterior).Draw();
        GameRenderer::Get().Backend().EndScene(0);
        assert(glGetError() == GL_NO_ERROR);
        Save(output / names[i]);
    }
}
void CaptureSurfaceRoadSignals(const std::filesystem::path &output, bool roadConnections = false)
{
    using G = world::SurfaceGeometry;
    auto &g = Game::Get();
    assert(g.EnterTestStage(TestStage::SurfaceSurvey));
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
    while (!g.Surface()->Ready() && std::chrono::steady_clock::now() < deadline)
    {
        g.Update(0);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    assert(g.Surface()->Ready());
    const auto plan = g.Surface()->Stream().Snapshot()->planet;
    const double radius = g.Surface()->Planet().radiusMeters;
    std::vector<std::pair<double, world::SurfacePoint>> candidates;
    for (const auto &region : plan->regions)
    {
        if (region.definition.kind != world::RegionKind::Settlement)
            continue;
        for (const auto &key : world::ContentLayout::Near(*plan, region.center.position, 480.))
        {
            if (plan->regions[key.region].definition.id != region.definition.id)
                continue;
            for (const auto &inter : world::ContentLayout::Generate(*plan, key).intersections)
                if (inter.control == world::IntersectionControl::Signalized ||
                    (roadConnections && inter.control == world::IntersectionControl::Unsignalized))
                    candidates.push_back({G::Distance(radius, inter.center, g.Surface()->Pose().origin), inter.center});
        }
    }
    std::sort(candidates.begin(), candidates.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
    std::optional<world::SurfacePoint> junction;
    std::array<std::optional<world::SurfacePoint>, 3> connections;
    std::atomic_bool cancel{false};
    const auto level = world::StreamSettings{}.Level(plan->terrain.Planet());
    for (const auto &[distance, point] : candidates)
    {
        const auto cell = world::CubeSphere::Address(plan->terrain.Planet(), point, level);
        auto patch = world::ContentLayout::Publish(*plan, cell, 180., cancel);
        for (const auto &inter : patch.intersections)
        {
            if (roadConnections && G::Distance(radius, point, inter.center) < 2. &&
                inter.control != world::IntersectionControl::GradeSeparated &&
                inter.control != world::IntersectionControl::Roundabout)
            {
                std::vector<int> arms;
                for (int arm=0; arm<4; ++arm)
                    if (inter.approachWidths[size_t(arm)] > 0.) arms.push_back(arm);
                if (arms.size()==2)
                {
                    const int type = arms[1]-arms[0]==2 ? 0 : 1;
                    if (!connections[type])
                    {
                        connections[type]=inter.center;
                        std::cout << "Road connection " << inter.id << " widths:";
                        for (auto width : inter.approachWidths) std::cout << ' ' << width;
                        std::cout << std::endl;
                    }
                }
                if (arms.size()==3 && !connections[2])
                {
                    const int missing=6-arms[0]-arms[1]-arms[2];
                    const double stem=inter.approachWidths[(missing+2)%4];
                    const double bar=(std::max)(inter.approachWidths[(missing+1)%4],inter.approachWidths[(missing+3)%4]);
                    if (stem>9. || bar>15.)
                    {
                        connections[2]=inter.center;
                        std::cout << "Wide tee " << inter.id << " stem " << stem << " bar " << bar << std::endl;
                    }
                }
                if (connections[0] && connections[1] && connections[2]) break;
                continue;
            }
            if (inter.control == world::IntersectionControl::Signalized && inter.arms >= 3 &&
                G::Distance(radius, point, inter.center) < 2.)
            {
                junction = inter.center;
                break;
            }
        }
        if (roadConnections ? bool(connections[0] && connections[1] && connections[2]) : bool(junction))
            break;
    }
    if (roadConnections)
    {
        const char *names[]={"through", "corner", "wide-tee"};
        for (int i=0; i<3; ++i)
        {
            if (!connections[i])
            {
                std::cout << "No " << names[i] << " node found in the sampled region\n";
                continue;
            }
            auto p=G::Advance(G::Frame(*connections[i]),1,1,radius).origin;
            assert(g.RelocateSurfaceSurvey(p));
            auto limit=std::chrono::steady_clock::now()+std::chrono::seconds(15);
            while (!g.Surface()->Stream().Detailed(p,45.) && std::chrono::steady_clock::now()<limit)
            {
                g.Update(0);
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            assert(g.Surface()->Stream().Detailed(p,45.));
            g.GetState().cameraPosition={};
            Begin();
            game::SceneManager::Get(game::SceneKind::Planet).Draw();
            GameRenderer::Get().Backend().EndScene(0);
            assert(glGetError()==GL_NO_ERROR);
            Save(output / (std::string("road-")+names[i]+".bmp"));
            std::cout << "Captured " << names[i] << std::endl;
        }
        assert(connections[0] || connections[1] || connections[2]);
        g.Reset();
        return;
    }
    assert(junction);
    auto p = G::Advance(G::Frame(*junction), 1, 1, radius).origin;
    assert(g.RelocateSurfaceSurvey(p));
    const auto streamDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(12);
    while (!g.Surface()->Stream().Detailed(p, 45.) && std::chrono::steady_clock::now() < streamDeadline)
    {
        g.Update(0);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    assert(g.Surface()->Stream().Detailed(p, 45.));
    auto &w = g.GetState();
    w.cameraPosition = {};
    for (float time : {1.f, 15.f, 30.f})
    {
        w.animationTimeSeconds = time;
        Begin();
        game::SceneManager::Get(game::SceneKind::Planet).Draw();
        GameRenderer::Get().Backend().EndScene(time);
        assert(glGetError() == GL_NO_ERROR);
        Save(output / ("surface-signals-" + std::to_string(int(time)) + ".bmp"));
    }
    g.Reset();
}
void CaptureStage3Visuals(const std::filesystem::path &output)
{
    auto &renderer = GameRenderer::Get().Backend();
    auto verifyTexture = [](unsigned int texture, GLint expectedSize) {
        assert(texture);
        glBindTexture(GL_TEXTURE_2D, texture);
        GLint width = 0, height = 0;
        glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH, &width);
        glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_HEIGHT, &height);
        glBindTexture(GL_TEXTURE_2D, 0);
        assert(width == expectedSize && height == expectedSize);
    };
    verifyTexture(renderer.CloudCumulusTexture(), 1024);
    verifyTexture(renderer.CloudWispsTexture(), 512);
    verifyTexture(renderer.WaterwayRipplesTexture(), 512);
    verifyTexture(renderer.LossZoneDistortionTexture(), 512);
    assert(renderer.HasEncounterEffects());
    using G = world::SurfaceGeometry;
    auto &g = Game::Get();
    auto waitReady = [&]() {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
        while (g.Surface() && !g.Surface()->Ready() && std::chrono::steady_clock::now() < deadline)
        {
            g.Update(0);
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        assert(g.Surface() && g.Surface()->Ready());
    };
    auto waitDetailed = [&](const world::SurfacePoint &pt) {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(15);
        while (!g.Surface()->Stream().Detailed(pt, 56.) && std::chrono::steady_clock::now() < deadline)
        {
            g.Update(0);
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        assert(g.Surface()->Stream().Detailed(pt, 56.));
    };
    auto snap = [&](const std::string &name) {
        auto &w = g.GetState();
        w.cameraPosition = {};
        w.animationTimeSeconds = 2.5f;
        Begin();
        game::SceneManager::Get(game::SceneKind::Planet).Draw();
        GameRenderer::Get().Backend().EndScene(2.5f);
        assert(glGetError() == GL_NO_ERROR);
        Save(output / name);
    };

    // 1) Overpass flush ramp join + 2) Underpass covered tunnel portal
    assert(g.EnterTestStage(TestStage::SurfaceSurvey));
    waitReady();
    const auto plan = g.Surface()->Stream().Snapshot()->planet;
    const double radius = g.Surface()->Planet().radiusMeters;
    std::optional<world::SurfaceStreet> elevatedRampSt, elevatedSpanSt, underpassRampSt;
    for (const auto &reg : plan->regions)
    {
        if (reg.definition.kind != world::RegionKind::Settlement)
        {
            continue;
        }
        for (const auto &key : world::ContentLayout::Near(*plan, reg.center.position, 680.))
        {
            if (plan->regions[key.region].definition.id != reg.definition.id)
            {
                continue;
            }
            for (const auto &st : world::ContentLayout::Generate(*plan, key).streets)
            {
                if (st.points.size() < 2)
                {
                    continue;
                }
                if (!elevatedRampSt && st.kind == world::StreetKind::ElevatedRamp)
                {
                    elevatedRampSt = st;
                }
                else if (!elevatedSpanSt && st.kind == world::StreetKind::Elevated)
                {
                    elevatedSpanSt = st;
                }
                else if (!underpassRampSt && st.kind == world::StreetKind::UnderpassRamp)
                {
                    underpassRampSt = st;
                }
            }
        }
        if (elevatedRampSt && elevatedSpanSt && underpassRampSt)
        {
            break;
        }
    }
    auto snapAtStreet = [&](const world::SurfaceStreet &st, double frac, double sideOffset, const std::string &name) {
        const auto &a = st.points.front();
        const auto &b = st.points.back();
        const auto f = G::Frame(a);
        const auto loc = G::ToLocal(f, b, radius);
        const double len = std::hypot(loc.x, loc.y);
        const double rx = len > 1e-6 ? -loc.y / len : 0.;
        const double ry = len > 1e-6 ? loc.x / len : 1.;
        const auto standPt = G::FromLocal(f, {loc.x * frac + rx * sideOffset, loc.y * frac + ry * sideOffset, 0.}, radius);
        const auto lookPt = G::FromLocal(f, {loc.x * frac, loc.y * frac, 0.}, radius);
        std::cout << "[stage3] snapAtStreet " << name << " relocating..." << std::endl;
        if (!g.RelocateSurfaceSurvey(standPt))
        {
            std::cerr << "[stage3] RelocateSurfaceSurvey FAILED for " << name << std::endl;
            assert(false);
        }
        std::cout << "[stage3] snapAtStreet " << name << " waiting detailed..." << std::endl;
        waitDetailed(lookPt);
        std::cout << "[stage3] snapAtStreet " << name << " drawing..." << std::endl;
        const auto delta = g.Surface()->Local(lookPt);
        auto &w = g.GetState();
        w.cameraPosition = {float(delta.x * .5), float(delta.y * .5)};
        w.animationTimeSeconds = 2.5f;
        Begin();
        game::SceneManager::Get(game::SceneKind::Planet).Draw();
        GameRenderer::Get().Backend().EndScene(2.5f);
        assert(glGetError() == GL_NO_ERROR);
        Save(output / name);
        std::cout << "[stage3] saved " << name << std::endl;
    };
    if (elevatedRampSt)
    {
        snapAtStreet(*elevatedRampSt, 0.20, 14.0, "stage3-overpass-join.bmp");
    }
    if (elevatedSpanSt)
    {
        snapAtStreet(*elevatedSpanSt, 0.50, 14.0, "stage3-overpass-span.bmp");
    }
    if (underpassRampSt)
    {
        snapAtStreet(*underpassRampSt, 0.25, 14.0, "stage3-underpass-entry.bmp");
        snapAtStreet(*underpassRampSt, 0.55, 14.0, "stage3-underpass-portal.bmp");
    }

    // 2b) Underpass interior cutaway + zoom-in when player is underground (-5.4m)
    for (const auto &reg : plan->regions)
    {
        if (reg.definition.kind != world::RegionKind::Settlement)
        {
            continue;
        }
        std::optional<world::SurfaceStreet> buriedSt;
        for (const auto &key : world::ContentLayout::Near(*plan, reg.center.position, 680.))
        {
            if (plan->regions[key.region].definition.id != reg.definition.id)
            {
                continue;
            }
            for (const auto &st : world::ContentLayout::Generate(*plan, key).streets)
            {
                if (st.points.size() >= 2 && st.kind == world::StreetKind::Underpass)
                {
                    buriedSt = st;
                    break;
                }
            }
            if (buriedSt)
            {
                break;
            }
        }
        if (buriedSt)
        {
            const auto &a = buriedSt->points.front();
            const auto &b = buriedSt->points.back();
            const auto f = G::Frame(a);
            const auto loc = G::ToLocal(f, b, radius);
            auto mid = G::FromLocal(f, {loc.x * 0.5, loc.y * 0.5, 0.}, radius);
            mid.altitudeMeters = plan->terrain.Sample(mid).elevationMeters - 5.4;
            assert(g.RelocateSurfaceSurvey(mid));
            waitDetailed(mid);
            for (int i = 0; i < 30; ++i)
            {
                g.Update(0.05f);
            }
            for (int warm = 0; warm < 8; ++warm)
            {
                Begin();
                game::SceneManager::Get(game::SceneKind::Planet).Draw();
                GameRenderer::Get().Backend().EndScene(2.5f);
            }
            snap("stage3-underpass-interior.bmp");
            // Restore surface pose
            auto surf = mid;
            surf.altitudeMeters = plan->terrain.Sample(mid).elevationMeters;
            assert(g.RelocateSurfaceSurvey(surf));
            for (int i = 0; i < 35; ++i)
            {
                g.Update(0.05f);
            }
            break;
        }
    }

    // 3) Act 2 Waterway mounted live on N-0 open world (entry + canal footbridge)
    assert(g.EnterTestStage(TestStage::ActTwoWaterway));
    waitReady();
    waitDetailed(g.Surface()->Pose().origin);
    g.Update(0.05f);
    snap("stage3-outdoor-waterway.bmp");
    if (const auto bridgePt = story::StoryArc::Get().SurfacePointFor({20.f, 22.f}))
    {
        assert(g.RelocateSurfaceSurvey(*bridgePt));
        waitDetailed(*bridgePt);
        g.Update(0.05f);
        snap("stage3-waterway-canal.bmp");
    }

    // 4) Post-Act-4 Halo East Loss Zone ("소실 구역") + Minimap Clipping & 3D Globe Scaling / North Pole N
    auto snapWithHud = [&](const std::string &name) {
        auto &w = g.GetState();
        w.cameraPosition = {};
        w.animationTimeSeconds = 2.5f;
        Begin();
        game::SceneManager::Get(game::SceneKind::Planet).Draw();
        GameRenderer::Get().Backend().EndScene(2.5f);
        Hud::Render();
        assert(glGetError() == GL_NO_ERROR);
        Save(output / name);
    };
    assert(g.EnterTestStage(TestStage::EpilogueRecovery));
    waitReady();
    const auto epPlan = g.Surface()->Stream().Snapshot()->planet;
    const auto &epHalo = epPlan->Region("halo_07");
    const auto lossRim = G::FromLocal(epHalo.frame, {46., 8., 0.}, g.Surface()->Planet().radiusMeters);
    assert(g.RelocateSurfaceSurvey(lossRim));
    waitDetailed(lossRim);
    g.Update(0.05f);
    snapWithHud("stage3-loss-zone.bmp");

    // 4b) Full 3D Globe zoomed in on Halo East Loss Zone (actual area polygon)
    {
        auto &w = g.GetState();
        w.mapVisible = true;
        w.planetMapSurface = true;
        w.mapSpaceMode = false;
        MapHud::OnMapOpened();
        w.planetMapRange = 850.f;
        snapWithHud("stage3-globe-loss-area.bmp");
    }
    // 4c) Full 3D Globe rotated to North Pole {0, 0, 1} showing N directly on the pole!
    {
        auto &w = g.GetState();
        w.mapVisible = true;
        w.planetMapSurface = true;
        w.mapSpaceMode = false;
        w.planetMapRange = float(world::SurfaceAtlas::MaximumRange(g.Surface()->Planet().radiusMeters));
        w.planetGlobeCenter = {{0., 0., 1.}, 0.};
        w.planetGlobeEast = {1., 0., 0.};
        w.planetGlobeNorth = {0., -1., 0.};
        w.planetGlobeInitialized = true;
        MapHud::Pan({0.f, 32.f}); // Slight tilt so North Pole sits clearly on front hemisphere
        snapWithHud("stage3-globe-northpole.bmp");
        w.mapVisible = false;
    }

    // 5) Act 4 Gate Core with delivered Stage 4 GateN0_InteriorFloor / CorePylon / CouplingNode / AnomalyMonolith
    {
        assert(g.EnterTestStage(TestStage::ActFourGateCore));
        auto &w = g.GetState();
        w.cameraPosition = {32.f, 22.f};
        w.animationTimeSeconds = 2.5f;
        Begin();
        game::SceneManager::Get(game::SceneKind::StoryOperation).Draw();
        GameRenderer::Get().Backend().EndScene(2.5f);
        assert(glGetError() == GL_NO_ERROR);
        Save(output / "stage3-gate-core.bmp");
    }

    g.Reset();
}
void CaptureAircraftThrusters(const std::filesystem::path &output)
{
    Game::Get().Reset();
    auto &world = Game::Get().GetState();
    world.cameraPosition = {0, 0};
    world.playerPosition = {80, 80};
    world.animationTimeSeconds = .4f;
    Begin();
    auto &renderer = GameRenderer::Get().Backend();
    renderer.BeginModels();
    for (int i = 0; i < 4; ++i)
    {
        constexpr float altitude = 4;
        float screenX = 370.f + (i % 2) * 550, screenY = 230.f + (i / 2) * 350;
        float u = (screenX - 640) / 36, v = (screenY - 456 + altitude * 44) / 18;
        Vector2 position = {(u + v) * .5f, (v - u) * .5f};
        Drawing::DrawWorldAircraft(position, altitude, AircraftType(i), i % 2 == 0, 0, .08f);
    }
    renderer.EndModels();
    renderer.EndScene(.4f);
    Save(output / "aircraft-thrusters.bmp");
}
void TestForwardFlashlightMask()
{
    auto &g = Game::Get();
    g.EnterTestStage(TestStage::Mine);
    auto &w = g.GetState();
    auto &mine = game::GameLevels::Mine().GetState();
    std::fill(mine.tiles.begin(), mine.tiles.end(), game::Tile::Floor);
    ++mine.mapRevision;
    mine.lights.clear();
    mine.survivors.clear();
    mine.tracers.clear();
    mine.scannerSeconds = mine.muzzleFlash = mine.riaCombat.muzzleFlash = 0;
    w.playerPosition = w.cameraPosition = {32.5f, 32.5f};
    // Isolate the GPU mask on a white ground plane. Cursor stays opposite to the actor.
    for (int i = 0; i < 8; ++i)
    {
        w.facingYaw = i * kPi / 4;
        Vector2 front = {w.playerPosition.x + std::cos(w.facingYaw) * 5,
                         w.playerPosition.y + std::sin(w.facingYaw) * 5};
        Vector2 back = {2 * w.playerPosition.x - front.x, 2 * w.playerPosition.y - front.y};
        w.cursorPosition = Drawing::WorldToScreen(back.x, back.y, WorldScale::aimHeightPixels);
        Begin();
        auto &renderer = GameRenderer::Get().Backend();
        renderer.EndScene(0);
        Drawing::DrawRectangle(0, 0, kCanvasWidth, kCanvasHeight, {1, 1, 1});
        assert(renderer.DrawMineDarkness());
        auto pixels = Pixels();
        auto brightness = [&](Vector2 position) {
            auto p = Drawing::WorldToScreen(position.x, position.y);
            auto index =
                size_t((kCanvasHeight - int(std::round(p.y)) - 1) * kCanvasWidth + int(std::round(p.x))) * 4;
            return int(pixels[index]) + pixels[index + 1] + pixels[index + 2];
        };
        assert(brightness(front) > 500 && brightness(back) < 20);
    }
    g.Reset();
}
void QualityCaptures(const std::filesystem::path &output)
{
    auto &world = Game::Get().GetState();
    Game::Get().Reset();
    world.isInsideHome = false;
    world.isInObservatory = true;
    world.cameraPosition = {0, 0};
    world.playerPosition = {0, 0};
    Begin();
    game::SceneManager::Get(game::SceneKind::Observatory).Draw();
    GameRenderer::Get().Backend().EndScene(0);
    Save(output / "observatory.bmp");
    // Close-up of the supplied twin-lobed silhouette, plus explicit sparks.
    Begin();
    Drawing::SetColor({.12f, .8f, 1, 1});
    const RenderPoint flame[] = {{560, 140}, {560, 680}, {860, 680}, {860, 140}};
    GameRenderer::Get().Backend().DrawEffect(flame, SurfaceEffect::JetExhaust, .7f);
    renderqueue::Flush();
    GameRenderer::Get().Backend().EndScene(.7f);
    Save(output / "exhaust-profile.bmp");
    Game::Get().Reset();
    game::GameLevels::Mine().Enter(true);
    world.playerPosition = {24.5f, 27.5f};
    world.cameraPosition = world.playerPosition;
    world.cursorPosition = {1000, 360};
    Begin();
    game::SceneManager::Get(game::SceneKind::Mine).Draw();
    GameRenderer::Get().Backend().EndScene(0);
    game::SceneManager::Get(game::SceneKind::Mine);
    static_cast<game::MineScene &>(game::SceneManager::Get(game::SceneKind::Mine)).DrawDarkness();
    Save(output / "mine-wall-lighting.bmp");
}
void TestEncounterDelivery(const std::filesystem::path &output)
{
    auto &renderer = GameRenderer::Get().Backend();
    assert(renderer.HasEncounterEffects());
    const auto *model = ModelLibrary::ColonyV4("RuinGuardianBoss_v4");
    assert(model && ResourceAssets::Get(model->resourceId).boneCount > 0);
    CharacterPose pose{};
    pose.authoredClip = "Guardian_Energy_Tell";
    SkinMatrices start, finish;
    ResourceAssets::Sample(model->resourceId, &pose, start);
    pose.authoredTime = 1.3f;
    ResourceAssets::Sample(model->resourceId, &pose, finish);
    assert(start != finish);

    const std::array<RenderPoint, 4> quad{{{540,300,0}, {740,300,0}, {740,500,0}, {540,500,0}}};
    auto draw = [&](bool blocked) {
        Begin();
        glDepthMask(GL_TRUE);
        glClearColor(0,0,0,1);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        if (blocked)
        {
            renderqueue::Depth(true);
            renderqueue::PushMatrix();
            renderqueue::Translate(0,0,128.f);
            Drawing::DrawRectangle(600,360,80,80,{0,1,0});
            renderqueue::PopMatrix();
        }
        renderer.DrawEncounterEffect(quad, EncounterEffect::EnrageCore, {1,0,0,1});
        return Pixels();
    };
    const size_t pixel = size_t((kCanvasHeight - 401) * kCanvasWidth + 640) * 4;
    const auto visible = draw(false);
    const auto occluded = draw(true);
    assert(visible[pixel] > 100 && occluded[pixel] < 10 && occluded[pixel + 1] > 180);

    auto &game = Game::Get();
    game.Reset();
    auto &world = game.GetState();
    auto &mine = game::GameLevels::Mine();
    mine.Enter(true);
    mine.AwakenRuinBoss();
    auto &enemy = mine.GetState().enemies.back();
    world.playerPosition = world.cameraPosition = {enemy.position.x + 2.f, enemy.position.y + 2.f};
    enemy.phase = game::MineAttackPhase::EnergyWindup;
    enemy.patternSeconds = 1.f;
    enemy.phaseAge = 1.f;
    enemy.safeZones = {{{enemy.position.x+4.2f,enemy.position.y}, {enemy.position.x,enemy.position.y+4.2f},
                        {enemy.position.x-4.2f,enemy.position.y}}};
    auto drawMine = [&]() {
        Begin();
        auto &scene = static_cast<game::MineScene &>(game::SceneManager::Get(game::SceneKind::Mine));
        scene.Draw();
        renderer.EndScene(0);
        scene.DrawDarkness();
        MineHud hud;
        hud.Draw();
    };
    drawMine();
    Save(output / "mine-guardian-burst.bmp");
    FieldMinigame::Begin(FieldMinigameKind::ExtractionTiming, "프리즘 수정맥 정밀 채굴",
                         "핵심 절단 지점에 맞춰 드릴을 작동하세요.", 37, {}, {}, 3, 1);
    drawMine();
    FieldMinigame::Draw();
    Save(output / "mine-extraction.bmp");
    FieldMinigame::Cancel();
    game.Reset();
}
void CaptureDistrictAndBodies(const std::filesystem::path &output)
{
    auto &game = Game::Get();
    game.Reset();
    auto &world = game.GetState();
    world.isInsideHome = false;
    for (Vector2 camera : {Vector2{16.5f, 0}, {0, 12.f}})
    {
        world.cameraPosition = world.playerPosition = camera;
        Begin();
        game::SceneManager::Get(game::SceneKind::Exterior).Draw();
        auto &graph = game::SceneManager::Get(game::SceneKind::Exterior).GetGraph();
        int gates = 0, walls = 0;
        for (const auto *actor : graph.CollectVisible({-100000, -100000, 100000, 100000}))
        {
            const auto &name = actor->GetName();
            if (name.find("boundary/") != 0)
            {
                continue;
            }
            gates += name.find("/gate/") != std::string::npos;
            walls += name.find("/wall/") != std::string::npos;
        }
        // The connected overworld removed the old tutorial enclosure around Halo.
        assert(gates == 0 && walls == 0);
        GameRenderer::Get().Backend().EndScene(0);
        CityHud{}.Draw();
        Save(output / (camera.x > 0 ? "east-gate.bmp" : "south-bulkhead.bmp"));
    }
    Begin();
    auto &renderer = GameRenderer::Get().Backend();
    renderer.BeginModels();
    for (int gender = 0; gender < 2; ++gender)
    {
        for (int role = 0; role < 5; ++role)
        {
            auto pose = ModelRig::Pose(.8f, true, role == 0, 0, false, Gender(gender));
            Transform3D rotation;
            rotation.yaw = -.25f;
            Palette palette;
            palette.body = {.6f, .7f, .74f, 1};
            palette.accent = {.95f, .59f, .24f, 1};
            Drawing::DrawModel3D(ModelLibrary::Character(CharacterType(role), Gender(gender)),
                                 {140.f + role * 245, 320.f + gender * 340}, {3.2f, 3.2f, 3.2f}, rotation, 0,
                                 palette, &pose);
            Drawing::DrawLabel(78.f + role * 245, 360.f + gender * 340,
                               gender ? "여성형 장비복" : "남성형 장비복");
        }
    }
    renderer.EndModels();
    renderer.EndScene(0);
    Save(output / "body-variants.bmp");
    // The same scene actor selects body type from game data, rather than outfit or palette.
    game.Reset();
    world.isInsideHome = false;
    world.playerGender = Gender::Female;
    world.cameraPosition = world.playerPosition = kLiaPosition;
    Begin();
    game::SceneManager::Get(game::SceneKind::Exterior).Draw();
    renderer.EndScene(0);
    auto *actor = game::SceneManager::Get(game::SceneKind::Exterior).GetGraph().Find("player");
    assert(actor && !actor->GetRenderObjects().empty());
    auto female = actor->GetRenderObjects()[0].mesh;
    world.playerGender = Gender::Male;
    Begin();
    game::SceneManager::Get(game::SceneKind::Exterior).Draw();
    renderer.EndScene(0);
    assert(actor->GetRenderObjects()[0].mesh != female);
    CityHud{}.Draw();
    Save(output / "district-hud.bmp");
}

void CaptureHairAndCombat(const std::filesystem::path &output)
{
    Game::Get().Reset();
    auto &world = Game::Get().GetState();
    auto &renderer = GameRenderer::Get().Backend();
    const char *names[] = {"Buzz", "Side part", "Curls", "Bob", "Ponytail", "Bun"};
    for (bool rear : {false, true})
    {
        Begin();
        renderer.BeginModels();
        for (int gender = 0; gender < 2; ++gender)
        {
            for (int hair = 0; hair < int(HairStyle::Count); ++hair)
            {
                Vector2 screen = {108.f + hair * 212, 330.f + gender * 340};
                auto pose = ModelRig::Pose(0, false, false, 0, false, Gender(gender));
                Transform3D rotation;
                rotation.yaw = rear ? -2.5f : .35f;
                Palette palette;
                palette.body = {.5f, .65f, .7f, 1};
                Drawing::DrawModel3D(ModelLibrary::Character(CharacterType::Explorer, Gender(gender)), screen,
                                     {3.6f, 3.6f, 3.6f}, rotation, 0, palette, &pose);
                Drawing::DrawHair(screen, {3.6f, 3.6f, 3.6f}, rotation, 0, pose, CharacterType::Explorer,
                                  Gender(gender), HairStyle(hair));
                Drawing::DrawLabel(screen.x - 44, screen.y + 35, names[hair]);
            }
        }
        renderer.EndModels();
        renderer.EndScene(0);
        Save(output / (rear ? "hair-rear.bmp" : "hair-and-bodies.bmp"));
    }
    game::GameLevels::Mine().Enter(true);
    auto &mine = game::GameLevels::Mine().GetState();
    world.playerPosition = world.cameraPosition = {14.5f, 16.5f};
    std::fill(mine.tiles.begin(), mine.tiles.end(), game::Tile::Floor);
    ++mine.mapRevision;
    mine.survivors.clear();
    mine.rescueGroups[0].combatants = true;
    mine.survivors.push_back({100, 0, {16.5f, 15.5f}});
    mine.survivors.back().gender = Gender::Female;
    mine.survivors.back().combat.engaged = true;
    mine.survivors.back().combat.muzzleFlash = .05f;
    mine.riaPosition = {14.5f, 15.5f};
    mine.riaCombat.engaged = true;
    mine.riaCombat.muzzleFlash = .05f;
    mine.enemies = {{{19, 15.5f}}, {{18, 16.5f}}};
    for (auto &enemy : mine.enemies)
    {
        enemy.facing.yaw = 3.14f;
    }
    mine.tracers = {{{16.5f, 15.5f}, {18.5f, 15.5f}, .12f, true},
                    {{14.5f, 15.5f}, {16.5f, 15.5f}, .12f, true}};
    mine.lights = {{{16, 16}, 10, false}};
    Begin();
    game::SceneManager::Get(game::SceneKind::Mine).Draw();
    renderer.EndScene(0);
    static_cast<game::MineScene &>(game::SceneManager::Get(game::SceneKind::Mine)).DrawDarkness();
    Save(output / "npc-defence.bmp");
    game::GameLevels::Reset();
}
void CaptureMapNavigation(const std::filesystem::path &output)
{
    auto &game = Game::Get();
    auto &world = game.GetState();
    auto &renderer = GameRenderer::Get().Backend();
    game.Reset();
    world.isInsideHome = false;
    world.noticeSecondsRemaining = 0;
    world.cameraPosition = world.playerPosition = {0, 0};
    auto mapPixels = [&]() {
        Begin();
        renderer.EndScene(0);
        Drawing::DrawRectangle(0, 0, kCanvasWidth, kCanvasHeight, {.01f, .02f, .03f});
        MapHud::DrawMinimap();
        return Pixels();
    };
    auto baseline = mapPixels();
    world.facingYaw += 1.7f;
    world.cursorPosition = {world.cursorPosition.x - 400, world.cursorPosition.y + 250};
    auto rotated = mapPixels();
    auto pixelIndex = [](int x, int y) { return size_t((kCanvasHeight - y - 1) * kCanvasWidth + x) * 4; };
    auto mapCenter = MapHud::WorldToMap(world.playerPosition, false);
    float mapRadius = 0;
    while (MapHud::Contains({mapCenter.x + mapRadius, mapCenter.y}, false))
    {
        ++mapRadius;
    }
    --mapRadius;
    // Rotating the player cannot rotate any road/building outside the arrow itself.
    for (int y = 34; y < 253; ++y)
    {
        for (int x = 1025; x < 1247; ++x)
        {
            if ((x - mapCenter.x) * (x - mapCenter.x) + (y - mapCenter.y) * (y - mapCenter.y) > 18 * 18)
            {
                size_t index = pixelIndex(x, y);
                assert(std::equal(baseline.begin() + index, baseline.begin() + index + 4,
                                  rotated.begin() + index));
            }
        }
    }
    auto buildings = world.buildings;
    world.buildings = {{-40, -40, 80, 80, 100}};
    auto spanning = mapPixels();
    for (int y = 0; y < 260; ++y)
    {
        for (int x = 1015; x < 1256; ++x)
        {
            // A huge building crosses the entire rim; no fragment may escape the clipped map.
            if ((x - mapCenter.x) * (x - mapCenter.x) + (y - mapCenter.y) * (y - mapCenter.y) >
                (mapRadius + 2) * (mapRadius + 2))
            {
                size_t index = pixelIndex(x, y);
                assert(std::equal(rotated.begin() + index, rotated.begin() + index + 4,
                                  spanning.begin() + index));
            }
        }
    }
    world.buildings = std::move(buildings);
    world.mapVisible = true;
    assert(MapHud::HandleClick(MapHud::WorldToMap({200, 0}, true)));
    world.mapVisible = false;
    auto waypoint = mapPixels();
    int blueArrowPixels = 0;
    auto projected = MapHud::WorldToMap({200, 0}, false);
    float bearing = std::atan2(projected.y - mapCenter.y, projected.x - mapCenter.x);
    int tipX = int(mapCenter.x + std::cos(bearing) * (mapRadius - 11)),
        tipY = int(mapCenter.y + std::sin(bearing) * (mapRadius - 11));
    for (int y = tipY - 13; y < tipY + 14; ++y)
    {
        for (int x = tipX - 13; x < tipX + 14; ++x)
        {
            size_t i = pixelIndex(x, y);
            blueArrowPixels += waypoint[i] < 160 && waypoint[i + 1] > 180 && waypoint[i + 2] > 240;
        }
    }
    assert(blueArrowPixels > 20);
    auto captureScene = [&](const char *name) {
        Begin();
        game::SceneManager::Get(game::SceneManager::Current()).Draw();
        renderer.EndScene(world.animationTimeSeconds);
        if (game::GameLevels::Mine().IsActive())
        {
            static_cast<game::MineScene &>(game::SceneManager::Get(game::SceneKind::Mine)).DrawDarkness();
        }
        Hud::Render();
        Save(output / name);
    };
    captureScene("map-city-circle-destination.bmp");
    world.mapVisible = true;
    captureScene("map-city-full.bmp");
    world.mapVisible = false;
    game::GameLevels::Mine().Enter(true);
    auto &mine = game::GameLevels::Mine().GetState();
    assert(!mine.rescueGroups.empty());
    auto &mineMap = game::GameLevels::Mine().Map();
    auto route = mineMap.FindRoute(mine.entry, mine.rescueGroups[0].position);
    assert(!route.empty());
    size_t destination = route.size() > 8 ? route.size() - 8 : 0;
    for (size_t i = 0; i <= destination; ++i)
    {
        mineMap.Reveal(route[i]);
    }
    world.cameraPosition = world.playerPosition = route[destination];
    mine.enemies.clear();
    mine.lights.push_back({world.playerPosition, 16, false});
    game::GameLevels::Mine().Rescue().Scan();
    game::GameLevels::Mine().Rescue().Update(.8f);
    assert(!mine.scannerContacts.empty());
    captureScene("map-mine-scan-bearings.bmp");
    world.mapVisible = true;
    assert(!MapHud::HandleClick(MapHud::WorldToMap(game::kRuinSignal, true)));
    assert(MapHud::HandleClick(MapHud::WorldToMap(mine.entry, true)));
    captureScene("map-mine-full.bmp");
    world.mapVisible = false;
    auto aim = game::MineLevel::GetAimDirection(game::GameLevels::Mine().GetAimAngle());
    mine.enemies = {{{world.playerPosition.x + aim.x * .8f, world.playerPosition.y + aim.y * .8f}}};
    game::GameLevels::Mine().Combat().Melee();
    mine.meleeSeconds = .4f;
    captureScene("mine-melee.bmp");
    game::GameLevels::Chapter().Enter(true);
    world.noticeSecondsRemaining = 0;
    world.mapVisible = true;
    assert(MapHud::HandleClick(MapHud::WorldToMap({32.5f, 12.5f}, true)));
    captureScene("map-frontier-full.bmp");
    game.Reset();
}

void CaptureCivicSystems(const std::filesystem::path &output)
{
    auto &game = Game::Get();
    auto &world = game.GetState();
    auto &renderer = GameRenderer::Get().Backend();
    game.Reset();
    world.isInsideHome = false;
    world.playerPosition = world.cameraPosition = {2, 0};
    auto &law = CivicJustice::State();
    law.wanted = 5;
    law.heat = 1000;
    law.identified = true;
    law.infamy = 75;
    SecurityOfficer officer;
    officer.position = {4, 2};
    officer.lastKnown = world.playerPosition;
    officer.tier = 5;
    officer.health = 260;
    officer.facing.yaw = -2.2f;
    officer.muzzleFlash = .05f;
    law.officers.push_back(officer);
    law.tracers.push_back({officer.position, world.playerPosition, .12f, true});
    auto draw = [&](const char *name) {
        Begin();
        game::SceneManager::Get(game::SceneKind::Exterior).Draw();
        renderer.EndScene(world.animationTimeSeconds);
        game::SceneManager::Get(game::SceneKind::Hud).Draw();
        renderqueue::Flush();
        assert(glGetError() == GL_NO_ERROR);
        Save(output / name);
    };
    draw("civic-wanted.bmp");
    auto wanted = Pixels();
    auto mapDifference = [](const std::vector<unsigned char> &a, const std::vector<unsigned char> &b) {
        size_t changed = 0;
        for (int y = 60; y < 220; ++y)
        {
            for (int x = 1065; x < 1224; ++x)
            {
                size_t at = (size_t(kCanvasHeight - 1 - y) * kCanvasWidth + x) * 4;
                changed += a[at] != b[at] || a[at + 1] != b[at + 1] || a[at + 2] != b[at + 2];
            }
        }
        return changed;
    };
    law.wanted = 0;
    draw("civic-no-search-markers.bmp");
    assert(mapDifference(wanted, Pixels()) > 10); // Search markers only appear while wanted.
    law.wanted = 5;
    law.officers.front().facing.yaw += kPi;
    draw("civic-security-turned.bmp");
    assert(mapDifference(wanted, Pixels()) > 10); // The map cone follows actual heading.
    law.officers.front().facing.yaw -= kPi;
    law.identified = false;
    law.responseStarted = true;
    law.initialUnseenSeconds = 8;
    draw("civic-unidentified-search.bmp");
    assert(mapDifference(wanted, Pixels()) > 10); // Search and identified pursuit have different colors.
    law.identified = true;
    game::GameLevels::Mine().GetState().player.health = 0;
    HospitalRecovery::Begin();
    HospitalRecovery::Update(.84f);
    assert(HospitalRecovery::Opacity() > .95f);
    draw("civic-medical-fade.bmp");
    auto pixels = Pixels();
    size_t dark = 0;
    for (size_t i = 0; i < pixels.size(); i += 4)
    {
        dark += pixels[i] < 30 && pixels[i + 1] < 30 && pixels[i + 2] < 30;
    }
    assert(dark > size_t(kCanvasWidth * kCanvasHeight * .9f));
    HospitalRecovery::Update(1.6f);
    assert(!HospitalRecovery::Active());
    assert(game::GameLevels::Mine().GetState().player.health > 0 && law.wanted == 0 && law.infamy > 0);
    draw("civic-hospital.bmp");
    game.Reset();
}

void ReadDialogue()
{
    auto &d = Game::Get().GetState().dialogue;
    int count = 0;
    while (Dialogue::Active())
    {
        assert(++count < 200);
        if (!d.pages[d.page].choices.empty())
        {
            assert(Dialogue::Select(0));
        }
        assert(Dialogue::Advance());
    }
}
void CaptureDialogue(const std::filesystem::path &output)
{
    auto &game = Game::Get();
    auto &world = game.GetState();
    auto &renderer = GameRenderer::Get().Backend();
    game.Reset();
    auto capture = [&](const char *name) {
        Begin();
        game::SceneManager::Get(game::SceneManager::Current()).Draw();
        renderer.EndScene(world.animationTimeSeconds);
        game::SceneManager::Get(game::SceneKind::Hud).Draw();
        renderqueue::Flush();
        assert(glGetError() == GL_NO_ERROR);
        Save(output / name);
    };
    world.journalVisible = true;
    capture("dialogue-prologue-journal.bmp");
    world.journalVisible = false;
    world.isInsideHome = false;
    world.isInObservatory = true;
    world.playerPosition = kObservatoryConsole;
    world.cameraPosition = {0, 0};
    game.InteractWithNearbyTarget();
    assert(Dialogue::Active());
    capture("dialogue-observatory-voice.bmp");
    Dialogue::Advance();
    capture("dialogue-observatory-player.bmp");
    Dialogue::Advance();
    capture("dialogue-observatory-ria.bmp");
    ReadDialogue();
    Dialogue::Start(
        "render/choices",
        {{"page",
          "리아",
          "현장",
          "문장을 천천히 읽어도 기록은 사라지지 않아. 조사 내용을 다시 확인하고 준비가 끝나면 출발하자.",
          {{"depart", "조사 기록을 확인했으니 현장으로 출발한다"},
           {"prepare", "아직 준비한다. 헤일로에서 장비와 보급품을 다시 확인한다"},
           {"review", "잠깐 기다린다. 지금까지 읽은 대사와 조사 기록을 다시 확인한다"}}}});
    Dialogue::Select(1);
    game.ShowNotice("보급품 획득 / 이 알림은 대화와 별도로 표시됩니다.");
    capture("dialogue-choices.bmp");
    world.dialogueHistoryVisible = true;
    capture("dialogue-history.bmp");
    game.Reset();
}

void CaptureDeliveredUi(const std::filesystem::path &output)
{
    auto &g = Game::Get();
    auto &w = g.GetState();
    auto &renderer = GameRenderer::Get().Backend();
    assert(renderer.UiSpriteCount() >= 159);
    auto draw = [&](const char *name) {
        Begin();
        game::SceneManager::Get(game::SceneManager::Current()).Draw();
        renderer.EndScene(w.animationTimeSeconds);
        if (game::GameLevels::Mine().IsActive())
        {
            static_cast<game::MineScene &>(game::SceneManager::Get(game::SceneKind::Mine)).DrawDarkness();
        }
        game::SceneManager::Get(game::SceneKind::Hud).Draw();
        renderqueue::Flush();
        assert(glGetError() == GL_NO_ERROR);
        Save(output / name);
    };
    g.Reset();
    Hud::OpenMenu(UiScreen::Title);
    draw("ui-title.bmp");
#if defined(_DEBUG) || defined(DEBUG)
    Hud::OpenMenu(UiScreen::Stages);
    draw("ui-stages.bmp");
    w.ui.focus = int(TestStage::WeaponUnlocked);
    draw("ui-stages-weapon-unlocked.bmp");
#endif
    Hud::OpenMenu(UiScreen::Pause);
    draw("ui-pause.bmp");
    Hud::OpenMenu(UiScreen::Options);
    draw("ui-options.bmp");
    Hud::OpenMenu(UiScreen::Summary);
    draw("ui-summary.bmp");
    Hud::OpenMenu(UiScreen::Help);
    draw("ui-help.bmp");
    Hud::OpenMenu(UiScreen::Confirm);
    draw("ui-confirm.bmp");
    Hud::CloseMenu();
    w.isInsideHome = false;
    w.playerPosition = w.cameraPosition = kCityReceiverPosition;
    auto &law = CivicJustice::State();
    law.wanted = 5;
    law.heat = 900;
    law.infamy = 80;
    auto &mine = game::GameLevels::Mine().GetState();
    mine.player.health = 18;
    draw("ui-city-unarmed.bmp");
    assert(WeaponWheel::Open());
    draw("ui-weapon-wheel-empty.bmp");
    WeaponWheel::Close();
    mine.loadout.GrantPistol();
    mine.loadout.Select(combat::WeaponSlot::Secondary);
    g.MouseMotion(640, 400);
    assert(WeaponWheel::Open());
    g.MouseMotion(780, 470);
    draw("ui-weapon-wheel-pistol.bmp");
    const auto savedWheelPreferences = w.uiPreferences;
    w.uiPreferences.background = .8f;
    w.uiPreferences.border = .8f;
    w.uiPreferences.content = .85f;
    draw("ui-weapon-wheel-minimum-opacity.bmp");
    w.uiPreferences = savedWheelPreferences;
    WeaponWheel::Close();
    combat::Shot shot{};
    mine.pistol.TryFire(0, shot);
    mine.pistol.Reload();
    draw("ui-city-combat.bmp");
    const std::string fullNotice =
        "헤일로 수신망에 조사 기록을 전달했습니다. 발전기·운송대·폐설비의 기록을 확인한 다음 "
        "리아에게 보고하세요. 확인한 기록은 의료 이송 뒤에도 유지됩니다. 아직 읽지 않은 중요한 "
        "대화는 안전한 곳에서 이어 읽을 수 있습니다. 마지막 문장도 생략 없이 표시합니다.";
    const auto noticePages = Hud::TextPages(fullNotice, 294, 16, 4);
    assert(noticePages.size() > 1);
    g.ShowNotice(fullNotice);
    for (size_t page = 0; page < noticePages.size(); ++page)
    {
        w.noticeSecondsRemaining = w.noticeDurationSeconds - float(page) * 6;
        const auto name = "ui-notice-complete-page-" + std::to_string(page + 1) + ".bmp";
        draw(name.c_str());
    }
    w.noticeSecondsRemaining = 0;
    w.isBikeMounted = true;
    w.bikeSpeed = -.65f;
    draw("ui-bike-reverse.bmp");
    w.bikeSpeed = 12.8f;
    w.pressedKeys[' '] = true;
    draw("ui-bike-boost.bmp");
    g.Reset();
    auto &chapter = game::GameLevels::Chapter();
    chapter.Enter(true);
    chapter.GetState().convoyRescued = true;
    w.playerPosition = w.cameraPosition = {21.4f, 23.0f};
    mine.player.salvage = 10;
    Hud::OpenMenu(UiScreen::Supply);
    draw("ui-supply.bmp");
    Hud::CloseMenu();
    mine.player.health = 0;
    HospitalRecovery::Begin();
    HospitalRecovery::Update(.7f);
    draw("ui-medical-transfer.bmp");
    HospitalRecovery::Update(3);
    HospitalRecovery::Update(3);
    assert(w.ui.screen == UiScreen::Medical);
    draw("ui-medical-result.bmp");
    g.Reset();
    game::GameLevels::Mine().Enter(true);
    mine.enemies.clear();
    w.playerPosition = w.cameraPosition = mine.entry;
    game::GameLevels::Mine().Rescue().Scan();
    game::GameLevels::Mine().Rescue().Update(.6f);
    draw("ui-mine-scan.bmp");
    Dialogue::Start(
        "ui/radio",
        {{"radio", "리아", "무전", "빛을 따라 이동해. 구조 신호는 가까워지면 다시 스캔하자.", {}}});
    w.dialogue.blocking = false;
    draw("ui-mine-radio.bmp");
    ReadDialogue();
    auto style = renderer.GetStyle();
    style.resolution = WorldResolution::Quarter;
    renderer.SetStyle(style);
    draw("ui-pixel-world.bmp");
    style.resolution = WorldResolution::Native;
    renderer.SetStyle(style);
    Hud::OpenMenu(UiScreen::Options);
    w.uiPreferences.background = .8f;
    w.uiPreferences.border = .8f;
    w.uiPreferences.content = .85f;
    draw("ui-opacity-minimum.bmp");
    Hud::CloseMenu();
    game::GameLevels::Mine().Leave();
    w.playerPosition = w.cameraPosition = kCityReceiverPosition;
    Hud::OpenMenu(UiScreen::Summary);
    draw("ui-opacity-minimum-city.bmp");
    w.uiPreferences = {};
    g.Reset();
    w.isInsideHome = false;
    w.playerPosition = w.cameraPosition = kCityReceiverPosition;
    Dialogue::Start("ui/high-resolution",
                    {{"text",
                      "헤일로 N-0 외곽 설비 통신 기록 관리 담당자 · 현장 연결",
                      "수신 기록",
                      "긴 한글과 English 123 문구를 실제 화면에서 확인합니다. 화면 크기가 달라도 필수 대사는 "
                      "빠지지 않고, 선택지와 조작 안내가 서로 겹치지 않아야 합니다.",
                      {{"one", "현재 조사 기록을 보관하고 현장으로 출발한다"},
                       {"two", "아직 준비한다. 보급품과 지금까지 확인한 내용을 다시 점검한다"},
                       {"three", "헤일로에 남아 다른 조사 현장의 기록을 먼저 확인한다"}}}});
    HWND surface = WindowFromDC(wglGetCurrentDC());
    auto resizeSurface = [&](int width, int height) {
        if (useGlfwContext)
        {
            // GLFW sizes the client area. SetWindowPos sizes the decorated outer
            // window and would leave glReadPixels reading beyond its framebuffer.
            glfwSetWindowSize(platform::Window(), width, height);
            glfwPollEvents();
            int actualWidth = 0, actualHeight = 0;
            glfwGetFramebufferSize(platform::Window(), &actualWidth, &actualHeight);
            if (actualWidth != width || actualHeight != height)
            {
                std::cerr << "Requested " << width << 'x' << height << "; GLFW framebuffer is " << actualWidth
                          << 'x' << actualHeight << '\n';
            }
            assert(actualWidth == width && actualHeight == height);
        }
        else
        {
            assert(SetWindowPos(surface, nullptr, 0, 0, width, height,
                                SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE));
        }
    };
    for (auto size : {std::pair<int, int>{1920, 1080}, {2560, 1440}})
    {
        resizeSurface(size.first, size.second);
        g.Resize(size.first, size.second);
        renderqueue::BeginFrame();
        renderer.BeginScene(size.first, size.second);
        glMatrixMode(GL_PROJECTION);
        glLoadIdentity();
        glOrtho(0, kCanvasWidth, kCanvasHeight, 0, -65536, 65536);
        glMatrixMode(GL_MODELVIEW);
        glLoadIdentity();
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        game::SceneManager::Get(game::SceneManager::Current()).Draw();
        renderer.EndScene(0);
        Hud::Render();
        renderqueue::Flush();
        assert(glGetError() == GL_NO_ERROR);
        Save(output /
                 ("ui-dialogue-" + std::to_string(size.first) + "x" + std::to_string(size.second) + ".bmp"),
             size.first, size.second);
    }
    resizeSurface(kCanvasWidth, kCanvasHeight);
    g.Resize(kCanvasWidth, kCanvasHeight);
    g.Reset();
}
void CaptureAnimationBlends(const std::filesystem::path &output)
{
    auto &renderer = GameRenderer::Get().Backend();
    const char *labels[] = {"전진", "전진·왼쪽",   "왼쪽",   "후진·왼쪽",
                            "후진", "후진·오른쪽", "오른쪽", "전진·오른쪽"};
    for (int gender = 0; gender < 2; ++gender)
    {
        Begin();
        renderer.BeginModels();
        for (int direction = 0; direction < 8; ++direction)
        {
            auto pose = ModelRig::Pose(2, true, true, 0, false, Gender(gender));
            pose.blended = true;
            pose.aimWeight = 1;
            pose.locomotionPhase = .21f;
            float angle = direction * 6.2831853f / 8;
            pose.moveLeft = std::sin(angle) * 1.25f;
            pose.moveForward = std::cos(angle) * 1.25f;
            Transform3D transform;
            transform.yaw = -.3f;
            Palette palette;
            palette.body = {.55f, .72f, .78f, 1};
            Vector2 screen = {180.f + (direction % 4) * 300, 300.f + (direction / 4) * 350};
            Drawing::DrawModel3D(ModelLibrary::Character(CharacterType::Explorer, Gender(gender)), screen,
                                 {3, 3, 3}, transform, 0, palette, &pose);
            Drawing::DrawHair(screen, {3, 3, 3}, transform, 0, pose, CharacterType::Explorer, Gender(gender),
                              HairStyle::SidePart);
            Drawing::DrawLabel(screen.x - 65, screen.y + 35, labels[direction]);
        }
        renderer.EndModels();
        renderer.EndScene(0);
        Save(output / (gender ? "animation-aim-female.bmp" : "animation-aim-male.bmp"));
    }
    Begin();
    renderer.BeginModels();
    for (int state = 0; state < 4; ++state)
    {
        auto pose = ModelRig::Pose(2, true, state != 0);
        pose.blended = true;
        pose.moveForward = 1.8f;
        pose.locomotionPhase = .23f;
        pose.aimWeight = state >= 2 ? 1.f : 0;
        if (state == 3)
        {
            pose.fireSeconds = .25f;
        }
        Transform3D transform;
        transform.yaw = -.3f;
        Palette palette;
        palette.body = {.55f, .72f, .78f, 1};
        Vector2 screen = {180.f + state * 300, 520};
        Drawing::DrawModel3D(ModelLibrary::Character(CharacterType::Explorer, Gender::Male), screen,
                             {4, 4, 4}, transform, 0, palette, &pose);
        const char *names[] = {"맨손 이동", "무장 이동", "조준 이동", "사격 상체 레이어"};
        Drawing::DrawLabel(screen.x - 80, screen.y + 45, names[state]);
    }
    renderer.EndModels();
    renderer.EndScene(0);
    Save(output / "animation-layers.bmp");
    for (bool reload : {false, true})
    {
        Begin();
        renderer.BeginModels();
        for (int i = 0; i < 8; ++i)
        {
            auto gender = Gender(i / 4);
            auto type = i % 2 ? CharacterType::Engineer : CharacterType::Explorer;
            auto pose = ModelRig::Pose(2, true, true, 0, false, gender);
            pose.blended = true;
            pose.moveForward = i % 4 == 0 ? 0.f : i % 4 == 1 ? 1.08f : 2.46f;
            pose.locomotionPhase = .31f;
            pose.aimWeight = i % 4 == 3 ? 1.f : 0.f;
            pose.reloadProgress = reload ? .22f + .19f * (i % 4) : -1.f;
            Transform3D transform;
            transform.yaw = -.3f;
            Palette palette;
            palette.body = {.55f, .72f, .78f, 1};
            Vector2 screen = {180.f + i % 4 * 300, 300.f + i / 4 * 350};
            Drawing::DrawModel3D(ModelLibrary::Character(type, gender), screen, {3, 3, 3}, transform, 0,
                                 palette, &pose);
            Drawing::DrawHair(screen, {3, 3, 3}, transform, 0, pose, type, gender, HairStyle::SidePart);
            Drawing::DrawLabel(screen.x - 90, screen.y + 40,
                               reload ? "재장전 / 하체 이동 유지" : "운반 / 정지·걷기·달리기·조준");
        }
        renderer.EndModels();
        renderer.EndScene(0);
        Save(output / (reload ? "animation-pistol-reload.bmp" : "animation-pistol-carry.bmp"));
    }
}

void CapturePlayerMomentum(const std::filesystem::path &output)
{
    auto &g = Game::Get();
    auto &w = g.GetState();
    auto &renderer = GameRenderer::Get().Backend();
    for (auto gender : {Gender::Male, Gender::Female})
    {
        g.EnterTestStage(TestStage::Mine);
        auto &mine = game::GameLevels::Mine().GetState();
        std::fill(mine.tiles.begin(), mine.tiles.end(), game::Tile::Floor);
        mine.enemies.clear();
        w.playerPosition = w.cameraPosition = {20.5f, 20.5f};
        w.playerGender = gender;
        w.facingYaw = -kPi / 4;
        struct Moment
        {
            CharacterPose pose;
            float yaw;
            std::string label;
        };
        std::vector<Moment> moments;
        auto step = [&](int frames, const char *label) {
            for (int i = 0; i < frames; ++i)
            {
                g.Update(1.f / 60);
            }
            auto pose = g.PlayerPose();
            assert(std::isfinite(pose.motionForwardLean) && std::fabs(pose.motionForwardLean) <= .091f);
            moments.push_back({pose, w.facingYaw, label});
        };
        g.KeyDown('d', 0, 0);
        step(2, "출발 · 체중 이동");
        step(14, "가속 · 보행 연결");
        for (int i = 0; i < 30; ++i)
        {
            g.Update(1.f / 60);
        }
        g.KeyUp('d', 0, 0);
        g.KeyDown('a', 0, 0);
        step(1, "반대 입력 · 제동");
        step(7, "속도 회수 · 회전");
        step(9, "반전 · 밀어내기");
        step(15, "반대 방향 재가속");
        Begin();
        renderer.BeginModels();
        for (size_t i = 0; i < moments.size(); ++i)
        {
            auto &moment = moments[i];
            Transform3D transform;
            transform.yaw = moment.yaw;
            Vector2 screen = {240.f + (i % 3) * 400, 300.f + (i / 3) * 350};
            Drawing::DrawModel3D(ModelLibrary::Character(CharacterType::Explorer, gender), screen, {3, 3, 3},
                                 transform, 0, {}, &moment.pose);
            Drawing::DrawHair(screen, {3, 3, 3}, transform, 0, moment.pose, CharacterType::Explorer, gender,
                              HairStyle::SidePart);
            Drawing::DrawLabel(screen.x - 90, screen.y + 40, moment.label);
        }
        renderer.EndModels();
        renderer.EndScene(0);
        Save(output / (gender == Gender::Male ? "motion-player-male.bmp" : "motion-player-female.bmp"));
    }
    g.Reset();
}
void CaptureChapter(const std::filesystem::path &output)
{
    auto &game = Game::Get();
    auto &world = game.GetState();
    auto &level = game::GameLevels::Chapter();
    auto &renderer = GameRenderer::Get().Backend();
    game.Reset();
    level.Enter(true);
    auto &s = level.GetState();
    auto interact = [&](game::ChapterAction action) {
        bool found = false;
        for (auto point : level.Interactions())
        {
            if (point.action == action)
            {
                world.playerPosition = point.position;
                found = true;
                break;
            }
        }
        assert(found);
        ReadDialogue();
        level.Interact();
        ReadDialogue();
    };
    auto capture = [&](const char *name, Vector2 camera, bool city = false) {
        world.cameraPosition = world.playerPosition = camera;
        s.ria.position = {camera.x + .8f, camera.y + .8f};
        Begin();
        game::SceneManager::Get(city ? game::SceneKind::Exterior : game::SceneKind::Frontier).Draw();
        renderer.EndScene(world.animationTimeSeconds);
        game::SceneManager::Get(game::SceneKind::Hud).Draw();
        renderqueue::Flush();
        assert(glGetError() == GL_NO_ERROR);
        const auto &stats = renderer.GetFrameStatistics();
        assert(stats.instancedDraws > 0 && stats.shadowDraws > 0);
        Save(output / name);
    };
    capture("chapter-generator.bmp", {11, 12});
    interact(game::ChapterAction::Generator);
    interact(game::ChapterAction::IsolateLine);
    interact(game::ChapterAction::PortableLight);
    capture("chapter-generator-restored.bmp", {11, 12});
    interact(game::ChapterAction::Kain);
    interact(game::ChapterAction::Receiver);
    capture("chapter-convoy.bmp", {33, 12.5f});
    interact(game::ChapterAction::SurveyOne);
    interact(game::ChapterAction::SurveyTwo);
    interact(game::ChapterAction::SurveyThree);
    interact(game::ChapterAction::Escort);
    for (int i = 0; i < 140; ++i)
    {
        level.Update(.05f);
    }
    capture("chapter-escort.bmp", {32, 19});
    for (int i = 0; i < 600 && !s.convoyRescued; ++i)
    {
        level.Update(.05f);
    }
    assert(s.convoyRescued && s.kainJoined);
    ReadDialogue();
    capture("chapter-relay.bmp", {30, 32});
    interact(game::ChapterAction::TradeProof);
    interact(game::ChapterAction::Scrappers);
    interact(game::ChapterAction::Ledger);
    interact(game::ChapterAction::DetailLedger);
    world.journalVisible = true;
    capture("chapter-journal.bmp", {32, 32});
    world.journalVisible = false;
    level.Leave();
    level.InteractHub();
    assert(s.comparisonStarted);
    level.Update(80.f);
    assert(!s.recordsCompared);
    capture("chapter-comparison-unread.bmp", kCityReceiverPosition, true);
    ReadDialogue();
    assert(s.recordsCompared);
    capture("chapter-comparison.bmp", kCityReceiverPosition, true);
    std::ofstream snapshot(output / "chapter-snapshot.json");
    snapshot << monitoring::WorldSnapshot::Build(1, "chapter-render");
    game.Reset();
}

void BenchmarkQuality(const std::filesystem::path &output)
{
    std::ofstream report(output / "performance.json");
#ifdef _DEBUG
    constexpr bool optimized = false;
#else
    constexpr bool optimized = true;
#endif
    const auto &pbr = GameRenderer::Get().Backend().GetPbrTextureBudget();
    report << "{\"gpu\":\"" << glGetString(GL_RENDERER)
           << "\",\"resolution\":[1280,800],\"optimized\":" << (optimized ? "true" : "false")
           << ",\"pbr_vram_bytes\":" << pbr.residentBytes
           << ",\"pbr_budget_bytes\":" << pbr.budgetBytes
           << ",\"pbr_pilot_layers\":" << pbr.pilotLayers
           << ",\"pbr_detail_layers\":" << pbr.detailLayers
           << ",\"pbr_immutable\":" << (pbr.immutableStorage ? "true" : "false")
           << ",\"pbr_anisotropy\":" << pbr.anisotropy
           << ",\"warmup\":24,\"frames\":120,\"scenes\":[";
    auto &world = Game::Get().GetState();
    for (int scenario = 0; scenario < 16; ++scenario)
    {
        Game::Get().Reset();
        world.noticeSecondsRemaining = 0;
        constexpr const char *names[] = {"city",
                                         "observatory",
                                         "bike",
                                         "mine_entry",
                                         "mine_ruins",
                                         "mine_90_enemies",
                                         "npc_firefight_90_enemies",
                                         "frontier_generator",
                                         "frontier_convoy",
                                         "frontier_relay_combat",
                                         "city_security_5stars",
                                         "roads_junction",
                                         "roads_overpass",
                                         "roads_ramp",
                                         "planet_surface",
                                         "planet_surface_security_5stars"};
        if (scenario >= 14)
        {
            auto &g = Game::Get();
            assert(g.EnterTestStage(TestStage::SurfaceSurvey));
            auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(15);
            while (g.Surface() && (!g.Surface()->Ready() || g.Surface()->Stream().Snapshot()->chunks.empty()) &&
                   std::chrono::steady_clock::now() < deadline)
            {
                g.Update(0);
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            assert(g.Surface() && g.Surface()->Ready() && !g.Surface()->Stream().Snapshot()->chunks.empty());
            if (scenario == 15)
            {
                auto &law = CivicJustice::State();
                law.playerGrace = 1000;
                for (int c = 0; c < 6; ++c)
                {
                    PlanetSecurity::Report(Offense::Homicide, g.Surface()->Pose().origin);
                }
                law.heat = 1000;
                law.wanted = 5;
                law.infamy = 100;
                for (int i = 0; i < 6; ++i)
                {
                    PlanetSecurity::Spawn();
                }
            }
        }
        if (scenario == 0)
        {
            world.isInsideHome = false;
            world.playerPosition = kLiaPosition;
            world.cameraPosition = kLiaPosition;
        }
        if (scenario >= 11 && scenario < 14)
        {
            world.isInsideHome = false;
            constexpr Vector2 stations[] = {{-32, -17}, {48, -17}, {48, -85}};
            world.playerPosition = world.cameraPosition = stations[scenario - 11];
        }
        if (scenario == 10)
        {
            world.isInsideHome = false;
            world.playerPosition = world.cameraPosition = {2, 0};
            auto &law = CivicJustice::State();
            law.heat = 1000;
            law.wanted = 5;
            law.infamy = 100;
            law.playerGrace = 1000;
            for (int i = 0; i < 10; ++i)
            {
                SecurityOfficer officer;
                officer.id = law.nextOfficer++;
                officer.tier = 5;
                officer.health = 260;
                officer.position = {4.f + (i % 5) * 2.f, -2.f + (i / 5) * 3.f};
                officer.lastKnown = world.playerPosition;
                if (CivicJustice::Solid(officer.position, .35f))
                {
                    officer.position = {-18.f + i, 0};
                }
                law.officers.push_back(officer);
            }
        }
        if (scenario == 1)
        {
            world.isInsideHome = false;
            world.isInObservatory = true;
        }
        if (scenario == 2)
        {
            auto &q = game::GameLevels::Mine().GetState().quest;
            q.Advance(game::MineQuestStage::ShowRecord);
            q.Advance(game::MineQuestStage::CheckCityRelay);
            world.isBikeMounted = true;
            world.isInsideHome = false;
            world.bikePosition = world.playerPosition = world.cameraPosition = {128, 0};
        }
        if (scenario >= 3 && scenario < 7)
        {
            game::GameLevels::Mine().Enter(true);
            auto &mine = game::GameLevels::Mine().GetState();
            mine.invulnerability = 1000;
            if (scenario >= 4)
            {
                mine.quest.Advance(game::MineQuestStage::BypassPower);
                world.playerPosition = game::kRuinSignal;
                world.cameraPosition = world.playerPosition;
            }
            if (scenario == 5)
            {
                auto enemies = mine.enemies;
                mine.enemies.insert(mine.enemies.end(), enemies.begin(), enemies.end());
                mine.enemies.insert(mine.enemies.end(), enemies.begin(), enemies.end());
            }
        }
        if (scenario == 6)
        {
            auto &mine = game::GameLevels::Mine().GetState();
            for (int y = 36; y < 59; ++y)
            {
                for (int x = 36; x < 59; ++x)
                {
                    mine.tiles[y * game::kMapSize + x] = game::Tile::Floor;
                }
            }
            ++mine.mapRevision;
            mine.enemies.clear();
            for (int i = 0; i < 90; ++i)
            {
                float angle = i * 6.2831853f / 90;
                mine.enemies.push_back(
                    {{47.5f + std::cos(angle) * 6.5f, 46.5f + std::sin(angle) * 6.5f}, 500});
            }
            mine.riaPosition = {46.5f, 46.5f};
            for (size_t i = 0; i < mine.survivors.size(); ++i)
            {
                auto &npc = mine.survivors[i];
                npc.position = {45.5f + float(i % 4), 45.5f + float(i / 4)};
                mine.rescueGroups[npc.group].position = {47, 46.5f};
            }
            mine.lights.push_back({{47, 46.5f}, 10, false});
        }
        if (scenario >= 7 && scenario < 10)
        {
            auto &chapter = game::GameLevels::Chapter();
            chapter.Enter(true);
            world.cameraPosition = world.playerPosition = scenario == 7   ? Vector2{11, 12}
                                                          : scenario == 8 ? Vector2{33, 13}
                                                                          : Vector2{30, 32};
            auto &s = chapter.GetState();
            s.ria.position = {world.playerPosition.x + 1, world.playerPosition.y};
            s.invulnerability = 1000;
            if (scenario == 9)
            {
                s.hostile = true;
                s.kainJoined = true;
                s.kain.position = {30, 33};
            }
        }
        if (scenario == 0 || scenario == 2 || (scenario >= 10 && scenario < 14))
        {
            for (int warm = 0; warm < 900; ++warm)
            {
                CivicCombat::Update(1.f / 60);
                CivicJustice::Update(1.f / 60);
                BodyCollision::Update(1.f / 60);
                Overworld::Traffic().Update(world, 1.f / 60);
                Overworld::Flights().Update(world, 1.f / 60);
                CityResidents::Get().Update(world, 1.f / 60);
            }
        }
        bool npcShotsObserved = false;
        std::vector<double> samples;
        double draws = 0, instanced = 0, triangles = 0, shadowTris = 0, lod1 = 0, lod2 = 0, culled = 0,
               skinReuses = 0;
        for (int frame = 0; frame < 144; ++frame)
        {
            const auto previousDraws = profiling::ReadCounter(profiling::Counter::DrawCalls);
            auto start = std::chrono::steady_clock::now();
            profiling::BeginFrame(names[scenario]);
            if (scenario >= 14)
            {
                Game::Get().Update(1.f / 60);
            }
            else
            {
                world.animationTimeSeconds += 1.f / 60;
                if (scenario == 0 || scenario == 2 || scenario >= 10)
                {
                    CivicCombat::Update(1.f / 60);
                    CivicJustice::Update(1.f / 60);
                    BodyCollision::Update(1.f / 60);
                    Overworld::Traffic().Update(world, 1.f / 60);
                    Overworld::Flights().Update(world, 1.f / 60);
                    CityResidents::Get().Update(world, 1.f / 60);
                }
                auto npcShotsBefore = profiling::ReadCounter(profiling::Counter::NpcShots);
                if (auto *level = game::GameLevels::Active())
                {
                    level->Update(1.f / 60);
                }
                npcShotsObserved |= profiling::ReadCounter(profiling::Counter::NpcShots) > npcShotsBefore;
                game::SceneManager::Update(1.f / 60);
            }
            Begin();
            if (scenario < 3 || (scenario >= 10 && scenario < 14))
            {
                game::SceneManager::Get(game::SceneKind::Background).Draw();
                renderqueue::Flush();
                glDepthMask(GL_TRUE);
                glClear(GL_DEPTH_BUFFER_BIT);
            }
            else if (scenario >= 14)
            {
                Drawing::DrawRectangle(0, 0, float(kCanvasWidth), float(kCanvasHeight), {.045f, .085f, .11f});
                renderqueue::Flush();
                glDepthMask(GL_TRUE);
                glClear(GL_DEPTH_BUFFER_BIT);
            }
            game::SceneManager::Get(game::SceneManager::Current()).Draw();
            GameRenderer::Get().Backend().EndScene(world.animationTimeSeconds);
            if (scenario >= 3 && scenario < 7)
            {
                static_cast<game::MineScene &>(game::SceneManager::Get(game::SceneKind::Mine)).DrawDarkness();
            }
            game::SceneManager::Get(game::SceneKind::Hud).Draw();
            renderqueue::Flush();
            profiling::EndGpuFrame();
            glFinish();
            assert(glGetError() == GL_NO_ERROR);
            const auto frameDraws = profiling::ReadCounter(profiling::Counter::DrawCalls) - previousDraws;
            profiling::EndFrame();
            double milliseconds =
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
            if (frame >= 24)
            {
                samples.push_back(milliseconds);
                draws += frameDraws;
                const auto &stats = GameRenderer::Get().Backend().GetFrameStatistics();
                instanced += stats.instancedDraws;
                triangles += stats.triangles;
                shadowTris += stats.shadowTriangles;
                lod1 += stats.lod1Instances;
                lod2 += stats.lod2Instances;
                culled += stats.culledObjects;
                skinReuses += stats.skinSlotReuses;
            }
        }
        if (scenario == 6)
        {
            assert(npcShotsObserved);
        }
        std::sort(samples.begin(), samples.end());
        double sum = 0;
        for (double n : samples)
        {
            sum += n;
        }
        double average = sum / samples.size(), p95 = samples[size_t(samples.size() * .95)],
               p99 = samples[size_t(samples.size() * .99)];
        const auto overBudget =
            std::count_if(samples.begin(), samples.end(), [](double ms) { return ms > 1000.0 / 60.0; });
        report << (scenario ? "," : "") << "{\"name\":\"" << names[scenario]
               << "\",\"average_ms\":" << average << ",\"p95_ms\":" << p95 << ",\"p99_ms\":" << p99
               << ",\"max_ms\":" << samples.back() << ",\"over_budget_frames\":" << overBudget
               << ",\"sample_frames\":" << samples.size() << ",\"draw_calls\":" << draws / samples.size()
               << ",\"instanced_draws\":" << instanced / samples.size()
               << ",\"triangles\":" << triangles / samples.size()
               << ",\"shadow_triangles\":" << shadowTris / samples.size()
               << ",\"lod1_instances\":" << lod1 / samples.size()
               << ",\"lod2_instances\":" << lod2 / samples.size()
               << ",\"culled_objects\":" << culled / samples.size()
               << ",\"skin_slot_reuses\":" << skinReuses / samples.size() << "}";
        std::cout << names[scenario] << ": average " << average << " ms; p95 " << p95 << " ms (" << 1000 / p95
                  << " fps); p99 " << p99 << " ms; draws " << draws / samples.size()
                  << "; tris " << triangles / samples.size() << " (shadow " << shadowTris / samples.size()
                  << "); skinReuse " << skinReuses / samples.size()
                  << "; over 16.67 ms " << overBudget << "/" << samples.size() << std::endl;
    }
    report << "]}";
}

} // namespace
int main(int argc, char **argv)
{
    setvbuf(stdout, nullptr, _IONBF, 0);
    setvbuf(stderr, nullptr, _IONBF, 0);
    _set_error_mode(_OUT_TO_STDERR);
    useGlfwContext = argc > 2 && std::string(argv[argc - 1]) == "--glfw";
    if (argc > 2 && std::string(argv[1]) == "--encounter-delivery")
    {
        OffscreenContext context;
        GameRenderer::Get().Initialize();
        const std::filesystem::path output = argv[2];
        std::filesystem::create_directories(output);
        TestEncounterDelivery(output);
        GameRenderer::Get().Shutdown();
        std::cout << "Encounter animation, depth-tested VFX atlas and mine HUD capture checks passed.\n";
        return 0;
    }
    if (argc > 1 && std::string(argv[1]) == "--civic-only")
    {
        OffscreenContext context;
        GameRenderer::Get().Initialize();
        std::filesystem::path output = argc > 2 ? argv[2] : "x64/RevisionChecks/civic-renders";
        std::filesystem::create_directories(output);
        CaptureCivicSystems(output);
        GameRenderer::Get().Shutdown();
        std::cout << "Civic minimap and medical visual checks passed.\n";
        return 0;
    }
    if (argc > 1 && std::string(argv[1]) == "--dialogue-only")
    {
        OffscreenContext context;
        GameRenderer::Get().Initialize();
        std::filesystem::path output = argc > 2 ? argv[2] : "x64/RevisionChecks/dialogue-renders";
        std::filesystem::create_directories(output);
        CaptureDialogue(output);
        CaptureChapter(output);
        CaptureDeliveredUi(output);
        GameRenderer::Get().Shutdown();
        std::cout << "Dialogue visual checks passed.\n";
        return 0;
    }
    if (argc > 2 && std::string(argv[1]) == "--stage3-render")
    {
        try
        {
            OffscreenContext context;
            GameRenderer::Get().Initialize();
            const std::filesystem::path output = argv[2];
            std::filesystem::create_directories(output);
            std::cout << "[stage3] starting CaptureStage3Visuals..." << std::endl;
            CaptureStage3Visuals(output);
            GameRenderer::Get().Shutdown();
            std::cout << "Stage 3 visual captures completed.\n";
            return 0;
        }
        catch (const std::exception &e)
        {
            std::cerr << "[stage3] exception: " << e.what() << std::endl;
            return 2;
        }
    }
    if (argc > 2 && (std::string(argv[1]) == "--surface-signals" || std::string(argv[1]) == "--road-connections"))
    {
        OffscreenContext context;
        GameRenderer::Get().Initialize();
        const std::filesystem::path output = argv[2];
        std::filesystem::create_directories(output);
        CaptureSurfaceRoadSignals(output, std::string(argv[1]) == "--road-connections");
        GameRenderer::Get().Shutdown();
        return 0;
    }
    if (argc > 1 && std::string(argv[1]) == "--roads-only")
    {
        OffscreenContext context;
        GameRenderer::Get().Initialize();
        std::filesystem::path output = argc > 2 ? argv[2] : "x64/RevisionChecks/road-renders";
        std::filesystem::create_directories(output);
        CaptureRoadDelivery(output);
        GameRenderer::Get().Shutdown();
        return 0;
    }
    if (argc > 1 && std::string(argv[1]) == "--maps-only")
    {
        OffscreenContext context;
        GameRenderer::Get().Initialize();
        std::filesystem::path output = argc > 2 ? argv[2] : "x64/RevisionChecks/renders";
        std::filesystem::create_directories(output);
        CaptureMapNavigation(output);
        GameRenderer::Get().Shutdown();
        std::cout << "Map visual checks passed.\n";
        return 0;
    }
    if (argc > 1 && std::string(argv[1]) == "--r4-only")
    {
        OffscreenContext context;
        GameRenderer::Get().Initialize();
        if (argc > 2 && std::string(argv[2]) != "--glfw")
        {
            std::filesystem::path output = argv[2];
            std::filesystem::create_directories(output);
            TestR4PbrAndSkinSharing(&output);
        }
        else
        {
            TestR4PbrAndSkinSharing();
        }
        GameRenderer::Get().Shutdown();
        return 0;
    }
    if (argc > 1 && std::string(argv[1]) == "--benchmark")
    {
        OffscreenContext context;
        GameRenderer::Get().Initialize();
        std::filesystem::path output = argc > 2 ? argv[2] : "x64/RevisionChecks/renders";
        std::filesystem::create_directories(output);
        BenchmarkQuality(output);
        GameRenderer::Get().Shutdown();
        return 0;
    }
    if (argc > 1 && std::string(argv[1]) == "--flight-stress")
    {
        OffscreenContext context;
        GameRenderer::Get().Initialize();
        auto &g = Game::Get();
        auto &w = g.GetState();
        assert(g.EnterTestStage(TestStage::SurfaceSurvey));
        auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(15);
        while (g.Surface() && (!g.Surface()->Ready() || g.Surface()->Stream().Snapshot()->chunks.empty()) &&
               std::chrono::steady_clock::now() < deadline)
        {
            g.Update(0);
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        assert(g.Surface() && g.Surface()->Ready());
        auto &a = w.aircraft;
        const auto plan = g.Surface()->Stream().Snapshot()->planet;
        std::vector<world::SurfacePoint> waypoints;
        for (const auto &reg : plan->regions)
        {
            if (reg.center.space == world::SpaceKind::Surface)
            {
                waypoints.push_back(reg.access.position);
            }
        }
        if (!waypoints.empty())
        {
            g.RelocateSurfaceSurvey(waypoints.front());
        }
        a.position = g.Surface()->Pose().origin;
        a.position->altitudeMeters += 4.;
        a.SetYaw(.25f, g.Surface()->Origin());
        a.mounted = true;
        a.grounded = false;
        a.health = PlayerAircraft::MaxHealth;
        size_t wpIndex = 1;
        for (unsigned frame = 0; frame < 1800; ++frame)
        {
            a.health = PlayerAircraft::MaxHealth;
            if (!waypoints.empty() && frame % 300 == 0 && frame > 0)
            {
                const auto &target = waypoints[wpIndex % waypoints.size()];
                ++wpIndex;
                auto nearTarget = world::SurfaceGeometry::Advance(world::SurfaceGeometry::Frame(target), -180, -180,
                                                                  g.Surface()->Planet().radiusMeters)
                                      .origin;
                g.RelocateSurfaceSurvey(nearTarget);
                a.position = g.Surface()->Pose().origin;
                a.position->altitudeMeters += (frame % 600 == 0) ? 140. : 35.;
                a.mounted = true;
                a.grounded = false;
                a.velocity = {};
                const auto localDir = g.Surface()->Local(target);
                a.SetYaw(float(std::atan2(localDir.y, localDir.x)), g.Surface()->Origin());
            }
            w.pressedKeys['w'] = 1;
            w.pressedKeys[platform::SprintKey] = 1;
            w.pressedKeys[' '] = (frame % 300 < 90) ? 1 : 0;
            w.pressedKeys['c'] = (frame % 300 >= 180 && frame % 300 < 210) ? 1 : 0;
            w.pressedKeys['d'] = (frame % 170 >= 130 && frame % 170 < 150) ? 1 : 0;
            w.pressedKeys['a'] = (frame % 230 >= 190 && frame % 230 < 210) ? 1 : 0;
            w.mapVisible = (frame % 200 >= 185 && frame % 200 < 195);
            g.Update(1.f / 60.f);
            GameRenderer::Get().Draw();
            if (frame % 30 == 0)
            {
                (void)monitoring::WorldSnapshot::Build(frame, "flight-stress");
            }
            if (frame % 4 == 0)
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
        }
        w.pressedKeys['w'] = w.pressedKeys[platform::SprintKey] = w.pressedKeys[' '] = w.pressedKeys['c'] =
            w.pressedKeys['a'] = w.pressedKeys['d'] = 0;
        w.mapVisible = false;
        g.Reset();
        GameRenderer::Get().Shutdown();
        std::cout << "High-speed aircraft flight stress test passed (1800 frames).\n";
        return 0;
    }
    TestModelsAndRig();
    TestAnimationBlending();
    TestHairAndBodyShape();
    TestCityAndTravel();
    TestScaleGenderAndDistrict();
    TestScrolling();
    OffscreenContext context;
    GameRenderer::Get().Initialize();
    std::cout << "Checking antialiasing, depth and effect occlusion.\n" << std::flush;
    TestAntialiasing();
    TestBatchReuse();
    TestR4PbrAndSkinSharing();
    TestShadowGroundRebase();
    TestDepth();
    TestEffectDepth();
    TestForwardFlashlightMask();
    std::cout << "Checking quest resources and city coverage.\n" << std::flush;
    TestQuestAndResources();
    std::filesystem::path output = argc > 1 ? argv[1] : "x64/ModelChecks/renders";
    std::filesystem::create_directories(output);
    TestR4PbrAndSkinSharing(&output);
    TestCityCoverage(output);
    CaptureScenes(output);
    TestPixelPresentation(output);
    QualityCaptures(output);
    TestTrafficOcclusion(output);
    CaptureCrossingSignals(output);
    CaptureRoadDelivery(output);
    CaptureAircraftThrusters(output);
    CaptureDistrictAndBodies(output);
    CaptureHairAndCombat(output);
    CaptureDialogue(output);
    CaptureChapter(output);
    CaptureDeliveredUi(output);
    CaptureMapNavigation(output);
    CaptureAnimationBlends(output);
    CapturePlayerMomentum(output);
    CaptureCivicSystems(output);
    CapturePlanetSurface(output);
    BenchmarkQuality(output);
    GameRenderer::Get().Shutdown();
    std::cout << "Resource GLB meshes, 23-bone skins, nine wardrobes, direct driving, billboard effects, "
                 "cartoon lighting, "
                 "pixel presentation and scene checks passed.\n";
}
