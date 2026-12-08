"""Worn hard surfaces. Bounds and anchors come from the original fitted slots."""

from math import copysign, cos, sin, tau

from mathutils import Vector
from ria_equipment_layout import equipment_uv
from roster_texture_layout import surface_uv


def category(role):
    lower=role.lower()
    if lower.endswith("_lens"):
        return "lens"
    if "helmet" in lower or "hardhat" in lower:
        return "helmet"
    if "visor" in lower or "goggles" in lower:
        return "visor"
    if any(k in lower for k in ("pack","rucksack","reactor","rack","powerrig","tank")) and "cartridge" not in lower:
        return "pack"
    if any(k in lower for k in ("scanner","injector","lamp","console")):
        return "instrument"
    if any(k in lower for k in ("pouch","roll","belt")):
        return "supply"
    return "armor"


def round_stack(g, bounds, rings, n):
    rows=[]
    for t,w,d,cy,material in rings:
        rows.append([bounds.point(.5+.5*w*cos(j*tau/n),cy+.5*d*sin(j*tau/n),t) for j in range(n)])
    g.face(rows[0][::-1],rings[0][-1])
    for i,(a,b) in enumerate(zip(rows,rows[1:])):
        g.rings((a,b),rings[i][-1],close=False)
    g.face(rows[-1],rings[-1][-1])


def housing(g,b,profiles,tier,axis=2):
    """Loft a molded housing with radiused corners and an authored taper."""
    i,j=((1,2),(0,2),(0,1))[axis]
    rows=[]
    for t,w,d,corner,material in profiles:
        points=[]
        cut=corner
        flat=((-1+cut,-1),(1-cut,-1),(1,-1+cut),(1,1-cut),
              (1-cut,1),(-1+cut,1),(-1,1-cut),(-1,-1+cut))
        for u,v in flat:
            p=[.5,.5,.5]
            p[axis]=t
            p[i]=.5+.5*w*u
            p[j]=.5+.5*d*v
            points.append(b.point(*p))
        if axis==1:
            points.reverse()
        rows.append(points)
    g.face(rows[0][::-1],profiles[0][-1])
    for k,(a,c) in enumerate(zip(rows,rows[1:])):
        g.rings((a,c),profiles[k][-1],close=False)
    g.face(rows[-1],profiles[-1][-1])


def pack_shell(g,role,b,tier):
    fabric="Rucksack" in role or "Rescue" in role
    x,y,z=b.point(.5,.5,.5)
    dx,dy,dz=b.size
    mat="gear_fabric" if fabric else "gear_shell"
    # The back pad is narrower than the load, and the shell tapers at the hips.
    profiles=((0,.77,.71,.40,"gear_dark"),(.08,.92,.89,.27,mat),(.23,.98,.95,.21,mat),
              (.67,1,1,.22,mat),(.89,.88,.87,.35,mat),(1,.65,.76,.41,"gear_dark"))
    if tier==1:
        profiles=tuple(profiles[i] for i in (0,2,3,5))
    if tier>=2:
        profiles=tuple(profiles[i] for i in (0,2,5))
    housing(g,b,profiles,tier)
    if tier<=1:
        backing=b.sub((.16,.84),(-.045,.26),(.11,.90))
        housing(g,backing,((0,.80,.62,.39,"gear_dark"),(.16,1,1,.26,"gear_dark"),
                          (.86,.94,.91,.32,"gear_fabric"),(1,.72,.74,.42,"gear_dark")),tier)
    if "Sample" in role and tier<=1:
        for side in (-1,1):
            u=.5+side*.31
            radius=min(dx,dy)*.136
            g.tube(b.point(u,.95,.21),b.point(u,.95,.71),radius,radius*.85,"gear_alloy",8 if tier<=0 else 6)
    elif not fabric and tier<=1:
        plate=b.sub((.265,.735),(.976,1.08),(.59,.73))
        housing(g,plate,((0,.86,.78,.29,"gear_dark"),(.23,1,1,.27,"gear_shell"),
                        (1,.91,.88,.25,"gear_meter")),tier,axis=1)
    if fabric and tier<=1:
        bag=b.sub((.13,.87),(.828,1.05),(.17,.48))
        housing(g,bag,((0,.83,.61,.43,"gear_fabric"),(.21,1,.99,.36,"gear_fabric"),
                       (1,.85,.78,.33,"gear_dark")),tier)


