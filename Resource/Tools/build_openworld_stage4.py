"""Build and export the Blender Stage 4 roads, story environments and vehicle."""

import hashlib
import json
import math
from pathlib import Path
import sys

import bpy
from mathutils import Vector

sys.path.insert(0, str(Path(__file__).resolve().parent))
from build_colony_v4 import (PALETTE, ROOT, TIERS, baked_parts, bounds, export,
                             images_for_blender, layer, make_materials, objects)
from openworld_road_forms import elevated, road_end, roundabout, underpass
import openworld_story_forms as story
from verify_resource_pack import read_glb

OUT = ROOT / "Export/ColonyV4/OpenWorldV4"
PREVIEW = ROOT / "Preview/OpenWorldV4"
PALETTE.update({
    "armor": ((.39,.49,.53),.51,.53,"Pilot_PaintedAlloy",0),
    "dark": ((.22,.28,.31),.68,.43,"Pilot_BrushedSteel",0),
    "oxide_paint": ((.95,.56,.22),.55,.34,"Pilot_PaintedAlloy",0),
    "bulkhead": ((.93,.93,.87),.79,0,"Habitat_Concrete",0),
    "road": ((.84,.85,.88),.89,0,"Road_Basalt",0),
    "terrain": ((1,1,1),.93,0,"Terrain_SoilDirt_v4",0),
    "basalt": ((1,1,1),.94,0,"Terrain_CliffBasalt_v4",0),
    "water_stain": ((1,1,1),.81,0,"Waterway_ConcreteWeathered",0),
    "obsidian": ((.85,.90,1),.75,0,"Ruin_Obsidian",0),
    "pad": ((.72,.79,.84),.91,0,"Habitat_Concrete",0),
    "paint": ((.83,.79,.67),.69,0,None,0),
    "soot": ((.030,.041,.048),.86,0,None,0),
    "ceramic": ((.72,.77,.73),.35,0,None,0),
    "aqua": ((.11,.80,.79),.30,.19,None,1.05),
    "resonance": ((.59,.11,.58),.39,.18,None,.87),
    "rock_nereus": ((.54,.63,.54),.88,0,"Rock_Surface_v4",0),
    "rock_arka": ((.54,.47,.62),.83,0,"Rock_Cliff",0),
    "saga_bark": ((.59,.63,.60),.82,0,"Alien_FoliageBark",0),
    "nereus_leaf": ((.10,.55,.38),.72,0,"Leaf",0),
    "arka_leaf": ((.33,.25,.51),.70,0,"Leaf",0),
    "saga_frame": ((.47,.56,.63),.54,.54,"Pilot_BrushedSteel",0),
    "saga_tidal_emissive": ((.14,.76,.89),.34,.08,"EmissiveHousing",.82),
    "saga_amber_emissive": ((.95,.68,.19),.40,.08,"EmissiveHousing",.82),
})

ROADS = "Roadworks_v4"
WATER = "StoryAct2_Waterway_v4"
CUTOFF = "StoryAct3_Cutoff_N0_v4"
GATE = "StoryAct4_GateN0_v4"
LOSS = "Epilogue_LossZone_v4"
FRONTIER = "Frontier_Construction_v4"
SAGA = "SagaWorlds_v4"


def socket(xyz, heading=(1,0,0), **contract):
    return dict(position_m=xyz, forward=heading, **contract)


def box(center, size):
    return dict(shape="box", center_m=center, size_m=size)


def road_socket(x, z, clear, width):
    return socket((x,0,z), (-1,0,0) if x==0 else (1,0,0),
                  carriageway_m=clear, total_width_m=width)


