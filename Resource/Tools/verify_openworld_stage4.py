"""Verify the published Stage 4 assets, including optional Blender round trips."""

import hashlib
import json
import math
from pathlib import Path
import struct
import sys

sys.path.insert(0,str(Path(__file__).resolve().parent))
from verify_resource_pack import ROOT, accessor, read_glb


def load(name):
    return json.loads((ROOT/"Documentation"/name).read_text(encoding="utf-8"))


def triangles(doc):
    return sum(doc["accessors"][p["indices"]]["count"]//3
               for m in doc["meshes"] for p in m["primitives"])


def validate_glb(path, tangents=True):
    doc,binary = read_glb(path)
    nodes = [(n.get("mesh"),n) for n in doc["nodes"] if "mesh" in n]
    assert nodes and doc["scenes"], path
    for i,node in nodes:
        assert node.get("extras",{}).get("asset_id"), (path,node)
        for part in doc["meshes"][i]["primitives"]:
            attrs = part["attributes"]
            assert {"POSITION","NORMAL","TEXCOORD_0"} <= attrs.keys(), path
            assert not tangents or "TANGENT" in attrs, path
            xyz = accessor(doc,binary,attrs["POSITION"])
            indices = accessor(doc,binary,part["indices"])
            assert part.get("mode",4)==4 and len(indices)%3==0, path
            assert all(math.isfinite(v) for p in xyz for v in p), path
            assert all(0<=i[0]<len(xyz) for i in indices), path
    for image in doc.get("images",[]):
        if "uri" in image:
            location = (path.parent/image["uri"]).resolve()
            assert (ROOT/"Export/Textures") in location.parents and location.is_file(), (path,location)
    assert not doc.get("animations"), path
    return doc,binary


def physical_points(path, role=None):
    """Read GLB mesh-space plus per-part translations, then recover the +Z-up frame."""
    doc,binary = read_glb(path)
    points = []
    parents = {child:i for i,n in enumerate(doc["nodes"]) for child in n.get("children",[])}
    for i,node in enumerate(doc["nodes"]):
        if "mesh" not in node or (role and node["extras"].get("part_role")!=role):
            continue
        assert all(key not in node for key in ("rotation","scale","matrix"))
        shift = [0,0,0]
        while i is not None:
            shift = [a+b for a,b in zip(shift,doc["nodes"][i].get("translation",(0,0,0)))]
            i = parents.get(i)
        dx,dy,dz = shift
        for part in doc["meshes"][node["mesh"]]["primitives"]:
            points.extend((x+dx,-(z+dz),y+dy) for x,y,z in
                          accessor(doc,binary,part["attributes"]["POSITION"]))
    assert points,(path,role)
    return points


def aabb(points):
    return [[min(p[j] for p in points) for j in range(3)],
            [max(p[j] for p in points) for j in range(3)]]


def close(a,b,tol=.0005):
    assert abs(a-b)<=tol,(a,b)


