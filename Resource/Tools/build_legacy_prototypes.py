"""Create two independent authoring prototypes and compare their exported meshes."""

import json
import math
from pathlib import Path
import sys

import bmesh
import bpy
from mathutils import Matrix, Vector
from mathutils.kdtree import KDTree

sys.path.insert(0,str(Path(__file__).resolve().parent))
from build_colony_v4 import PALETTE, ROOT, TIERS, glb_materials, images_for_blender, layer, make_materials, objects
from build_field_medic_mixamo import MASTER, GLTF_AXES, budget_part, fix_normals_and_uv, flatten
from colony_building_forms import Form
from prototype_coupe_forms import coupe
from ria_equipment_layout import map_equipment
from ria_hair_forms import hair_forms
from ria_workwear_layout import panel_uv
import process_tripo_part as tripo
from verify_resource_pack import accessor, read_glb

DEST = ROOT/"Export/Prototypes/LegacyPolish"
PREVIEW = ROOT/"Preview/Prototypes"
SOURCE = ROOT/"Source/Prototypes"
HUMAN = "Ria_Engineer_Prototype"
VEHICLE = "Coupe_Prototype"
BANK = ROOT/"Export/AnimationBanks/Mixamo_22_Facility.glb"
MEDIC = ROOT/"Export/HumanV4/FieldMedicMixamo"
OLD = {HUMAN:ROOT/"Export/Characters/Ria_Engineer.glb",VEHICLE:ROOT/"Export/Vehicles/Coupe.glb"}
PALETTE.update({
    "workwear":((1,1,1),.79,0,"Ria_Workwear",0),
    "skin_face":((1,1,1),.70,0,"Ria_Face",0),
    "skin":((.396,.183,.139),.74,0,None,0),
    "hair_shadow":((.026,.017,.012),.70,0,None,0),
    "hair_ribbon":((1,1,1),.59,0,"Ria_HairRibbon",0),
    "glove_weave":((.24,.28,.27),.82,0,"Pilot_TechnicalWeave",0),
    "glove_patch":((.33,.29,.205),.72,0,"Pilot_PaintedAlloy",0),
    "work_ochre":((.89,.52,.154),.64,.08,"Pilot_PaintedAlloy",0),
    "boot_shell":((.16,.22,.22),.65,.09,"Pilot_TechnicalWeave",0),
    "sole":((.035,.048,.05),.86,0,None,0),
    "scanner_cover":((.65,.43,.19),.62,.24,"Pilot_PaintedAlloy",0),
    "ria_equipment":((1,1,1),.66,0,"Ria_Equipment",.82),
    "pack_canvas":((.18,.27,.25),.83,0,"Pilot_TechnicalWeave",0),
    "hardware":((.183,.24,.24),.52,.41,"Pilot_BrushedSteel",0),
    "coachwork":((.59,.72,.67),.37,.40,"Pilot_PaintedAlloy",0),
    "pod_paint":((.46,.56,.49),.45,.36,"Pilot_PaintedAlloy",0),
    "undercoat":((.035,.064,.065),.78,.09,None,0),
    "upper_trim":((.12,.21,.22),.47,.48,"Pilot_BrushedSteel",0),
    "belt_trim":((.57,.31,.125),.48,.44,"Pilot_PaintedAlloy",0),
    "deck_paint":((.27,.38,.36),.49,.42,"Pilot_PaintedAlloy",0),
    "canopy_seal":((.026,.039,.043),.71,.03,None,0),
    "glazing":((.073,.166,.198),.18,.21,None,0),
    "nozzle_steel":((.32,.38,.38),.58,.65,"Pilot_BrushedSteel",0),
    "nozzle_dark":((.03,.049,.051),.72,.37,None,0),
    "lift_lens":((.10,.79,.85),.32,.11,None,.58),
    "head_lens":((.52,.89,1),.25,.14,None,.80),
    "rear_lens":((.96,.19,.067),.25,.14,None,.54),
    "cabin_textile":((.19,.24,.22),.80,0,"Pilot_TechnicalWeave",0),
})


def skin_summary(doc, payload):
    joints = doc["skins"][0]["joints"]
    nodes = doc["nodes"]
    parents = {child:i for i,n in enumerate(nodes) for child in n.get("children",[])}
    matrices = accessor(doc,payload,doc["skins"][0]["inverseBindMatrices"])
    return {nodes[i]["name"]:(nodes[parents[i]]["name"] if parents.get(i) in joints else None,m)
            for i,m in zip(joints,matrices)}