def hardhat(g,b,tier):
    n=(20,14,10,8)[max(0,tier)]
    profile=((0,.91,.93,.50),(.09,1,1,.51),(.21,.94,.91,.53),(.50,.89,.87,.54),
             (.76,.75,.73,.55),(.94,.53,.52,.55),(1,.34,.33,.55))
    if tier==1:
        profile=tuple(profile[k] for k in (0,1,2,4,6))
    if tier>1:
        profile=tuple(profile[k] for k in (0,2,4,6))
    rows=[]
    for t,w,d,cy in profile:
        row=[]
        for j in range(n):
            c,s=cos(j*tau/n),sin(j*tau/n)
            brim=.13*(-s)**1.8 if t<.10 and s<0 else 0
            rib=.021*max(0,1-abs(c)*3)*sin(t*2.6)**2 if t>.25 else 0
            row.append(b.point(.5+w*.5*c,cy+d*.5*s-brim,t+rib))
        rows.append(row)
    g.rings(rows,"gear_shell",close=False)
    if tier<2:
        mid=b.axis(1,.5)
        inner=[(x*.965,mid+(y-mid)*.965,z+.004) for x,y,z in rows[0]]
        g.rings((inner,rows[0]),"gear_dark",close=False)
    g.face(rows[-1],"gear_shell")
    if tier<2:
        x,y,z=b.point(.5,.064,.265)
        dx,dy,dz=b.size
        g.block(x,y,z,dx*.34,dy*.185,dz*.20,"gear_alloy",.014 if tier<=0 else 0)
        g.block(x,y-dy*.092,z,dx*.237,dy*.038,dz*.119,"gear_meter",.006 if tier<=0 else 0)


def helmet(g,role,b,tier,skull):
    heavy="Heavy" in role
    n=(16,12,10,8)[max(0,tier)]
    # Elevation, half width, front/rear depth and applied forehead or jaw rake.
    profile=(((.00,.70,.65,.00),(.16,.91,.88,-.02),(.38,.96,.94,.01),
              (.57,.94,.96,.01),(.68,1,1,.01),(.81,.87,.84,.025),(.94,.65,.66,.025),
              (1,.36,.41,.018)) if heavy else
             ((.00,.77,.68,.24),(.20,.94,.87,.15),(.36,.99,.96,.02),
              (.53,1,1,-.012),(.72,.97,.97,-.018),(.84,.86,.86,-.012),(.95,.60,.64,0),
              (1,.24,.29,0)))
    if tier<0:
        n=24 if heavy else 28
    if tier==1:
        keep=(0,2,3,4,5,7)
    elif tier>=2:
        keep=(0,2,4,6,7)
    else:
        keep=tuple(range(len(profile)))
    rows=[]
    for i in keep:
        t,w,d,rake=profile[i]
        row=[]
        for j in range(n):
            c,s=cos(j*tau/n),sin(j*tau/n)
            power=.71 if heavy else .95
            front=max(0,-s)
            x=.5+.5*w*copysign(abs(c)**power,c)
            y=.525+.5*d*copysign(abs(s)**power,s)
            z=t+rake*front
            if heavy and i in (2,3,4):
                y-=front*(.034 if i==4 else .014)
                z+=.056*abs(c)*front
            point=Vector(b.point(x,y,z))
            # Keep the low-profile shell outside the fitted head at forehead,
            # jaw and ear. The dome above the scalp follows the authored crown.
            pivot=Vector((0,b.axis(1,.525),point.z))
            direction=(point-pivot).normalized()
            hit,_,_,_=skull.ray_cast(pivot+direction*.25,-direction,.24)
            if hit is not None:
                clearance=.023 if heavy else .019
                point+=direction*max(0,(hit-point).dot(direction)+clearance)
            row.append(point)
        rows.append(row)

    section=g.section
    glazed=set()
    for i,source in enumerate(keep[:-1]):
        if source in (2,3):
            for j in range(n):
                angle=(j+.5)*tau/n
                if sin(angle)<(-.62 if heavy else -.04):
                    glazed.add((i,j))
    for i,(a,c) in enumerate(zip(rows,rows[1:])):
        for j in range(n):
            k=(j+1)%n
            face=(a[j],a[k],c[k],c[j])
            front_arc=sin((j+.5)*tau/n)
            if not heavy and keep[i]<2 and front_arc<-.32:
                continue
            if (i,j) not in glazed:
                front=front_arc<-.35
                mat="gear_dark" if keep[i]==0 else "gear_alloy" if front and keep[i]==4 else "gear_shell"
                g.face(face,mat)
                continue
            inset=tuple((p.x*(.947 if heavy else .956),
                         p.y+(b.axis(1,.525)-p.y)*(.062 if heavy else .046),p.z) for p in face)
            g.section=section+"_Lens"
            g.face(inset,"gear_visor")
            g.section=section
            around=((i-1,j),(i,(j+1)%n),(i+1,j),(i,(j-1)%n))
            for edge,adjacent in enumerate(around):
                if adjacent not in glazed:
                    next_edge=(edge+1)%4
                    g.face((face[edge],face[next_edge],inset[next_edge],inset[edge]),"gear_dark")
    g.face(rows[-1],"gear_shell")
    if tier>=2:
        return
    if heavy:
        a,c=rows[keep.index(2)-1:keep.index(2)+1]
        for corner in (.625,.875):
            j=round(n*corner)-1
            bottom=[a[k].lerp(c[k],.23 if tier<=0 else .48) for k in range(j,j+3)]
            top=[a[k].lerp(c[k],.87) for k in range(j,j+3)]
            rim=bottom+top[::-1]
            center=sum(rim,Vector())/len(rim)
            direction=Vector((center.x,center.y-b.axis(1,.525),0)).normalized()
            outer=[center.lerp(p,.81)+direction*.018 for p in rim]
            g.face(outer,"gear_shell")
            for k in range(len(rim)):
                following=(k+1)%len(rim)
                g.face((rim[k],rim[following],outer[following],outer[k]),"gear_alloy")
        return
    # Pivot earcups and a short boom microphone lie behind the swept visor edge.
    for side in (-1,1):
        g.tube(b.point(.5+side*.496,.53,.394),b.point(.5+side*.567,.53,.394),
               .037,.030,"gear_dark",7 if tier<=0 else 5)
    points=[b.point(.01,.49,.33),b.point(.045,.27,.225),b.point(.23,.030,.27)]
    if tier<=0:
        g.tube(points[0],points[1],.007,.006,"gear_alloy",5)
    g.tube(points[1] if tier<=0 else points[0],points[2],.006,.005,"gear_dark",5)
    if tier<=0:
        tip=b.point(.31,.014,.268)
        g.tube(points[-1],tip,.010,.008,"gear_alloy",5)
        slot=b.sub((.35,.65),(-.033,.115),(.73,.85))
        housing(g,slot,((0,.86,.80,.34,"gear_dark"),(1,1,.90,.40,"gear_alloy")),tier,axis=1)


