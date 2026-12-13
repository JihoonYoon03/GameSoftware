"""Publish Ria-derived character improvements on the original HUMAN_7H rigs."""

from dataclasses import replace
import json
from math import copysign, exp
from pathlib import Path
import sys

import bmesh
import bpy
from mathutils import Vector
from mathutils.bvhtree import BVHTree

sys.path.insert(0,str(Path(__file__).resolve().parent))
from build_legacy_fleet import box, dominant
from build_legacy_prototypes import (Form, HUMAN, MASTER, PALETTE, ROOT, SOURCE, TIERS,
    budget, coverall, emit, hair, images_for_blender, import_model, layer,
    make_materials, objects, pose, preview_snapshot, ramp, read_glb, suit_hardware,
    remove_objects, skin_summary, skinned, solid_weight, studio, tag)
from legacy_character_equipment import build_accessory, category, helmet, pauldron, project_equipment
from legacy_character_looks import LOOKS, hair_style
from prototype_fleet_forms import Bounds
from roster_face_layout import FACES, face_atlas
from roster_head_forms import COLLAR_CENTER_Y, COLLAR_HEIGHT, COLLAR_RADII, fit_neck_to_collar, head_mesh
from roster_texture_layout import fabric_uv, surface_uv, uniform_map
from roster_wearable_forms import boots, gloves
from roster_coats import COATS, layered_coat
from roster_gender_fits import ENGINEER, GENDER_FITS, original_fit
from ria_equipment_layout import map_equipment
from build_field_medic_mixamo import budget_part

OUT=ROOT/"Export/CharacterRosterV4"
HAIR_LOOK="hair_roster"
PROFILE_MAP={
    "Hips":"pelvis","Spine":"spine","Spine1":"spine","Spine2":"chest","Neck":"neck","Head":"head",
}
for prefix,side in (("Left",".L"),("Right",".R")):
    for a,b in (("Shoulder","clavicle"),("Arm","upper_arm"),("ForeArm","forearm"),
                ("Hand","hand"),("UpLeg","thigh"),("Leg","shin"),("Foot","foot"),("ToeBase","foot")):
        PROFILE_MAP[prefix+a]=b+side
PALETTE.update({
    "roster_gloves":((1,1,1),.79,0,"Roster_Surfaces",0),
    "roster_footwear":((1,1,1),.69,0,"Roster_Footwear",0),
    "roster_groom_proxy":((.80,.71,.60),.69,0,"Roster_Surfaces",0),
    "gear_shell":((.34,.42,.46),.50,.28,None,0),
    "gear_alloy":((.43,.53,.54),.46,.54,None,0),
    "gear_dark":((.07,.11,.12),.76,.07,None,0),
    "gear_meter":((.18,.55,.66),.40,.13,None,.30),
    "gear_fabric":((.24,.33,.33),.88,0,None,0),
    "gear_visor":((.72,.88,.94),.23,.37,"Roster_Surfaces",0),
    "visor_pilot":((.84,.94,.97),.20,.10,"Roster_Surfaces",0),
    "visor_heavy":((.58,.79,.84),.21,.16,"Roster_Surfaces",0),
    "visor_research":((.80,.93,.90),.19,.12,"Roster_Surfaces",0),
})
VISORS={"NPC_Pilot":("visor_pilot",.36),"NPC_HeavyCombat":("visor_heavy",.48),
        "NPC_Researcher":("visor_research",.40)}
ALTERNATE_HAIR={"NPC_Civilian":"curls","NPC_Researcher":"bob"}
SELECTABLE_HAIR={"Buzz":"crop","SidePart":"swept","Curls":"curls","Bob":"bob",
                 "Ponytail":"ponytail","Bun":"knot"}
HELMET_TINTS={"NPC_HeavyCombat":(.56,.64,.55),"NPC_Miner":(1,.69,.20),"NPC_Pilot":(.86,.96,1)}
for style in FACES:
    PALETTE["portrait_"+style]=((1,1,1),.70,0,face_atlas(style)[0],0)
for asset,look in LOOKS.items():
    PALETTE["uniform_"+asset]=((1,1,1),.79,0,uniform_map(asset),0)
    if asset in COATS:
        shade=(.93,1,.97) if asset=="Mara_Medic" else (.88,.90,.80)
        PALETTE["overcoat_"+asset]=(shade,.76,0,"Roster_Overcoats",0)
    PALETTE["equipment_"+asset]=(look.hardware,.62,0,"Roster_Equipment",.76)
    PALETTE[HAIR_LOOK+"_"+asset]=(look.hair_tint,.67,0,"Ria_HairRibbon",0)
    glove_tint={
        "Mara_Medic":(.84,1,.95),"NPC_HeavyCombat":(.65,.76,.68),"NPC_Pilot":(.68,.81,.96),
        "NPC_Civilian":(.94,.80,.61),"NPC_Miner":(.90,.79,.58),
    }.get(asset,(.81,.89,.88))
    PALETTE["glove_"+asset]=(glove_tint,.79,0,"Roster_Surfaces",0)
    if asset in HELMET_TINTS:
        PALETTE["helmet_"+asset]=(HELMET_TINTS[asset],.44,0,"Roster_Equipment",0)

