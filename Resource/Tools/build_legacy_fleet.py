"""Rebuild the legacy fleet in Blender while retaining v3 rig and slot identities."""

from collections import defaultdict
import json
from math import dist
from pathlib import Path
import sys

import bpy
from mathutils import Vector

sys.path.insert(0,str(Path(__file__).resolve().parent))
from build_legacy_prototypes import (PALETTE, ROOT, TIERS, Form, budget, emit, images_for_blender,
    import_model, layer, make_materials, objects, read_glb, remove_objects, skin_summary, solid_weight, tag)
from prototype_fleet_forms import (Bounds, drive, glazing, ground_pod, hull, induction, nose,
    shaped_panel, skid, wing)

OUTPUT=ROOT/"Export/FleetV4"
SOURCE=ROOT/"Source/Prototypes"
PREVIEW=ROOT/"Preview/Prototypes"
FAMILIES={
    "Vehicles":("Shuttle","Hauler","Patrol","JetBike"),
    "Aircraft":("Kite_Courier","Manta_AirTaxi","Mule_Skycrane","Warden_Survey"),
}
LIVERIES={
    "Shuttle":(.63,.76,.72), "Hauler":(.79,.52,.245), "Patrol":(.26,.43,.50), "JetBike":(.56,.69,.60),
    "Kite_Courier":(.65,.74,.70), "Manta_AirTaxi":(.76,.75,.58), "Mule_Skycrane":(.84,.49,.20),
    "Warden_Survey":(.42,.58,.66),
}
PALETTE.update({f"fleet_{key}":(color,.40,.42,"Pilot_PaintedAlloy",0) for key,color in LIVERIES.items()})
PALETTE["signal_blue"]=((.125,.43,1),.25,.12,None,1.0)


def donor_parts(added,prefix):
    parts={}
    for obj in added:
        if obj.type=="MESH" and obj.get("asset_id","").startswith(prefix):
            parts[obj["asset_id"].removeprefix(prefix)]=obj
    return parts


def box(obj):
    positions=[obj.matrix_world@vert.co for vert in obj.data.vertices]
    return Bounds(*(tuple(op(p[i] for p in positions) for i in range(3)) for op in (min,max)))


def dominant(obj):
    weights=defaultdict(float)
    for vertex in obj.data.vertices:
        for group in vertex.groups:
            weights[obj.vertex_groups[group.group].name]+=group.weight
    return max(weights,key=weights.get)


def changed(b, axis, lower=None, upper=None):
    lo,hi=list(b.low),list(b.high)
    if lower is not None:
        lo[axis]=lower
    if upper is not None:
        hi[axis]=upper
    return Bounds(tuple(lo),tuple(hi))


