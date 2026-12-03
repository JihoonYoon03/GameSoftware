"""Author wearable story layers against the shared Mixamo master and clip bank."""

import json
from math import cos, sin, tau
from pathlib import Path
import sys

import bpy
from mathutils import Matrix, Vector
from mathutils.bvhtree import BVHTree

sys.path.insert(0,str(Path(__file__).resolve().parent))
from build_colony_v4 import (PALETTE, ROOT, TIERS, glb_materials, images_for_blender,
                             make_materials, objects, layer, triangulate_ngons)
from build_field_medic_mixamo import AXES, GLTF_AXES, MASTER, flatten, verify_export
from colony_building_forms import Form
import process_tripo_part as tripo

FOLDER = ROOT/"Export/HumanV4/StoryCharacters_v4"
MEDIC = ROOT/"Export/HumanV4/FieldMedicMixamo"
BANK = ROOT/"Export/AnimationBanks/Mixamo_22_Facility.glb"
PACK_OFFSET = Vector((0,.103,1.267))
PARTS = ("Mara_ShelterVest_v4","Kain_TacticalArmor_v4","RuinsSurvey_MeasurementPack_v4")
BODY_MASK = ("Torso","UpperArms","Forearms")
REVIEW_POSES = ("Idle","Walk","Run","Aim_Base","Dodge_Left_L","Support_Inspect_Loop")
PALETTE.update({
    "mara_base": ((.14,.24,.24),.84,0,"HumanSheet_Fabric",0),
    "mara_shell": ((.22,.49,.45),.80,0,"HumanSheet_Fabric",0),
    "mara_trim": ((.84,.59,.20),.71,0,"HumanSheet_Fabric",0),
    "kain_base": ((.16,.199,.225),.84,0,"HumanSheet_Fabric",0),
    "kain_band": ((.37,.39,.38),.78,0,"HumanSheet_Fabric",0),
    "kain_hard": ((.225,.31,.36),.51,.35,"HumanSheet_Shell",0),
    "kain_edge": ((.14,.20,.22),.61,.35,"HumanSheet_Shell",0),
    "survey_cover": ((.59,.47,.29),.56,.19,"HumanSheet_Equipment",0),
    "survey_frame": ((.21,.28,.31),.60,.38,"HumanSheet_Equipment",0),
    "survey_rubber": ((.075,.095,.099),.79,0,"HumanSheet_Equipment",0),
})


def sleeves(g, tier, armor, body, tree, material):
    sites = ((.156,.208,.281,.377,.474,.559,.661),(.157,.33,.661),
             (.157,.661),(.157,.661))[tier]
    steps = (10,8,6,6)[tier]
    for side in (-1,1):
        rings = []
        for site in sites:
            x = site*side
            section = arm_section(body,x)
            center = Vector((x,(min(p.y for p in section)+max(p.y for p in section))*.5,
                             (min(p.z for p in section)+max(p.z for p in section))*.5))
            row = []
            for j in range(steps):
                a = j*side*tau/steps
                direction = Vector((0,cos(a),sin(a)))
                point,_,_,_ = tree.ray_cast(center,direction,.20)
                padding = .016 if armor else .013
                if side==-1 and site>=.55:
                    # The other palm passes over the front of this cuff in the shared aim clip.
                    padding = .016-.012*max(0,-cos(a))
                if point is None:
                    point = max(section,key=lambda p:(p-center).dot(direction))
                point = point+direction*padding
                row.append(point)
            rings.append(row)
        for lo,hi in zip(rings,rings[1:]):
            for j in range(steps):
                n = (j+1)%steps
                g.face((lo[j],lo[n],hi[n],hi[j]),material)


def arm_section(body, x):
    result = []
    for edge in body.data.edges:
        a,b = (body.data.vertices[i].co for i in edge.vertices)
        if (a.x<=x<b.x or b.x<=x<a.x):
            hit = a.lerp(b,(x-a.x)/(b.x-a.x))
            if hit.z>1.30:
                result.append(hit)
    assert result,x
    return result