def research_visor(g,b,tier):
    steps=10 if tier<=0 else 8 if tier==1 else 6
    rows=[]
    for v in (0,.19,.86,1):
        row=[]
        for i in range(steps+1):
            u=i/steps
            side=abs(u-.5)*2
            y=.05+.815*side**2
            z=.16+.73*v+.08*side
            row.append(b.point(u,y,z))
        rows.append(row)
    section=g.section
    for band,(a,c) in enumerate(zip(rows,rows[1:])):
        for i in range(len(a)-1):
            patch=(a[i],a[i+1],c[i+1],c[i])
            if band!=1:
                g.face(patch,"gear_shell")
                continue
            inset=tuple((x*.993,y+.005,z) for x,y,z in patch)
            g.section=section+"_Lens"
            g.face(inset,"gear_visor")
            g.section=section
            for j in (0,2,*((3,) if i==0 else ()),*((1,) if i==len(a)-2 else ())):
                k=(j+1)%4
                g.face((patch[j],patch[k],inset[k],inset[j]),"gear_dark")
    for side in (-1,1):
        x,y,z=b.point(.5+side*.522,.766,.53)
        g.block(x,y,z,.017,.063,.026,"gear_alloy",.004 if tier<=0 else 0)
        if tier<2:
            g.beam((x,y+.026,z),(x-side*.004,y+.061,z-.022),.014,"gear_dark")