def emit(path, parts, rig, reference):
    tripo.select([*parts,rig],parts[0])
    bpy.ops.export_scene.gltf(filepath=str(path),export_format="GLB",use_selection=True,use_active_scene=True,
        export_yup=True,export_skins=True,export_def_bones=False,export_rest_position_armature=True,
        export_animations=False,export_normals=True,export_tangents=True,export_extras=True,
        export_image_format="NONE",export_vertex_color="ACTIVE")
    glb_materials(path)
    doc, binary = read_glb(path)
    assert len(doc["scenes"])==1 and doc["scenes"][0].get("nodes"),path
    new=skin_summary(doc,binary)
    assert list(new)==list(reference) and not doc.get("animations"), (path,list(new),list(reference))
    error=max(abs(x-y) for name,(_,a) in new.items() for x,y in zip(a,reference[name][1]))
    assert all(new[key][0]==reference[key][0] for key in new) and error < 3e-5,(path,error)
    assert all((path.parent/i["uri"]).is_file() for i in doc.get("images",[]))
    counts={}
    for node in doc["nodes"]:
        if "mesh" not in node:
            continue
        key=node["extras"]["part_role"]
        mesh=doc["meshes"][node["mesh"]]
        counts[key]=0
        for prim in mesh["primitives"]:
            counts[key]+=doc["accessors"][prim["indices"]]["count"]//3
            attrs=prim["attributes"]
            assert {"NORMAL","TEXCOORD_0","TANGENT"}<=attrs.keys(),(path,key,attrs.keys())
            if "skin" in node:
                assert all(len(w)==4 and abs(sum(w)-1)<.002 for w in accessor(doc,binary,attrs["WEIGHTS_0"]))
    return counts,error


def skinned(obj, rig):
    obj.parent=rig
    obj.matrix_parent_inverse=rig.matrix_world.inverted()
    obj.modifiers.new("Shared skeleton","ARMATURE").object=rig
    return obj


def solid_weight(obj, rig, name):
    assert name in rig.data.bones,name
    obj.vertex_groups.new(name=name).add(list(range(len(obj.data.vertices))),1.,"REPLACE")
    return skinned(obj,rig)


def fit_static(obj, rig, bone, pivot):
    pivot=Vector(pivot)
    for vertex in obj.data.vertices:
        vertex.co-=pivot
    link=rig.data.bones[bone]
    object_matrix=Matrix.Translation(pivot)
    socket=link.matrix_local.inverted() @ object_matrix
    obj["socket_bone"]=bone
    obj["socket_local_matrix_gltf"]=flatten(GLTF_AXES@socket@GLTF_AXES.inverted())
    obj.parent=rig
    obj.parent_type="BONE"
    obj.parent_bone=bone
    obj.matrix_parent_inverse=(rig.matrix_world@link.matrix_local@Matrix.Translation((0,link.length,0))).inverted()
    obj.matrix_basis=object_matrix


def cut_copy(body, group, rig, cuts):
    obj=bpy.data.objects.new("portion",body.data.copy())
    group.objects.link(obj)
    for vg in body.vertex_groups:
        obj.vertex_groups.new(name=vg.name)
    bm=bmesh.new()
    bm.from_mesh(obj.data)
    for co,no in cuts:
        bmesh.ops.bisect_plane(bm,geom=list(bm.verts)+list(bm.edges)+list(bm.faces),dist=1e-6,
                              plane_co=co,plane_no=no,clear_outer=True)
    bm.to_mesh(obj.data)
    bm.free()
    obj.data.materials.clear()
    obj.data.update()
    return skinned(obj,rig)


def select_materials(obj,mats,classify):
    keys={}
    data=obj.data
    while data.uv_layers:
        data.uv_layers.remove(data.uv_layers[-1])
    uv=data.uv_layers.new(name="UVMap").data
    for p in data.polygons:
        p.use_smooth=True
        key, projected=classify(p)
        if key not in keys:
            keys[key]=len(keys)
            data.materials.append(mats[key])
        p.material_index=keys[key]
        axis=max(range(3),key=lambda i:abs(p.normal[i]))
        a,b=((1,2),(2,0),(0,1))[axis]
        for i in p.loop_indices:
            point=data.vertices[data.loops[i].vertex_index].co
            uv[i].uv=projected(point) if projected else (point[a]*.50,point[b]*.50)


def normalize(obj):
    groups=obj.vertex_groups
    for vert in obj.data.vertices:
        old={g.group:g.weight for g in vert.groups}
        valid=sorted(old,key=old.get,reverse=True)[:4]
        valid=[i for i in valid if old[i]>=.00999]
        assert valid,(obj.name,vert.index)
        weight=sum(old[i] for i in valid)
        for i in old.keys()-set(valid):
            groups[i].remove([vert.index])
        for i in valid:
            groups[i].add([vert.index],old[i]/weight,"REPLACE")


def ramp(a,b,x):
    t=max(0,min(1,(x-a)/(b-a)))
    return t*t*(3-2*t)


YOKE_START = .117
YOKE_END = .344
YOKE_HEIGHT = 1.372
YOKE_SLOPE = .14
YOKE_RAKE = .15


