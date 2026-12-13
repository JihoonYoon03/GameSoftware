"""Check fitted human GLBs, their original rigs and representative posed meshes."""

import json
from math import isfinite
from pathlib import Path
import struct
import sys

import bpy
from mathutils.bvhtree import BVHTree

sys.path.insert(0, str(Path(__file__).resolve().parent))
from build_legacy_prototypes import copy_pose, import_model, pose, read_glb, skin_summary
from roster_gender_fits import GENDER_FITS, gender_for, original_fit
from verify_openworld_stage4 import triangles, validate_glb
from verify_resource_pack import ROOT, accessor


CLIPS = ("Idle", "Walk", "Run", "Aim_Base", "Aim_Walk_Back", "Aim_Walk_Left", "Ride_Base")


def remove_objects(objects):
    for obj in objects:
        bpy.data.objects.remove(obj, do_unlink=True)


def posed_geometry(obj, depsgraph):
    evaluated = obj.evaluated_get(depsgraph)
    return ([tuple(evaluated.matrix_world @ vert.co) for vert in evaluated.data.vertices],
            [tuple(face.vertices) for face in evaluated.data.polygons])


def verify_textures(path, document):
    for surface in document["materials"]:
        pbr = surface["pbrMetallicRoughness"]
        for channel in (pbr["baseColorTexture"], surface["normalTexture"],
                        pbr["metallicRoughnessTexture"], surface["occlusionTexture"]):
            texture = document["textures"][channel["index"]]
            png = path.parent / document["images"][texture["source"]]["uri"]
            with png.open("rb") as handle:
                header = handle.read(24)
            assert header.startswith(b"\x89PNG\r\n\x1a\n"), png
            assert max(struct.unpack_from(">II", header, 16)) <= 1024, png


def verify_pose(rig, donor, parts, clip):
    copy_pose(rig, donor)
    dep = bpy.context.evaluated_depsgraph_get()
    for role, mesh in parts.items():
        coords, _ = posed_geometry(mesh, dep)
        assert coords and all(isfinite(v) and abs(v) < 4 for point in coords for v in point), (role, clip)