def catalog():
    for width, suffix in ((17.6, ""), (12.8, "_RoadOnly")):
        for portal in (True, False):
            name, length = ("Underpass_Portal_v4", 5) if portal else ("Underpass_TunnelWall_v4", 16)
            yield ROADS, name+suffix, lambda tier, w=width, p=portal: underpass(tier,w,p), 4500, dict(
                road_sockets=[road_socket(x,-5.4,12.8,width) for x in (0,length)],
                passage=dict(floor_m=-5.4, ceiling_m=-.8, clear_width_m=width, roof_thickness_m=1),
                channels={"cutaway": ["roof_slab"] + (["roof_guide"] if portal else [])},
                collision=[box((length/2,s*(width/2+.26),-3.22),(length,.52,4.36)) for s in (-1,1)])
    yield ROADS, "Elevated_GirderPier_v4", elevated, 5000, dict(
        road_sockets=[road_socket(x,8.4,12.8,17.6) for x in (0,16)],
        girder_depth_m=1.35, pier_clear_width_m=8.14, bottom_of_girder_m=7.05,
        collision=[box((8,s*5.45,3.52),(2.72,2.76,7.04)) for s in (-1,1)])
    for ramp, suffix in ((False,""), (True,"_RampEnd")):
        yield ROADS, "Elevated_Parapet_v4"+suffix, lambda tier, r=ramp: elevated(tier,True,r), 2000, dict(
            road_sockets=[road_socket(0,7.056 if ramp else 8.4,12.8,17.6),
                          road_socket(16,8.4,12.8,17.6)],
            rail_height_m=.78, rail_lateral_limits_m=[[8.42,8.8],[-8.8,-8.42]],
            channels={"cutaway":["parapet_left","parapet_right"]})
    for lane in (1,2):
        radius, island, width = (13,7,6) if lane==1 else (20.5,11,12.8)
        sockets, pivots = {}, {}
        for i, (x,y) in enumerate(((1,0),(0,1),(-1,0),(0,-1)),1):
            pos = (x*radius,y*radius,0)
            role = f"approach_{i}"
            for component in ("asphalt","sidewalk","crosswalk"):
                pivots[f"{role}_{component}"] = pos
            sockets[role] = socket((x*(radius+7),y*(radius+7),0),(x,y,0),
                                   rotation_pivot_m=pos, carriageway_m=width, total_width_m=width+4.8)
        yield ROADS, f"Roundabout_Modular_v4_{lane}Lane", lambda tier,l=lane: roundabout(tier,l), 5000, dict(
            lane_count=lane, outer_radius_m=radius, island_radius_m=island, pivots_m=pivots,
            sockets=sockets, approach_rule="Rotate all three components of an approach together. "
            "Reposition its group root along the road ring then rotate to the radial heading.")
    yield ROADS, "Frontier_RoadEndCap_v4", road_end, 2500, dict(
        road_sockets=[road_socket(0,0,9,10.7),road_socket(16,-.013,7,7)])
    yield WATER, "Waterway_CanalWall_v4", story.canal_wall, 2800, dict(
        sockets={"start":socket((0,0,0),(-1,0,0)),"end":socket((8,0,0))},
        collision=[box((4,.12,-1.4),(8,.75,2.8))], material="Waterway_ConcreteWeathered")
    yield WATER, "Waterway_Footbridge_v4", story.footbridge, 3300, dict(
        sockets={"start":socket((0,0,0),(-1,0,0)),"end":socket((9.2,0,0))},
        deck_span_m=9.2, clear_walk_width_m=2.46, collision=[box((4.6,0,-.2),(9.2,2.84,.4))])
    yield WATER, "Waterway_SluiceGate_v4", story.sluice, 3600, dict(
        pivots_m={"moving_gate":(0,0,-2.63)}, motion={"moving_gate":{"axis":[0,0,1],"travel_m":[0,3.60]}},
        slots={"water_effect":"Waterway_FlowRipples_Tex"}, collision=[
            box((0,s*3.08,.13),(1.68,.89,5.86)) for s in (-1,1)])
    yield CUTOFF, "Cutoff_PowerConduit_v4", story.conduit, 3500, dict(
        sockets={"bus_in":socket((-2.81,0,2.31),(-1,0,0)),"bus_out":socket((2.81,0,2.31))},
        channels={"status":["status_emissive"]}, collision=[box((0,0,1),(5.58,1.55,2))])
    yield CUTOFF, "N0_ControlStation_v4", story.station, 4800, dict(
        sockets={"entrance":socket((4.68,0,.24)),"antenna":socket((-1.79,2.42,6.49),(0,0,1))},
        collision=[box((-3.55,0,1.72),(.63,7.93,2.8))]+[
            box((0,s*3.77,1.72),(7.47,.56,2.8)) for s in (-1,1)]+[
            box((3.52,s*2.65,1.72),(.60,2.57,2.8)) for s in (-1,1)])
    yield CUTOFF, "N0_GateThreshold_v4", story.threshold, 3400, dict(
        sockets={"distortion_ring":socket((.459,0,3.10),radius_m=3.47),"entrance":socket((0,0,0))},
        collision=[box((0,s*3.79,.35),(1.8,1.34,.70)) for s in (-1,1)])
    yield GATE, "GateN0_InteriorFloor_v4", story.interior_floor, 64, dict(
        budgets=(64,16,4,4),surface_m=0, tile_size_m=(4,4),
        collision=[box((0,0,-.16),(4,4,.32))])
    yield GATE, "GateN0_CorePylon_v4", story.pylon, 4000, dict(
        channels={"idle":["idle_emissive"],"absorption":["absorption_emissive"]},
        sockets={"core":socket((0,0,6),(0,0,1))}, collision=[box((0,0,2.72),(2.4,2.4,5.44))])
    for state, suffix in (("normal",""),("broken","_Broken")):
        yield GATE, "GateN0_CouplingNode_v4"+suffix, lambda tier,b=(state=="broken"): story.coupling(tier,b), 1200, dict(
            state=state, state_family="GateN0_CouplingNode_v4", instance_count=4,
            sockets={"effect":socket((0,0,.61 if state=="broken" else 1.62),(0,0,1))})
    yield GATE, "GateN0_AnomalyMonolith_v4", story.monolith, 1200, dict(
        pivots_m={"rotating_monolith":(0,0,2.66)}, motion={"rotating_monolith":{"axis":[0,0,1]}},
        sockets={"observation_focus":socket((0,0,2.66),(0,0,1))})
    yield LOSS, "LossZone_VoidEdge_v4", story.void_edge, 2800, dict(
        sockets={"start":socket((0,0,0),(-1,0,0)),"end":socket((8,0,0))},
        safe_side="+Y", cut_plane_y_m=0, slots={"boundary_fx":"LossZone_Distortion_Noise"})
    yield LOSS, "LossZone_SensorBeacon_v4", story.beacon, 1200, dict(
        channels={"warning":["warning_emissive"]}, sockets={"sample":socket((.46,0,1.42))})
    for width, depth in ((8,8),(12,10)):
        yield FRONTIER, f"Frontier_ConstructionFrame_v4_{width}x{depth}", lambda tier,w=width,d=depth: story.frame(tier,w,d), 4500, dict(
            footprint_m=[width,depth], collision=[box((0,0,.11),(width,depth,.22))])
    for i, name in enumerate(("MixedStone","ExcavatedMound","ScatteredCut")):
        yield FRONTIER, "Frontier_RubblePile_v4_"+name, lambda tier,n=i: story.rubble(tier,n), 1200, dict(
            variant=name, surface="soil and cut basalt")
    yield FRONTIER, "Public_AircraftPad_v4", story.aircraft_pad, 4800, dict(
        sockets={"aircraft":socket((0,0,.002)),"destination":socket((-2.8,0,.002)),
                 "board":socket((7.15,0,0),(-1,0,0)),"gate":socket((7.64,0,0),(-1,0,0))},
        boarding_clear_zone=box((6.55,0,1.1),(3.40,2.52,2.2)),
        collision=[dict(shape="cylinder",center_m=(0,0,-.16),radius_m=6.70,height_m=.32),
                   box((7.05,0,-.12),(2.31,3.33,.24))]+[
            box((7.64,s*1.45,1.25),(.33,.28,2.5)) for s in (-1,1)])
    yield "Vehicles", "Raider_Transport_v4", story.raider, 4500, dict(
        pivots_m={"rear_ramp":(-2.828,0,1.22),"rear_ramp_extension":(-2.74,0,1.38),**{
            axle+"_wheel_"+side:(x,y,.681) for axle,x in (("front",1.92),("rear",-1.91))
            for side,y in (("left",1.61),("right",-1.61))}},
        parents={"rear_ramp_extension":"rear_ramp"},
        motion={"rear_ramp":{"axis":[0,-1,0],"degrees":[0,126]},
                "rear_ramp_extension":{"axis_local":[0,0,1],"travel_m":[0,1.08]}},
        sockets=dict(driver=socket((.55,.53,1.77)), passenger=socket((.55,-.53,1.77)),
                     crew_1=socket((-1.53,.96,1.54),(0,-1,0)),
                     crew_2=socket((-1.53,-.96,1.54),(0,1,0)), exit=socket((-4.54,0,0),(-1,0,0))),
        collision=[box((.12,0,.97),(5.90,2.64,.94)), box((.42,0,1.92),(3.35,1.95,1.0))])
    yield from saga_catalog()


