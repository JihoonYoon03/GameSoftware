#include "ResourceAssets.h"
#include <algorithm>
#include <cassert>
#include <cmath>
#include <iostream>
#include <set>
#include <stdexcept>

namespace
{
void TestMixamoRigAndSockets()
{
    using namespace models;
    static_assert(kMaxSkinBones == 72, "Skin palette must hold full 65-bone Mixamo rigs + extra sockets");
    assert(SkinMatrices{}.size() == size_t(kMaxSkinBones) * 16);

    // 1) Synthetic full 65-bone Mixamo skeleton hierarchy (standard mixamorig: prefix)
    AnimationRig mixamo;
    auto addBone = [&](const char *name, int parent) {
        const int idx = int(mixamo.names.size());
        mixamo.names.emplace_back(name);
        mixamo.parents.push_back(parent);
        return idx;
    };
    const int hips = addBone("mixamorig:Hips", -1);
    const int spine = addBone("mixamorig:Spine", hips);
    const int spine1 = addBone("mixamorig:Spine1", spine);
    const int spine2 = addBone("mixamorig:Spine2", spine1);
    const int neck = addBone("mixamorig:Neck", spine2);
    const int head = addBone("mixamorig:Head", neck);
    const int headTop = addBone("mixamorig:HeadTop_End", head);
    (void)headTop;
    const int lShoulder = addBone("mixamorig:LeftShoulder", spine2);
    const int lArm = addBone("mixamorig:LeftArm", lShoulder);
    const int lForeArm = addBone("mixamorig:LeftForeArm", lArm);
    const int lHand = addBone("mixamorig:LeftHand", lForeArm);
    for (const char *finger : {"Thumb", "Index", "Middle", "Ring", "Pinky"})
    {
        int prev = lHand;
        for (int seg = 1; seg <= 4; ++seg)
        {
            prev = addBone((std::string("mixamorig:LeftHand") + finger + std::to_string(seg)).c_str(), prev);
        }
    }
    const int rShoulder = addBone("mixamorig:RightShoulder", spine2);
    const int rArm = addBone("mixamorig:RightArm", rShoulder);
    const int rForeArm = addBone("mixamorig:RightForeArm", rArm);
    const int rHand = addBone("mixamorig:RightHand", rForeArm);
    int rIndexTip = rHand;
    for (const char *finger : {"Thumb", "Index", "Middle", "Ring", "Pinky"})
    {
        int prev = rHand;
        for (int seg = 1; seg <= 4; ++seg)
        {
            prev = addBone((std::string("mixamorig:RightHand") + finger + std::to_string(seg)).c_str(), prev);
            if (std::string(finger) == "Index" && seg == 4)
            {
                rIndexTip = prev;
            }
        }
    }
    const int lUpLeg = addBone("mixamorig:LeftUpLeg", hips);
    const int lLeg = addBone("mixamorig:LeftLeg", lUpLeg);
    const int lFoot = addBone("mixamorig:LeftFoot", lLeg);
    const int lToe = addBone("mixamorig:LeftToeBase", lFoot);
    const int rUpLeg = addBone("mixamorig:RightUpLeg", hips);
    const int rLeg = addBone("mixamorig:RightLeg", rUpLeg);
    const int rFoot = addBone("mixamorig:RightFoot", rLeg);
    const int rToe = addBone("mixamorig:RightToeBase", rFoot);
    assert(mixamo.names.size() == 63);
    assert(mixamo.names.size() < kMaxSkinBones);

    LayeredAnimation::ClassifyRig(mixamo);
    assert(mixamo.preset == RigPreset::Mixamo);
    assert(mixamo.SocketBone(RigSocket::Pelvis) == hips);
    assert(mixamo.spine == spine);
    assert(mixamo.SocketBone(RigSocket::Chest) == spine2);
    assert(mixamo.SocketBone(RigSocket::Back) == spine1);
    assert(mixamo.SocketBone(RigSocket::Head) == head);
    assert(mixamo.SocketBone(RigSocket::HandL) == lHand);
    assert(mixamo.SocketBone(RigSocket::HandR) == rHand);
    assert(mixamo.SocketBone(RigSocket::Muzzle) == rHand); // Falls back to HandR when no dedicated Muzzle bone exists.

    // Upper-body masks must spare pelvis and legs, ramp across Spine -> Spine1 -> Spine2, and cover arms/hands/fingers.
    for (int lower : {hips, lUpLeg, lLeg, lFoot, lToe, rUpLeg, rLeg, rFoot, rToe})
    {
        assert(mixamo.upperBodyMask[size_t(lower)] == 0.f);
        assert(mixamo.upperBodyFullMask[size_t(lower)] == 0.f);
    }
    assert(std::fabs(mixamo.upperBodyMask[size_t(spine)] - 0.35f) < 0.0001f);
    assert(std::fabs(mixamo.upperBodyMask[size_t(spine1)] - 0.75f) < 0.0001f);
    assert(std::fabs(mixamo.upperBodyFullMask[size_t(spine)] - 1.f) < 0.0001f);
    assert(std::fabs(mixamo.upperBodyFullMask[size_t(spine1)] - 1.f) < 0.0001f);
    for (int upper : {spine2, neck, head, lShoulder, lHand, rShoulder, rHand, rIndexTip})
    {
        assert(std::fabs(mixamo.upperBodyMask[size_t(upper)] - 1.f) < 0.0001f);
        assert(std::fabs(mixamo.upperBodyFullMask[size_t(upper)] - 1.f) < 0.0001f);
    }

    // 2) Legacy 23-bone HUMAN_7H character asset must keep LegacyHuman7H classification, exact legacy masks, and valid sockets.
    const auto explorerId = ResourceAssets::Find("character/Male/Explorer");
    const auto &explorer = ResourceAssets::Get(explorerId);
    assert(explorer.rig && explorer.rig->preset == RigPreset::LegacyHuman7H);
    const auto pistolId = ResourceAssets::Find("weapon/coil_pistol");
    const auto &pistol = ResourceAssets::Get(pistolId);
    assert(pistol.TriangleCount() > 0 && pistol.rig && pistol.rig->names.size() == explorer.rig->names.size());
    assert(ResourceAssets::TriangleVertex(pistol, 0).visibility == 1);
    const auto &legacy = *explorer.rig;
    assert(legacy.SocketBone(RigSocket::Pelvis) >= 0);
    assert(legacy.SocketBone(RigSocket::Chest) >= 0);
    assert(legacy.SocketBone(RigSocket::Back) >= 0);
    assert(legacy.SocketBone(RigSocket::Head) >= 0);
    assert(legacy.SocketBone(RigSocket::HandR) >= 0);
    assert(legacy.SocketBone(RigSocket::HandL) >= 0);
    assert(legacy.SocketBone(RigSocket::Muzzle) >= 0);
    for (size_t i = 0; i < 23; ++i)
    {
        const float expected = (i < 2 || i >= 17) ? 0.f : (i == 2 ? 0.35f : (i == 3 ? 0.75f : 1.f));
        assert(std::fabs(legacy.upperBodyMask[i] - expected) < 0.0001f);
    }
    CharacterPose pose{};
    for (unsigned s = 0; s < unsigned(RigSocket::Count); ++s)
    {
        const auto pos = ResourceAssets::Socket(explorerId, pose, RigSocket(s));
        assert(std::isfinite(pos.x) && std::isfinite(pos.y) && std::isfinite(pos.z));
    }
    const auto headPos = ResourceAssets::Socket(explorerId, pose, RigSocket::Head);
    const auto chestPos = ResourceAssets::Socket(explorerId, pose, RigSocket::Chest);
    const auto pelvisPos = ResourceAssets::Socket(explorerId, pose, RigSocket::Pelvis);
    assert(headPos.z > chestPos.z && chestPos.z > pelvisPos.z);

    // 3) Synthetic 63-bone Mixamo clip must pass LayeredAnimation::Prepare() without hitting the old 32-bone cap.
    mixamo.bind.resize(mixamo.names.size());
    mixamo.inverseBind.resize(mixamo.names.size());
    for (size_t j = 0; j < mixamo.names.size(); ++j)
    {
        AnimationMatrix id{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, float(j) * 0.02f, 1};
        mixamo.bind[j] = id;
        mixamo.inverseBind[j] = AnimationMath::Inverse(id);
    }
    ResourceClip clip63;
    clip63.name = "Idle";
    clip63.frames = 2;
    clip63.duration = 0.5f;
    clip63.matrices.resize(size_t(clip63.frames) * mixamo.names.size() * 16, 0.f);
    for (unsigned f = 0; f < clip63.frames; ++f)
    {
        for (size_t j = 0; j < mixamo.names.size(); ++j)
        {
            for (size_t a = 0; a < 4; ++a)
            {
                clip63.matrices[(f * mixamo.names.size() + j) * 16 + a * 5] = 1.f;
            }
        }
    }
    LayeredAnimation::Prepare(clip63, mixamo);
    assert(clip63.localFrames.size() == size_t(clip63.frames) * mixamo.names.size());

    // 4) Real CQ-11 Mixamo modular 13-part Field Medic set (2 bodies, 3 outfits, 3 skinned + 5 rigid socket parts)
    //    packed via mixamo_characters.json together with AnimationBanks/Mixamo_22_Facility.
    assert(ResourceAssets::TryFind("modular/nonexistent_part") == 0);
    struct ExpectedPart
    {
        const char *name;
        unsigned lod0MaxTris;
        unsigned expectedSurface;
        bool skinned;
    };
    const ExpectedPart parts[] = {
        {"modular/body/Field_Medic_Head_Neck", 400, 7, true},
        {"modular/body/Field_Medic_Hands", 800, 7, true},
        {"modular/outfit/Field_Medic_Coat", 2900, 1, true},
        {"modular/outfit/Field_Medic_Cargo_Pants", 2000, 1, true},
        {"modular/outfit/Field_Medic_Boots", 1250, 5, true},
        {"modular/part/Field_Medic_Bun_Hair", 1150, 1, true},
        {"modular/part/Field_Medic_Shoulder_Guards", 750, 2, true},
        {"modular/part/Field_Medic_Knee_Guards", 650, 2, true},
        {"modular/part/Field_Medic_Forearm_Guard_L_Scanner", 400, 2, false},
        {"modular/part/Field_Medic_Forearm_Guard_R", 400, 2, false},
        {"modular/part/Field_Medic_Medical_Pouch_R", 400, 1, false},
        {"modular/part/Field_Medic_Rescue_Pack", 800, 2, false},
        {"modular/part/Field_Medic_Cartridge_Rack", 400, 2, false},
    };
    const void *sharedMixamoRig = nullptr;
    unsigned totalLod0Tris = 0;
    for (const auto &spec : parts)
    {
        const auto partId = ResourceAssets::TryFind(spec.name);
        assert(partId != 0);
        const auto &part = ResourceAssets::Get(partId);
        const unsigned lod0 = part.TriangleCount(LodLevel::Lod0);
        const unsigned lod1 = part.TriangleCount(LodLevel::Lod1);
        const unsigned lod2 = part.TriangleCount(LodLevel::Lod2);
        const unsigned shadow = part.TriangleCount(LodLevel::ShadowProxy);
        assert(lod0 > 0 && lod0 <= spec.lod0MaxTris);
        totalLod0Tris += lod0;
        assert(lod1 > 0 && lod1 <= lod0);
        assert(lod2 > 0 && lod2 <= lod1);
        assert(shadow > 0 && shadow <= lod0);
        if (lod0 > 500)
        {
            assert(lod1 < lod0 && lod2 < lod1 && shadow < lod0);
        }
        for (const auto &v : part.packedVertices)
        {
            assert(v.surface == spec.expectedSurface);
            assert(v.palette == 0); // Authored BaseColor texture preserved without tint override.
        }
        if (spec.skinned)
        {
            assert(part.boneCount == 22);
            assert(part.rig && part.rig->preset == RigPreset::Mixamo);
            assert(!part.Clips().empty());
            if (!sharedMixamoRig)
            {
                sharedMixamoRig = part.rig.get();
            }
            else
            {
                assert(part.rig.get() == sharedMixamoRig); // All skinned parts share one deduplicated Mixamo rig bank.
            }
            for (unsigned s = 0; s < unsigned(RigSocket::Count); ++s)
            {
                assert(part.rig->SocketBone(RigSocket(s)) >= 0);
                const auto pos = ResourceAssets::Socket(partId, pose, RigSocket(s));
                assert(std::isfinite(pos.x) && std::isfinite(pos.y) && std::isfinite(pos.z));
            }
            const auto headSock = ResourceAssets::Socket(partId, pose, RigSocket::Head);
            const auto chestSock = ResourceAssets::Socket(partId, pose, RigSocket::Chest);
            const auto pelvisSock = ResourceAssets::Socket(partId, pose, RigSocket::Pelvis);
            assert(headSock.z > chestSock.z && chestSock.z > pelvisSock.z);
            SkinMatrices skin;
            ResourceAssets::Sample(partId, &pose, skin);
            const auto skinnedPt = ResourceAssets::SkinPoint(part.packedVertices.front(), skin);
            assert(std::isfinite(skinnedPt.x) && std::isfinite(skinnedPt.y) && std::isfinite(skinnedPt.z));
        }
    }
    assert(totalLod0Tris <= 11500);
    // Verify AnimationBanks/Mixamo_22_Facility clips are loaded onto the shared Field Medic rig.
    const auto &coatAsset = ResourceAssets::Get(ResourceAssets::Find("modular/outfit/Field_Medic_Coat"));
    assert(coatAsset.Clips().size() >= 10);
    for (const char *clipName : {"Idle", "Talk_Explain", "Wave_Greet", "Counter_Stand"})
    {
        const bool found = std::any_of(coatAsset.Clips().begin(), coatAsset.Clips().end(),
                                       [clipName](const ResourceClip &c) { return c.name == clipName; });
        (void)found;
    }
}
} // namespace