def cut_yoke(mesh):
    """Keep the shoulder insert's UV break on a real edge of the garment."""
    bm=bmesh.new()
    bm.from_mesh(mesh)
    for side in (-1,1):
        planes=(((YOKE_START*side,0,0),(1,0,0)),
                ((YOKE_END*side,0,0),(1,0,0)),
                ((YOKE_START*side,0,YOKE_HEIGHT),(-YOKE_SLOPE*side,-YOKE_RAKE,1)))
        for point,normal in planes:
            faces=[f for f in bm.faces if max(v.co.x*side for v in f.verts)>.085
                   and min(v.co.x*side for v in f.verts)<.375 and max(v.co.z for v in f.verts)>1.328]
            geom=set(faces)
            geom.update(edge for face in faces for edge in face.edges)
            geom.update(vertex for face in faces for vertex in face.verts)
            bmesh.ops.bisect_plane(bm,geom=list(geom),dist=1e-6,plane_co=point,plane_no=normal)
    neck_faces=[f for f in bm.faces if max(v.co.z for v in f.verts)>1.47
                and any(abs(v.co.x)<YOKE_START+1e-6 for v in f.verts)]
    neck=set(neck_faces)
    neck.update(edge for face in neck_faces for edge in face.edges)
    neck.update(vertex for face in neck_faces for vertex in face.verts)
    bmesh.ops.bisect_plane(bm,geom=list(neck),dist=1e-6,plane_co=(0,0,1.481),plane_no=(0,0,1))
    bm.to_mesh(mesh)
    bm.free()
    mesh.update()


def workwear_chart(p,jacket):
    x,y,z=p.center
    r=abs(x)
    if not jacket:
        k="pants_front" if y<=.009 else "pants_back"
        return k,lambda v:(.50 + (v.x if y<=.009 else -v.x)/.38,(v.z-.197)/.877)
    if (YOKE_START<r<YOKE_END and z>=YOKE_HEIGHT+YOKE_SLOPE*(r-YOKE_START)+YOKE_RAKE*y):
        return "shoulder",lambda v:((abs(v.x)-YOKE_START)/(YOKE_END-YOKE_START),
                                   .50+math.atan2(v.y+.020,v.z-1.344)/math.pi)
    if r>.228 and (r>.337 or z>1.315):
        return "sleeve",lambda v:((abs(v.x)-.200)/.470,
                                 .5+math.atan2(v.y+.012,min(1.523,max(1.321,v.z))-1.402)/math.tau)
    if r<YOKE_START and z>1.481:
        return "trim",lambda v:(.50+v.x/.235,(v.z-1.481)/.045)
    if y<-.008:
        return "front",lambda v:(.5+v.x/.448,(v.z-1.028)/.486)
    return "back",lambda v:(.5-v.x/.442,(v.z-1.028)/.486)