def verify_fit(assets):
    for name,asset in assets.items():
        for tier,info in asset["lods"].items():
            path = ROOT/info["file"]
            lo,hi = aabb(physical_points(path))
            for a,b in zip(lo+hi,sum(info["bounds_m"],[])):
                close(a,b)
            if name.startswith("Underpass_"):
                roof_lo,roof_hi = aabb(physical_points(path,"roof_slab"))
                close(roof_lo[2],-.8)
                close(roof_hi[2],.2)
                for left in (-1,1):
                    role = "retaining_wall_left" if left==1 else "retaining_wall_right"
                    low,high = aabb(physical_points(path,role))
                    boundary = low[1] if left==1 else -high[1]
                    if name.startswith("Underpass_Portal") and tier!="ShadowProxy":
                        assert abs(boundary)>=asset["passage"]["clear_width_m"]/2-.055
                    else:
                        assert boundary>=asset["passage"]["clear_width_m"]/2-.035
            if name.startswith("Elevated_"):
                fixture_ports = asset["road_sockets"]
                baseline = load("cq04b_city_kit_v4.json")["assets"]["road_collector_4lane_16m"]["ports"]
                for got,prior in zip(fixture_ports,baseline):
                    close(got["position_m"][0],prior["point_m"][0])
                    close(got["total_width_m"],prior["width_m"])
                    close(got["carriageway_m"],prior["paved_width_m"])
                close(lo[0],0)
                close(hi[0],16)
                if "Parapet" in name:
                    close(hi[2],8.4+.78)
                    close(hi[1],8.8)
                    assert min(abs(y) for _,y,_ in physical_points(path))>=8.416
                else:
                    close(aabb(physical_points(path,"girder_left"))[0][2],8.4-1.35)
                    left = aabb(physical_points(path,"pier_left"))[0][1]
                    right = aabb(physical_points(path,"pier_right"))[1][1]
                    assert left-right>=3.2
            if name.startswith("Roundabout_"):
                radius = asset["outer_radius_m"]
                for role,socket in asset["sockets"].items():
                    p = socket["position_m"]
                    close(math.hypot(*p[:2]),radius+7)
                    geom = physical_points(path,role+"_asphalt")
                    forward = socket["forward"]
                    points = [x*forward[0]+y*forward[1] for x,y,_ in geom]
                    close(max(points),radius+7)
                    assert min(points)<radius
                    if role=="approach_1":
                        theta=math.radians(37)
                        rotated=[(x*math.cos(theta)-y*math.sin(theta),
                                  x*math.sin(theta)+y*math.cos(theta)) for x,y,_ in geom]
                        assert sum(math.hypot(x,y)<radius-.05 for x,y in rotated)>=2
                        close(max(x*math.cos(theta)+y*math.sin(theta) for x,y in rotated),radius+7)
                    if tier!="ShadowProxy":
                        paint = physical_points(path,role+"_crosswalk")
                        assert all(z>=0 for _,_,z in paint)
            if name=="Waterway_Footbridge_v4":
                close(lo[0],0)
                close(hi[0],9.2)
            if name=="GateN0_InteriorFloor_v4":
                for a,b in zip(lo[:2]+hi,[-2,-2,2,2,0]):
                    close(a,b)
            if name=="GateN0_CorePylon_v4":
                close(hi[2],6)
            for role,p in asset.get("pivots_m",{}).items():
                if tier=="ShadowProxy" and role.endswith("_crosswalk"):
                    continue
                doc,_ = read_glb(path)
                part, = [n for n in doc["nodes"] if n.get("extras",{}).get("part_role")==role]
                expected = p
                parent = asset.get("parents",{}).get(role)
                if parent:
                    parent_node, = [n for n in doc["nodes"] if n.get("extras",{}).get("part_role")==parent]
                    assert doc["nodes"].index(part) in parent_node["children"]
                    expected = [a-b for a,b in zip(p,asset["pivots_m"][parent])]
                for a,b in zip(part.get("translation",(0,0,0)),(expected[0],expected[2],-expected[1])):
                    close(a,b)


def test_textures(records):
    for key,info in records.items():
        png = ROOT/info["file"]
        content = png.read_bytes()
        assert content.startswith(b"\x89PNG\r\n\x1a\n"), key
        w,h,depth,kind = struct.unpack_from(">IIBB",content,16)
        assert [w,h]==info["size"] and max(w,h)<=1024 and depth==8, key
        assert len(content)<(4_000_000 if kind==6 else 8_000_000), key
        if key.endswith(("_Normal","_ORM")):
            assert info["colorspace"]=="linear",key


def reimport(files):
    import bpy
    bpy.ops.wm.read_factory_settings(use_empty=True)
    for path,expected in files.items():
        bpy.ops.import_scene.gltf(filepath=str(path),merge_vertices=False)
        meshes = [o for o in bpy.context.scene.objects if o.type=="MESH" and o.get("asset_id")]
        total = 0
        for obj in meshes:
            obj.data.calc_loop_triangles()
            total += len(obj.data.loop_triangles)
        assert total==expected,(path,total,expected)
        for o in list(bpy.data.objects):
            bpy.data.objects.remove(o,do_unlink=True)
        for m in list(bpy.data.meshes):
            if not m.users:
                bpy.data.meshes.remove(m)
    return len(files)


