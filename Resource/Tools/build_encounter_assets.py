"""Export the 7.9 encounter models and their original-rig action libraries."""
from hashlib import sha256
import json
from math import cos, pi, sin, tau
from pathlib import Path
import sys

import bpy
from mathutils import Matrix, Vector

sys.path.insert(0,str(Path(__file__).resolve().parent))
from build_colony_v4 import PALETTE, ROOT, TIERS, baked_parts, glb_materials, images_for_blender, layer, make_materials
from build_dodge_animations import bake
from civic_motion import Pose
from encounter_motion import DRONE, FAUNA, GUARDIAN, NEST, creature_pose, drone_pose, nest_pose
from encounter_forms import (BURNT, CORE, EDGE, GUARDIAN_CORE_OFFSET, HIDE, ROCK, SEAM, SENSOR,
                             creature, drone, failure, nest)
from verify_resource_pack import accessor, read_glb
from verify_human_reference_v4 import skeleton


PALETTE.update({
    ROCK:((.49,.47,.57),.81,.07,"Rock_Mine",0),
    EDGE:((.29,.23,.32),.49,.41,None,0),
    HIDE:((.25,.32,.22),.73,.05,"Alien_FoliageBark",0),
    SEAM:((.31,.09,.67),.49,.23,None,.33),
    CORE:((.63,.08,.91),.25,.27,None,1.25),
    SENSOR:((.09,.76,.75),.31,.24,None,1.15),
    BURNT:((.115,.067,.038),.87,.09,None,0),
})
MODELS={
    "RuinElite_v4":("elite","VeilWalker",2.60,1.10,(5000,2000,700,450),GUARDIAN),
    "RuinGuardianBoss_v4":("boss","VeilWalker",4.0,1.60,(8000,3200,1200,700),GUARDIAN),
    "ResonanceFauna_v4":("fauna","RiftGrazer",1.45,1.0,(3500,1400,500,300),FAUNA),
    "SurveyDefenseDrone_v4":("drone","AIRCRAFT_Warden_Survey",.80,.91,(3500,1400,500,350),DRONE),
    "ResonanceNest_v4":("nest","nest",2.40,1.0,(2000,800,250,150),NEST),
    "CollapsedOreVein_v4":("vein",None,None,.68,(2000,800,250,150),{}),
    "ScorchedSupplyCache_v4":("cache",None,None,.47,(1200,450,150,100),{}),
}
RIG_GLB={"VeilWalker":"Creatures/VeilWalker","RiftGrazer":"Creatures/RiftGrazer",
         "AIRCRAFT_Warden_Survey":"Aircraft/Warden_Survey"}


def source_rig(name, collection):
    if name=="nest":
        data=bpy.data.armatures.new("Resonance Nest armature")
        rig=bpy.data.objects.new("Nest mechanical skeleton",data)
        collection.objects.link(rig)
        bpy.context.view_layer.objects.active=rig
        bpy.ops.object.mode_set(mode="EDIT")
        root=data.edit_bones.new("root")
        root.head,root.tail=(0,0,0),(0,0,.15)
        core=data.edit_bones.new("core")
        core.head,core.tail=(0,0,1.15),(0,0,1.43)
        core.parent=root
        for i in range(3):
            a=i*tau/3+.28
            b=data.edit_bones.new(f"shell.{i}")
            b.head=(.53*cos(a),.53*sin(a),.33)
            b.tail=(.60*cos(a),.60*sin(a),1.48)
            b.parent=root
        bpy.ops.object.mode_set(mode="OBJECT")
        return rig
    with bpy.data.libraries.load(str(ROOT/"Source/Erma_Resource_Library.blend"),link=False) as (src,dst):
        assert name in src.objects
        dst.objects=[name]
    rig,=dst.objects
    collection.objects.link(rig)
    rig.animation_data_clear()
    return rig


def shape(kind,rig,tier):
    if kind in ("elite","boss","fauna"):
        return creature(rig,kind,tier)
    if kind=="drone":
        return drone(tier)
    if kind=="nest":
        return nest(tier)
    return failure(kind,tier)


