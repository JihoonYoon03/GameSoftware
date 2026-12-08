"""Fitted two-lobe gloves and role-specific boot lasts in the source bind pose."""

from dataclasses import dataclass
from math import copysign, cos, sin, tau

from mathutils import Vector
from mathutils.kdtree import KDTree

from build_legacy_prototypes import Form, objects, ramp, skinned
from roster_texture_layout import boot_uv, surface_uv

@dataclass(frozen=True)
class Last:
    length: float
    width: float
    toe_power: float
    stack: float
    throat: float
    cuff: float
    heel_step: float
    flex: float
    lug: float
    toe_cap: float


LASTS={
    "Player_Explorer":Last(1.08,1.03,.77,.044,.147,.254,.013,.013,.010,.012),
    "Mara_Medic":Last(.95,.99,.94,.033,.137,.259,.002,.008,.003,.007),
    "Kain_Guard":Last(1.02,.99,.68,.043,.151,.280,.014,.009,.007,.012),
    "NPC_Civilian":Last(.91,.98,1.04,.029,.129,.219,.001,.012,.002,.004),
    "NPC_HeavyCombat":Last(1.12,1.14,.53,.058,.163,.282,.011,.005,.010,.021),
    "NPC_Miner":Last(1.07,1.16,.61,.054,.154,.292,.022,.005,.012,.022),
    "NPC_Pilot":Last(.99,.92,.95,.029,.147,.266,.001,.014,.001,.006),
    "NPC_Researcher":Last(1.04,.97,.79,.037,.136,.238,.007,.010,.006,.010),
}


def assign_pair(obj,rig,prefix,names,factor):
    link,end=[obj.vertex_groups.new(name="mixamorig:"+prefix+b) for b in names]
    for v in obj.data.vertices:
        w=factor(v.co)
        if w>0:
            end.add([v.index],w,"REPLACE")
        if w<1:
            link.add([v.index],1-w,"REPLACE")
    skinned(obj,rig)


def gloves(group,source_rig,mats,tier,sign):
    g=Form()
    g.section="mitt"
    side="Left" if sign>0 else "Right"
    key="roster_gloves"
    n=(12,10,8,8)[max(0,tier)]
    profiles=((.646,-.010,1.420,.030,.027),(.671,-.011,1.420,.033,.029),
              (.691,-.012,1.419,.037,.031),(.726,-.014,1.416,.039,.031),
              (.765,-.017,1.413,.036,.025),(.791,-.018,1.412,.025,.018),
              (.801,-.020,1.413,.012,.009))
    if tier>=2:
        profiles=tuple(profiles[i] for i in (0,2,3,4,6))
    root=next(i for i,p in enumerate(profiles) if p[0]==.691)
    rows=[]
    for x,y,z,w,h in profiles:
        rows.append([Vector((sign*x,y+w*cos(j*tau/n),z+h*sin(j*tau/n))) for j in range(n)])
    # Cut one window in the palm and use its perimeter as the root of the thumb.
    start,end=n//2-1,n//2+1
    for i,(a,b) in enumerate(zip(rows,rows[1:])):
        for j in range(n):
            if i==root and start<=j<end:
                continue
            k=(j+1)%n
            face=(a[j],a[k],b[k],b[j])
            g.face(face if sign>0 else face[::-1],key)
    g.face(rows[0][::-1] if sign>0 else rows[0],key)
    g.face(rows[-1] if sign>0 else rows[-1][::-1],key)
    rim=[*rows[root][start:end+1],*rows[root+1][start:end+1][::-1]]
    if sign<0:
        rim.reverse()
    center=sum(rim,Vector())/len(rim)
    normal=(rim[1]-rim[0]).cross(rim[-1]-rim[0]).normalized()
    angle=Vector((sign*.039,-.043,-.010))
    turn=normal.rotation_difference(angle.normalized())
    branch=[rim]
    for t,scale in ((.38,.90),(.78,.66),(1,.34)) if tier<=1 else ((.53,.79),(1,.38)):
        rotation=normal.rotation_difference(normal.lerp(angle.normalized(),t).normalized()).slerp(turn,t*.26)
        branch.append([center+angle*t+(rotation@(v-center))*scale for v in rim])
    g.rings(branch,key,close=False)
    g.face(branch[-1],key)
    obj,=objects(g,group,mats)
    uv=obj.data.uv_layers.active.data
    for face in obj.data.polygons:
        face.use_smooth=True
        axis=max(range(3),key=lambda i:abs(face.normal[i]))
        a,b=((1,2),(0,2),(1,0))[axis]
        for i in face.loop_indices:
            v=obj.data.vertices[obj.data.loops[i].vertex_index].co
            x=(abs(v.x)-.643)/.160
            if b==0:
                u,t=(v.y+.12)/.164,x
            else:
                u,t=(x if a==0 else (v.y+.12)/.164),(v.z-1.375)/.080
            uv[i].uv=surface_uv("gloves",u,t)
    assign_pair(obj,source_rig,side,("ForeArm","Hand"),lambda p:ramp(.643,.690,abs(p.x)))
    return obj