def main():
    source,characters = load("openworld_v4_assets.json"),load("openworld_v4_characters.json")
    textures = load("openworld_v4_textures.json")
    verify_fit(source["assets"])
    test_textures(textures)
    files = {}
    for asset in source["assets"].values():
        for lod in asset["lods"].values():
            path = ROOT/lod["file"]
            doc,_ = validate_glb(path)
            count = triangles(doc)
            assert count==lod["triangles"]<=lod["limit"],path
            assert hashlib.sha256(path.read_bytes()).hexdigest()==lod["sha256"],path
            assert all(part["tris"]<=part["limit"] for part in lod["parts"].values()),path
            files[path] = count
    for asset in characters["parts"].values():
        for lod in asset.values():
            path = ROOT/lod["file"]
            doc,_ = validate_glb(path)
            assert bool(doc.get("skins"))==lod["skinned"]
            assert triangles(doc)==lod["triangles"]<=lod["limit"],path
            files[path] = lod["triangles"]
    pose_probes = [hits["exposed_neck_or_hands"] for poses in characters["pose_probe_intersections"].values()
                   for hits in poses.values()]
    assert pose_probes and not any(any(samples) for samples in pose_probes)
    corrections = load("openworld_v4_corrections.json")
    existing = load("colony_v4_assets.json")
    for name,levels in corrections.items():
        rows = existing["props" if name.startswith("prop_") else "buildings"][name]["levels"]
        for tier,contract in levels.items():
            path = ROOT/rows[tier]["file"]
            doc,_ = validate_glb(path)
            assert triangles(doc)==rows[tier]["triangles"],path
            assert hashlib.sha256(path.read_bytes()).hexdigest()==rows[tier]["sha256"],path
            if name.startswith("prop_"):
                assert contract["uv_tiles_per_m"]==1 and (tier!="LOD0" or triangles(doc)<=700)
                if tier!="ShadowProxy":
                    materials = doc["materials"]
                    assert len(materials)==1 and "emissiveTexture" not in materials[0],path
                    expected = rows[tier]["file"].split("rock_")[1].split("_v4")[0].capitalize()
                    assert {img["name"] for img in doc["images"]}=={
                        "Rock_"+expected+"_"+suffix for suffix in ("BaseColor","ORM","Normal")}
            else:
                assert contract["grating_surface_fraction"]<=.15 and contract["max_grating_uv_span"]<=6.001
            files[path] = triangles(doc)
    for lod in load("cq04b_city_kit_v4.json")["assets"]["plaza_tile_8m"]["lods"].values():
        path = ROOT/"Export/CQ04B"/lod["file"]
        doc,_ = validate_glb(path)
        assert triangles(doc)==lod["triangles"]<=64,path
        for a,b in zip(sum(aabb(physical_points(path)),[]),(-4,-4,-.09,4,4,0)):
            close(a,b)
        files[path] = triangles(doc)
    report = dict(new_mesh_variants=len(source["assets"])+len(characters["parts"]),
                  corrected_meshes=len(corrections)+1, texture_files=len(textures),
                  glb_files=len(files), garment_pose_samples=sum(map(len,pose_probes)),
                  exposed_neck_and_hand_intersections=sum(map(sum,pose_probes)),
                  blender_roundtrips=reimport(files) if "--reimport" in sys.argv else 0)
    print("OPENWORLD_STAGE4",report,flush=True)
    if report["blender_roundtrips"]:
        (ROOT/"Validation/openworld_stage4_delivery.json").write_text(
            json.dumps(report,indent=2)+"\n",encoding="utf-8")


if __name__=="__main__":
    main()