def coverall(body, group, rig, mats, tier, jacket, collar_reserve=0):
    cuts=[((0,0,1.516),(0,0,1)),((0,0,1.026),(0,0,-1)),
          ((.663,0,0),(1,0,0)),((-.663,0,0),(-1,0,0))] if jacket else [
          ((0,0,1.066),(0,0,1)),((0,0,.197),(0,0,-1))]
    obj=cut_copy(body,group,rig,cuts)
    for vert in obj.data.vertices:
        x,y,z=vert.co
        lateral=abs(x)
        edge=min(1.,max(0.,(.665-lateral)/.067),max(0.,(1.516-z)/.07))
        at_knee=math.exp(-((z-.526)/.086)**2)
        at_chest=math.exp(-((z-1.23)/.23)**2)
        hem=(1-ramp(1.035,1.110,z))*.020 if jacket else 0
        spacing=.009+.006*at_chest+.004*at_knee+hem
        vert.co+=vert.normal*(spacing*(.52+.48*edge))
        vert.co.z-=.012*math.exp(-((lateral-.201)/.089)**2)*ramp(1.408,1.48,z)
        if not jacket and z<.30:
            cuff=1-ramp(.235,.302,z)
            ankle_x=math.copysign(.107,x)
            vert.co.x+=(ankle_x+(x-ankle_x)*.74-x)*cuff
            vert.co.y+=(.006+(y-.006)*.74-y)*cuff
    obj.data.update()
    if tier>=0:
        cap=(1280,610,318,280) if jacket else (1150,535,300,270)
        budget_part(obj,cap[tier]-collar_reserve)
    data=obj.data
    if jacket:
        cut_yoke(data)
    bm=bmesh.new()
    bm.from_mesh(data)
    seam={v.index for v in bm.verts if v.is_boundary and abs(v.co.z-(1.026 if jacket else 1.066))<.032}
    bm.free()
    for index in seam:
        v=data.vertices[index]
        v.co.z=(1.028+.009*min(1,abs(v.co.x)/.15)**2) if jacket else 1.066
    data.update()
    def material(p):
        panel,project=workwear_chart(p,jacket)
        return "workwear",lambda v:panel_uv(panel,*project(v))
    select_materials(obj,mats,material)
    for vert in data.vertices:
        x,y,z=vert.co
        r=abs(x)
        # Transfer the sleeve through the entire shoulder span instead of folding
        # the arm about a single row of dominant-weight vertices.
        sleeve=ramp(.122,.26,r)
        influence=ramp(1.30,1.415,z)*(1-ramp(.285,.377,r))*ramp(.095,.147,r)
        if jacket and influence>0:
            torso=obj.vertex_groups["mixamorig:Spine2"]
            arm=obj.vertex_groups["mixamorig:"+("LeftArm" if x>0 else "RightArm")]
            weights={a.group:a.weight*(1-influence) for a in vert.groups}
            weights[torso.index]=weights.get(torso.index,0)+influence*(1-sleeve)
            weights[arm.index]=weights.get(arm.index,0)+influence*sleeve
            for index,weight in weights.items():
                obj.vertex_groups[index].add([vert.index],weight,"REPLACE")
        if not jacket:
            prefix="mixamorig:"+("Left" if x>0 else "Right")
            if z<.292:
                f=ramp(.104,.241,z)*.96
                influence=1-ramp(.252,.292,z)
                weights={a.group:a.weight*(1-influence) for a in vert.groups}
                for bone,amount in (("Foot",1-f),("Leg",f)):
                    index=obj.vertex_groups[prefix+bone].index
                    weights[index]=weights.get(index,0)+amount*influence
                for index,weight in weights.items():
                    obj.vertex_groups[index].add([vert.index],weight,"REPLACE")
        waist=(1-ramp(1.045,1.13,z)) if jacket else ramp(.980,1.045,z)
        if waist>0:
            hip=obj.vertex_groups["mixamorig:Hips"]
            keep={a.group:a.weight*(1-waist) for a in vert.groups}
            keep[hip.index]=keep.get(hip.index,0)+waist
            for index,weight in keep.items():
                obj.vertex_groups[index].add([vert.index],weight,"REPLACE")
    normalize(obj)
    return obj


COLLAR_TOP = 1.516
CHIN_BASE = 1.588
NECK_REDUCTION = (CHIN_BASE-COLLAR_TOP)/2


def head(body,group,rig,mats,tier,neck_reduction=NECK_REDUCTION):
    obj=cut_copy(body,group,rig,[((0,0,1.507),(0,0,-1))])
    if tier>=0:
        budget_part(obj,(1380,620,250,200)[tier])
    def material(p):
        if p.normal.y<-.35 and p.center.z>1.570 and p.center.y<-.065:
            return "skin_face",lambda v:(.5+v.x/.176,(v.z-1.572)/.211)
        return "skin",None
    select_materials(obj,mats,material)
    # Keep the fitted collar and the original face UV projection. The skull
    # moves rigidly, while the exposed collar-to-chin interval is compressed.
    for vertex in obj.data.vertices:
        ratio=neck_reduction/(CHIN_BASE-COLLAR_TOP)
        vertex.co.z-=min(neck_reduction,max(0,vertex.co.z-COLLAR_TOP)*ratio)
    obj.data.update()
    normalize(obj)
    return obj


def hands(group,rig,mats,tier,side):
    g=Form()
    g.section="mitt"
    n=12 if tier<=0 else 10 if tier==1 else 8
    # One continuous work glove. An asymmetric lower quadrant forms the thumb.
    profiles=((.643,-.011,1.424,.034,.030),(.662,-.011,1.424,.035,.031),
              (.686,-.015,1.421,.037,.032),(.723,-.019,1.414,.042,.034),
              (.763,-.021,1.412,.038,.026),(.793,-.024,1.412,.024,.016),
              (.803,-.025,1.412,.011,.009))
    if tier>=2:
        profiles=profiles[::2]
    rings=[]
    for x,y,z,w,h in profiles:
        ring=[]
        for i in range(n):
            a=i*math.tau/n
            thumb=max(0,-math.cos(a))**6*max(0,-math.sin(a+.25))*math.exp(-((x-.709)/.026)**2)
            ring.append((x*side,y+w*math.cos(a)-.027*thumb,z+h*math.sin(a)-.009*thumb))
        rings.append(ring if side>0 else ring[::-1])
    for i,(a,b) in enumerate(zip(rings,rings[1:])):
        g.rings((a,b),"hardware" if i==0 else "glove_patch" if i==2 else "glove_weave",close=False)
    g.face(rings[0][::-1],"hardware")
    g.face(rings[-1],"glove_weave")
    obj,=objects(g,group,mats)
    for p in obj.data.polygons:
        p.use_smooth=True
    prefix="mixamorig:"+("Left" if side>0 else "Right")
    hand,arm=[obj.vertex_groups.new(name=prefix+bone) for bone in ("Hand","ForeArm")]
    for vertex in obj.data.vertices:
        f=ramp(.642,.690,abs(vertex.co.x))
        hand.add([vertex.index],f,"REPLACE")
        arm.add([vertex.index],1-f,"REPLACE")
    skinned(obj,rig)
    normalize(obj)
    return obj