def design(style,bounds,tier,members):
    g=Form()
    paint=f"fleet_{style}"
    body=bounds.get("PressureHull") or bounds["Chassis"]
    for role,b in bounds.items():
        g.section=role
        side=1 if role.endswith("_L") else -1
        if role.endswith("_Glazing") or role=="Payload_CoilTurret":
            continue
        if role in {"Chassis","PressureHull"}:
            hull(g,b,style,tier,paint)
        elif role.startswith("Nose_"):
            nose(g,b,body,style,tier,paint,role.endswith("Utility"))
        elif role.startswith("Canopy_"):
            # Move the lower return into the belt where the legacy glass floated.
            lower=b.low[2]-(.11 if role.startswith("Canopy") and role.endswith(("Windscreen","RallyScreen"))
                            else .16 if style=="Mule_Skycrane" else .10)
            if style=="Shuttle":
                payload=next(bounds[p] for p in bounds if p.startswith("Payload") and not p.endswith("Glazing"))
                rear=max(b.low[0],payload.high[0]+.016)
                b=changed(b,0,lower=rear)
            if style=="Manta_AirTaxi":
                b=changed(b,0,lower=min(b.low[0],bounds[next(p for p in bounds if p.startswith("Payload"))].high[0]))
            glazing(g,role,changed(b,2,lower=lower),tier,style,role.endswith(("Armored","Reinforced","RallyScreen")))
        elif role.startswith("Engine_"):
            drive(g,b,tier,paint,role.startswith("Engine_Boost"))
            x,y,z=b.point(.79,.5,.57)
            c=(x+b.size[0]*.05,y-side*b.size[1]*.62,z+b.size[2]*.15)
            g.tube((x,y,z),c,b.size[1]*.34,b.size[1]*.29,"upper_trim",8 if tier<=0 else 4)
        elif role.startswith("Pod_"):
            ground_pod(g,b,tier,paint,"Rugged" in role,side,style)
        elif role.startswith("LiftField_") or role=="Underbody_FieldCoil":
            induction(g,b,tier,paint,role=="Underbody_FieldCoil")
        elif role.startswith("Wing_"):
            fields=[bound for name,bound in bounds.items()
                    if name.startswith("LiftField_") and name[-1]==role[-1]]
            wing(g,b,tier,paint,side,style,fields)
        elif role.startswith("LandingSkid_"):
            skid(g,b,tier,side)
        elif role.startswith("TailFin_"):
            shaped_panel(g,b,tier,paint,"fin")
        elif "Seat" in role:
            if style=="JetBike":
                b=changed(b,0,lower=b.axis(0,.19),upper=b.axis(0,.94))
                b=changed(b,2,lower=body.axis(2,.94),upper=b.axis(2,.60))
                shaped_panel(g,b,tier,"cabin_textile","saddle")
            else:
                if "PressureHull" in bounds:
                    canopy=bounds[next(p for p in bounds if p.startswith("Canopy_") and not p.endswith("Glazing"))]
                    # Passenger socket stays in place. Seat backs fit inside the glazing envelope.
                    rear=max(b.low[0],canopy.axis(0,.24))
                    b=changed(b,0,lower=min(rear,b.axis(0,.48)))
                    b=changed(b,2,upper=min(b.high[2],canopy.axis(2,.50)))
                shaped_panel(g,b,tier,paint,"seat")
        elif role.startswith("OutboardBoom_"):
            shaped_panel(g,b,tier,paint,"beam")
        elif role.startswith("Rail_"):
            b=changed(b,0,lower=b.axis(0,.08),upper=b.axis(0,.91))
            b=changed(b,1,lower=b.low[1]-.033,upper=b.high[1]+.033)
            shaped_panel(g,b,tier,"upper_trim","beam")
        elif role.startswith("Footrest_"):
            shaped_panel(g,b,tier,"nozzle_steel")
        elif role.startswith("Service"):
            if style=="Patrol":
                b=changed(b,2,lower=body.axis(2,.79),upper=body.axis(2,.92))
            elif style=="JetBike":
                payload=bounds[next(p for p in bounds if p.startswith("Payload"))]
                b=changed(b,2,lower=payload.axis(2,.90),upper=payload.axis(2,1.02))
            elif style in ("Shuttle","Hauler"):
                b=changed(b,0,upper=b.axis(0,1.47))
                b=changed(b,2,upper=b.axis(2,.80) if style=="Shuttle" else b.axis(2,.95))
            shaped_panel(g,b,tier,"deck_paint","hatch")
        elif role=="Payload_Passenger":
            # Lower body, upper cabin and glass are sealed as one profile.
            waist=b.axis(2,.44)
            shaped_panel(g,changed(b,2,upper=waist+.052),tier,paint,"cargo")
            glazing(g,role,changed(b,2,lower=waist),tier,style,rear=True)
        elif style=="Manta_AirTaxi" and role.startswith("Payload_"):
            # Same cargo joint also carries the rear passenger cabin.
            waist=max(b.low[2]+.15,min(body.high[2]-.18,b.axis(2,.42)))
            cabin=changed(b,2,upper=waist)
            shaped_panel(g,cabin,tier,paint)
            glazing(g,role,changed(b,2,lower=waist-.04),tier,style,
                    armored=role.endswith("Alternate"),rear=True)
            # Existing payload is a single module.
            g.sections[role].extend(g.sections.pop(role+"_Glazing"))
        elif role=="Payload_Lightbar":
            shaped_panel(g,b.sub((.07,.94),(0,1),(0,.58)),tier,"upper_trim")
            for i in (0,1):
                shaped_panel(g,b.sub((.12+i*.43,.42+i*.43),(.09,.91),(.42,1)),tier,
                             "rear_lens" if i else "signal_blue")
            # A low bridge reaches the narrower crown and keeps the bar mounted.
            g.block(*b.point(.52,.5,-.45),b.size[0]*.72,b.size[1]*.65,b.size[2]*2.1,"upper_trim")
        elif style=="Warden_Survey" and role.startswith("Payload_"):
            shaped_panel(g,b,tier,paint,"sensor")
            a=b.point(.51,.5,.80)
            c=(a[0]-.13,a[1],max(a[2]+.09,body.axis(2,.46)))
            g.tube(a,c,b.size[1]*.19,b.size[1]*.25,"upper_trim",8 if tier<=0 else 5)
        elif role.startswith("Payload_"):
            shaped_panel(g,b,tier,paint,"cargo")
        else:
            raise ValueError(role)
    assert not g.sections.keys()-members.keys()
    return g


