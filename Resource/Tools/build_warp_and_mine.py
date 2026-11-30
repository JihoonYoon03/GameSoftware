"""Author the 1:1 warp station and Ordine mine entrance in Blender."""

from hashlib import sha256
import json
from math import cos, hypot, pi, sin, tau
from pathlib import Path
from random import Random
import sys

import bpy
from mathutils import Vector
from mathutils.bvhtree import BVHTree

sys.path.insert(0,str(Path(__file__).resolve().parent))
from build_colony_v4 import PALETTE, ROOT, TIERS, baked_parts, bounds, export, images_for_blender, layer, make_materials
from colony_building_forms import ARMOR, BLUE, BODY, DARK, GLASS, OXIDE, SIGN, STONE, TRIM, Form
from verify_resource_pack import accessor, read_glb


WARP="Warp_Station_v4"
MINE="Ordine_Mine_Entrance_v4"
BUDGETS={WARP:(4500,1600,550,450),MINE:(4500,1700,600,450)}
PAD="warp_coil"
CORE="warp_field"
SCREEN="warp_screen"
WARNING="mine_beacon"
PALETTE.update({
    PAD:((.051,.94,.65),.24,.22,None,.88),
    CORE:((.051,.94,.65),.28,.32,None,.81),
    SCREEN:((.051,.94,.65),.31,.23,None,.71),
    WARNING:((1,.405,.095),.36,.18,None,.75),
    "ore_rock":((.59,.61,.64),.82,0,"Rock_Mine",0),
    "ore_fracture":((.28,.37,.44),.85,0,"Rock_Mine",0),
})


def annulus(g, ri, ro, zi, zo, mat, n, start=0., angle=tau):
    def p(radius,t,z):
        return radius*cos(t), radius*sin(t), z
    for i in range(n):
        a=start+angle*i/n
        b=start+angle*(i+1)/n
        g.face((p(ri,a,zi),p(ro,a,zo),p(ro,b,zo),p(ri,b,zi)),mat)


def stacks(g, center, sections, mat, edges=8):
    # XY section corners stay in phase between the bent sections.
    rows=[]
    for z,dx,dy,sx,sy in sections:
        cx,cy=center[0]+dx,center[1]+dy
        row=[(cx+sx*cos(tau*i/edges+pi/edges),cy+sy*sin(tau*i/edges+pi/edges),z)
             for i in range(edges)]
        rows.append(row)
    g.rings(rows,mat)


def warp_pylon(g,x,y,side,tier):
    g.section="West pylon" if side<0 else "East pylon"
    g.block(x,y,.279,.71,.49,.48,ARMOR,.10 if tier<2 else 0.)
    edges=(8,8,4,4)[tier]
    rows=[(.46,0,0,.35,.245),(1.01,0,0,.29,.229),(2.68,-side*.14,-.04,.26,.217),
          (3.69,-side*.38,-.23,.275,.231),(4.48,-side*.52,-.45,.29,.248)]
    if tier>=2:
        rows=[rows[i] for i in (0,2,4)]
    stacks(g,(x,y),rows,ARMOR,edges)
    g.block(x-side*.52,y-.45,4.56,.64,.54,.26,BODY,.12 if tier<2 else 0.)
    g.beam((x-side*.49,y-.36,4.54),(x-side*.70,y-.24,4.78),.10,TRIM)
    # Twin cheeks form a visible gap and pitch toward the pad instead of creating a roof.
    g.beam((x-side*.16,y-.19,2.28),(x-side*.61,y-.57,4.46),.14,TRIM)
    if tier==3:
        return
    g.section="West field rail" if side<0 else "East field rail"
    a=(x-side*.31,y-.19,2.35)
    b=(x-side*.71,y-.58,4.39)
    g.tube(a,b,.060,.074,CORE,6 if tier<2 else 4)
    if tier<=1:
        # Short brackets attach the rail to the housing while leaving the fork open.
        for z,shift,depth in ((2.49,.34,.215),(3.72,.58,.445)):
            g.beam((x-side*(shift-.18),y-depth+.025,z-.02),
                   (x-side*shift,y-depth,z),.110,TRIM)
        for i in range(4 if tier==0 else 2):
            z=1.18+i*.27
            g.block(x-side*.08,y-.23,z,.31,.077,.11,DARK,.024)
        g.beam((x+side*.19,y+.10,.57),(x+side*.23,y+.10,1.74),.09,OXIDE)
    if tier==0:
        g.block(x-side*.51,y-.72,4.57,.40,.085,.092,CORE,.018)
        g.tube((x+side*.12,y+.05,.53),(x+side*.08,y+.05,1.58),.054,.044,TRIM,10)
        g.block(x-side*.10,y-.20,.97,.23,.072,.13,BLUE,.027)