def saga_catalog():
    for planet, arka in (("Nereus",False),("Arka",True)):
        yield SAGA, f"prop_rock_{planet.lower()}_v4", lambda tier,a=arka: story.saga_rock(tier,a), 1200, dict(
            planet=planet, surface="fractured basalt" if arka else "tidal sediment", ground_m=0)
        plant = "tree" if arka else "plant"
        yield SAGA, f"prop_{plant}_{planet.lower()}_v4", lambda tier,a=arka: story.saga_plant(tier,a), 1200, dict(
            planet=planet, foliage="highland fronds" if arka else "salt-tolerant kelp fronds", ground_m=0)
        yield SAGA, ("N00_OriginCore_v4" if arka else "N4_TidalAnchor_v4"), lambda tier,a=arka: story.saga_core(tier,a), 2500, dict(
            planet=planet, ground_m=0, slots={"status_emissive":"emissive_center"},
            sockets={"interaction":socket((1.22,0,0)),"focus":socket((0,0,2.13 if arka else 1.18),(0,0,1))})


def set_pivot(obj, point):
    obj.location = point
    for vertex in obj.data.vertices:
        vertex.co -= Vector(point)


def set_assembly(objects_by_role, description):
    for role,location in description.get("pivots_m",{}).items():
        if role in objects_by_role:
            set_pivot(objects_by_role[role],location)
    for child,parent in description.get("parents",{}).items():
        obj,root = objects_by_role[child],objects_by_role[parent]
        obj.location -= root.location
        obj.parent = root