def garment(tier, armor, body, tree):
    g = Form()
    g.section = "garment"
    n = (24,20,12 if armor else 16,12)[tier]
    base,shell,border = ("kain_base","kain_band","kain_band") if armor else ("mara_base","mara_shell","mara_trim")
    cut = 1 if armor else 0
    profile = [
        (1.030-.045*cut,.147+.013*cut,.142,.111),
        (1.105,.139+.012*cut,.134,.098),
        (1.195,.148+.011*cut,.142,.098),
        (1.286,.167+.010*cut,.165,.108),
        (1.339,.169+.011*cut,.147,.102),
    ]
    if tier >= 2:
        profile = [profile[k] for k in (0,2,4)] if tier==2 else [profile[0],profile[-1]]
    def fabric_y(x, z):
        for a,b in zip(profile,profile[1:]):
            if z>b[0] and b!=profile[-1]:
                continue
            f = min(1,max(0,(z-a[0])/(b[0]-a[0])))
            width = a[1]+f*(b[1]-a[1])
            front = a[2]+f*(b[2]-a[2])
            return -front*(1-min(.97,(x/width)**2))**.37
    rings = []
    for z,w,front,back in profile:
        rings.append([(w*sin(a),(-front if cos(a)>=0 else back)*abs(cos(a))**.74,z)
                      for a in (i*tau/n for i in range(n))])
    for ri,(lo,hi) in enumerate(zip(rings,rings[1:])):
        for i in range(n):
            j = (i+1)%n
            mid = (i+.5)*tau/n
            panel = (not armor and abs(cos(mid))>.48) or (armor and ri==0 and abs(cos(mid))>.82)
            kind = shell if panel else base
            if not armor and tier<2 and ri==1 and abs(cos(mid))>.38:
                kind = border
            g.face((lo[i],lo[j],hi[j],hi[i]),kind)
    foot = rings[0]
    inside = [(x*.91,y*.92,z+.009) for x,y,z in foot]
    for i in range(n):
        j = (i+1)%n
        g.face((foot[j],foot[i],inside[i],inside[j]),base)
    top = rings[-1]
    k = round(n*.172)
    shoulders = {}
    for facing in (0,n//2):
        def collar(j):
            lateral = j/k
            side = -1 if facing==0 else 1
            x = lateral*.174*(-1 if facing else 1)
            y = side*(.104-.069*abs(lateral)**2) - .020
            z = 1.407+.067*abs(lateral)**1.16 + .018*bool(facing)
            return (x,y,z)
        for i in range(-k,k):
            ia,ib = (i+facing)%n,(i+1+facing)%n
            g.face((top[ia],top[ib],collar(i+1),collar(i)),shell)
            if tier<2:
                a,b = collar(i),collar(i+1)
                am,bm = [(x,y,z-.007) for x,y,z in (a,b)]
                g.face((a,b,bm,am),border if not armor else base)
        for sign in (-1,1):
            key = sign if facing==0 else -sign
            outside = collar(sign*k)
            inside = collar(sign*(k-1))
            shoulders[key,facing] = inside,outside
    for sign in (-1,1):
        fi,fo = shoulders[sign,0]
        bi,bo = shoulders[sign,n//2]
        mid_i = (fi[0],-.031,max(fi[2],bi[2])+.018)
        mid_o = (fo[0],-.032,max(fo[2],bo[2])+.006)
        first = (fi,fo,mid_o,mid_i)
        second = (mid_i,mid_o,bo,bi)
        for face in (first,second):
            g.face(face if sign==1 else face[::-1],base if armor else shell)
    if armor:
        # Plates sink into the fabric at their edges. Polygon detail is reserved for their profile.
        for side in (-1,1):
            for j in range((3,2,1,1)[tier]):
                z = 1.324-j*.076
                width = .134-j*.012
                border_points = [(.012,z-.034),(.018,z+.039),(width*.79,z+.041),
                                 (width,z+.016),(width*.88,z-.024),(.040,z-.042)]
                rim = [(side*x,fabric_y(x,zz)+.009,zz) for x,zz in border_points]
                face = [(side*(.062+(x-.062)*.86),fabric_y(x,zz)-.018,z+(zz-z)*.84)
                        for x,zz in border_points]
                if side == 1:
                    rim.reverse()
                    face.reverse()
                for k,a in enumerate(rim):
                    q = (k+1)%len(rim)
                    g.face((a,rim[q],face[q],face[k]),"kain_edge")
                g.face(face,"kain_hard")
    sleeves(g,tier,armor,body,tree,base)
    return g


def survey_pack(tier):
    g = Form()
    g.section = "survey pack"
    c = .043 if tier<2 else .023
    g.block(-.071,0,.005,.142,.28,.389,"survey_rubber",c if tier<2 else 0)
    g.block(-.147,0,.019,.146,.30,.348,"survey_cover",c)
    g.block(-.224,0,.035,.039,.225,.276,"survey_frame",c*.52 if tier<2 else 0)
    g.block(-.188,.165,-.073,.124,.057,.147,"survey_frame",.018 if tier<2 else 0)
    g.block(-.188,-.164,-.057,.124,.055,.183,"survey_frame",.018 if tier<2 else 0)
    if tier<3:
        g.block(-.247,0,.072,.015,.145,.088,"dark",.012 if tier==0 else 0)
        g.block(-.256,0,.076,.010,.119,.056,"cyan",.008 if tier==0 else 0)
        g.tube((-.139,.117,.172),(-.155,.142,.312),.014,.007,"survey_frame",8 if tier==0 else 6)
    if tier==0:
        for s in (-1,1):
            g.block(-.168,s*.092,.196,.113,.055,.051,"survey_frame",.013)
        g.block(-.202,0,-.151,.11,.216,.066,"survey_cover",.023)
    return g


def prepare(obj, skinned):
    data = obj.data
    data.set_sharp_from_angle(angle=.52)
    for polygon in data.polygons:
        polygon.use_smooth = True
        # Shared body layers use 256 pixels per metre (1024 atlas, one repeat per 4 metres).
        for li in polygon.loop_indices:
            data.uv_layers[0].data[li].uv *= .50
    triangulate_ngons(data)
    if skinned:
        obj["visibilityMask"] = "|".join(BODY_MASK)
        obj["equipment_layer"] = "OuterClothing"
    else:
        obj["socket"] = "Back"
        obj["equipment_layer"] = "RigidAccessory"


def assign_hard_panels(obj):
    groups = obj.vertex_groups
    spine = groups.get("mixamorig:Spine2") or groups.new(name="mixamorig:Spine2")
    hard = set()
    soft = set()
    for p in obj.data.polygons:
        mat = obj.data.materials[p.material_index].name
        (hard if mat in {"Colony_kain_hard","Colony_kain_edge"} else soft).update(p.vertices)
    hard -= soft
    for group in groups:
        group.remove(list(hard))
    spine.add(list(hard),1,"REPLACE")


def publish(rig, body, mats, library):
    FOLDER.mkdir(parents=True,exist_ok=True)
    reference = tripo.skin_contract(*tripo.read_glb(MEDIC/"Field_Medic_Boots_LOD0.glb"))
    records, first = {}, {}
    tree = BVHTree.FromObject(body,bpy.context.evaluated_depsgraph_get())
    for index,asset in enumerate(PARTS):
        caps = (800,400,180,150) if index<2 else (400,250,150,140)
        group = layer(library,asset)
        records[asset] = {}
        for tier, level in enumerate(TIERS):
            current = layer(group,level+" | "+asset)
            geometry = garment(tier,index==1,body,tree) if index<2 else survey_pack(tier)
            obj, = objects(geometry,current,mats)
            obj.name = asset+"_"+level
            obj["asset_id"] = asset
            prepare(obj,index<2)
            if index<2:
                tripo.bind(obj,rig,body)
                if index==1:
                    assign_hard_panels(obj)
            tripo.select([obj,rig] if index<2 else [obj],obj)
            path = FOLDER/(obj.name+".glb")
            bpy.ops.export_scene.gltf(filepath=str(path),export_format="GLB",use_selection=True,
                export_yup=True,export_skins=index<2,export_def_bones=False,export_rest_position_armature=True,
                export_animations=False,export_normals=True,export_tangents=True,export_extras=True,
                export_image_format="NONE")
            if tier<3:
                glb_materials(path)
            tris = verify_export(path,reference,caps[tier],index<2)
            records[asset][level] = dict(file=path.relative_to(ROOT).as_posix(),triangles=tris,
                                          limit=caps[tier],skinned=index<2)
            print("STORY_NPC",asset,level,tris,flush=True)
            if not tier:
                first[asset] = obj
            if tier:
                current.hide_render = current.hide_viewport = True
        assert all(records[asset][a]["triangles"] >= records[asset][b]["triangles"]
                   for a,b in zip(TIERS,TIERS[1:]))
    return records,first


def check_poses(rig,body,parts):
    """Measure exposed-surface intersections in the existing locomotion poses."""
    start = {o.as_pointer() for o in bpy.data.objects}
    bpy.ops.import_scene.gltf(filepath=str(BANK))
    added = [o for o in bpy.data.objects if o.as_pointer() not in start]
    donor, = [o for o in added if o.type=="ARMATURE"]
    state = donor.animation_data
    track_names = [(track,strip) for track in state.nla_tracks for strip in track.strips]
    rig.data.pose_position = "POSE"
    exposed = {p.index for p in body.data.polygons if abs(p.center.x)>.667 or
               (p.center.z>1.487 and abs(p.center.x)<.095)}
    results = {}
    for label in REVIEW_POSES:
        track,strip = next((t,s) for t,s in track_names if label==s.action.name or label==t.name
                          or s.action.name.startswith(label+"."))
        for other in state.nla_tracks:
            other.mute = True
        action,slot = strip.action,strip.action_slot
        state.action = None
        state.action = action
        state.action_slot = slot
        a,b = action.frame_range
        hits = {obj.name:dict(full_body=[],exposed_neck_or_hands=[]) for obj in parts}
        for t in (.23,.61,.87):
            bpy.context.scene.frame_set(round(a+(b-a)*t))
            for pb in rig.pose.bones:
                other = donor.pose.bones[pb.name]
                delta = other.matrix @ other.bone.matrix_local.inverted()
                pb.matrix = delta @ pb.bone.matrix_local
                bpy.context.view_layer.update()
            deps = bpy.context.evaluated_depsgraph_get()
            body_tree = BVHTree.FromObject(body,deps)
            for obj in parts:
                overlaps = body_tree.overlap(BVHTree.FromObject(obj,deps))
                hits[obj.name]["full_body"].append(len({g for _,g in overlaps}))
                hits[obj.name]["exposed_neck_or_hands"].append(
                    len({g for body_face,g in overlaps if body_face in exposed}))
        results[label] = hits
    for pb in rig.pose.bones:
        pb.matrix_basis.identity()
    rig.data.pose_position = "REST"
    for obj in added:
        bpy.data.objects.remove(obj,do_unlink=True)
    bpy.context.view_layer.update()
    return results


def mannequin_preview(body,parts):
    scene = bpy.data.scenes.new("StoryCharacters | Kit review")
    bpy.context.window.scene = scene
    skin = bpy.data.materials.new("Neutral fitting mannequin")
    skin.diffuse_color = (.29,.331,.34,1)
    for i,(asset,obj) in enumerate(parts.items()):
        x = (i-1)*1.27
        # Front Mara, quarter-view Kain, back view on the rigid instrument pack.
        pivot = bpy.data.objects.new(asset,None)
        scene.collection.objects.link(pivot)
        pivot.location = (x,0,0)
        pivot.rotation_euler.z = (.12,-.47,2.78)[i]
        person = bpy.data.objects.new("Shared Mixamo fitting mannequin",body.data.copy())
        person.data.materials.clear()
        person.data.materials.append(skin)
        scene.collection.objects.link(person)
        person.parent = pivot
        part = bpy.data.objects.new(asset,obj.data)
        scene.collection.objects.link(part)
        part.parent = pivot
        if i==2:
            part.matrix_basis = Matrix.Translation(PACK_OFFSET) @ AXES
    camdata = bpy.data.cameras.new("Story kit camera")
    cam = bpy.data.objects.new("Story kit camera",camdata)
    scene.collection.objects.link(cam)
    cam.location = (.04,-6.78,2.59)
    cam.rotation_euler = (Vector((0,0,1.10))-cam.location).to_track_quat("-Z","Y").to_euler()
    camdata.type,camdata.ortho_scale = "ORTHO",4.12
    scene.camera = cam
    floor = bpy.data.meshes.new("Studio floor")
    floor.from_pydata([(-100,-100,-.01),(100,-100,-.01),(100,100,-.01),(-100,100,-.01)],[],[(0,1,2,3)])
    scene.collection.objects.link(bpy.data.objects.new("Studio floor",floor))
    scene.world = bpy.data.worlds.new("Review environment")
    scene.world.use_nodes = True
    scene.world.node_tree.nodes["Background"].inputs[0].default_value = (.28,.34,.39,1)
    studio = bpy.data.materials.new("Studio floor")
    studio.diffuse_color = (.10,.13,.16,1)
    floor.materials.append(studio)
    for position,energy,color in (((-3,-4,5),430,(1,.91,.79)),((3,-.1,4),365,(.62,.84,1))):
        data = bpy.data.lights.new("Studio softbox","AREA")
        data.energy,data.color,data.size = energy,color,3.
        lamp = bpy.data.objects.new("Studio softbox",data)
        lamp.location = position
        lamp.rotation_euler = (Vector((0,0,.95))-lamp.location).to_track_quat("-Z","Y").to_euler()
        scene.collection.objects.link(lamp)
    scene.render.engine="CYCLES"
    scene.cycles.samples=20
    scene.cycles.use_denoising=True
    scene.render.resolution_x,scene.render.resolution_y = 1500,870
    destination = ROOT/"Preview/OpenWorldV4/StoryCharacters_v4.png"
    scene.render.filepath = str(destination)
    bpy.ops.render.render(write_still=True)
    scene.render.filepath = "//../../Preview/OpenWorldV4/"+destination.name
    return scene


def main():
    bpy.ops.wm.open_mainfile(filepath=str(MASTER))
    library = bpy.context.scene
    library.name = "StoryCharacters | Mixamo fitting library"
    body = bpy.data.objects["MasterBody"]
    rig = body.find_armature()
    rig.animation_data_clear()
    rig.data.pose_position = "REST"
    bpy.context.view_layer.update()
    mats = make_materials()
    records,parts = publish(rig,body,mats,library.collection)
    poses = check_poses(rig,body,[parts[key] for key in PARTS[:2]])
    bone = rig.data.bones["mixamorig:Spine1"]
    binding = bone.matrix_local.inverted() @ Matrix.Translation(PACK_OFFSET) @ AXES
    images_for_blender({key:mat for key,mat in mats.items() if mat.users})
    mannequin_preview(body,parts)
    bpy.context.preferences.filepaths.save_version=0
    bpy.ops.file.pack_all()
    source = ROOT/"Source/Characters/StoryCharacters_v4.blend"
    bpy.ops.wm.save_as_mainfile(filepath=str(source),compress=True)
    doc = dict(source=source.relative_to(ROOT).as_posix(), animation_bank=BANK.relative_to(ROOT).as_posix(),
               master=MASTER.relative_to(ROOT).as_posix(),bones=len(rig.data.bones),engine_capacity=72,
               reference_skin=(MEDIC/"Field_Medic_Boots_LOD0.glb").relative_to(ROOT).as_posix(),
               layers=dict(Mara=dict(clothing=PARTS[0],visibility_mask=BODY_MASK),
                           Kain=dict(clothing=PARTS[1],visibility_mask=BODY_MASK),
                           RuinsSurvey=dict(accessory=PARTS[-1],socket="Back",bone=bone.name,
                                            socket_local_matrix_gltf=flatten(GLTF_AXES@binding@GLTF_AXES.inverted()))),
               reused_skin_parts=["Head","Hands"], pose_probe_intersections=poses,parts=records)
    (ROOT/"Documentation/openworld_v4_characters.json").write_text(json.dumps(doc,indent=2)+"\n",encoding="utf-8")


if __name__=="__main__":
    main()