def boots(asset,group,source_rig,mats,tier):
    last=LASTS[asset]
    n=28 if tier<0 else (18,12,8,6)[tier]
    heavy=asset in ("NPC_HeavyCombat","NPC_Miner")
    # Sole perimeter, welt, toe shell, instep saddle, shaft and turned lining.
    # The last column aligns the shared atlas to the seams on each different last.
    rings=((0,-.074,.059,.127,.035),(.008,-.075,.064,.132,.067),
           (last.stack*.62,-.074,.067,.134,.15),(last.stack,-.074,.061,.129,.23),
           (last.stack+.023,-.070,.061,.122,.36),(last.stack+.051,-.050,.055,.099,.49),
           (last.throat,-.021,.052,.073,.61),(last.cuff-.037,.004,.054,.055,.76),
           (last.cuff,.006,.057,.059,.91),(last.cuff-.002,.006,.047,.049,.96),
           (last.cuff-.022,.006,.046,.048,.90))
    if tier==1:
        rings=tuple(rings[i] for i in (0,2,3,4,6,8,9,10))
    if tier>=2:
        rings=tuple(rings[i] for i in (0,3,5,8,9,10))
    for sign,side,prefix in ((1,"L","Left"),(-1,"R","Right")):
        g=Form()
        g.section="boot."+side
        key="roster_footwear"
        rows=[]
        coords=[]
        for z,cy,wx,wy,tex_v in rings:
            t=1-ramp(last.stack+.028,last.throat+.015,z)
            shape=1+(last.toe_power-1)*t
            wx*=1+(last.width-1)*t
            wy*=1+(last.length-1)*t
            row=[]
            for j in range(n):
                a=j*tau/n
                xx,yy=cos(a),sin(a)
                front=max(0,-yy)
                back=max(0,yy)
                waist=(1-abs(yy+.13))**2 if -.8<yy<.65 else 0
                width=wx*(1-t*(.21 if xx<0 else .10)*waist+.10*t*front)
                lug=last.lug*(j%2)*(1-ramp(.012,last.stack,z)) if tier<=1 else 0
                offset=.012*front*t-.008*back*t
                rise=(last.heel_step*waist+last.flex*front**3)*(1-ramp(.012,last.stack+.03,z))
                armor=last.toe_cap*front**2*ramp(.23,.36,tex_v)*(1-ramp(.36,.53,tex_v))
                guard=(.009 if heavy else .004)*back*ramp(.23,.44,tex_v)*(1-ramp(.50,.80,tex_v))
                collar_drop=(.010 if asset=="NPC_Civilian" else .018 if asset=="NPC_Pilot" else .009)
                collar=-collar_drop*front*ramp(.76,.91,tex_v)
                if asset in ("NPC_Civilian","NPC_Researcher"):
                    collar-=.015*abs(xx)**4*ramp(.76,.91,tex_v)
                saddle=(.008 if asset in ("Kain_Guard","NPC_HeavyCombat") else .003)
                saddle*=abs(xx)**3*ramp(.32,.49,tex_v)*(1-ramp(.62,.76,tex_v))
                point=Vector((sign*(.107+offset+copysign(abs(xx)**shape,xx)*(width+lug)),
                              cy+copysign(abs(yy)**shape,yy)*(wy+lug*.50)+guard-saddle,
                              z+rise+armor+collar))
                row.append(point)
                coords.append((point,j/n,tex_v))
            rows.append(row if sign>0 else row[::-1])
        g.face(rows[0][::-1],key)
        g.rings(rows,key,close=False)
        obj,=objects(g,group,mats)
        nearest=KDTree(len(coords))
        for i,(v,_,_) in enumerate(coords):
            nearest.insert(v,i)
        nearest.balance()
        uv=obj.data.uv_layers.active.data
        for face in obj.data.polygons:
            face.use_smooth=True
            pairs=[]
            for i in face.loop_indices:
                v=obj.data.vertices[obj.data.loops[i].vertex_index].co
                if len(face.vertices)==n:
                    pairs.append((.5+(v.x-sign*.107)/.15,.025+.08*((v.y+.21)/.28)))
                else:
                    _,j,_=nearest.find(v)
                    pairs.append(coords[j][1:])
            wraps=max(t[0] for t in pairs)-min(t[0] for t in pairs)>.55 and len(pairs)==4
            for loop,(u,v) in zip(face.loop_indices,pairs):
                uv[loop].uv=boot_uv(asset,u+int(wraps and u<.4),v)
        obj.data.set_sharp_from_angle(angle=.70)
        obj["footwear_profile"]=asset
        obj["boot_collar_m"]=last.cuff
        assign_pair(obj,source_rig,prefix,("Foot","Leg"),lambda p:ramp(.108,.237,p.z)*.94)
        yield obj["asset_id"],obj