def export_asset(parent, mats, family, asset, geometry, limit, description):
    asset_group = layer(parent, asset)
    source = layer(asset_group, asset+" | editable detail")
    detail = objects(geometry(0), source, mats)
    for obj in detail:
        obj["part_role"] = obj["asset_id"]
    set_assembly({obj["part_role"]:obj for obj in detail},description)
    source.hide_viewport = source.hide_render = True
    folder = OUT/family
    folder.mkdir(parents=True,exist_ok=True)
    output, first = {}, None
    budgets = description.get("budgets",(limit,math.ceil(limit*.50),math.ceil(limit*.24),math.ceil(limit*.22)))
    for tier, level in enumerate(TIERS):
        group = layer(asset_group, asset+"_"+level)
        chunk, parts = baked_parts(geometry(tier),group,mats,family,tier)
        bbox = bounds(chunk)
        for obj in chunk:
            obj["asset_id"] = asset
        set_assembly({obj["part_role"]:obj for obj in chunk},description)
        group["asset_id"] = asset
        if tier == 0:
            first = group
        path = folder/(asset+"_"+level+".glb")
        count = export(path,group,chunk,shadow_materials=family==SAGA)
        assert 0 < count <= budgets[tier], (asset,level,count,budgets[tier])
        print("STAGE4",asset,level,count,flush=True)
        output[level] = dict(file=path.relative_to(ROOT).as_posix(),triangles=count,
                             limit=budgets[tier],bounds_m=bbox,parts=parts,
                             sha256=hashlib.sha256(path.read_bytes()).hexdigest())
        # Keep Blender's library readable while the exported submeshes stay independently addressable.
        for obj in chunk:
            obj["lod"] = level
        if tier:
            group.hide_viewport = group.hide_render = True
    assert all(output[a]["triangles"]>=output[b]["triangles"] for a,b in zip(TIERS,TIERS[1:]))
    return output, first