def transfer_turret(donor,rig,group,mats,tier):
    # Articulation spans multiple joints. Preserve per-vertex weights on this assembly.
    obj=donor.copy()
    obj.data=donor.data.copy()
    group.objects.link(obj)
    obj.parent=rig
    for mod in obj.modifiers:
        if mod.type=="ARMATURE":
            mod.object=rig
    for index,mat in enumerate(donor.data.materials):
        name=mat.name.lower()
        obj.data.materials[index]=mats["lift_lens" if "glow" in name or "emiss" in name
                                       else "nozzle_steel" if "metal" in name else "fleet_Patrol"]
    if tier>=2:
        from build_field_medic_mixamo import budget_part
        budget_part(obj,142)
    return obj


def author_variant(asset,prefix,variant,tier,group,mats,donors,bounds,rig,cache):
    geometry=design(asset,bounds,tier,donors)
    result=[]
    generated=objects(geometry,group,mats)
    if "Payload_CoilTurret" in donors:
        turret=transfer_turret(donors["Payload_CoilTurret"],rig,group,mats,tier)
        turret["asset_id"]="Payload_CoilTurret"
        generated.append(turret)
    for obj in generated:
        role=obj["asset_id"]
        donor=donors[role]
        if role!="Payload_CoilTurret":
            skin=dominant(donor)
            obj.data.set_sharp_from_angle(angle=.57)
            for p in obj.data.polygons:
                p.use_smooth=True
            solid_weight(obj,rig,skin)
        for key in ("slot","family","attachment_slot","units","forward"):
            if key in donor:
                obj[key]=donor[key]
        tag(obj,asset,role)
        obj["asset_id"]=prefix+role
        obj.name=prefix+role
        obj["design_revision"]="coupe_surface_v4"
        reused=cache.get(role)
        if reused and variant and role not in {"Rail_L","Rail_R","Wing_L","Wing_R"}:
            old_mesh=obj.data
            obj.data=reused
            bpy.data.meshes.remove(old_mesh)
        else:
            cache[role]=obj.data
        result.append(obj)
    assert {o["part_role"] for o in result}==donors.keys()
    return result


def stage(scene,asset,parts):
    world=bpy.data.worlds.new(asset+" studio")
    world.use_nodes=True
    world.node_tree.nodes["Background"].inputs[0].default_value=(.36,.45,.55,1)
    world.node_tree.nodes["Background"].inputs[1].default_value=.55
    scene.world=world
    positions=[obj.matrix_world@v.co for obj in parts for v in obj.data.vertices]
    z_bottom=min(p.z for p in positions)
    span=max(max(p[i] for p in positions)-min(p[i] for p in positions) for i in (0,1))
    focus=Vector((0,0,(z_bottom+max(p.z for p in positions))*.49))
    view=Vector((1.23,-1.69,.98 if asset in FAMILIES["Vehicles"] else 1.49))
    studio=layer(scene.collection,"Studio")
    stage_mat=bpy.data.materials.new("Studio floor")
    stage_mat.diffuse_color=(.105,.133,.152,1)
    floor=bpy.data.meshes.new("Ground")
    z=(0 if asset in FAMILIES["Vehicles"] else z_bottom)-.02
    floor.from_pydata([(-45,-45,z),(45,-45,z),(45,45,z),(-45,45,z)],[],[(0,1,2,3)])
    floor.materials.append(stage_mat)
    obj=bpy.data.objects.new("Ground",floor)
    studio.objects.link(obj)
    obj.hide_set(True)
    camera_data=bpy.data.cameras.new(asset)
    camera=bpy.data.objects.new("Review camera",camera_data)
    studio.objects.link(camera)
    camera.location=focus+view*span
    camera.rotation_euler=(focus-camera.location).to_track_quat("-Z","Y").to_euler()
    camera_data.type="ORTHO"
    camera_data.ortho_scale=span*(1.18 if asset in FAMILIES["Vehicles"] else 1.42)
    scene.camera=camera
    for name,xyz,power,color in (
        ("Key",(.46,-.70,1.1),19,(1,.91,.80)),("Fill",(-.7,-.12,.85),12,(.68,.82,1)),
        ("Rim",(-.36,.81,1),25,(.94,.97,1)),
    ):
        data=bpy.data.lights.new(name,"AREA")
        data.energy,data.size,data.color=power*span**2,span*.82,color
        light=bpy.data.objects.new(name,data)
        studio.objects.link(light)
        light.location=focus+Vector(xyz)*span
        light.rotation_euler=(focus-light.location).to_track_quat("-Z","Y").to_euler()
    scene.render.engine="CYCLES"
    scene.cycles.samples=18
    scene.cycles.use_denoising=True
    scene.render.resolution_x=980
    scene.render.resolution_y=720
    for screen in bpy.data.screens:
        for area in screen.areas:
            if area.type=="VIEW_3D":
                space=area.spaces.active
                space.region_3d.view_location=focus
                space.region_3d.view_rotation=camera.rotation_euler.to_quaternion()
                space.region_3d.view_distance=span*1.7
                space.shading.color_type="MATERIAL"
    return obj