def pauldron(g,role,origin,elbow,cloth,tier):
    """Form a thin curved plate over the outer deltoid and trailing upper arm."""
    direction=(elbow-origin).normalized()
    front=Vector((0,-1,0))
    side=1 if origin.x>0 else -1
    exterior=front.cross(direction).normalized()*side
    heavy="Heavy" in role
    counts=(9,7,6,5)[max(0,tier)]
    axial=((- .025,.48),(.015,.91),(.067,1),(.112,.87),(.159,.50)) if heavy else (
           (-.018,.44),(.024,.84),(.071,.89),(.112,.44))
    if tier>1:
        axial=(axial[0],axial[len(axial)//2],axial[-1])
    def create(profiles,lame=False):
        shells=[[],[]]
        for distance,span in profiles:
            center=origin+direction*distance
            for layer,layers in enumerate(shells):
                row=[]
                for j in range(counts):
                    s=-1+2*j/(counts-1)
                    angle=s*(1.33 if heavy else 1.18)*(.83+.17*span)
                    normal=exterior*cos(angle)+front*sin(angle)
                    origin_ray=center+normal*.19
                    point,_,_,_=cloth.ray_cast(origin_ray,-normal,.225)
                    sleeve=(point-center).dot(normal) if point else .065
                    sleeve=max(.047,min(.103,sleeve))
                    thickness=(.017 if heavy else .012)*(1-abs(s)*.53)
                    if layer:
                        thickness-=.011 if heavy else .008
                    if lame:
                        thickness+=.011
                    cut=direction*(abs(s)**1.7)*(.021 if heavy else .010)
                    row.append(center+normal*(sleeve+thickness*span)+cut)
                layers.append(row)
        top,inner=shells
        for i,(a,b) in enumerate(zip(top,top[1:])):
            for j in range(counts-1):
                patch=(a[j],a[j+1],b[j+1],b[j])
                raw=(patch[1]-patch[0]).cross(patch[-1]-patch[0])
                if raw.dot(exterior+front*(j/(counts-1)-.5))<0:
                    patch=patch[::-1]
                g.face(patch,"gear_shell" if 0<j<counts-2 else "gear_dark")
        for i in range(len(top)-1):
            for j in (0,-1):
                rim=(top[i][j],top[i+1][j],inner[i+1][j],inner[i][j])
                g.face(rim if (j==0)==(side>0) else rim[::-1],"gear_dark")
        for i in (0,-1):
            for j in range(counts-1):
                rim=(top[i][j],top[i][j+1],inner[i][j+1],inner[i][j])
                g.face(rim if (i==0)==(side>0) else rim[::-1],"gear_dark")
    create(axial)
    if heavy and tier<=1:
        create(((.117,.67),(.148,.62),(.183,.43)),lame=True)


def build_accessory(g,role,b,tier):
    style=category(role)
    x,y,z=b.point(.5,.5,.5)
    dx,dy,dz=b.size
    edge=min(dx,dy)*(.25 if tier<=0 else .16 if tier==1 else .09)
    if style=="helmet":
        hardhat(g,b,tier)
        return
    if style=="visor":
        research_visor(g,b,tier)
        return
    if "CartridgeRack" in role:
        g.block(x,b.axis(1,.66),z,dx,dy*.64,dz,"gear_dark",edge)
        for i in range(3):
            u=(i+.5)/3
            g.tube(b.point(u,.26,.13),b.point(u,.26,.92),dx*.099,dx*.099,
                   "gear_shell" if i!=1 else "gear_alloy",6 if tier<=1 else 5)
        g.block(x,b.axis(1,.22),b.axis(2,.29),dx*.97,dy*.37,dz*.24,"gear_dark",edge*.37)
        return
    if "Respirator" in role:
        g.block(x,b.axis(1,.60),z,dx,dy*.86,dz,"gear_dark",edge)
        for side in (-1,1):
            u=.5+side*.23
            radius=min(dx,dz)*.207
            g.tube(b.point(u,.60,.50),b.point(u,.06,.50),radius,radius*.88,"gear_alloy",8 if tier<=0 else 6)
        return
    if style=="pack" and "Tank" in role:
        for shift in ((0,.5),(.50,1)):
            tank=b.sub(shift,(.10,1),(0,1))
            rows=((0,.55,.59,.54,"gear_dark"),(.10,.89,.88,.53,"gear_alloy"),
                  (.20,1,1,.50,"gear_shell"),(.84,1,1,.50,"gear_shell"),
                  (.96,.82,.82,.50,"gear_dark"),(1,.55,.53,.50,"gear_alloy"))
            if tier>=1:
                rows=tuple(rows[i] for i in (0,2,3,5))
            round_stack(g,tank,rows,(10,8,6,6)[max(0,tier)])
        if tier<2:
            g.block(x,b.axis(1,.13),z,dx*.92,dy*.35,dz*.49,"gear_dark",edge)
        return
    if style=="pack":
        pack_shell(g,role,b,tier)
        return
    if style=="supply":
        profiles=((0,.78,.72,.38,"gear_dark"),(.085,.93,.91,.30,"gear_shell"),
                  (.50,1,1,.25,"gear_shell"),(.86,.91,.94,.30,"gear_shell"),
                  (1,.78,.82,.31,"gear_dark"))
        if tier>=2:
            profiles=(profiles[0],profiles[2],profiles[-1])
        housing(g,b,profiles,tier)
        if tier<=1:
            widest=0 if dx>dy*.86 else 1
            if widest==0:
                latch=b.sub((.23,.77),(-.043,.16),(.48,.83))
                housing(g,latch,((0,.68,.81,.33,"gear_dark"),(.32,1,1,.35,"gear_alloy"),
                                (1,.88,.98,.34,"gear_dark")),tier)
            else:
                side=-1 if x<0 else 1
                g.block(x+side*.40*dx,y,b.axis(2,.65),dx*.24,dy*.66,dz*.40,"gear_dark",edge*.72)
        return
    if style=="instrument":
        profiles=((0,.70,.71,.40,"gear_dark"),(.14,.95,.88,.30,"gear_alloy"),(.26,1,1,.26,"gear_shell"),
                  (.76,.96,.94,.26,"gear_shell"),(1,.79,.78,.34,"gear_dark"))
        if tier>=2:
            profiles=(profiles[0],profiles[2],profiles[-1])
        housing(g,b,profiles,tier)
        if tier<2:
            display=b.sub((.12,.88),(-.13,.17),(.24,.85))
            housing(g,display,((0,.74,.73,.28,"gear_meter"),(.19,.91,.91,.31,"gear_dark"),
                              (1,1,1,.32,"gear_alloy")),tier,axis=1)
        return
    g.block(x,y,z,dx,dy,dz,"gear_shell",edge)


def project_equipment(obj,role,bounds,mats,mat_key):
    mesh=obj.data
    uv=mesh.uv_layers.active.data
    style=category(role)
    names=[mat.name.removeprefix("Colony_") for mat in mesh.materials]
    out=1 if style=="pack" else -1
    for face in mesh.polygons:
        kind=names[face.material_index]
        if kind=="gear_visor":
            face.material_index=0
            for loop in face.loop_indices:
                p=mesh.vertices[mesh.loops[loop].vertex_index].co
                u=(p.x-bounds.low[0])/bounds.size[0]
                v=(p.z-bounds.low[2])/bounds.size[2]
                uv[loop].uv=surface_uv("visor",u,v)
            continue
        face.material_index=0
        axis=max(range(3),key=lambda a:abs(face.normal[a]))
        i,j=((1,2),(0,2),(0,1))[axis]
        front=axis==1 and face.normal.y*out>.62
        if kind=="gear_meter" and front:
            panel="pack_screen" if style=="pack" else "scanner_screen"
        elif kind=="gear_shell" and (front or style=="supply" and axis==0):
            panel={"pack":"pack_cover","supply":"tool_case","instrument":"scanner_cover"}.get(style,"polymer")
            if role=="chest_shell":
                panel="pack_cover"
        else:
            panel=("alloy" if kind=="gear_alloy" else "gasket" if kind in ("gear_dark","gear_meter")
                   else "webbing" if kind=="gear_fabric" else "polymer")
        points=[mesh.vertices[mesh.loops[k].vertex_index].co for k in face.loop_indices]
        if kind=="gear_meter" and front:
            low_i,high_i=min(v[i] for v in points),max(v[i] for v in points)
            low_j,high_j=min(v[j] for v in points),max(v[j] for v in points)
        else:
            low_i,high_i=bounds.low[i],bounds.high[i]
            low_j,high_j=bounds.low[j],bounds.high[j]
        for loop,p in zip(face.loop_indices,points):
            u=(p[i]-low_i)/max(.001,high_i-low_i)
            v=(p[j]-low_j)/max(.001,high_j-low_j)
            if front and kind=="gear_meter" and ("Lamp" in role or "Hardhat" in role):
                uv[loop].uv=equipment_uv("pack_screen",.117+.050*u,.35+.28*v)
            else:
                uv[loop].uv=equipment_uv(panel,1-u if style=="pack" else u,v)
    mesh.materials.clear()
    mesh.materials.append(mats[mat_key])
