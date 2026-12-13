"""Publish the reviewed portrait atlases and skinned head/neck parts for the roster."""

from dataclasses import replace
import json
from pathlib import Path
import shutil
import sys

import bpy
from mathutils.bvhtree import BVHTree

sys.path.insert(0, str(Path(__file__).resolve().parent))
from build_legacy_prototypes import (PALETTE, ROOT, TIERS, emit, images_for_blender,
                                     make_materials, read_glb, skin_summary, solid_weight, tag)
from build_legacy_character_roster import SELECTABLE_HAIR, roster_groom
from roster_face_layout import face_atlas
from roster_gender_fits import GENDER_FITS, original_fit
from roster_head_forms import fit_neck_to_collar


REVIEW = ROOT / "Reference/Test/Cartoon_Face_Projection"
TEXTURES = ROOT / "Export/Textures/Prototypes"
ROSTER = ROOT / "Export/CharacterRosterV4"
OUT = ROOT / "Export/CharacterHeadsV4"
SOURCE = ROOT / "Source/Prototypes/Character_Heads_V4.blend"
PRESETS = {
    "Player_Explorer": "Male_Oval", "Player_Explorer_Female": "Female_Heart",
    "Ria_Engineer_Female": "Female_Medium", "Ria_Engineer_Male": "Male_Medium",
    "Kain_Guard": "Male_Long", "Kain_Guard_Female": "Female_Square",
    "Mara_Medic": "Female_Medium", "Mara_Medic_Male": "Male_Medium",
    "NPC_Researcher": "Male_Medium", "NPC_Researcher_Female": "Female_Square",
    "NPC_Miner": "Male_Full", "NPC_Miner_Female": "Female_Full",
    "NPC_HeavyCombat": "Male_Round", "NPC_HeavyCombat_Female": "Female_Lean",
    "NPC_Pilot": "Female_Lean", "NPC_Pilot_Male": "Male_Lean",
    "NPC_Civilian": "Female_Round", "NPC_Civilian_Male": "Male_Full",
}


def append_scenes(path, names):
    with bpy.data.libraries.load(str(path), link=False) as (_, data):
        data.scenes = list(names)
    return dict(zip(names, data.scenes))


def head_at(scene, tier):
    collection = next(c for c in scene.collection.children if c.name.split('.')[0] == tier)
    return next(obj for obj in collection.objects if obj.get('part_role') == 'head_neck')


def reviewed_heads(styles):
    scenes = append_scenes(REVIEW / 'Cartoon_Face_Projection.blend', styles)
    return {styles[name]['asset']: {tier: scene.objects[f'{name} | {tier}'] for tier in TIERS}
            for name, scene in scenes.items()}


def cage(obj):
    return BVHTree.FromPolygons([obj.matrix_world @ v.co for v in obj.data.vertices],
                                [tuple(p.vertices) for p in obj.data.polygons])


def export_hair(scene,head,rig,fit,look,materials,reference):
    # Fit the same six styles to the exact revised skull used for this outfit.
    scalp_mesh=head.data.copy()
    scalp=bpy.data.objects.new("Hair fitting surface",scalp_mesh)
    scene.collection.objects.link(scalp)
    for vert in scalp_mesh.vertices:
        vert.co.y-=.020
        vert.co.z+=look.neck
    scalp_mesh.update()
    bpy.context.view_layer.update()
    group=bpy.data.collections.new(fit+' | Wardrobe hairstyles')
    scene.collection.children.link(group)
    parts=[]
    for name,style in SELECTABLE_HAIR.items():
        groom=roster_groom(scalp,group,materials,0,replace(look,hairstyle=style))
        for vert in groom.data.vertices:
            vert.co.y+=.020
        groom.data.materials[0]=materials["hair_roster_Ria_Engineer"]
        solid_weight(groom,rig,"head")
        parts.append(tag(groom,fit,"hair_"+name))
    bpy.data.objects.remove(scalp,do_unlink=True)
    bpy.data.meshes.remove(scalp_mesh)
    path=OUT/fit/f'{fit}_SelectableHair.glb'
    counts,delta=emit(path,parts,rig,reference)
    assert all(0<count<=1200 for count in counts.values()),(fit,counts)
    group.hide_viewport=group.hide_render=True
    return dict(file=path.relative_to(ROOT).as_posix(),triangles=counts,inverse_bind_delta=delta)


