"""Publish the natural-rock, exterior-trim and plaza corrections in place."""

import hashlib
import json
from pathlib import Path
import sys

import bpy

sys.path.insert(0,str(Path(__file__).resolve().parent))
import build_cq04b_city_kit as cq
from build_colony_v4 import (EXTERIOR_UPDATES, ROOT, TIERS, baked_parts, bounds, export,
                             images_for_blender, layer, make_materials)
from colony_building_forms import NEW, REPLACEMENTS, measured_specs, building
from colony_prop_forms import prop

DOC = ROOT/"Documentation"


def read(name):
    return json.loads((DOC/name).read_text(encoding="utf-8"))


def write(name,value):
    (DOC/name).write_text(json.dumps(value,indent=2)+"\n",encoding="utf-8")


def grating(meshes):
    area = sum(p.area for part in meshes for p in part.data.polygons)
    retained = 0.
    largest = 0.
    for part in meshes:
        data = part.data
        uv = []
        for poly in data.polygons:
            if data.materials[poly.material_index].name != "Colony_grating":
                continue
            retained += poly.area
            uv.extend(data.uv_layers[0].data[i].uv for i in poly.loop_indices)
        if uv:
            largest = max(largest,*(max(p[a] for p in uv)-min(p[a] for p in uv) for a in (0,1)))
    assert retained/area <= .15 and largest <= 6.001, (retained/area,largest)
    return dict(grating_surface_fraction=round(retained/area,6), max_grating_uv_span=round(largest,5))


def apply_source(library, bundle, groups):
    bpy.ops.wm.open_mainfile(filepath=str(library))
    existing = {name:bpy.data.collections[name] for name in groups}
    with bpy.data.libraries.load(str(bundle), link=False) as (source,destination):
        assert all(name in source.collections for name in groups)
        destination.collections = groups
    for old, corrected in zip(existing.values(), destination.collections):
        original = {o.get("part_role",o.get("asset_id")):o for o in old.objects}
        for obj in corrected.objects:
            role = obj.get("part_role",obj.get("asset_id"))
            previous = original.pop(role)
            previous_data = previous.data
            previous.data = obj.data
            bpy.data.objects.remove(obj,do_unlink=True)
            if not previous_data.users:
                bpy.data.meshes.remove(previous_data)
        assert not original,(old.name,list(original))
        bpy.data.collections.remove(corrected)
    bpy.context.preferences.filepaths.save_version = 0
    bpy.ops.wm.save_as_mainfile(filepath=str(library),compress=True)


def main():
    bpy.ops.wm.read_factory_settings(use_empty=True)
    scene = bpy.context.scene
    colony = read("colony_v4_assets.json")
    prior = read("measured_buildings.json")["prefabs"]
    specs = {s.name:s for s in (*NEW,*REPLACEMENTS,*measured_specs(prior))}
    palette = make_materials()
    groups = []
    optics = {}
    for section,names in (("buildings",sorted(EXTERIOR_UPDATES)),
                          ("props",["prop_rock_"+n+"_v4" for n in ("erma","seira","orren")])):
        for name in names:
            optics[name] = {}
            for tier, level in enumerate(TIERS):
                group = layer(scene.collection,name+"_"+level)
                groups.append(group.name)
                if section=="buildings":
                    geometry = building(specs[name],tier,prior.get(name))[0]
                else:
                    geometry = prop(name.removeprefix("prop_").removesuffix("_v4"),tier,"nature")
                chunks,parts = baked_parts(geometry,group,palette,section.title(),tier)
                record = colony[section][name]["levels"][level]
                path = ROOT/record["file"]
                count = export(path,group,chunks)
                assert count==record["triangles"] and bounds(chunks)==record["bounds_m"], (name,level)
                record.update(parts=parts,sha256=hashlib.sha256(path.read_bytes()).hexdigest())
                optics[name][level] = grating(chunks) if section=="buildings" else dict(uv_tiles_per_m=1,triangles=count)
    images_for_blender({key:mat for key,mat in palette.items() if mat.users})
    plaza = read("cq04b_city_kit_v4.json")
    city_mats = cq.materials()
    plaza_groups = []
    for tier, level in enumerate(TIERS):
        name = "plaza_tile_8m_"+level
        geometry = cq.Mesh()
        cq.prop(geometry,tier,"plaza_tile_8m")
        group = layer(scene.collection,name)
        plaza_groups.append(group.name)
        chunks = cq.objects(geometry,group,city_mats)
        bpy.ops.object.select_all(action="DESELECT")
        for obj in chunks:
            obj.select_set(True)
        path = ROOT/"Export/CQ04B"/(name+".glb")
        bpy.ops.export_scene.gltf(filepath=str(path),export_format="GLB",use_selection=True,
                                 export_animations=False,export_tangents=True,export_extras=True)
        aabb = bounds(chunks)
        assert aabb==[[-4,-4,-.09],[4,4,0]],(name,aabb)
        count = sum(len(o.data.loop_triangles) for o in chunks)
        assert count<=64
        plaza["assets"]["plaza_tile_8m"]["lods"][level].update(bounds_m=aabb,triangles=count)
    bpy.ops.file.pack_all()
    bundle = ROOT/".openworld_corrections.blend"
    bpy.ops.wm.save_as_mainfile(filepath=str(bundle),compress=True)
    apply_source(ROOT/"Source/Colony_V4_Resources.blend",bundle,groups)
    apply_source(ROOT/"Source/CQ04B_City_Kit.blend",bundle,plaza_groups)
    bundle.unlink()
    write("colony_v4_assets.json",colony)
    write("cq04b_city_kit_v4.json",plaza)
    write("openworld_v4_corrections.json",optics)


if __name__=="__main__":
    main()