def raw_scale(native,height):
    return 1. if height is None else height/max(p[2] for faces in native.sections.values()
        for vertices,_ in faces for p in vertices)


def make_action(rig,kind,name,rows,loop,events):
    maker=drone_pose if kind=="drone" else nest_pose if kind=="nest" else creature_pose
    samples=[maker(rig,name,i/(2*rows)) for i in range(2*rows+1)]
    if loop:
        samples[-1]=samples[0]
    root=Matrix.Identity(4)
    assert all(all(abs(a-b)<1.e-6 for arow,brow in zip(p.basis["root"],root)
                   for a,b in zip(arow,brow)) for p in samples)
    metrics={}
    if name in {"Guardian_Charge_Tell","Guardian_Energy_Tell","Guardian_Absorb_Loop"}:
        feet=[k for k in samples[0].rest if k.startswith("foot.")]
        ground=max((p.fk(k).translation-p.rest[k].translation).length for p in samples for k in feet)
        assert ground<.018,(name,ground)
        metrics["max_planted_foot_error_native_m"]=round(ground,5)
    action=bake(rig,rig.name+"__"+name,samples)
    action["motion_revision"]="encounter_v4"
    action["loop"]=loop
    for label,t in events.items():
        action.pose_markers.new(label).frame=round(t*rows)
    return action,metrics


def prepare_tracks(rig,actions):
    data=rig.animation_data_create()
    data.action=None
    data.use_nla=True
    for name,action in actions.items():
        track=data.nla_tracks.new()
        track.name=name
        strip=track.strips.new(name,0,action)
        strip.name=name
        strip.scale=2


def bone_socket(rig,bone,model):
    bind=rig.data.bones[bone].matrix_local
    native=Vector(model)
    return {"bone":bone,"model_bind_xyz_m":list(rig.matrix_world@native),
            "rig_bind_xyz":list(native),"bone_local_xyz":list(bind.inverted()@native)}