PALETTE.update({
    "glove_Ria_Engineer":((.78,.84,.79),.79,0,"Roster_Surfaces",0),
    "hair_roster_Ria_Engineer":((1,1,1),.67,0,"Ria_HairRibbon",0),
    "sole":((.10,.13,.14),.88,0,"Rubber",0),
})


def map_uniform(obj,mats,asset):
    for loop in obj.data.uv_layers.active.data:
        loop.uv=fabric_uv(asset,*loop.uv)
    obj.data.materials[0]=mats["uniform_"+asset]


def swap_face_style(head,material,style):
    """Switch the portrait atlas tile while preserving the fitted head and rig."""
    _,previous=face_atlas(head["face_style"])
    _,tile=face_atlas(style)
    delta=((tile%2-previous%2)/2,(tile//2-previous//2)/2)
    for loop in head.data.uv_layers.active.data:
        u,v=loop.uv
        loop.uv=(u+delta[0],v+delta[1])
    head.data.materials[0]=material
    head["face_style"]=style


class Fitting:
    """Transport the sculpted T-pose sleeve sections onto the 7H A-pose."""

    def __init__(self,rig,look,asset,form):
        self.look=look
        self.asset=asset
        self.masculine=form.family=="masculine"
        self.arms={}
        for sign,side in ((1,".L"),(-1,".R")):
            root=Vector((copysign(.178+(look.chest-1)*.113,sign),.005,1.427))
            elbow=rig.data.bones["forearm"+side].head_local.copy()
            wrist=rig.data.bones["hand"+side].head_local.copy()
            direction=Vector((sign,0,0))
            upper=direction.rotation_difference((elbow-root).normalized())
            lower=direction.rotation_difference((wrist-elbow).normalized())
            self.arms[sign]=root,elbow,wrist,upper,lower

    def point(self,p,role):
        x,y,z=p
        r=abs(x)
        side=1 if x>=0 else -1
        look=self.look
        if role=="head_neck":
            return p
        if role=="hair":
            return Vector((x,y+.020,z))
        if role=="work_trousers" or role.startswith("boot."):
            leg_depth=1+(look.limb-1)*.78
            core=ramp(.55,.99,z)
            center=.105+.009*(1-core)
            scalar=look.limb+(look.hips-look.limb)*core
            if role=="work_trousers":
                width={"NPC_Civilian":.077,"NPC_Pilot":-.083,"NPC_Miner":.098,
                       "NPC_HeavyCombat":.076,"Kain_Guard":.062,"Mara_Medic":.020,
                       "Player_Explorer":.066,"NPC_Researcher":.048}.get(self.asset,0)
                scalar+=width*exp(-((z-(.66 if self.asset in ("NPC_Miner","Player_Explorer") else .51))/.24)**2)
            target=.115+(look.hips-1)*.066*core
            xx=side*(target+(r-center)*scalar)
            xx=x*look.hips if r<.034 and z>.71 else xx
            yy=y*leg_depth+.006
            if role.startswith("boot."):
                yy+=.003*(1-ramp(-.107,-.035,y))
            return Vector((xx,yy,z))
        body=Vector((x*(look.hips+(look.chest-look.hips)*ramp(1.03,1.42,z)),
                     y*look.depth+.020,z))
        if self.masculine and role=="work_jacket":
            breast=ramp(1.194,1.272,z)*(1-ramp(1.333,1.421,z))
            torso=1-ramp(.148,.212,r)
            body.y+=.029*breast*torso*(1-ramp(-.112,-.041,y))
            body.x+=side*.017*(1-ramp(1.058,1.263,z))*ramp(.024,.130,r)
        hem=look.hem*(1-ramp(1.027,1.176,z))*(1-ramp(.185,.257,r))
        if role=="work_jacket":
            front_opening=.55+.45*ramp(.025,.10,r) if y<0 else 1
            body.z-=hem*front_opening
            fit_bias={"NPC_Civilian":.015,"Mara_Medic":.009,"NPC_Researcher":.018,
                      "NPC_Pilot":-.011,"NPC_Miner":.012}.get(self.asset,0)
            body.x+=side*fit_bias*ramp(.062,.150,r)*(1-ramp(.22,.30,r))*(1-ramp(1.10,1.32,z))
        arm_mix=ramp(.145,.276,r)*max(ramp(1.304,1.380,z),ramp(.280,.465,r))
        if not arm_mix:
            return body
        root,elbow,wrist,upper,lower=self.arms[side]
        if r<=.4445:
            center=root.lerp(elbow,(r-.1611)/(.4445-.1611))
            cross_section=upper.slerp(lower,ramp(.393,.480,r))
        else:
            center=elbow.lerp(wrist,(r-.4445)/(.708-.4445))
            cross_section=upper.slerp(lower,ramp(.393,.480,r))
        offset=Vector((0,(y+.014)*look.limb,(z-1.419)*look.limb))
        return body.lerp(center+cross_section@offset,arm_mix)


def bind_fitted(obj,rig,fit,role):
    bone_names=[PROFILE_MAP.get(v.name.removeprefix("mixamorig:")) for v in obj.vertex_groups]
    records=[]
    for v in obj.data.vertices:
        weights={}
        for a in v.groups:
            name=bone_names[a.group]
            if name and a.weight>.0009:
                weights[name]=weights.get(name,0)+a.weight
        start=v.co.copy()
        v.co=fit.point(start,role)
        if role=="hair" and fit.look.hairstyle=="long" and start.z<1.55:
            descent=ramp(1.55,1.30,start.z)
            weights={"head":1-.94*descent,"neck":.28*descent,"chest":.66*descent}
        if role=="work_jacket" and fit.look.hem>.065 and v.co.z<1.005:
            f=.82*(1-ramp(.84,1.005,v.co.z))*ramp(.034,.106,abs(v.co.x))
            weights={name:w*(1-f) for name,w in weights.items()}
            leg="thigh."+("L" if v.co.x>0 else "R")
            weights[leg]=weights.get(leg,0)+f
        records.append(weights)
    for g in list(obj.vertex_groups):
        if not g.name.startswith("Hair section |"):
            obj.vertex_groups.remove(g)
    groups={}
    for index,weights in enumerate(records):
        total=sum(weights.values())
        assert total>0,(role,index)
        for name,w in weights.items():
            if name not in groups:
                groups[name]=obj.vertex_groups.new(name=name)
            groups[name].add([index],w/total,"REPLACE")
    obj.parent=rig
    obj.matrix_parent_inverse=rig.matrix_world.inverted()
    for mod in obj.modifiers:
        if mod.type=="ARMATURE":
            mod.object=rig
    obj.data.update()


def clear_hem(jacket,trousers):
    target=support_surface(trousers)
    for vertex in jacket.data.vertices:
        p=vertex.co
        if p.z>1.078:
            continue
        center=Vector((0,.014,p.z))
        axis=(p-center).normalized()
        hit,_,_,_=target.ray_cast(center+axis*.35,-axis,.36)
        if hit is not None:
            overlap=(hit-p).dot(axis)+.022
            p+=axis*min(.071,max(0,overlap))
        if p.z<1.022:
            p+=axis*.007*(1-ramp(.947,1.022,p.z))
    jacket.data.update()


def tuck_trouser_cuffs(trousers,parts):
    for sign,side in ((1,"L"),(-1,"R")):
        boot=parts["boot."+side]
        upper=boot["boot_collar_m"]
        shell=support_surface(boot)
        shin=trousers.vertex_groups["shin."+side]
        foot=trousers.vertex_groups["foot."+side]
        for vertex in trousers.data.vertices:
            point=vertex.co
            if sign*point.x<0 or point.z>upper+.059:
                continue
            center=Vector((sign*.115,.012,point.z))
            level=point.z
            direction=(point-center).normalized()
            # Project from the edge of the shaft toward the pad that lies inside it.
            center.z=min(level,upper-.025)
            hit,_,_,_=shell.ray_cast(center+direction*.17,-direction,.17)
            if hit is None:
                continue
            inside=(hit-center).dot(direction)-.016
            amount=max(0,(point-center).dot(direction)-inside)
            point-=direction*amount*(1-ramp(upper-.012,upper+.059,level))
            if level<=upper:
                weight=.94*ramp(.108,.237,level)
                for index in [group.group for group in vertex.groups]:
                    trousers.vertex_groups[index].remove([vertex.index])
                shin.add([vertex.index],weight,"REPLACE")
                foot.add([vertex.index],1-weight,"REPLACE")
    trousers.data.update()


def engineer_boots(group,source_rig,mats,tier):
    form=suit_hardware(tier)
    form.sections={key:faces for key,faces in form.sections.items() if key.startswith("boot.")}
    for obj in objects(form,group,mats):
        role=obj["asset_id"]
        prefix="mixamorig:"+ ("Left" if role.endswith("L") else "Right")
        foot,leg=[obj.vertex_groups.new(name=prefix+bone) for bone in ("Foot","Leg")]
        for vertex in obj.data.vertices:
            blend=ramp(.104,.241,vertex.co.z)*.96
            foot.add([vertex.index],1-blend,"REPLACE")
            if blend:
                leg.add([vertex.index],blend,"REPLACE")
        skinned(obj,source_rig)
        if tier>=0:
            budget_part(obj,(378,192,114,76)[tier])
        obj["boot_collar_m"]=.258
        obj.data.set_sharp_from_angle(angle=.67)
        for face in obj.data.polygons:
            face.use_smooth=True
        yield role,obj


def roster_groom(scalp,group,mats,tier,look):
    return hair(scalp,group,mats,tier,neck_reduction=look.neck,
                scalp_clearance=.008,ribbon_width=1.08,**hair_style(look.hairstyle))


def line_collar(jacket):
    mesh=bmesh.new()
    mesh.from_mesh(jacket.data)
    uv=mesh.loops.layers.uv.active
    deform=mesh.verts.layers.deform.verify()
    neck=jacket.vertex_groups["neck"].index
    rim=[edge.link_loops[0] for edge in mesh.edges if edge.is_boundary and
         all(v.co.z>1.508 and abs(v.co.x)<.100 for v in edge.verts)]
    assert len(rim)>=6,jacket.name
    lining={}
    for loop in rim:
        for outer in (loop.vert,loop.link_loop_next.vert):
            if outer in lining:
                continue
            direction=Vector((outer.co.x,outer.co.y-COLLAR_CENTER_Y)).normalized()
            inside=mesh.verts.new((direction.x*COLLAR_RADII[0],
                                   COLLAR_CENTER_Y+direction.y*COLLAR_RADII[1],COLLAR_HEIGHT))
            inside[deform][neck]=1
            lining[outer]=inside
        next_loop=loop.link_loop_next
        a,b=loop.vert,next_loop.vert
        panel=mesh.faces.new((b,a,lining[a],lining[b]))
        panel.material_index=loop.face.material_index
        panel.smooth=True
        left,right=loop[uv].uv.copy(),next_loop[uv].uv.copy()
        interior=sum((edge[uv].uv for edge in loop.face.loops),Vector((0,0)))/len(loop.face.loops)
        chart={b:right,a:left,lining[a]:left.lerp(interior,.32),lining[b]:right.lerp(interior,.32)}
        for target in panel.loops:
            target[uv].uv=chart[target.vert]
    mesh.normal_update()
    mesh.to_mesh(jacket.data)
    mesh.free()
    jacket.data.update()


def body_parts(asset,profile,source_body,source_rig,rig,scalp,group,mats,tier,alternate=None):
    look=profile.look
    fit=Fitting(rig,replace(look,hem=.005) if asset in COATS else look,asset,profile.head)
    jacket=coverall(source_body,group,source_rig,mats,tier,True,collar_reserve=24 if tier>=2 else 0)
    trousers=coverall(source_body,group,source_rig,mats,tier,False)
    if asset!=ENGINEER:
        map_uniform(jacket,mats,asset)
        map_uniform(trousers,mats,asset)
    face_style=profile.face
    face=head_mesh(group,profile.head,tier,look.neck,mats["portrait_"+face_style],face_style,source_rig)
    parts={"head_neck":face,"work_jacket":jacket,"work_trousers":trousers}
    for sign,side in ((-1,"R"),(1,"L")):
        hand=gloves(group,source_rig,mats,tier,sign)
        hand.data.materials[0]=mats["glove_"+asset]
        parts["hand."+side]=hand
    parts.update(engineer_boots(group,source_rig,mats,tier) if asset==ENGINEER else
                 boots(asset,group,source_rig,mats,tier))
    if look.hairstyle!="helmet":
        groom=roster_groom(scalp,group,mats,tier,look)
        if tier<3:
            groom.data.materials[0]=mats[HAIR_LOOK+"_"+asset]
        else:
            groom.data.materials[0]=mats["roster_groom_proxy"]
            for loop in groom.data.uv_layers.active.data:
                loop.uv=surface_uv("groom_shadow",*loop.uv)
        parts["hair"]=solid_weight(groom,source_rig,"mixamorig:Head")
    for role,obj in parts.items():
        bind_fitted(obj,rig,fit,role)
    line_collar(jacket)
    fit_neck_to_collar(face)
    tuck_trouser_cuffs(trousers,parts)
    if asset in COATS:
        if alternate is not None:
            for role in ("work_jacket","work_trousers"):
                spare=parts[role].copy()
                spare.data=parts[role].data.copy()
                alternate.objects.link(spare)
                tag(spare,asset,"alternate_"+role)
        parts["outer_coat"]=layered_coat(asset,jacket,trousers,group,mats,tier)
        trousers["wear_order"]=0
    else:
        clear_hem(jacket,trousers)
    for role,obj in parts.items():
        tag(obj,asset,role)
    return parts


def revision_bounds(asset,role,b):
    if "Hardhat" in role:
        return Bounds((-.136,-.151,1.697),(.136,.127,1.827))
    if "Helmet" in role:
        if asset=="NPC_HeavyCombat":
            return Bounds((-.132,-.167,1.539),(.132,.112,1.793))
        return Bounds((-.106,-.153,1.531),(.106,.104,1.790))
    if "Respirator" in role:
        return Bounds((-.101,-.232,1.192),(.101,-.141,1.304))
    if "CartridgeRack" in role:
        return Bounds((.027,-.178,1.254),(.139,-.126,1.335))
    if "Work_Lamp" in role:
        x=b.axis(0,.50)
        return Bounds((x-.043,-.115,1.389),(x+.043,-.053,1.465))
    if asset=="Kain_Guard" and "Reactor" in role:
        return Bounds((-.112,.098,1.174),(.112,.239,1.420))
    if "Tactical" in role and "Shoulder" in role:
        x,y,z=b.point(.50,.50,.50)
        dx,dy,dz=b.size
        x*=.93
        return Bounds((x-dx*.41,y-dy*.42,z-dz*.27),(x+dx*.41,y+dy*.42,z+dz*.30))
    if "Navigation_Console" in role:
        return Bounds((-.079,-.208,1.285),(.079,-.139,1.379))
    if "SampleRack" in role:
        return Bounds((-.130,.109,1.124),(.130,.322,1.472))
    if "Research_Visor" in role:
        return Bounds((-.105,-.167,1.640),(.105,.010,1.694))
    if category(role)=="pack":
        return Bounds((b.low[0],min(b.low[1],.105),b.low[2]),b.high)
    return b


def support_surface(obj):
    return BVHTree.FromPolygons([v.co for v in obj.data.vertices],
                               [tuple(p.vertices) for p in obj.data.polygons])


def mounted_bounds(asset,role,b,bone,rig,cloth,trousers):
    """Place each equipment back against its actual rest-pose support surface."""
    kind=category(role)
    center=Vector(b.point(.5,.5,.5))
    if kind in ("helmet","visor") or "Shoulder" in role:
        return b,None
    back=kind=="pack" or bone=="back_socket"
    flank=bone=="pelvis" and abs(center.x)>.105
    axis=0 if flank else 1
    side=1 if back or flank and center.x>0 else -1
    direction=Vector(tuple(side if i==axis else 0 for i in range(3)))
    if bone.startswith("forearm"):
        side_label=bone[-2:]
        p=rig.data.bones[bone].head_local.lerp(rig.data.bones["hand"+side_label].head_local,.45)
        center.x,center.z=p.x,p.z
    elif flank:
        center.y=max(-.074,min(.019,center.y))
        center.z=max(.972,min(1.035,center.z+.022))
    elif back:
        center.x*=.82
    origin=center.copy()
    origin[axis]=side*.54
    target=trousers if bone=="pelvis" else cloth
    hit,_,_,_=target.ray_cast(origin,-direction,.85)
    if hit is None:
        return b,None
    inside=b.size[axis]*.5
    # The fitted shell has a deeper contact face than the textile beneath it.
    plate=.013 if not back and bone=="chest" and asset in (
        "Player_Explorer","Kain_Guard","NPC_Miner","NPC_HeavyCombat") else 0
    center[axis]=hit[axis]+side*(inside-.007+plate)
    half=Vector(b.size)*.5
    return Bounds(tuple(center-half),tuple(center+half)),tuple(round(v,4) for v in hit)


def crest(g,asset,jacket,tier):
    """Pressure shell or armor insert follows the fitted garment under it."""
    tree=support_surface(jacket)
    size={"Player_Explorer":(.154,1.168,1.412), "Kain_Guard":(.166,1.143,1.419),
          "NPC_HeavyCombat":(.190,1.125,1.441),"NPC_Miner":(.167,1.178,1.390)}[asset]
    width,low,high=size
    paths=((.00,.77),(.12,1),(.48,1),(.83,.81),(1,.52))
    if tier>1:
        paths=(paths[0],paths[2],paths[-1])
    u_values=(-1,-.76,-.38,0,.38,.76,1) if tier<=0 else (-1,-.62,0,.62,1)
    rows=[]
    for t,w in paths:
        row=[]
        for u in u_values:
            x=u*w*width
            z=low+(high-low)*t-.029*abs(u)**1.65*t
            start=Vector((x,-.36,z))
            hit,_,_,_=tree.ray_cast(start,Vector((0,1,0)),.45)
            delta=abs(u)
            y=(hit.y if hit else -.085)-(.008+.015*(1-delta)**.64)
            row.append((x,y,z))
        rows.append(row)
    for a,b in zip(rows,rows[1:]):
        for i in range(len(a)-1):
            g.face((a[i],a[i+1],b[i+1],b[i]),"gear_shell" if 0<i<len(a)-2 else "gear_dark")
    for sign,i in ((-1,0),(1,-1)):
        for a,b in zip(rows,rows[1:]):
            r,s=a[i],b[i]
            wall=(r,s,(s[0],s[1]+.014,s[2]),(r[0],r[1]+.014,r[2]))
            g.face(wall if sign<0 else wall[::-1],"gear_dark")
    return Bounds((-width,-.25,low),(width,.0,high))


def accessories(asset,old,parts,rig,group,mats,tier):
    g=Form()
    fitted={}
    cloth=support_surface(parts.get("outer_coat",parts["work_jacket"]))
    trousers=support_surface(parts["work_trousers"])
    for role,original in old.items():
        if not role.startswith("Accessory_") or "Ablative_RibPlate" in role:
            continue
        g.section=role
        bone=dominant(original)
        b=revision_bounds(asset,role,box(original))
        b,contact=mounted_bounds(asset,role,b,bone,rig,cloth,trousers)
        if "Shoulder" in role:
            shoulder=rig.data.bones[bone].head_local
            elbow=rig.data.bones["forearm"+bone[-2:]].head_local
            pauldron(g,role,shoulder,elbow,cloth,tier)
            points=[p for face,_ in g.sections[role] for p in face]
            b=Bounds(*(tuple(op(p[i] for p in points) for i in range(3)) for op in (min,max)))
            contact=tuple(round(v,4) for v in shoulder)
        elif "Helmet" in role:
            helmet(g,role,b,tier,support_surface(parts["head_neck"]))
        else:
            build_accessory(g,role,b,tier)
        fitted[role]=(b,bone,contact)
        if role+"_Lens" in g.sections:
            fitted[role+"_Lens"]=(b,bone,None)
    if asset in ("Player_Explorer","Kain_Guard","NPC_HeavyCombat","NPC_Miner"):
        g.section="chest_shell"
        fitted[g.section]=(crest(g,asset,parts["work_jacket"],tier),"chest",None)
    for obj in objects(g,group,mats):
        key=obj["asset_id"]
        b,bone,contact=fitted[key]
        obj.data.set_sharp_from_angle(angle=.68)
        for face in obj.data.polygons:
            face.use_smooth=True
        finish=(VISORS[asset][0] if category(key)=="lens" else
                ("helmet_" if category(key)=="helmet" else "equipment_")+asset)
        project_equipment(obj,key,b,mats,finish)
        solid_weight(obj,rig,bone)
        obj["attachment_bone"]=bone
        if key.endswith("_Lens"):
            obj["frame_part"]=key.removesuffix("_Lens")
        if contact is not None:
            obj["surface_contact_m"]=contact
        if key in old:
            obj["source_slot"]=old[key]["asset_id"]
        parts[key]=tag(obj,asset,key)


def engineer_accessories(parts,rig,profile,group,mats,tier):
    form=suit_hardware(tier)
    form.sections={key:faces for key,faces in form.sections.items() if not key.startswith("boot.")}
    fit=Fitting(rig,profile.look,ENGINEER,profile.head)
    cloth=support_surface(parts["work_jacket"])
    trousers=support_surface(parts["work_trousers"])
    for obj in objects(form,group,mats):
        role=obj["asset_id"]
        bone={"forearm_scanner":"forearm.L","field_pack":"back_socket","belt_pouch":"pelvis"}[role]
        map_equipment(obj,role,mats["ria_equipment"])
        if bone=="forearm.L":
            for vertex in obj.data.vertices:
                vertex.co=fit.point(vertex.co,role)
        original=box(obj)
        mounted,contact=mounted_bounds(ENGINEER,role,original,bone,rig,cloth,trousers)
        offset=Vector(mounted.low)-Vector(original.low)
        for vertex in obj.data.vertices:
            vertex.co+=offset
        solid_weight(obj,rig,bone)
        obj["attachment_bone"]=bone
        if contact is not None:
            obj["surface_contact_m"]=contact
        parts[role]=tag(obj,ENGINEER,role)


def assemble(asset,profile,old,source_body,source_rig,rig,scalp,group,mats,tier,alternate=None):
    parts=body_parts(asset,profile,source_body,source_rig,rig,scalp,group,mats,tier,alternate)
    if asset==ENGINEER:
        engineer_accessories(parts,rig,profile,group,mats,tier)
    else:
        accessories(asset,old,parts,rig,group,mats,tier)
    return list(parts.values())


def author_alternate(scene,asset,profile,scalp,source_rig,rig,mats):
    if asset not in ALTERNATE_HAIR:
        return
    kind=ALTERNATE_HAIR[asset]
    group=layer(scene.collection,"Alternate hair | "+kind)
    look=replace(profile.look,hairstyle=kind)
    model=roster_groom(scalp,group,mats,0,look)
    model.data.materials[0]=mats[HAIR_LOOK+"_"+asset]
    solid_weight(model,source_rig,"mixamorig:Head")
    bind_fitted(model,rig,Fitting(rig,look,asset,profile.head),"hair")
    tag(model,asset,"hair_alternate_"+kind)
    group.hide_viewport=group.hide_render=True


def mesh_budgets(asset,tier,parts,counts):
    rules={}
    for obj in parts:
        key=obj["part_role"]
        bounds=box(obj)
        diagonal=(Vector(bounds.high)-Vector(bounds.low)).length
        cap=budget(HUMAN,"work_jacket" if key=="outer_coat" else key,tier,diagonal)
        assert 0<counts[key]<=cap,(asset,TIERS[tier],key,counts[key],cap)
        rules[key]={"triangles":counts[key],"cap":cap}
    return rules


def replaced_slots(asset,look,old):
    slots={
        "head_neck":[k for k in old if k=="Body_Neck" or k.startswith(("Head_","Face_"))],
        "work_jacket":[k for k in old if k.startswith("Outfit_")
                        and ("_Torso" in k and not k.endswith("_OuterAssembly") or "_Sleeve_" in k or "_Cuff_" in k)],
        "work_trousers":[k for k in old if "_Trouser_" in k or "_Greave_" in k or k.endswith("_Pelvis")],
        "hand.L":["Body_Hand_L"],"hand.R":["Body_Hand_R"],"boot.L":["Boot_L"],"boot.R":["Boot_R"],
    }
    outer=[k for k in old if k.endswith("_OuterAssembly") or k.endswith("Ablative_RibPlate")]
    if asset in ("Player_Explorer","Kain_Guard","NPC_HeavyCombat","NPC_Miner"):
        slots["chest_shell"]=outer
    else:
        slots["work_jacket"].extend(outer)
    if asset in COATS:
        slots["outer_coat"]=outer
        slots["work_jacket"]=[key for key in slots["work_jacket"] if key not in outer]
    if look.hairstyle!="helmet":
        slots["hair"]=[k for k in old if k.startswith("Hair_")]
    return slots


def main(jobs, fitted_variants=False, render=False):
    bpy.ops.wm.open_mainfile(filepath=str(MASTER))
    bpy.context.preferences.filepaths.save_version=0
    library=bpy.context.scene
    body=bpy.data.objects["MasterBody"]
    source_rig=body.find_armature()
    source_rig.animation_data_clear()
    source_rig.data.pose_position="REST"
    mats=make_materials()
    for key,opacity in VISORS.values():
        glass=mats[key].node_tree.nodes["Principled BSDF"]
        glass.inputs["Alpha"].default_value=opacity
        glass.inputs["IOR"].default_value=1.46
    output={}
    reviews=[]
    scenes=[]
    for asset,gender,profile in jobs:
        fit_name=f"{asset}_{gender}" if fitted_variants else asset
        scene=bpy.data.scenes.new(fit_name)
        bpy.context.window.scene=scene
        scene.unit_settings.system="METRIC"
        scene.collection.objects.link(body)
        scene.collection.objects.link(source_rig)
        donor_path=ROOT/"Export/Characters"/(asset+".glb")
        source_doc,source_bin=read_glb(donor_path)
        reference=skin_summary(source_doc,source_bin)
        before=set(bpy.data.actions)
        rig,original=import_model(donor_path)
        old={obj["asset_id"]:obj for obj in original if obj.type=="MESH" and obj.get("asset_id")}
        rig.data.pose_position="REST"
        form=profile.head
        look=profile.look
        scalp=head_mesh(scene.collection,form,-1,0) if look.hairstyle!="helmet" else None
        bpy.context.view_layer.update()
        folder=OUT/fit_name
        folder.mkdir(parents=True,exist_ok=True)
        records={}
        for tier,name in enumerate(("Editable design",*TIERS),-1):
            group=layer(scene.collection,name)
            alternate=layer(scene.collection,"Alternate outfit | two piece") if asset in COATS and tier==0 else None
            parts=assemble(asset,profile,old,body,source_rig,rig,scalp,group,mats,tier,alternate)
            for obj in parts:
                obj["asset_id"]=fit_name
            if alternate:
                alternate.hide_viewport=alternate.hide_render=True
            bpy.context.view_layer.update()
            if tier>=0:
                path=folder/(fit_name+"_"+name+".glb")
                counts,error=emit(path,parts,rig,reference)
                payload,_=read_glb(path)
                for surface in payload["materials"]:
                    pbr=surface["pbrMetallicRoughness"]
                    assert {"baseColorTexture","metallicRoughnessTexture"}<=pbr.keys(),(path,surface["name"])
                    assert {"normalTexture","occlusionTexture"}<=surface.keys(),(path,surface["name"])
                limits=(18000,8000,4000,2000) if asset=="Player_Explorer" else (12000,5500,2000,1800)
                rules=mesh_budgets(asset,tier,parts,counts)
                total=sum(counts.values())
                assert total<=limits[tier],(asset,name,total,limits[tier])
                records[name]=dict(file=path.relative_to(ROOT).as_posix(),
                    triangles=total,assembly_cap=limits[tier],parts=rules,max_inverse_bind_delta=error)
                print("ROSTER",fit_name,name,total,flush=True)
            if tier==0:
                primary=parts
            else:
                group.hide_viewport=group.hide_render=True
        author_alternate(scene,asset,profile,scalp,source_rig,rig,mats)
        if scalp is not None:
            temporary=scalp.data
            bpy.data.objects.remove(scalp,do_unlink=True)
            bpy.data.meshes.remove(temporary)
        scenes.append(scene)
        rig.data.pose_position="POSE"
        pose(rig,"Idle",.44)
        reviews.append((fit_name,preview_snapshot(primary)))
        pose(rig,"Walk",.32)
        data=[obj.evaluated_get(bpy.context.evaluated_depsgraph_get()).bound_box[:] for obj in primary]
        assert all(data),(asset,"walk pose")
        rig.animation_data_clear()
        for pb in rig.pose.bones:
            pb.matrix_basis.identity()
        rig.data.pose_position="REST"
        for action in set(bpy.data.actions)-before:
            bpy.data.actions.remove(action,do_unlink=True)
        remove_objects(original-{rig})
        scene.collection.objects.unlink(body)
        scene.collection.objects.unlink(source_rig)
        output[fit_name]=dict(asset=fit_name,scene=scene.name,label=look.label,
            skeleton="HUMAN_7H",skeleton_count=len(reference),lods=records,
            animation_source=donor_path.relative_to(ROOT).as_posix(),
            inherited_animations=len(source_doc.get("animations",())),
            replaced_slots=replaced_slots(asset,look,old),
            hidden_source_slots=[k for k in old if k.startswith("Hair_") and look.hairstyle=="helmet"],
            hairstyle=look.hairstyle,source_hair_alternate=ALTERNATE_HAIR.get(asset),
            face_style=profile.face,
            head_form=dict(family=form.family,build=form.build,fullness=form.fullness),
            wear_layers=(["work_trousers","work_jacket","outer_coat"] if asset in COATS else
                         ["work_trousers","work_jacket"]),
            source_hand_item=[key for key in old if key.startswith("Weapon_")])
    bpy.data.scenes.remove(library)
    for style in FACES:
        mats["portrait_"+style].use_fake_user=True
    images_for_blender({key:mat for key,mat in mats.items() if mat.users and mat.name.startswith("Colony_")})
    for asset,snapshot in reviews:
        studio(asset+"_V4",HUMAN,[snapshot],gallery=True,render_now=render or
               (not fitted_variants and "--export-only" not in sys.argv))
    bpy.context.window.scene=scenes[0]
    for screen in bpy.data.screens:
        for area in screen.areas:
            if area.type=="VIEW_3D":
                region=area.spaces.active.region_3d
                region.view_location=(0,0,.92)
                region.view_rotation=Vector((-1,6,-.75)).to_track_quat("-Z","Y")
                region.view_distance=2.5
                area.spaces.active.shading.color_type="MATERIAL"
    bpy.ops.file.pack_all()
    full=len(jobs)==(len(GENDER_FITS) if fitted_variants else len(LOOKS))
    source=SOURCE/("Character_Roster_V4_Fits.blend" if fitted_variants else "Character_Roster_V4.blend")
    if not full:
        source=ROOT.parent/"build/Roster_Review.blend"
    bpy.ops.wm.save_as_mainfile(filepath=str(source),compress=True)
    if full:
        for asset,data in output.items():
            data["source"]=source.relative_to(ROOT).as_posix()
            (OUT/asset/"assembly.json").write_text(json.dumps(data,indent=2)+"\n",encoding="utf-8")
    print("ROSTER_READY",len(jobs),flush=True)


if __name__=="__main__":
    requested=sys.argv[sys.argv.index("--")+1:] if "--" in sys.argv else []
    if "--gender-variants" in requested:
        names={arg for arg in requested if not arg.startswith("--")}
        jobs=[(asset,gender,profile) for (asset,gender),profile in GENDER_FITS.items()
              if not names or asset in names]
        main(jobs,fitted_variants=True,render="--render" in requested)
    else:
        names=[arg for arg in requested if not arg.startswith("--")]
        main([(asset,None,original_fit(asset)) for asset in (names or tuple(LOOKS))])