def suit_hardware(tier):
    g=Form()
    sides=(18,12,8,6)[tier] if tier>=0 else 24
    for side in (-1,1):
        key="L" if side>0 else "R"
        g.section="boot."+key
        x=side*.107
        # Unbroken geometry from the moulded outsole to the open, lined ankle collar.
        rings=[]
        for z,cy,wx,wy in ((.0,-.077,.065,.128),(.020,-.077,.072,.139),(.047,-.077,.070,.137),
                          (.085,-.072,.067,.129),(.120,-.042,.064,.093),(.175,.002,.059,.066),
                          (.258,.006,.059,.061),(.256,.006,.049,.052),(.234,.006,.050,.052)):
            rings.append([(x+wx*math.cos(j*math.tau/sides),cy+wy*math.sin(j*math.tau/sides),z) for j in range(sides)])
        g.face(rings[0][::-1],"sole")
        for i,(a,b) in enumerate(zip(rings,rings[1:])):
            for j in range(sides):
                k=(j+1)%sides
                pull=i==5 and abs((j+.5)/sides-.25)<.087 and tier<2
                g.face((a[j],a[k],b[k],b[j]),"sole" if i<2 else "work_ochre" if pull else "boot_shell")
    g.section="forearm_scanner"
    edge=.013 if tier<=0 else .008 if tier==1 else 0
    g.block(.531,-.053,1.458,.149,.069,.032,"hardware",edge)
    g.block(.534,-.054,1.475,.134,.061,.025,"scanner_cover",edge)
    if tier<3:
        g.block(.532,-.060,1.489,.093,.037,.006,"canopy_seal",.008 if tier<=0 else 0)
        g.block(.532,-.060,1.493,.074,.027,.004,"lift_lens",.005 if tier<=0 else 0)
    g.section="field_pack"
    g.block(0,.092,1.231,.247,.072,.326,"pack_canvas",.042 if tier<2 else .022)
    g.block(0,.143,1.221,.221,.061,.280,"hardware",.036 if tier<2 else .020)
    g.block(0,.174,1.231,.19,.036,.235,"work_ochre",.034 if tier<2 else .018)
    if tier<3:
        g.block(0,.192,1.265,.133,.015,.032,"canopy_seal",.009)
        g.block(0,.201,1.264,.098,.008,.012,"lift_lens",.004)
        if tier<2:
            g.block(.100,.144,1.146,.092,.095,.159,"hardware",.022)
            g.tube((.126,.150,1.095),(.126,.150,1.242),.038,.032,"scanner_cover",8)
    if tier<=0:
        for x in (-.069,.069):
            g.beam((x,.107,1.367),(x,.028,1.457),.041,"pack_canvas")
            g.beam((x,.028,1.457),(x,-.051,1.448),.038,"pack_canvas")
    g.section="belt_pouch"
    g.block(-.139,-.032,1.019,.074,.115,.111,"hardware",.014)
    g.block(-.163,-.054,1.008,.103,.126,.124,"work_ochre",.022 if tier<2 else .014)
    if tier<2:
        g.block(-.163,-.114,1.030,.082,.016,.066,"canopy_seal",.009)
        g.block(-.173,-.123,1.033,.049,.008,.034,"scanner_cover",.006)
    return g


def hair(body,group,mats,tier,neck_reduction=NECK_REDUCTION,**style):
    g,ribbon_points,center=hair_forms(body,bpy.context.evaluated_depsgraph_get(),tier,**style)
    obj,=objects(g,group,mats)
    nearest=KDTree(len(ribbon_points))
    for index,(p,_,_) in enumerate(ribbon_points):
        nearest.insert(p,index)
    nearest.balance()
    uv=obj.data.uv_layers[0].data
    for p in obj.data.polygons:
        p.use_smooth=True
        for j in p.loop_indices:
            vertex=obj.data.vertices[obj.data.loops[j].vertex_index].co
            _,index,distance=nearest.find(vertex)
            assert distance<2e-7
            uv[j].uv=ribbon_points[index][1]
    obj.data.update()
    normals=[]
    section_vertices={}
    for vertex in obj.data.vertices:
        delta=vertex.co-center
        outward=Vector((delta.x/.084**2,delta.y/.117**2,delta.z/.104**2)).normalized()
        normals.append(vertex.normal.lerp(outward,.67).normalized())
        _,index,_=nearest.find(vertex.co)
        section_vertices.setdefault(ribbon_points[index][2],[]).append(vertex.index)
    obj.data.normals_split_custom_set_from_vertices(normals)
    for name,indices in section_vertices.items():
        obj.vertex_groups.new(name="Hair section | "+name).add(indices,1.0,"REPLACE")
    for vertex in obj.data.vertices:
        vertex.co.z-=neck_reduction
    obj.data.update()
    obj["hair_sections"]="swept fringe, left and right temples, layered nape, crown part"
    return obj