def warp_console(g,tier):
    g.section="Control kiosk"
    g.block(2.64,0,.074,.47,.45,.075,ARMOR,.055 if tier<2 else 0.)
    stacks(g,(2.64,0),[(.105,0,0,.188,.155),(.68,.105,0,.11,.122),
                       (1.05,.05,0,.148,.161)],DARK,8 if tier<2 else 4)
    if tier==3:
        g.block(2.63,0,1.14,.45,.39,.18,ARMOR)
        return
    # Front screen and keyboard are tilted toward the pad centre (-X).
    def sloped_plate(x0,x1,half,z0,z1,depth,mat):
        pts=[(x0,-half,z0),(x1,-half,z1),(x1,half,z1),(x0,half,z0)]
        g.rings([[(x,y,z-depth) for x,y,z in pts],pts],mat)
    sloped_plate(2.43,2.85,.224,1.02,1.39,.105,ARMOR)
    sloped_plate(2.474,2.811,.171,1.061,1.359,.016,DARK)
    sloped_plate(2.505,2.794,.144,1.091,1.348,.005,SCREEN)
    if tier==0:
        for y in (-.101,0,.101):
            g.block(2.478,y,1.063,.041,.062,.027,TRIM,.008)
        g.block(2.802,.202,1.335,.088,.031,.052,OXIDE)