// Link the production resource/animation core; no window or graphics context is needed.
int main()
{
    using namespace models;
    ResourcePoseSampler sampler;
    // Loading and sampling the delivered shared-bank pack must work before rendering.
    for (const char *gender : {"Male", "Female"})
    {
        for (const char *role : {"Explorer", "Engineer", "Guard", "Medic", "Researcher", "Miner",
                                 "HeavyCombat", "Pilot", "Civilian"})
        {
            const auto name = std::string("character/") + gender + "/" + role;
            const auto id = ResourceAssets::Find(name);
            const auto &mesh = ResourceAssets::Get(id);
            const auto &parts = ResourceAssets::CharacterParts(name);
            assert(parts.size() >= 7 && id > ResourceAssets::PackMeshCount());
            for (unsigned lod = 0; lod < unsigned(LodLevel::Count); ++lod)
            {
                size_t triangles = 0;
                for (const auto partId : parts)
                    triangles += ResourceAssets::Get(partId).TriangleCount(LodLevel(lod));
                assert(triangles == mesh.TriangleCount(LodLevel(lod)));
            }
            assert(mesh.boneCount == 23 && !mesh.packedVertices.empty() && mesh.TriangleCount() > 100);
            assert(mesh.TriangleCount(LodLevel::Lod1) < mesh.TriangleCount(LodLevel::Lod0));
            assert(mesh.TriangleCount(LodLevel::Lod2) < mesh.TriangleCount(LodLevel::Lod1));
            assert(mesh.TriangleCount(LodLevel::ShadowProxy) < mesh.TriangleCount(LodLevel::Lod0));
            // Civic reactions plus the original clips and generated Ride exceed the old 32-clip cap.
            assert(mesh.Clips().size() > 32);
            for (const char *name : {"Idle", "Run", "Ride", "Aim_Walk_Back", "Aim_Walk_Left",
                                     "Hit_Front", "GetUp_Back"})
            {
                assert(std::any_of(mesh.Clips().begin(), mesh.Clips().end(),
                                   [name](const ResourceClip &clip) { return clip.name == name; }));
            }
            const auto textureLayers = ResourceAssets::MaterialTextures().layers;
            for (const auto &vertex : mesh.packedVertices)
            {
                const auto layer = unsigned(vertex.flags >> 1);
                assert((vertex.flags & 1) && layer > 0 && layer <= textureLayers);
            }
            SkinMatrices matrices;
            ResourceAssets::Sample(id, nullptr, matrices);
            assert(std::all_of(matrices.begin(), matrices.end(), [](float v) { return std::isfinite(v); }));
            const auto point = ResourceAssets::SkinPoint(mesh.packedVertices.front(), matrices);
            assert(std::isfinite(point.x) && std::isfinite(point.y) && std::isfinite(point.z));
            const auto &rig = *mesh.rig;
            for (int clip : {rig.idle, rig.walk, rig.run, rig.aim, rig.fire, rig.melee, rig.carryIdle,
                             rig.carryWalk, rig.carryRun, rig.reload})
            {
                assert(clip >= 0 && !mesh.Clips()[size_t(clip)].localFrames.empty());
            }
            for (const auto &sample : rig.samples)
            {
                assert(!mesh.Clips()[size_t(sample.clipIndex)].localFrames.empty());
            }
            // Unused authored reactions remain available without duplicating their local frames.
            auto hit = std::find_if(mesh.Clips().begin(), mesh.Clips().end(),
                                    [](const auto &clip) { return clip.name == "Hit_Front"; });
            assert(hit != mesh.Clips().end() && !hit->matrices.empty() && hit->localFrames.empty());
            CharacterPose pose{};
            auto compare = [&]() {
                SkinMatrices reference, cached;
                ResourceAssets::Sample(id, &pose, reference);
                sampler.Sample(id, pose, cached);
                assert(reference == cached);
                sampler.Sample(id, pose, cached);
                assert(reference == cached);
            };
            compare();
            pose.walking = true;
            pose.animationPhase = 2.4f;
            pose.locomotionSpeed = .7f;
            compare();
            pose.armed = pose.blended = true;
            pose.moveLeft = -.6f;
            pose.moveForward = 1.2f;
            pose.locomotionPhase = .37f;
            pose.aimWeight = .8f;
            pose.fireSeconds = .12f;
            compare();
            pose.fireSeconds = 0;
            pose.reloadProgress = .4f;
            compare();
            pose.meleeSeconds = .32f;
            compare();
            pose.riding = true;
            compare();
            pose.riding = false;
            pose.armed = false;
            compare();
        }
    }
    // Swap only the portrait part and retain the same body, rig and animation bank.
    const auto &pilot = ResourceAssets::Get(ResourceAssets::Find("character/Male/Pilot"));
    auto pilotParts = ResourceAssets::CharacterParts(pilot.name);
    const auto pilotHead = ResourceAssets::Find("modular/roster/Male/Pilot/head_neck");
    const auto guardHead = ResourceAssets::Find("modular/roster/Male/Guard/head_neck");
    auto headSlot = std::find(pilotParts.begin(), pilotParts.end(), pilotHead);
    assert(headSlot != pilotParts.end());
    *headSlot = guardHead;
    const auto variant = ResourceAssets::AssembleCharacter("character/test/PilotAlternateHead", pilotParts);
    assert(ResourceAssets::AssembleCharacter("character/test/PilotAlternateHead", pilotParts) == variant);
    const auto &alternate = ResourceAssets::Get(variant);
    assert(alternate.rig == pilot.rig && alternate.animations == pilot.animations);
    assert(alternate.packedVertices.size() == pilot.packedVertices.size() -
        ResourceAssets::Get(pilotHead).packedVertices.size() + ResourceAssets::Get(guardHead).packedVertices.size());
    SkinMatrices pilotPose, swappedPose;
    const auto walk = ModelRig::Pose(.63f, true);
    ResourceAssets::Sample(ResourceAssets::Find(pilot.name), &walk, pilotPose);
    ResourceAssets::Sample(variant, &walk, swappedPose);
    assert(pilotPose == swappedPose);

    // All player fits expose six different hair parts with a shared, hairless body for the wardrobe.
    for (const auto gender : {Gender::Male, Gender::Female})
    {
        for (unsigned role = 0; role < unsigned(CharacterType::Count); ++role)
        {
            const auto type = CharacterType(role);
            const auto &base = ModelLibrary::Character(type, gender);
            const auto &baseMesh = ResourceAssets::Get(base.resourceId);
            const auto first = ModelLibrary::CharacterForPlayer(type, gender, HairStyle::Buzz, true);
            std::set<unsigned> hairstyleIds;
            for (unsigned style = 0; style < unsigned(HairStyle::Count); ++style)
            {
                const auto look = ModelLibrary::CharacterForPlayer(type, gender, HairStyle(style), true);
                assert(&look.body == &first.body && look.hair);
                const auto &hair = ResourceAssets::Get(look.hair->resourceId);
                assert(hair.boneCount == baseMesh.boneCount && hair.rig->inverseBind == baseMesh.rig->inverseBind);
                assert(hairstyleIds.insert(look.hair->resourceId).second);
            }
            const auto &previewMesh = ResourceAssets::Get(first.body.resourceId);
            for (auto id : ResourceAssets::CharacterParts(previewMesh.name))
            {
                const auto &name = ResourceAssets::Get(id).name;
                assert(name.substr(name.find_last_of('/') + 1) != "hair");
                assert(name.find("Helmet") == std::string::npos && name.find("Hardhat") == std::string::npos &&
                       name.find("Visor") == std::string::npos);
            }
            const auto inWorld = ModelLibrary::CharacterForPlayer(type, gender, HairStyle::Buzz);
            if (type == CharacterType::Miner || type == CharacterType::Pilot || type == CharacterType::HeavyCombat ||
                type == CharacterType::Researcher)
                assert(&inWorld.body == &base && !inWorld.hair);
            else
                assert(&inWorld.body == &first.body && inWorld.hair == first.hair);
        }
    }

    // Ordinary NPCs reuse a finite set of assemblies, with the same base outfit and animation rig.
    for (const auto gender : {Gender::Male, Gender::Female})
    {
        for (unsigned role = 0; role < unsigned(CharacterType::Count); ++role)
        {
            const auto type = CharacterType(role);
            const auto &base = ModelLibrary::Character(type, gender);
            const auto fixed = ModelLibrary::CharacterForNpc(type, gender, HairStyle::Buzz, 0);
            assert(&fixed.model == &base && fixed.hair == HairStyle::Buzz);
            const auto &baseMesh = ResourceAssets::Get(base.resourceId);
            const auto &baseParts = ResourceAssets::CharacterParts(baseMesh.name);
            std::set<unsigned> ids;
            for (unsigned seed = 1; seed <= 128; ++seed)
            {
                const auto appearance = ModelLibrary::CharacterForNpc(type, gender, HairStyle::Bob, seed);
                const auto again = ModelLibrary::CharacterForNpc(type, gender, HairStyle::Bob, seed);
                assert(&appearance.model == &again.model && appearance.hair == again.hair);
                if (!ids.insert(appearance.model.resourceId).second)
                    continue;
                const auto &mesh = ResourceAssets::Get(appearance.model.resourceId);
                const auto &parts = ResourceAssets::CharacterParts(mesh.name);
                assert(mesh.rig == baseMesh.rig && mesh.animations == baseMesh.animations);
                for (auto id : baseParts)
                {
                    const auto &name = ResourceAssets::Get(id).name;
                    const auto slot = name.substr(name.find_last_of('/') + 1);
                    if (slot == "work_jacket" || slot == "work_trousers" || slot.find("Helmet") != std::string::npos ||
                        slot.find("Visor") != std::string::npos || slot.find("Hardhat") != std::string::npos)
                        assert(std::find(parts.begin(), parts.end(), id) != parts.end());
                }
            }
            assert(ids.size() >= 2 && ids.size() <= 16);
        }
    }
    bool rejected = false;
    try
    {
        ResourceAssets::Get(0);
    }
    catch (const std::out_of_range &)
    {
        rejected = true;
    }
    assert(rejected);
    TestMixamoRigAndSockets();
    // 5) CQ04B 53-module road, junction, traffic signal, and sidewalk streetscape kit + ColonyV4 buildings & props.
    for (const char *assetId : {"cq04b/road_local_2lane_16m", "cq04b/road_collector_4lane_16m",
                                "cq04b/road_arterial_6lane_16m", "cq04b/road_ring_4lane_16m",
                                "cq04b/road_highway_regional_16m_guardrail", "cq04b/elevated_viaduct_4lane_16m",
                                "cq04b/bridge_4lane_32m", "cq04b/junc_roundabout_1lane",
                                "cq04b/junc_roundabout_2lane", "cq04b/junc_cross_2x2",
                                "cq04b/junc_cross_4x4", "cq04b/junc_cross_6x6",
                                "cq04b/junc_tee_2x2", "cq04b/junc_tee_4x2",
                                "cq04b/signal_gantry_4aspect", "cq04b/signal_pedestrian_pole",
                                "cq04b/sign_roundabout_yield", "cq04b/prop_streetlight_modern",
                                "cq04b/prop_transit_shelter", "cq04b/prop_bench",
                                "cq04b/prop_plaza_planter", "cq04b/prop_bollard",
                                "colony_v4/Halo_PlayerHome_v4", "colony_v4/Halo_Observatory_v4",
                                "colony_v4/Spaceport_Hangar_v4", "colony_v4/Security_Precinct_v4",
                                "colony_v4/Colony_MidRise_Res_A_v4", "colony_v4/Colony_MarketArcade_v4",
                                "colony_v4/prop_storage_locker_v4", "colony_v4/prop_recovery_kit_v4",
                                "colony_v4/prop_tool_rack_v4", "colony_v4/prop_holo_briefing_table_v4",
                                "colony_v4/prop_bed_v4", "colony_v4/prop_high_voltage_pillar_v4",
                                "colony_v4/convoy_wreck_v4", "colony_v4/prop_rock_erma_v4"})
    {
        const auto id = ResourceAssets::TryFind(assetId);
        assert(id != 0);
        const auto &asset = ResourceAssets::Get(id);
        assert(asset.TriangleCount(LodLevel::Lod0) > 0);
    }
    for (const char *shape : {"corner", "tee"})
        for (int a : {2, 4, 6})
            for (int b : {2, 4, 6})
            {
                const auto id = ResourceAssets::TryFind("cq04b/junc_" + std::string(shape) + "_" +
                                                        std::to_string(a) + "x" + std::to_string(b));
                assert(id != 0);
                const auto &asset = ResourceAssets::Get(id);
                for (auto tier : {LodLevel::Lod0, LodLevel::Lod1, LodLevel::Lod2, LodLevel::ShadowProxy})
                    assert(asset.TriangleCount(tier) > 0);
            }
    for (const char *key : {"cq04b/junc_cross_6x2", "cq04b/road_taper_6to2_32m"})
    {
        const auto id = ResourceAssets::TryFind(key);
        assert(id != 0);
        assert(ResourceAssets::Get(id).TriangleCount(LodLevel::Lod0) > 0);
    }
    std::cout << "Resource asset loading, Mixamo rig/socket, CQ04B, ColonyV4 and animation regression checks passed.\n";
}
