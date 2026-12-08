"""Layered, vented coats fitted to the clothed figure and its existing skin."""

import bmesh
from mathutils import Vector
from mathutils.bvhtree import BVHTree
from mathutils.geometry import barycentric_transform

from build_field_medic_mixamo import budget_part
from build_legacy_prototypes import ramp
from ria_workwear_layout import PANELS, panel_uv
from roster_texture_layout import coat_uv, uniform_tile

COATS={"Mara_Medic":(.784,.044),"NPC_Researcher":(.681,.045)}
WAIST=1.061
WAIST_HALF_WIDTH=.278


def _opening(obj,inner):
    bm=bmesh.new()
    bm.from_mesh(obj.data)
    width=.035+(.012 if inner else 0)
    rake=.104
    front=-.029
    planes=[((side*width,0,1.035),(side,0,-rake)) for side in (-1,1)]
    collar_floor=1.457 if inner else 1.501
    planes.extend((((0,front,0),(0,1,0)),((0,0,collar_floor),(0,0,1))))
    if inner:
        planes.append(((0,0,1.057),(0,0,1)))
    for k,(point,normal) in enumerate(planes):
        faces=[f for f in bm.faces if (
            any(v.co.y<front+.017 for v in f.verts) and min(abs(v.co.x) for v in f.verts)<.137
            if k<3 else any(abs(v.co.x)<.155 for v in f.verts))]
        geom=set(faces)
        geom.update(edge for f in faces for edge in f.edges)
        geom.update(vertex for f in faces for vertex in f.verts)
        bmesh.ops.bisect_plane(bm,geom=list(geom),dist=1e-6,
                              plane_co=point,plane_no=normal)
    removed=[]
    for f in bm.faces:
        x,y,z=f.calc_center_median()
        window=y<front and abs(x)<width+rake*(z-1.035) and (not inner or z>1.057)
        collar=z>collar_floor and abs(x)<(.119 if inner else .085)
        if inner and not (window or collar) or not inner and (window or collar):
            removed.append(f)
    bmesh.ops.delete(bm,geom=removed,context="FACES")
    bm.to_mesh(obj.data)
    bm.free()
    obj.data.update()


def _trousers_surface(trousers):
    trousers.data.calc_loop_triangles()
    positions=[v.co.copy() for v in trousers.data.vertices]
    triangles=[tuple(t.vertices) for t in trousers.data.loop_triangles]
    return BVHTree.FromPolygons(positions,triangles,all_triangles=True),positions,triangles


def _take_in_waist_uv(bm,asset,uv):
    tile=uniform_tile(asset)
    cx,cy=tile%2,tile//2
    for face in bm.faces:
        for loop in face.loops:
            u,v=loop[uv].uv
            u,v=u*2-cx,v*2-cy
            a,b=u*1024,v*1024
            for key in ("front","back"):
                x,y,w,h=PANELS[key]
                if x+9<a<x+w-9 and y+9<b<y+h-9:
                    row=ramp(1.055,1.493,loop.vert.co.z)
                    v=(y+12+(.37+.63*row)*(h-24))/1024
                    break
            loop[uv].uv=coat_uv(asset,u,v)