def main():
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.context.preferences.filepaths.save_version = 0
    empty = bpy.context.scene
    styles = json.loads((REVIEW / 'face_styles.json').read_text(encoding='utf-8'))
    records = {fit: json.loads((ROSTER/fit/'assembly.json').read_text(encoding='utf-8')) for fit in PRESETS}
    # Keep the exported filenames compatible with the repository's shared material exporter.
    for page in (1, 2, 3):
        family = f'Cartoon_Portraits_{page}'
        shutil.copyfile(REVIEW/f'{family}_BaseColor.png', TEXTURES/f'{family}_BaseColor.png')
        PALETTE[f'cartoon_portrait_{page}'] = ((1,1,1), .71, 0, family, 0)
    for channel in ('Normal', 'ORM'):
        filename = f'Cartoon_Portraits_Shared_{channel}.png'
        shutil.copyfile(REVIEW/filename, TEXTURES/filename)
    materials = make_materials()
    materials = {key: mat for key, mat in materials.items() if key.startswith('cartoon_portrait_') or
                 key in ('hair_ribbon','hair_roster_Ria_Engineer')}
    fitting_scenes = {}
    for source in dict.fromkeys(record['source'] for record in records.values()):
        fitting_scenes.update(append_scenes(ROOT/source, [fit for fit, row in records.items() if row['source'] == source]))
    exact = reviewed_heads(styles)
    imported = list(bpy.data.scenes)
    published = {}
    for fit, preset in PRESETS.items():
        portrait = styles[preset]
        record = records[fit]
        family = {'masculine': 'Male', 'feminine': 'Female'}[record['head_form']['family']]
        assert preset.startswith(family), (fit, preset)
        scene = bpy.data.scenes.new(fit + ' | ' + preset)
        scene.unit_settings.system = 'METRIC'
        bpy.context.window.scene = scene
        donor = ROOT / record['animation_source']
        profile=GENDER_FITS[(donor.stem,family)] if (donor.stem,family) in GENDER_FITS else original_fit(donor.stem)
        reference = skin_summary(*read_glb(donor))
        result = dict(preset=preset, head_form=record['head_form'], animation_source=record['animation_source'], lods={})
        for tier in TIERS:
            original = head_at(fitting_scenes[fit], tier)
            source = exact.get(fit, {}).get(tier, original)
            rig = original.find_armature()
            if tier == 'LOD0':
                scene.collection.objects.link(rig)
                rig.data.pose_position = 'REST'
            assert source.vertex_groups.keys() == original.vertex_groups.keys(), (fit, tier)
            head = original.copy()
            head.data = source.data.copy()
            if not source.get('common_collar_fit'):
                fit_neck_to_collar(head)
            head.name = fit+'_'+tier+'_HeadNeck'
            head['face_style'] = preset
            head['asset_id'] = fit
            head['part_role'] = 'head_neck'
            head.material_slots[0].link = 'DATA'
            head.data.materials[0] = materials[f"cartoon_portrait_{portrait['page']}"]
            old_tile = source.get('face_uv_source_tile') if source != original else face_atlas(record['face_style'])[1]
            tile = portrait['tile']
            du = (tile % 2 - old_tile % 2) * .5
            dv = (tile // 2 - old_tile // 2) * .5
            for loop in head.data.uv_layers['Portrait UV'].data:
                loop.uv.x += du
                loop.uv.y += dv
            group = bpy.data.collections.new(fit+' | '+tier)
            scene.collection.children.link(group)
            group.objects.link(head)
            bpy.context.view_layer.update()
            if tier == 'LOD0':
                skull = cage(head)
                for obj in original.users_collection[0].objects:
                    role = obj.get('part_role','')
                    if any(word in role for word in ('Helmet','Hardhat','Research_Visor')):
                        assert not skull.overlap(cage(obj)), (fit, role)
            path = OUT/fit/f'{fit}_{tier}.glb'
            path.parent.mkdir(parents=True, exist_ok=True)
            counts, delta = emit(path, [head], rig, reference)
            assert counts['head_neck'] <= record['lods'][tier]['parts']['head_neck']['cap'], path
            result['lods'][tier] = dict(file=path.relative_to(ROOT).as_posix(), triangles=counts['head_neck'],
                                        inverse_bind_delta=delta)
            if tier=='LOD0':
                result['selectable_hair']=export_hair(scene,head,rig,fit,profile.look,materials,reference)
            group.hide_viewport = group.hide_render = tier != 'LOD0'
        result['used_reviewed_geometry'] = fit in exact
        published[fit] = result
        (OUT/fit/'assembly.json').write_text(json.dumps(result, indent=2)+'\n', encoding='utf-8')
        print('PORTRAIT READY', fit, preset, flush=True)
    assert {r['preset'] for r in published.values()} == set(styles)
    for scene in imported:
        bpy.data.scenes.remove(scene)
    for mat in bpy.data.materials:
        if mat not in materials.values():
            mat.use_fake_user = False
    materials = {key: mat for key, mat in materials.items() if key != 'hair_ribbon'}
    bpy.data.orphans_purge(do_recursive=True)
    images_for_blender(materials)
    bpy.ops.file.pack_all()
    bpy.ops.wm.save_as_mainfile(filepath=str(SOURCE), compress=True)


if __name__ == '__main__':
    main()