def build(asset,family,scene,mats,folder):
    prefix=("Vehicle_" if family=="Vehicles" else "Aircraft_")+asset+"_"
    donor_dir=ROOT/"Export"/family
    variants=("Standard","Variant")
    originals=[donor_dir/(asset+("_Variant" if v else "")+".glb") for v in range(2)]
    rig,original=import_model(originals[0])
    alt,alternate=import_model(originals[1])
    bpy.context.view_layer.update()
    donor_set=[donor_parts(added,prefix) for added in (original,alternate)]
    table=[{key:box(obj) for key,obj in members.items()} for members in donor_set]
    reference=skin_summary(*read_glb(originals[0]))
    variant_ref=skin_summary(*read_glb(originals[1]))
    assert reference==variant_ref
    limits=(12000,5500,2000,2000) if family=="Vehicles" else (20000,9000,3000,3000)
    rig.animation_data_clear()
    rig.data.pose_position="REST"
    scene.unit_settings.system="METRIC"
    result={}
    for tier,name in enumerate(("Editable design",*TIERS),-1):
        cache={}
        group=layer(scene.collection,name)
        for index,variant in enumerate(variants):
            subgroup=layer(group,variant)
            parts=author_variant(asset,prefix,index,tier,subgroup,mats,donor_set[index],table[index],rig,cache)
            bpy.context.view_layer.update()
            if tier==0 and index==0:
                primary=parts
            if tier>=0:
                file=folder/(asset+("_Variant" if index else "")+"_"+name+".glb")
                counts,error=emit(file,parts,rig,reference)
                budgets={}
                for o in parts:
                    bd=box(o)
                    role=o["part_role"]
                    budgets[role]=budget(asset,role,tier,dist(bd.low,bd.high))
                    assert 0<counts[role]<=budgets[role],(asset,name,variant,role,counts[role],budgets[role])
                total=sum(counts.values())
                assert total<=limits[tier],(asset,name,total,limits[tier])
                result.setdefault(variant,{})[name]=dict(file=file.relative_to(ROOT).as_posix(),
                        triangles=total,assembly_cap=limits[tier],inverse_bind_delta=error,
                        part_triangles=counts,part_caps=budgets)
                print("FLEET",asset,variant,name,total,flush=True)
            if index:
                subgroup.hide_render=subgroup.hide_viewport=True
        if tier!=0:
            group.hide_render=group.hide_viewport=True
    remove_objects((original|alternate)-{rig})
    rig.select_set(False)
    bpy.context.view_layer.update()
    return primary,dict(skeleton_count=len(reference),motion_source=[p.relative_to(ROOT).as_posix() for p in originals],
                        variants=result)


def main(family):
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.context.preferences.filepaths.save_version=0
    temp=ROOT.parent/"build/fleet-previews"
    for d in (OUTPUT,SOURCE,PREVIEW,temp):
        d.mkdir(parents=True,exist_ok=True)
    mats=make_materials()
    glass=mats["glazing"].node_tree.nodes["Principled BSDF"]
    glass.inputs["Alpha"].default_value=.79
    glass.inputs["Transmission Weight"].default_value=.17
    glass.inputs["IOR"].default_value=1.46
    scenes=[]
    specs={}
    for i,asset in enumerate(FAMILIES[family]):
        scene=bpy.data.scenes.new(asset) if i else bpy.context.scene
        scene.name=asset
        bpy.context.window.scene=scene
        folder=OUTPUT/asset
        folder.mkdir(exist_ok=True)
        parts,specs[asset]=build(asset,family,scene,mats,folder)
        ground=stage(scene,asset,parts)
        scenes.append((scene,ground))
    images_for_blender({key:mat for key,mat in mats.items() if mat.users})
    for scene,ground in scenes:
        bpy.context.window.scene=scene
        path=temp/(scene.name+".png")
        scene.render.filepath=str(path)
        ground.hide_set(False)
        bpy.ops.render.render(write_still=True)
        ground.hide_set(True)
        scene.render.filepath="//"
    bpy.context.window.scene=scenes[0][0]
    bpy.ops.file.pack_all()
    filename=SOURCE/(family+"_Coupe_Design_V4.blend")
    bpy.ops.wm.save_as_mainfile(filepath=str(filename),compress=True)
    for asset,spec in specs.items():
        spec.update(asset=asset,source=filename.relative_to(ROOT).as_posix(),scene=asset,units="metres; GLB Y-up")
        (OUTPUT/asset/"assembly.json").write_text(json.dumps(spec,indent=2)+"\n",encoding="utf-8")


if __name__=="__main__":
    main(sys.argv[-1])