def warp(tier):
    g=Form()
    n=(48,32,16,12)[tier]
    g.section="Terrain skirt"
    g.profile(0,0,[(-.35,3.20),(-.17,3.27),(.021,3.34),(.037,3.30)],STONE,n)
    g.section="Pedestrian pad"
    g.profile(0,0,[(.037,1.80),(.129,1.80)],BODY,n)
    annulus(g,1.80,2.20,.129,.037,TRIM if tier<2 else BODY,n)
    if tier<3:
        g.section="Induction coils"
        annulus(g,1.272,1.318,.132,.132,PAD,n)
        # Break the outer ring into isolated service modules so the pad is readable from orbit.
        for i in range(8 if tier<2 else 4):
            count=8 if tier<2 else 4
            annulus(g,1.665,1.731,.132,.132,PAD,max(2,n//count),tau*i/count+.045,tau/count-.090)
        if tier==0:
            g.section="Deck inlays"
            for i in range(8):
                annulus(g,.48,.54,.130,.130,TRIM,4,tau*i/8+.09,.57)
                annulus(g,2.45,2.55,.040,.040,ARMOR,4,tau*i/8+.08,.57)
            for side in (-1,1):
                g.block(2.16,side*.49,.059,.14,.098,.027,OXIDE,.012)
    for (x,y,side) in ((-1.31,2.50,-1),(1.10,2.51,1)):
        warp_pylon(g,x,y,side,tier)
    warp_console(g,tier)
    return g


def portal_outline(width, shoulder, height, floor):
    w=width*.5
    return [(-w,floor),(-w,shoulder),(-w*.88,shoulder+(height-shoulder)*.55),
            (-w*.66,height),(w*.66,height),(w*.88,shoulder+(height-shoulder)*.55),
            (w,shoulder),(w,floor)]


def arch_band(g,x0,x1,wide,h,mat,int_width=4.24,inner_h=3.34):
    inner=portal_outline(int_width,3.02,inner_h,-.13)
    outer=portal_outline(wide,3.23,h,-.13)
    for i in range(len(inner)-1):
        p,q=inner[i:i+2]
        a,b=outer[i:i+2]
        def at(x,*path):
            return [(x,y,z) for y,z in path]
        g.face(at(x1,p,q,b,a),mat)
        g.face(at(x0,a,b,q,p),mat)
        g.face((*at(x0,p,q),*at(x1,q,p)),mat)
        g.face((*at(x1,a,b),*at(x0,b,a)),mat)
    for side in (0,-1):
        p,a=inner[side],outer[side]
        g.face(((x0,*p),(x0,*a),(x1,*a),(x1,*p)),mat)


def tunnel(g,x0,x1,mat):
    outline=portal_outline(4.28,3.025,3.36,-.14)
    for a,b in zip(outline,outline[1:]):
        g.face(((x0,*a),(x0,*b),(x1,*b),(x1,*a)),mat)


def strata(g,tier,side):
    g.section="South rock buttress" if side<0 else "North rock buttress"
    rng=Random(432 if side<0 else 517)
    stones=[(-2.22,side*3.27,1.92,1.21,4.08),
            (-.49,side*3.61,1.68,1.12,2.67),
            (1.12,side*3.95,1.34,.78,1.22)]
    if tier>=2:
        stones=stones[:2]
    for x,y,dx,dy,top in stones:
        n=(11,8,7,5)[tier]
        rough=[rng.uniform(.91,1.05) for _ in range(n)]
        layers=[(-.43,1.01),(.18,1),(.67*top,.86),(top*.89,.61),(top,.23)]
        if tier>=2:
            layers=[layers[i] for i in (0,2,4)]
        rings=[]
        for k,(z,r) in enumerate(layers):
            ring=[]
            for i in range(n):
                angle=tau*i/n+.10+side*k*.08
                rx=x+dx*r*cos(angle)*rough[i]-.16*k
                ry=y+dy*r*sin(angle)*rough[(i+3)%n]+side*k*.04
                rz=z+(.09*rng.uniform(-1,1) if k and k<len(layers)-1 else 0)
                ring.append((max(-4.35,min(2.75,rx)),side*min(4.79,max(2.49,abs(ry))),rz))
            rings.append(ring)
        g.rings(rings,"ore_rock" if top>3 else "ore_fracture")


def mine(tier):
    g=Form()
    g.section="Entry apron"
    half=2.30
    ramp=[(-4.36,.016),(-2.76,.018),(0,.014),(1.79,.025),(3.61,0)]
    for (x,z),(xx,zz) in zip(ramp,ramp[1:]):
        g.face(((x,-half,z),(xx,-half,zz),(xx,half,zz),(x,half,z)),TRIM if tier<2 else ARMOR)
        for side in (-1,1):
            y=side*half
            face=((x,y,z),(xx,y,zz),(xx,y,-.43),(x,y,-.43))
            g.face(face if side<0 else face[::-1],STONE)
    for x,z in (ramp[0],ramp[-1]):
        g.face(((x,-half,z),(x,half,z),(x,half,-.43),(x,-half,-.43)),STONE)
    for side in (-1,1):
        strata(g,tier,side)
    g.section="Roof stone"
    n=(14,10,6,6)[tier]
    rng=Random(625)
    ridges=[rng.uniform(.87,1.07) for _ in range(n)]
    rows=[]
    for row,(z,r,shift) in enumerate(((3.76,2.18,0),(4.30,2.36,-.08),(4.93,1.92,-.17),(5.20,.90,-.28))):
        rows.append([(max(-4.35,-2.0+shift+r*ridges[i]*cos(tau*i/n+.12)),
                      1.47*r*ridges[(i+2)%n]*sin(tau*i/n+.12)+.07*row,
                      z+(rng.uniform(-.11,.10) if row in (1,2) else 0))
                     for i in range(n)])
    g.rings(rows,"ore_rock")
    g.section="Portal collar"
    arch_band(g,-.61,.29,6.08,4.24,ARMOR)
    if tier<2:
        arch_band(g,.29,.365,5.79,4.11,BODY)
    g.section="Tunnel liner"
    tunnel(g,-3.83,-.58,DARK)
    # Secondary ribs retain the same opening when small equipment is stripped out.
    if tier<=1:
        for x in (-1.63,-2.69,-3.70) if tier==0 else (-2.72,):
            arch_band(g,x-.13,x+.085,4.83,3.72,TRIM,int_width=4.2,inner_h=3.31)
    if tier>=2:
        return g
    g.section="Warning and utility"
    for side in (-1,1):
        y=side*2.54
        g.block(.37,y,.18,.48,.57,.36,DARK,.08)
        g.block(.37,y,2.30,.20,.44,.34,OXIDE,.065)
        g.block(.496,y,2.30,.055,.27,.09,WARNING,.016)
        g.beam((.305,y,.62),(.352,y,1.89),.105,TRIM)
        for i in range(4 if tier==0 else 2):
            c=side*(1.06+i*.31)
            g.face(((2.21,c-.083,.021),(2.37,c-.023,.020),(2.37,c+.077,.020),(2.21,c+.017,.021)),OXIDE)
    g.block(.40,0,3.81,.16,1.96,.27,DARK,.08)
    g.block(.492,0,3.81,.035,1.71,.121,SIGN,.014)
    if tier==0:
        for side in (-1,1):
            y=side*2.73
            g.block(.205,y,1.12,.25,.37,.33,BLUE,.048)
            g.block(.346,y,1.15,.045,.21,.094,GLASS,.015)
            g.tube((-.32,y,.89),(-1.66,y,.71),.073,.055,TRIM,8)
            g.tube((-1.66,y,.71),(-2.53,y,.71),.055,.060,TRIM,8)
    return g


def detail_asset(name, maker, group, mats):
    # Keep sub-centimetre hardware in the editable model; the game takes it from the shared trim.
    source=maker(0)
    source.section="Fasteners · detail source"
    if name==WARP:
        for x,y in ((-1.31,2.50),(1.10,2.51),(2.64,0)):
            for dx in (-.188,.188):
                for dy in (-.156,.156):
                    z=.518 if x<2 else .1115
                    source.tube((x+dx,y+dy,z),(x+dx,y+dy,z+.007),.021,.021,TRIM,8)
    else:
        for side in (-1,1):
            for i in range(10):
                z=.36+i*.29
                source.tube((.362,side*2.51,z),(.377,side*2.51,z),.032,.029,TRIM,10)
    collection=layer(group,name+" editable master")
    for obj in baked_parts(source,collection,mats,"Props",0)[0]:
        obj["detail_source_only"]=True
    return collection


def export_tiers(asset, maker, parent, mats, root):
    group=layer(parent,asset)
    levels={}
    for tier,label in enumerate(TIERS):
        col=layer(group,asset+"_"+label)
        col["tier"]=tier
        chunk,parts=baked_parts(maker(tier),col,mats,"Props",tier)
        for obj in chunk:
            obj["asset_id"]=asset
            obj["lod"]=label
        file=root/(asset+"_"+label+".glb")
        count=export(file,col,chunk)
        limit=BUDGETS[asset][tier]
        assert 0<count<=limit,(asset,label,count,limit)
        checks=verify_geometry(asset,file,tier)
        levels[label]=dict(file=file.relative_to(ROOT).as_posix(),triangles=count,max_triangles=limit,
                           bounds_m=bounds(chunk),parts=parts,sha256=sha256(file.read_bytes()).hexdigest(),
                           checks=checks)
    assert all(a["triangles"]>b["triangles"] for a,b in zip(levels.values(),list(levels.values())[1:]))
    return group,levels


def verify_geometry(asset, file, tier):
    doc,data=read_glb(file)
    assert all(not set(node)&{"matrix","scale","translation","rotation"} for node in doc["nodes"])
    vertices=[]
    triangles=[]
    for mesh in doc["meshes"]:
        for primitive in mesh["primitives"]:
            fields=primitive["attributes"]
            assert {"POSITION","NORMAL","TANGENT","TEXCOORD_0"}<=set(fields)
            start=len(vertices)
            vertices.extend((x,-z,y) for x,y,z in accessor(doc,data,fields["POSITION"]))
            index=[start+j[0] for j in accessor(doc,data,primitive["indices"])]
            triangles.extend(index[i:i+3] for i in range(0,len(index),3))
    tree=BVHTree.FromPolygons(vertices,triangles,all_triangles=True)
    bottom=min(p[2] for p in vertices)
    top=max(p[2] for p in vertices)
    if asset==WARP:
        diameter=2*max(hypot(x,y) for x,y,_ in vertices)
        assert 6<=diameter<=7 and abs(bottom+.35)<.0001 and 4.2<=top<=5
        checks=0
        for z in (.197,1.0,1.78,2.40):
            for i in range(24):
                t=tau*i/24
                heading=(cos(t),sin(t),0)
                assert tree.ray_cast((0,0,z),heading,2.20)[0] is None,(tier,z,t)
                checks+=1
        floors=[]
        for x in (0,1.55,1.82,2.05,2.19):
            p=tree.ray_cast((x,0,1),(0,0,-1),1.5)[0]
            assert p is not None and .03 <= p.z <= .16
            floors.append(round(p.z,4))
        names={mat["name"] for mat in doc["materials"]}
        assert all(("Colony_"+k in names)==(tier<3) for k in (PAD,CORE,SCREEN))
        return dict(diameter_m=round(diameter,4),radial_clearance_rays=checks,floor_samples_m=floors)
    assert -.46<=bottom<=-.39 and abs(top-5.20)<.002
    checks=0
    for y in (-2.,-1.5,0,1.5,2.):
        for z in (.25,1.4,2.2,3.0):
            hit=tree.ray_cast((3.57,y,z),(-1,0,0),7.82)[0]
            assert hit is None,(tier,y,z,hit)
            checks+=1
    for x in (-4,-3,-1.5,0,1.75,3.5):
        for y in (-1.98,0,1.98):
            hit=tree.ray_cast((x,y,.21),(0,0,-1),.45)[0]
            assert hit is not None and -.13<=hit.z<=.0255
    return dict(passage_ray_count=checks,continuous_floor_samples=18)


def review(asset, collection, render_path):
    scene=bpy.data.scenes.new(asset.replace("_v4","")+" preview")
    bpy.context.window.scene=scene
    scene.unit_settings.system="METRIC"
    entry=bpy.data.objects.new(asset,None)
    entry.instance_type="COLLECTION"
    entry.instance_collection=collection
    scene.collection.objects.link(entry)
    camera_data=bpy.data.cameras.new("Quarter-view camera")
    camera=bpy.data.objects.new("Quarter-view camera",camera_data)
    scene.collection.objects.link(camera)
    is_warp=asset==WARP
    camera.location=(-8.75,-11.6,8.05) if is_warp else (12.5,-13.75,8.55)
    target=Vector((0,0,1.98) if is_warp else (-.70,0,1.61))
    camera.rotation_euler=(target-camera.location).to_track_quat("-Z","Y").to_euler()
    camera_data.type="ORTHO"
    camera_data.ortho_scale=10.18 if is_warp else 12.65
    scene.camera=camera
    ground=bpy.data.meshes.new("Review ground")
    ground.from_pydata([(-200,-200,-.035),(200,-200,-.035),(200,200,-.035),(-200,200,-.035)],[],[(0,1,2,3)])
    obj=bpy.data.objects.new("Review ground",ground)
    scene.collection.objects.link(obj)
    material=bpy.data.materials.new("Review plain slate")
    material.diffuse_color=(.119,.154,.176,1)
    ground.materials.append(material)
    scene.world=bpy.data.worlds.new(asset+" environment")
    scene.world.use_nodes=True
    env=scene.world.node_tree.nodes["Background"]
    env.inputs[0].default_value=(.33,.42,.55,1)
    env.inputs[1].default_value=.39
    for name,xyz,energy,size,color in (
        ("Key",(-3,-6,9) if is_warp else (8,-7,7),2150,8.,(1,.87,.73)),
        ("Reflector",(8,-1,4),1150,6.2,(.71,.88,1)),
        ("Rim",(-2,7,8),2600,7.,(.43,.72,1)),
    ):
        data=bpy.data.lights.new(name,"AREA")
        data.energy,data.size,data.color=energy,size,color
        lamp=bpy.data.objects.new(name,data)
        scene.collection.objects.link(lamp)
        lamp.location=xyz
        lamp.rotation_euler=(target-lamp.location).to_track_quat("-Z","Y").to_euler()
    scene.render.engine="CYCLES"
    scene.cycles.samples=28
    scene.cycles.use_denoising=True
    scene.render.resolution_x,scene.render.resolution_y=1440,1080
    scene.render.resolution_percentage=100
    scene.view_settings.exposure=.60
    scene.render.filepath=str(render_path)
    bpy.ops.render.render(write_still=True)
    scene.render.filepath="//../Preview/ColonyV4/"+render_path.name
    return scene


def sRGB_hex(color):
    return [c/12.92 if c<=.04045 else ((c+.055)/1.055)**2.4
            for c in (int(color[i:i+2],16)/255 for i in (1,3,5))]


def main():
    bpy.ops.wm.read_factory_settings(use_empty=True)
    authoring=bpy.context.scene
    authoring.name="Warp and mine | editable library"
    authoring.unit_settings.system="METRIC"
    materials=make_materials()
    export_path=ROOT/"Export/ColonyV4/Landmarks"
    export_path.mkdir(parents=True,exist_ok=True)
    preview=ROOT/"Preview/ColonyV4"
    preview.mkdir(parents=True,exist_ok=True)
    result={}
    sources=[]
    shown=[]
    for asset,maker in ((WARP,warp),(MINE,mine)):
        group,levels=export_tiers(asset,maker,authoring.collection,materials,export_path)
        sources.append(detail_asset(asset,maker,group,materials))
        shown.append((asset,group.children[asset+"_LOD0"]))
        result[asset]={"levels":levels,"pivot_xyz_m":[0,0,0]}
    station=result[WARP]
    station.update({
        "deck_diameter_m":3.60, "walk_keep_clear_radius_m":2.20, "pad_surface_z_m":.129,
        "arrival_anchor_xyz_m":[0,0,0], "console_center_xyz_m":[2.64,0,1.20],
        "console_interaction_xyz_m":[2.34,0,.037], "front_approach_xyz_m":[3.34,0,.037],
        "collision_boxes_xyz_m":{
            "west_pylon":[[-1.675,2.26,.037],[-.945,2.75,3.10]],
            "east_pylon":[[.737,2.27,.037],[1.46,2.76,3.10]],
            "console":[[2.40,-.229,.037],[2.88,.229,1.40]],
        },
        "emissive":{
            "slots":{"pad":"Colony_"+PAD,"field_cores":"Colony_"+CORE,"console":"Colony_"+SCREEN},
            "state_values":{
                "unregistered":{"srgb":"#738894","linear_rgb":sRGB_hex("#738894"),"gain":[.20,.12,.28]},
                "registered":{"srgb":"#40FFD9","linear_rgb":sRGB_hex("#40FFD9"),"gain":[.88,.81,.71]},
                "transmitting":{"srgb":"#A8FFF2","linear_rgb":sRGB_hex("#A8FFF2"),"gain_min":[.75,.70,.52],
                                "gain_peak":[3.1,2.65,1.60],"pulse_hz":2.4},
            },
            "gain_slot_order":["pad","field_cores","console"],"baked_preview_state":"registered",
        },
    })
    result[MINE].update({
        "approach_xyz_m":[3.55,0,0], "transition_anchor_xyz_m":[0,0,0],
        "tunnel_connection_xyz_m":[-4.33,0,.016],"passage_clear_width_m":4.0,"passage_clear_height_m":3.,
        "keep_clear_m":[[-4.32,-2.0],[3.55,2.0]],"related_support_asset":"Mine_AccessSupport",
        "warning_emissive_slot":"Colony_"+WARNING,
        "collision_boxes_xyz_m":{
            "west_support":[[-3.85,-3.10,-.13],[.36,-2.13,3.28]],
            "east_support":[[-3.85,2.13,-.13],[.36,3.10,3.28]],
            "south_rock":[[-4.30,-4.79,-.43],[1.48,-2.49,2.50]],
            "north_rock":[[-4.30,2.49,-.43],[1.48,4.79,2.50]],
        },
    })
    images_for_blender(materials)
    for asset,col in shown:
        review(asset,col,preview/(asset+".png"))
    for top in authoring.view_layers[0].layer_collection.children:
        for item in top.children:
            if item.collection in sources or item.collection.get("tier",0)>0:
                item.exclude=True
    bpy.context.window.scene=bpy.data.scenes["Warp_Station preview"]
    for screen in bpy.data.screens:
        for area in screen.areas:
            if area.type=="VIEW_3D":
                area.spaces.active.region_3d.view_perspective="CAMERA"
                area.spaces.active.overlay.show_overlays=False
    bpy.ops.file.pack_all()
    bpy.context.preferences.filepaths.save_version=0
    bpy.ops.wm.save_as_mainfile(filepath=str(ROOT/"Source/Warp_Station_And_Mine_Entrance.blend"),compress=True)
    catalog=dict(schema="erma.landmarks.v4",requests=["7.7","7.8"],units="m",
                 authoring_axes=["+X front","+Y left","+Z up"],gltf_transform="(x,z,-y)",
                 world_units_per_meter=.5,assets=result)
    (ROOT/"Documentation/warp_and_mine_landmarks.json").write_text(json.dumps(catalog,ensure_ascii=False,indent=2)+"\n",
                                                                             encoding="utf-8")
    print({k:{l:v["triangles"] for l,v in a["levels"].items()} for k,a in result.items()})


if __name__=="__main__":
    main()