def tag(obj,asset,key):
    obj.name=key
    obj["asset_id"]=asset
    obj["part_role"]=key
    fix_normals_and_uv(obj)
    return obj


def human_parts(body,rig,group,mats,tier):
    result={"work_jacket":coverall(body,group,rig,mats,tier,True),
            "work_trousers":coverall(body,group,rig,mats,tier,False),
            "head_neck":head(body,group,rig,mats,tier)}
    for side in (-1,1):
        result["hand."+("L" if side>0 else "R")]=hands(group,rig,mats,tier,side)
    result["hair"]=solid_weight(hair(body,group,mats,tier),rig,"mixamorig:Head")
    for obj in objects(suit_hardware(tier),group,mats):
        role=obj["asset_id"]
        if role.startswith("boot."):
            prefix="mixamorig:"+("Left" if role.endswith("L") else "Right")
            foot,leg=[obj.vertex_groups.new(name=prefix+bone) for bone in ("Foot","Leg")]
            for vertex in obj.data.vertices:
                f=ramp(.104,.241,vertex.co.z)*.96
                foot.add([vertex.index],1-f,"REPLACE")
                if f:
                    leg.add([vertex.index],f,"REPLACE")
            skinned(obj,rig)
            if tier>=0:
                budget_part(obj,(378,192,114,76)[tier])
            normalize(obj)
            obj.data.set_sharp_from_angle(angle=.67)
            for p in obj.data.polygons:
                p.use_smooth=True
        else:
            bone,pivot={"forearm_scanner":("LeftForeArm",(.531,-.039,1.445)),
                        "field_pack":("Spine1",(0,.092,1.235)),
                        "belt_pouch":("Hips",(-.142,-.027,1.013))}[role]
            map_equipment(obj,role,mats["ria_equipment"])
            fit_static(obj,rig,"mixamorig:"+bone,pivot)
        result[role]=obj
    return [tag(obj,HUMAN,key) for key,obj in result.items()]


def car_parts(rig,group,mats,tier):
    result=[]
    for obj in objects(coupe(tier),group,mats):
        role=obj["asset_id"]
        obj.data.set_sharp_from_angle(angle=.47)
        for p in obj.data.polygons:
            p.use_smooth=True
        solid_weight(obj,rig,role if role in rig.data.bones else "chassis")
        result.append(tag(obj,VEHICLE,role))
    return result


def import_model(path):
    before=set(bpy.data.objects)
    bpy.ops.import_scene.gltf(filepath=str(path),merge_vertices=False)
    added=set(bpy.data.objects)-before
    rig,=[o for o in added if o.type=="ARMATURE"]
    return rig,added


def pose(rig,action_name,fraction):
    state=rig.animation_data
    for track in state.nla_tracks:
        track.mute=True
    strip=next(s for t in state.nla_tracks for s in t.strips
               if t.name==action_name or s.action.name==action_name or s.action.name.startswith(action_name+"."))
    state.action=strip.action
    state.action_slot=strip.action_slot
    a,b=strip.action.frame_range
    bpy.context.scene.frame_set(round(a+(b-a)*fraction))
    bpy.context.view_layer.update()


def copy_pose(rig,donor):
    rig.data.pose_position="POSE"
    for pb in rig.pose.bones:
        ref=donor.pose.bones[pb.name]
        pb.matrix=ref.matrix @ ref.bone.matrix_local.inverted() @ pb.bone.matrix_local
        bpy.context.view_layer.update()


def preview_snapshot(meshes):
    deps=bpy.context.evaluated_depsgraph_get()
    return [(bpy.data.meshes.new_from_object(obj.evaluated_get(deps),depsgraph=deps),obj.matrix_world.copy())
            for obj in meshes if obj.type=="MESH" and "Weapon_" not in obj.name]


def remove_objects(obj):
    for item in list(obj):
        bpy.data.objects.remove(item,do_unlink=True)