def gallery(name, entries, render):
    scene = bpy.data.scenes.new(name)
    bpy.context.window.scene = scene
    scene.unit_settings.system = "METRIC"
    columns = min(4,len(entries))
    rows = math.ceil(len(entries)/columns)
    for i,(asset,collection,record) in enumerate(entries):
        lo,hi = map(Vector,record["LOD0"]["bounds_m"])
        center = (lo+hi)/2
        scale = 3.7/max(hi-lo)
        obj = bpy.data.objects.new(asset,None)
        obj.instance_type = "COLLECTION"
        obj.instance_collection = collection
        obj.scale = (scale,)*3
        row,col = divmod(i,columns)
        x = (col-(columns-1)/2)*5.2
        y = ((rows-1)/2-row)*4.1
        obj.location = Vector((x,y,-lo.z*scale))-Vector((center.x*scale,center.y*scale,0))
        scene.collection.objects.link(obj)
    data = bpy.data.cameras.new("Review camera")
    camera = bpy.data.objects.new("Review camera",data)
    scene.collection.objects.link(camera)
    camera.location = (11.8,-19.5,17.3) if columns<3 else (6.7,-22.5,19.6)
    camera.rotation_euler = (Vector((0,0,.52))-camera.location).to_track_quat("-Z","Y").to_euler()
    data.type = "ORTHO"
    data.ortho_scale = max(columns*5.2+.65, rows*4.76) if columns>1 else 5.2
    scene.camera = camera
    mesh = bpy.data.meshes.new("Review slate")
    mesh.from_pydata([(-100,-100,-.028),(100,-100,-.028),(100,100,-.028),(-100,100,-.028)],[],[(0,1,2,3)])
    slate = bpy.data.objects.new("Review slate",mesh)
    scene.collection.objects.link(slate)
    mat = bpy.data.materials.new("Review slate")
    mat.diffuse_color = (.105,.135,.154,1)
    mesh.materials.append(mat)
    scene.world = bpy.data.worlds.new("Review atmosphere")
    scene.world.use_nodes = True
    scene.world.node_tree.nodes["Background"].inputs[0].default_value = (.37,.46,.57,1)
    scene.world.node_tree.nodes["Background"].inputs[1].default_value = .62
    for xyz,energy,color in (((-6,-5,9),2.26,(1,.92,.81)),((8,6,11),1.19,(.62,.82,1))):
        lamp_data = bpy.data.lights.new("Review sun","SUN")
        lamp_data.energy,lamp_data.angle,lamp_data.color = energy,.12,color
        lamp = bpy.data.objects.new("Review sun",lamp_data)
        lamp.rotation_euler = (-Vector(xyz)).to_track_quat("-Z","Y").to_euler()
        scene.collection.objects.link(lamp)
    scene.render.engine = "CYCLES"
    scene.cycles.samples = 12
    scene.cycles.use_denoising = True
    scene.render.resolution_x = 1344
    scene.render.resolution_y = (760 if rows<3 else 982)
    scene.render.filepath = str(PREVIEW/(name+".png"))
    if render:
        bpy.ops.render.render(write_still=True)
    scene.render.filepath = "//../Preview/OpenWorldV4/"+name+".png"
    return scene


def main():
    render = "--no-render" not in sys.argv
    saga_only = "--saga-only" in sys.argv
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.context.preferences.filepaths.save_version = 0
    scene = bpy.context.scene
    scene.name = "OpenWorld Stage 4 | Editable library"
    scene.unit_settings.system = "METRIC"
    mats = make_materials()
    records, family_layers, previews = {}, {}, {}
    for family,asset,geometry,limit,contract in saga_catalog() if saga_only else catalog():
        if family not in family_layers:
            family_layers[family] = layer(scene.collection,family)
            previews[family] = []
        lods, first = export_asset(family_layers[family],mats,family,asset,geometry,limit,contract)
        records[asset] = dict(family=family,lods=lods,**contract)
        if "RoadOnly" not in asset:
            previews[family].append((asset,first,lods))
    images_for_blender(mats)
    PREVIEW.mkdir(parents=True,exist_ok=True)
    scenes = [gallery(family, entries, render) for family,entries in previews.items()]
    bpy.context.window.scene = scenes[0]
    source = ROOT/("Source/SagaWorlds_v4.blend" if saga_only else "Source/OpenWorld_Stage4.blend")
    bpy.ops.wm.save_as_mainfile(filepath=str(source))
    bpy.ops.file.make_paths_relative()
    bpy.ops.wm.save_as_mainfile(filepath=str(source))
    for record in records.values():
        for lod in record["lods"].values():
            path = ROOT/lod["file"]
            payload,_ = read_glb(path)
            assert payload["asset"]["version"] == "2.0"
            assert all({"TANGENT","NORMAL","TEXCOORD_0"} <= primitive["attributes"].keys()
                       for mesh in payload["meshes"] for primitive in mesh["primitives"])
    document = dict(coordinates="+X forward, +Y left, +Z up, metres (Blender)", source=source.relative_to(ROOT).as_posix(),
                    families={family:[asset for asset,r in records.items() if r["family"]==family] for family in family_layers},
                    assets=records)
    manifest = ROOT/"Documentation/openworld_v4_assets.json"
    if saga_only:
        existing = json.loads(manifest.read_text(encoding="utf-8"))
        existing["families"].update(document["families"])
        existing["assets"].update(document["assets"])
        existing.setdefault("family_sources",{})[SAGA] = document["source"]
        document = existing
    manifest.write_text(json.dumps(document,indent=2)+"\n",encoding="utf-8")


if __name__ == "__main__":
    main()