def _extend_waist(asset,trousers,coat,tier):
    """Extrude the existing waist edge, welding the coat body and skirt."""
    hem,clearance=COATS[asset]
    tree,positions,triangles=_trousers_surface(trousers)
    for group in trousers.vertex_groups:
        if group.name not in coat.vertex_groups:
            coat.vertex_groups.new(name=group.name)
    lookup={g.index:coat.vertex_groups[g.name].index for g in trousers.vertex_groups}
    basis=(Vector((1,0,0)),Vector((0,1,0)),Vector((0,0,1)))
    bm=bmesh.new()
    bm.from_mesh(coat.data)
    # In the fitted A-pose the cuffs can be below the waist. Include only
    # the torso faces, so neither cuff becomes a skirt edge.
    waist_faces=[face for face in bm.faces if min(v.co.z for v in face.verts)<WAIST
                 and all(abs(v.co.x)<WAIST_HALF_WIDTH for v in face.verts)]
    waist_geometry=set(waist_faces)
    waist_geometry.update(edge for face in waist_faces for edge in face.edges)
    waist_geometry.update(vertex for face in waist_faces for vertex in face.verts)
    bmesh.ops.bisect_plane(bm,geom=list(waist_geometry),dist=1e-7,
                          plane_co=(0,0,WAIST),plane_no=(0,0,1),clear_inner=True)
    boundary=[e for e in bm.edges if e.is_boundary and all(
        abs(v.co.z-WAIST)<7e-6 and abs(v.co.x)<WAIST_HALF_WIDTH for v in e.verts)]
    assert len(boundary)>8,(asset,tier,len(boundary))
    uv=bm.loops.layers.uv.verify()
    deform=bm.verts.layers.deform.verify()
    pelvis=coat.vertex_groups["pelvis"].index
    for vert in bm.verts:
        x,_,z=vert.co
        retain=ramp(WAIST+.021,WAIST+.101,z)*ramp(.246,.181,abs(x))
        if abs(x)>.173:
            retain=max(retain,ramp(.173,.236,abs(x)))
        if z<WAIST+.101 and abs(x)<.240 and retain<.999:
            weights=vert[deform]
            for i,w in list(weights.items()):
                weights[i]=w*retain
            weights[pelvis]=weights.get(pelvis,0)+(1-retain)
    _take_in_waist_uv(bm,asset,uv)
    rows={}
    levels=(.16,.40,.67,1) if tier<=0 else (.22,.56,1) if tier==1 else (.37,1)

    def make_row(root,t):
        x,y,_=root.co
        sign=-1 if x<0 else 1
        z=WAIST+(hem-WAIST)*t+.027*t*ramp(.08,.02,abs(x))
        theta=Vector((sign*(abs(x)-.078)*1.23,y-.014,0)).normalized()
        center=Vector((sign*.106,.013,z))
        hit,_,index,_=tree.ray_cast(center+theta*.34,-theta,.36)
        weights={}
        if hit is not None:
            vertices=triangles[index]
            bary=barycentric_transform(hit,*(positions[i] for i in vertices),*basis)
            for i,w in zip(vertices,bary):
                for group in trousers.data.vertices[i].groups:
                    key=lookup[group.group]
                    weights[key]=weights.get(key,0)+max(0,w)*group.weight
        else:
            hit=center+theta*.084
            weights={coat.vertex_groups["thigh."+("L" if sign>0 else "R")].index:1}
        wide=Vector((x*1.05,y*1.06,z))
        native=hit+theta*(clearance+.012*t)
        if y<-.025:
            native.x=sign*max(abs(native.x),.060+.022*t)
        if y>.035 and abs(x)<.045:
            native.x=sign*max(abs(native.x),.028+.017*t)
        point=wide.lerp(native,ramp(.0,.43,t))
        lift=ramp(.0,.34,t)
        merged={i:w*(1-lift) for i,w in root[deform].items()}
        for i,w in weights.items():
            merged[i]=merged.get(i,0)+w*lift
        active=sorted(((i,w) for i,w in merged.items() if w>.0008),key=lambda x:x[1],reverse=True)[:4]
        total=sum(w for _,w in active)
        v=bm.verts.new(point)
        for i,w in active:
            v[deform][i]=w/total
        return v

    for edge in boundary:
        for root in edge.verts:
            if root not in rows:
                rows[root]=(root,*(make_row(root,t) for t in levels))
    for edge in boundary:
        loop=edge.link_loops[0]
        a,b=loop.vert,loop.link_loop_next.vert
        back=a.co.y+b.co.y>.05
        vent=back and a.co.x*b.co.x<=0
        for k in range(len(levels)):
            if vent and k==len(levels)-1:
                break
            face=bm.faces.new((rows[b][k],rows[a][k],rows[a][k+1],rows[b][k+1]))
            face.smooth=True
            zone="back" if back else "front"
            for l in face.loops:
                x=l.vert.co.x
                u=.5+(-x if back else x)/.51
                v=.028+.35*ramp(hem,WAIST,l.vert.co.z)
                l[uv].uv=coat_uv(asset,*panel_uv(zone,u,v))
    bm.normal_update()
    bm.to_mesh(coat.data)
    bm.free()
    coat.data.update()


def _under_coat_mask(asset,trousers,coat):
    """Remove only inner faces fully shielded by the skirt, leaving vents lined."""
    hem,_=COATS[asset]
    tree=BVHTree.FromPolygons([v.co for v in coat.data.vertices],
                              [tuple(f.vertices) for f in coat.data.polygons])
    bm=bmesh.new()
    bm.from_mesh(trousers.data)
    hidden=[]
    for face in bm.faces:
        if not all(hem+.047<v.co.z<WAIST+.017 and abs(v.co.x)>.080 for v in face.verts):
            continue
        covered=True
        for vert in face.verts:
            p=vert.co
            d=Vector((p.x-(.106 if p.x>0 else -.106),p.y-.013,0)).normalized()
            hit,_,_,distance=tree.ray_cast(p+d*.004,d,.115)
            if hit is None or distance<.008:
                covered=False
                break
        if covered:
            hidden.append(face)
    bmesh.ops.delete(bm,geom=hidden,context="FACES")
    bm.to_mesh(trousers.data)
    bm.free()
    trousers.data.update()


def layered_coat(asset,jacket,trousers,group,mats,tier):
    """Upper shell, visible underlayer and two animated skirt vents."""
    coat=jacket.copy()
    coat.data=jacket.data.copy()
    group.objects.link(coat)
    if tier>=0:
        budget_part(coat,(1006,504,226,172)[tier])
    for p in coat.data.vertices:
        a=p.co
        edge=abs(a.x)
        depth=.014+.007*(1-ramp(1.12,1.37,a.z))*(1-ramp(.17,.38,edge))
        a+=p.normal*depth
    coat.data.update()
    _opening(coat,inner=False)
    _opening(jacket,inner=True)
    for v in jacket.data.vertices:
        if v.co.z<1.455 and abs(v.co.x)<.129:
            v.co.y+=.020*(1-ramp(1.388,1.455,v.co.z))
    jacket.data.update()
    if tier>=2:
        budget_part(jacket,104 if tier==2 else 86)
    coat.data.materials[0]=mats["overcoat_"+asset]
    _extend_waist(asset,trousers,coat,tier)
    _under_coat_mask(asset,trousers,coat)
    coat["wear_order"]=2
    jacket["wear_order"]=1
    coat["vented_tails"]=True
    return coat