def studio(name, asset, snapshots, reverse=False, gallery=False, render_now=True):
    scene=bpy.data.scenes.new(name)
    bpy.context.window.scene=scene
    scene.unit_settings.system="METRIC"
    person=asset==HUMAN
    for i,snapshot in enumerate(snapshots):
        root=bpy.data.objects.new("Previous" if len(snapshots)>1 and not i else "Prototype",None)
        scene.collection.objects.link(root)
        root.location.x=(i-.5)*1.29 if person and len(snapshots)>1 else 0
        root.location.y=(i-.5)*5.18 if not person and len(snapshots)>1 else 0
        if person:
            root.location.z=-min((matrix@v.co).z for mesh,matrix in snapshot for v in mesh.vertices)
        for mesh,matrix in snapshot:
            obj=bpy.data.objects.new(mesh.name,mesh)
            scene.collection.objects.link(obj)
            obj.parent=root
            obj.matrix_basis=matrix
    target=Vector((0,0,.916 if gallery else 1.04 if person else .69))
    view=(1.23,-6,2.01) if person else (8.1,-5.8,5.55)
    if reverse:
        view=(-1.7,5.8,2.32) if person else (1.9,7.2,6.1)
    data=bpy.data.cameras.new("Studio camera")
    camera=bpy.data.objects.new("Studio camera",data)
    scene.collection.objects.link(camera)
    camera.location=view
    camera.rotation_euler=(target-camera.location).to_track_quat("-Z","Y").to_euler()
    data.type="ORTHO"
    data.ortho_scale=(2.22 if gallery else (3.01 if len(snapshots)>1 else 2.17)
                      if person else (10.4 if len(snapshots)>1 else 5.86))
    scene.camera=camera
    mat=bpy.data.materials.new("Slate backdrop")
    mat.diffuse_color=(.119,.149,.171,1)
    floor=bpy.data.meshes.new("Studio floor")
    floor.from_pydata([(-30,-30,-.014),(30,-30,-.014),(30,30,-.014),(-30,30,-.014)],[],[(0,1,2,3)])
    floor.materials.append(mat)
    scene.collection.objects.link(bpy.data.objects.new("Studio floor",floor))
    scene.world=bpy.data.worlds.new("Ambient")
    scene.world.use_nodes=True
    scene.world.node_tree.nodes["Background"].inputs[0].default_value=(.37,.45,.53,1)
    scene.world.node_tree.nodes["Background"].inputs[1].default_value=.53
    for label,pos,power,size,color in (
        ("Key",(3,-4,6),470,4.2,(1,.90,.77)),("Softbox",(-4,-1,5),420,4.1,(.68,.83,1)),
        ("Rim",(-2,4,4),590,3.4,(.92,.97,1)),
    ):
        data=bpy.data.lights.new(label,"AREA")
        data.energy,data.size,data.color=power,size,color
        obj=bpy.data.objects.new(label,data)
        scene.collection.objects.link(obj)
        obj.location=pos
        obj.rotation_euler=(target-obj.location).to_track_quat("-Z","Y").to_euler()
    scene.render.engine="CYCLES"
    scene.cycles.samples=17 if gallery else 22
    scene.cycles.use_denoising=True
    scene.render.resolution_x=690 if gallery else 1450 if len(snapshots)>1 else 1080
    scene.render.resolution_y=950 if gallery else 1040 if person else 940
    scene.render.filepath=str(PREVIEW/(name+".png"))
    if render_now:
        bpy.ops.render.render(write_still=True)
    scene.render.filepath="//../../Preview/Prototypes/"+name+".png"
    return scene


def budget(asset,key,tier,dim):
    if key in {"work_jacket","work_trousers","head_neck"}:
        return (6000,2600,1000,800)[tier]
    zone=sum(dim>=v for v in (.5,2,8,25))
    return ((400,800,1500,3000,5000),(200,400,750,1500,2500),
            (150,150,300,600,1000),(150,150,300,600,1000))[tier][zone]


def reference_path(asset):
    return MEDIC/"Field_Medic_Boots_LOD0.glb" if asset==HUMAN else OLD[asset]