def file_export(file, rig, rows, clip_data, source):
    bpy.ops.object.select_all(action="DESELECT")
    for obj in rows:
        obj.select_set(True)
    if rig:
        rig.select_set(True)
        rig.data.pose_position="POSE" if clip_data else "REST"
    bpy.context.scene.frame_set(0)
    bpy.ops.export_scene.gltf(filepath=str(file),export_format="GLB",use_selection=True,
        export_animations=bool(clip_data),export_animation_mode="NLA_TRACKS",export_force_sampling=True,
        export_frame_range=False,export_anim_slide_to_zero=True,export_extras=True,export_skins=True,
        export_normals=True,export_tangents=True,export_image_format="NONE",export_def_bones=False)
    if not file.stem.endswith("ShadowProxy"):
        glb_materials(file)
    doc,binary=read_glb(file)
    count=sum(doc["accessors"][p["indices"]]["count"]//3 for m in doc["meshes"] for p in m["primitives"])
    assert count==sum(len(o.data.loop_triangles) for o in rows)
    assert set(clip_data)=={a["name"] for a in doc.get("animations",[])}
    assert all((file.parent/i["uri"]).is_file() for i in doc.get("images",[]))
    if source in RIG_GLB:
        expected=skeleton(*read_glb(ROOT/"Export"/(RIG_GLB[source]+".glb")))
        actual=skeleton(doc,binary)
        assert [r[:2] for r in expected]==[r[:2] for r in actual],file
        def normalize(rig):
            matrices=[Matrix([tuple(a[i:i+4]) for i in range(0,16,4)]).transposed() for _,_,a in rig]
            root=matrices[0].inverted()
            return [m@root for m in matrices]
        # Remove the shared placement scale/yaw before comparing the original palette.
        bind_drift=max(abs(a-b) for x,y in zip(normalize(expected),normalize(actual))
                       for row1,row2 in zip(x,y) for a,b in zip(row1,row2))
        assert bind_drift<3e-5,(file,bind_drift)
    for action in doc.get("animations",[]):
        expected=clip_data[action["name"]]
        duration=max(accessor(doc,binary,s["input"])[-1][0] for s in action["samplers"])
        assert abs(duration-expected["seconds"])<2e-5,(action["name"],duration,expected)
        for channel in action["channels"]:
            sample=action["samplers"][channel["sampler"]]
            values=accessor(doc,binary,sample["output"])
            node=doc["nodes"][channel["target"]["node"]]["name"]
            if node=="root":
                assert max(abs(a-b) for v in values for a,b in zip(v,values[0]))<1e-6,action["name"]
            if expected["loop"]:
                assert max(abs(a-b) for a,b in zip(values[0],values[-1]))<1e-5,action["name"]
    return count


def mesh_for_asset(name,kind,source,target,radius,caps,clips,world,mats,output):
    group=layer(world,name)
    skeleton_group=layer(group,"Rig")
    rig=source_rig(source,skeleton_group) if source else None
    native=shape(kind,rig,0)
    size=raw_scale(native,target)
    rotation=pi/2 if kind in ("elite","boss","fauna") else 0
    if rig is not None:
        rig.name=name+" skeleton"
        rig.animation_data_create()
    actions={}
    metadata={}
    for title,(frames,loop,events) in clips.items():
        action,extra=make_action(rig,kind,title,frames,loop,events)
        actions[title]=action
        metadata[title]={"seconds":frames/30,"loop":loop,"events":events,**extra}
    if rig:
        prepare_tracks(rig,actions)
        rig.rotation_euler.z=rotation
        rig.scale=(size,)*3
    levels={}
    for tier,label in enumerate(TIERS):
        parts=layer(group,label)
        parts["tier"]=tier
        form=native if not tier else shape(kind,rig,tier)
        objs,part_stats=baked_parts(form,parts,mats,"Props",tier)
        for obj in objs:
            bone,role=obj["part_role"].split(" | ",1)
            obj["asset_id"],obj["part_role"]=name,role
            if rig is not None:
                obj.parent=rig
                vg=obj.vertex_groups.new(name=bone)
                vg.add(list(range(len(obj.data.vertices))),1,"REPLACE")
                obj.modifiers.new("Deformation","ARMATURE").object=rig
        file=output/(name+"_"+label+".glb")
        triangles=file_export(file,rig,objs,metadata if tier==0 else {},source)
        assert 0<triangles<=caps[tier],(name,label,triangles,caps[tier])
        if rig:
            bpy.context.view_layer.update()
        mesh_coords=[obj.matrix_world@v.co for obj in objs for v in obj.data.vertices]
        bounds=[[round(f(v[i] for v in mesh_coords),5) for i in range(3)] for f in (min,max)]
        if label=="LOD0" and target is not None:
            assert abs(bounds[1][2]-target)<.011 and abs(bounds[0][2])<.001,(name,bounds)
        levels[label]=dict(file=file.relative_to(ROOT).as_posix(),triangles=triangles,budget=caps[tier],
                           bounds_m=bounds,parts=part_stats,sha256=sha256(file.read_bytes()).hexdigest())
        if tier>0:
            bpy.context.view_layer.layer_collection.children[group.name].children[parts.name].exclude=True
    if rig:
        rig.data.pose_position="POSE"
        for track in rig.animation_data.nla_tracks:
            track.mute=True
        rig.animation_data.use_nla=False
        Pose(rig).apply()
    if kind in ("elite","boss","fauna"):
        sockets={"muzzle":bone_socket(rig,"muzzle",rig.data.bones["muzzle"].head_local)}
        if kind!="fauna":
            x,y,z=GUARDIAN_CORE_OFFSET
            sockets["resonance_core"]=bone_socket(rig,"body",(x,y,rig.data.bones["body"].head_local.z+z))
    elif kind=="drone":
        sockets={"muzzle":bone_socket(rig,"sensor",(2.30,0,1.20)),
                 "lift_core":bone_socket(rig,"hull",(0,0,1.36))}
    elif kind=="nest":
        sockets={"resonance_core":bone_socket(rig,"core",(0,0,1.15))}
    else:
        sockets={}
    collision_center_z=.52 if not target else (.5*target if kind in ("drone","nest") else .49*target)
    data=dict(lods=levels,rig_source=source,model_scale=size,asset_yaw_degrees=90 if rotation else 0,clips=metadata,
              root_motion=False,collision={"hit_radius_m":radius,"center_m":[0,0,collision_center_z],
                                           "height_m":target if target else levels["LOD0"]["bounds_m"][1][2]},
              sockets=sockets,pivot_xyz_m=[0,0,0])
    if kind in ("elite","boss","nest"):
        data["emissive_slots"]={"shell_seams":"Colony_"+SEAM,"core":"Colony_"+CORE}
    if kind=="drone":
        data["emissive_slots"]={"sensor":"Colony_"+SENSOR}
    if kind=="nest":
        data["visual_states"]={"ready":"Nest_Breathe","cracked":"Nest_Crack",
                               "destroyed":"Nest_Collapse, hide core at marker"}
    return (group,rig,actions),data


def studio(name,instances,eye,aim,scale,output,warning=False):
    scene=bpy.data.scenes.new(name)
    bpy.context.window.scene=scene
    scene.render.fps=30
    scene.frame_start=0
    scene.frame_end=30
    for collection,offset in instances:
        view=bpy.data.objects.new(collection.name,None)
        scene.collection.objects.link(view)
        view.instance_type,view.instance_collection="COLLECTION",collection
        view.location=offset
        # Preview group references by default include every layer, independent of authoring view-layer switches.
        for child in collection.children:
            if child.get("tier",0)>0:
                child.hide_render=True
                child.hide_viewport=True
    if warning:
        from encounter_forms import Form
        marks=Form()
        mats={}
        for key,color in (("edge",(.90,.20,.045)),("body",(.13,.036,.024))):
            mat=bpy.data.materials.new(key+" warning")
            mat.diffuse_color=(*color,1)
            mats[key]=mat
        # Boss damage half-width is .95 world units = 1.9 m.
        half=1.9
        marks.face(((.10,-half,.011),(7.0,-half,.011),(7.0,half,.011),(.10,half,.011)),"body")
        for sign in (-1,1):
            y=sign*half
            marks.box(3.52,y,.016,6.91,.063,.012,"edge")
        for x in (1.5,2.5,3.5,4.5,5.5,6.5):
            marks.face(((x,-.39,.019),(x+.36,0,.019),(x,.39,.019),
                        (x-.08,.30,.019),(x+.20,0,.019),(x-.08,-.30,.019)),"edge")
        from build_cq04b_city_kit import objects
        objects(marks,scene.collection,mats)
    cam=bpy.data.objects.new("Review camera",bpy.data.cameras.new("Review camera"))
    scene.collection.objects.link(cam)
    cam.location=eye
    cam.rotation_euler=(Vector(aim)-cam.location).to_track_quat("-Z","Y").to_euler()
    cam.data.type,cam.data.ortho_scale="ORTHO",scale
    scene.camera=cam
    plane=bpy.data.meshes.new("Review floor")
    plane.from_pydata([(-80,-80,-.023),(80,-80,-.023),(80,80,-.023),(-80,80,-.023)],[],[(0,1,2,3)])
    floor=bpy.data.objects.new("Review floor",plane)
    background=bpy.data.materials.new("Slate")
    background.diffuse_color=(.058,.072,.083,1)
    plane.materials.append(background)
    scene.collection.objects.link(floor)
    scene.world=bpy.data.worlds.new("Review environment")
    scene.world.use_nodes=True
    ns=scene.world.node_tree.nodes["Background"]
    ns.inputs[0].default_value=(.15,.21,.30,1)
    ns.inputs[1].default_value=.62
    for xyz,intensity,color in (((4,-5,8),2000,(1,.91,.79)),((-4,-3,3.5),1050,(.59,.71,1)),((-2,5,7),2800,(.61,.65,1))):
        data=bpy.data.lights.new("Review light","AREA")
        data.energy,data.size,data.color=intensity,5,color
        ob=bpy.data.objects.new("Review light",data)
        scene.collection.objects.link(ob)
        ob.location=xyz
        ob.rotation_euler=(Vector(aim)-ob.location).to_track_quat("-Z","Y").to_euler()
    scene.render.engine="CYCLES"
    scene.cycles.samples=16
    scene.cycles.use_denoising=True
    scene.view_settings.exposure=.52
    scene.render.resolution_x,scene.render.resolution_y,scene.render.resolution_percentage=1280,900,100
    scene.frame_set(19 if warning else 0)
    scene.render.filepath=str(output)
    bpy.ops.render.render(write_still=True)
    scene.render.filepath="//../Preview/Encounters/"+output.name
    return scene


def main():
    bpy.ops.wm.read_factory_settings(use_empty=True)
    scene=bpy.context.scene
    scene.name="Encounter asset library"
    scene.unit_settings.system="METRIC"
    scene.render.fps=60
    out=ROOT/"Export/ColonyV4/Encounters"
    out.mkdir(parents=True,exist_ok=True)
    review=ROOT/"Preview/Encounters"
    review.mkdir(parents=True,exist_ok=True)
    materials=make_materials()
    visual={}
    records={}
    for name,(kind,source,target,radius,caps,actions) in MODELS.items():
        visual[name],records[name]=mesh_for_asset(name,kind,source,target,radius,caps,actions,scene.collection,materials,out)
        print(name, {k:v["triangles"] for k,v in records[name]["lods"].items()},flush=True)
    images_for_blender(materials)
    boss,rig,actions=visual["RuinGuardianBoss_v4"]
    roster=[(visual[name][0],(x,y,z)) for name,x,y,z in (
        ("RuinGuardianBoss_v4",-.9,-1.0,0),("RuinElite_v4",-.9,2.8,0),("ResonanceFauna_v4",2.55,-1.5,0),
        ("SurveyDefenseDrone_v4",2.75,2.40,.60),("ResonanceNest_v4",-.65,6.10,0),
        ("CollapsedOreVein_v4",3.6,5.07,0),("ScorchedSupplyCache_v4",4.45,5.98,0))]
    studio("Encounter quarter view",roster,(9,-12,10),(0,2.2,1.55),13.0,review/"Encounter_Roster.png")
    studio("Guardian front",[(boss,(0,0,0))],(11,0,2.15),(0,0,2.02),6.35,review/"Guardian_Front.png")
    studio("Guardian side",[(boss,(0,0,0))],(0,-11,2.2),(0,0,2.02),6.35,review/"Guardian_Side.png")
    rig.animation_data.action=actions["Guardian_Charge_Tell"]
    rig.animation_data.action_slot=actions["Guardian_Charge_Tell"].slots[0]
    show=studio("Charge warning | 1 second",[(boss,(0,0,0))],(8,-10,9),(3,0,1.36),10.4,
                review/"Guardian_Charge_Warning.png",warning=True)
    for screen in bpy.data.screens:
        for area in screen.areas:
            if area.type=="VIEW_3D":
                area.spaces.active.region_3d.view_perspective="CAMERA"
                area.spaces.active.overlay.show_overlays=False
    bpy.context.window.scene=show
    bpy.ops.file.pack_all()
    bpy.context.preferences.filepaths.save_version=0
    bpy.ops.wm.save_as_mainfile(filepath=str(ROOT/"Source/Encounter_V4.blend"),compress=True)
    contract=dict(schema="erma.encounters.v4",requests=["7.9","7.10"],units="m",forward="+X",up="+Z",
                  baked_rate_hz=60,interrupt_blend_s=.14,root_motion="fixed",
                  actors_own_transform=True,gameplay_events_from_engine=True,
                  resume="idle/recovery before starting a fresh tell",
                  timing_lock_s={"Guardian_Charge_Tell":1,"Guardian_Energy_Tell":2,"Guardian_Absorb_Loop":4},
                  charge_combo={"boss":3,"elite":1,"warning_required_every_charge":True,
                                "intermediate":"blend from Charge_Loop into next Charge_Tell within its fixed warning clock",
                                "final":"Charge_Loop > Charge_End"},
                  assets=records)
    (ROOT/"Documentation/encounter_v4.json").write_text(json.dumps(contract,indent=2)+"\n",encoding="utf-8")


if __name__=="__main__":
    main()