def verify_head_uv(document, data, tile):
    # glTF UV origin is top-left, while portrait tile numbering is Blender's bottom-left.
    u0, v0 = (tile % 2) * .5, (1 - tile // 2) * .5
    for mesh in document['meshes']:
        for primitive in mesh['primitives']:
            uv = accessor(document, data, primitive['attributes']['TEXCOORD_0'])
            assert all(u0 - 1.e-6 <= u <= u0 + .500001 and v0 - 1.e-6 <= v <= v0 + .500001 for u,v in uv)
            corners = accessor(document, data, primitive['indices'])
            for i in range(0, len(corners), 3):
                a,b,c = [uv[index[0]] for index in corners[i:i+3]]
                assert abs((b[0]-a[0])*(c[1]-a[1])-(b[1]-a[1])*(c[0]-a[0])) > 1.e-10


def main():
    bpy.ops.wm.read_factory_settings(use_empty=True)
    # The original fit remains the canonical mesh for its authored gender.
    entries = [(asset, gender, f"{asset}_{gender}") for asset, gender in GENDER_FITS]
    for asset in dict.fromkeys(asset for asset, _ in GENDER_FITS if asset != "Ria_Engineer"):
        entries.append((asset, gender_for(original_fit(asset)), asset))

    portrait_mode = '--portraits' in sys.argv
    styles = json.loads((ROOT/'Reference/Test/Cartoon_Face_Projection/face_styles.json').read_text(encoding='utf-8')) if portrait_mode else {}
    report = {"models": {}, "roundtrips": 0, "pose_samples": 0}
    for asset, gender, fit in entries:
        donor_path = ROOT / f"Export/Characters/{asset}.glb"
        donor_doc, donor_data = read_glb(donor_path)
        donor_skin = skin_summary(donor_doc, donor_data)
        catalogue = ROOT / f"Export/CharacterRosterV4/{fit}/assembly.json"
        metadata = json.loads(catalogue.read_text(encoding="utf-8"))
        assert metadata["head_form"]["family"] == {"Male": "masculine", "Female": "feminine"}[gender]
        clips = {clip["name"] for clip in donor_doc["animations"]}
        assert len(donor_skin) == 23 and set(CLIPS) <= clips
        report["models"][fit] = {"gender": gender, "inherited_clips": len(clips), "maximum_inverse_bind_delta": 0}
        if portrait_mode:
            portrait = json.loads((ROOT/f'Export/CharacterHeadsV4/{fit}/assembly.json').read_text(encoding='utf-8'))
            report['models'][fit]['preset'] = portrait['preset']
            report['models'][fit]['used_reviewed_geometry'] = portrait['used_reviewed_geometry']
        for tier, record in metadata["lods"].items():
            path = ROOT / record["file"]
            document, data = validate_glb(path)
            skin = skin_summary(document, data)
            assert list(skin) == list(donor_skin), path
            assert all(skin[name][0] == donor_skin[name][0] for name in skin), path
            delta = max(abs(x-y) for name in skin for x,y in zip(skin[name][1], donor_skin[name][1]))
            assert delta < 3e-5, (path, delta)
            row = report["models"][fit]
            row["maximum_inverse_bind_delta"] = max(delta, row["maximum_inverse_bind_delta"])
            assert triangles(document) == record["triangles"] <= record["assembly_cap"], path
            verify_textures(path, document)
            rig, objects = import_model(path)
            parts = {obj["part_role"]: obj for obj in objects if obj.type == "MESH" and obj.get("part_role")}
            assert all(obj.find_armature() == rig for obj in parts.values()), path
            counts = []
            for obj in parts.values():
                obj.data.calc_loop_triangles()
                counts.append(len(obj.data.loop_triangles))
            assert sum(counts) == record["triangles"], path
            if portrait_mode:
                head_path = ROOT/portrait['lods'][tier]['file']
                head_doc, head_data = validate_glb(head_path)
                head_skin = skin_summary(head_doc, head_data)
                assert list(head_skin) == list(donor_skin) and all(head_skin[n][0] == donor_skin[n][0] for n in donor_skin)
                assert max(abs(x-y) for n in donor_skin for x,y in zip(head_skin[n][1], donor_skin[n][1])) < 3e-5
                assert triangles(head_doc) == record['parts']['head_neck']['triangles'], head_path
                verify_textures(head_path, head_doc)
                verify_head_uv(head_doc, head_data, styles[portrait['preset']]['tile'])
                head_rig, head_objects = import_model(head_path)
                head_part, = [o for o in head_objects if o.get('part_role') == 'head_neck']
                assert head_part.find_armature() == head_rig
                del parts['head_neck']
                report['roundtrips'] += 1
            if tier == "LOD0":
                dep = bpy.context.evaluated_depsgraph_get()
                head = BVHTree.FromPolygons(*posed_geometry(head_part if portrait_mode else parts['head_neck'], dep))
                for key, obj in parts.items():
                    if "Helmet" in key or "Hardhat" in key or "Research_Visor" in key:
                        assert not head.overlap(BVHTree.FromPolygons(*posed_geometry(obj, dep))), (fit, key)
                before = set(bpy.data.actions)
                donor, source_objects = import_model(donor_path)
                for clip in CLIPS:
                    for time in (.23, .67):
                        pose(donor, clip, time)
                        verify_pose(rig, donor, parts, clip)
                        if portrait_mode:
                            verify_pose(head_rig, donor, {'head_neck': head_part}, clip)
                        report["pose_samples"] += 1
                remove_objects(source_objects)
                for action in set(bpy.data.actions) - before:
                    bpy.data.actions.remove(action)
            remove_objects(objects)
            if portrait_mode:
                remove_objects(head_objects)
            report["roundtrips"] += 1
        print("ROSTER_FIT_CHECKED", fit, flush=True)
    path = ROOT / ('Validation/character_roster_v4_assembly.json' if portrait_mode else 'Validation/character_roster_v4_fits.json')
    path.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    print("ROSTER_FITS_READY", len(entries), report["roundtrips"], report["pose_samples"], flush=True)


if __name__ == "__main__":
    main()