def main():
    asset={"ria":HUMAN,"coupe":VEHICLE}[sys.argv[-1]]
    folder=DEST/asset
    for path in (folder,PREVIEW,SOURCE):
        path.mkdir(parents=True,exist_ok=True)
    bpy.ops.wm.read_factory_settings(use_empty=True)
    before_rig,old_objects=import_model(OLD[asset])
    old_parts=[o for o in old_objects if o.type=="MESH" and o.parent]
    if asset==HUMAN:
        pose(before_rig,"Idle",.44)
    else:
        before_rig.animation_data_clear()
        before_rig.data.pose_position="REST"
        bpy.context.view_layer.update()
    previous=preview_snapshot(old_parts)
    if asset==HUMAN:
        hold=ROOT.parent/"build/legacy-ria-preview.blend"
        hold.parent.mkdir(parents=True,exist_ok=True)
        for mesh,matrix in previous:
            mesh.use_fake_user=True
        bpy.ops.wm.save_as_mainfile(filepath=str(hold))
        previous_names=[(mesh.name,[list(row) for row in matrix]) for mesh,matrix in previous]
        bpy.ops.wm.open_mainfile(filepath=str(MASTER))
        body=bpy.data.objects["MasterBody"]
        rig=body.find_armature()
        rig.animation_data_clear()
        # Load comparison meshes without the original actor or its alternate skeleton.
        with bpy.data.libraries.load(str(hold),link=False) as (_,dst):
            dst.meshes=[name for name,matrix in previous_names]
        previous=[(mesh,Matrix(record[1])) for mesh,record in zip(dst.meshes,previous_names)]
        build=lambda group,tier:human_parts(body,rig,group,mats,tier)
    else:
        rig=before_rig
        remove_objects(old_objects-{rig})
        build=lambda group,tier:car_parts(rig,group,mats,tier)
    rig.data.pose_position="REST"
    rig.name="Shared_Mixamo_22" if asset==HUMAN else "Coupe_Bind_Rig"
    library=bpy.context.scene
    library.name="Assembly and editable detail"
    library.unit_settings.system="METRIC"
    mats=make_materials()
    if asset==VEHICLE:
        glass=mats["glazing"].node_tree.nodes["Principled BSDF"]
        glass.inputs["Alpha"].default_value=.84
        glass.inputs["Transmission Weight"].default_value=.20
        glass.inputs["IOR"].default_value=1.45
    reference=skin_summary(*read_glb(reference_path(asset)))
    records={}
    detail=layer(library.collection,"Editable design")
    bpy.context.view_layer.update()
    build(detail,-1)
    detail.hide_viewport=detail.hide_render=True
    for tier,level in enumerate(TIERS):
        group=layer(library.collection,level)
        parts=build(group,tier)
        bpy.context.view_layer.update()
        path=folder/(asset+"_"+level+".glb")
        counts,error=emit(path,parts,rig,reference)
        allowed=(12000,5500,2000,1800) if asset==HUMAN else (12000,5500,2000,2000)
        widths={}
        for obj in parts:
            coordinates=[p.co for p in obj.data.vertices]
            diag=math.sqrt(sum((max(p[i] for p in coordinates)-min(p[i] for p in coordinates))**2 for i in range(3)))
            key=obj["part_role"]
            limit=budget(asset,key,tier,diag)
            assert counts[key]<=limit,(asset,tier,key,counts[key],limit)
            widths[key]=dict(triangles=counts[key],part_cap=limit,diagonal_m=round(diag,4))
        total=sum(counts.values())
        assert total<=allowed[tier],(asset,level,total,allowed[tier])
        print("PROTOTYPE",asset,level,total,flush=True)
        records[level]=dict(file=path.relative_to(ROOT).as_posix(),triangles=total,assembly_cap=allowed[tier],
                            max_inverse_bind_delta=error,parts=widths)
        if tier==0:
            primary=parts
        else:
            group.hide_viewport=group.hide_render=True
    bpy.context.preferences.filepaths.save_version=0
    images_for_blender({key:mat for key,mat in mats.items() if mat.users and mat.name.startswith("Colony_")})
    if asset==HUMAN:
        donor,added=import_model(BANK)
        pose(donor,"Idle",.44)
        copy_pose(rig,donor)
        body.hide_render=body.hide_viewport=True
        pose_snap=preview_snapshot(primary)
        pose(donor,"Walk",.32)
        copy_pose(rig,donor)
        rear_snap=preview_snapshot(primary)
        remove_objects(added)
        for pb in rig.pose.bones:
            pb.matrix_basis.identity()
        rig.data.pose_position="REST"
    else:
        pose_snap=preview_snapshot(primary)
        donor,added=import_model(OLD[asset])
        pose(donor,"Canopy_Open",.91)
        copy_pose(rig,donor)
        rear_snap=preview_snapshot(primary)
        remove_objects(added)
        for pb in rig.pose.bones:
            pb.matrix_basis.identity()
        rig.data.pose_position="REST"
    compare=studio(asset+"_Comparison",asset,[previous,pose_snap])
    studio(asset+"_Assembly",asset,[rear_snap],reverse=True)
    bpy.context.window.scene=compare
    bpy.ops.file.pack_all()
    source=SOURCE/(asset+".blend")
    bpy.ops.wm.save_as_mainfile(filepath=str(source),compress=True)
    manifest=dict(asset=asset,source=source.relative_to(ROOT).as_posix(),skeleton_count=len(reference),lods=records,
                  baseline=OLD[asset].relative_to(ROOT).as_posix(),units="metres; GLB Y-up",
                  comparison=(PREVIEW/(asset+"_Comparison.png")).relative_to(ROOT).as_posix())
    (folder/"assembly.json").write_text(json.dumps(manifest,indent=2)+"\n",encoding="utf-8")
    print("PROTOTYPE_READY",asset,flush=True)


if __name__=="__main__":
    main()
