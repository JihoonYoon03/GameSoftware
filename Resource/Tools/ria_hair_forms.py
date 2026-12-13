"""Guide curves for Ria's swept crop, in scalp-polar degrees."""

from dataclasses import dataclass
from math import atan2, cos, hypot, pi, radians, sin

from mathutils import Vector
from mathutils.bvhtree import BVHTree

from colony_building_forms import Form


@dataclass(frozen=True)
class Lock:
    tip_angle: float
    tip_drop: float
    sweep: float
    width: float
    root_drop: float = 6


# Fringe curves share a side part. The long tips cross toward the temple.
FRINGE = (
    Lock(-66, 76, -20, 17), Lock(-48, 58, -11, 17), Lock(-30, 48, 16, 18, 3),
    Lock(-13, 57, 39, 19, 3), Lock(3, 67, 48, 19, 3), Lock(19, 78, 62, 19, 4),
    Lock(35, 76, 67, 19, 5), Lock(51, 81, 66, 17, 7), Lock(67, 88, 64, 18, 8),
)
TEMPLES = (
    Lock(82, 99, 39, 16), Lock(96, 93, 30, 15), Lock(109, 99, 29, 16),
    Lock(-79, 92, -29, 16), Lock(-93, 89, -32, 15), Lock(-107, 100, -29, 17),
)
NAPE = (
    Lock(123, 111, 26, 17), Lock(138, 121, 22, 18), Lock(154, 129, 18, 18),
    Lock(171, 133, 19, 18), Lock(188, 129, 20, 18), Lock(204, 131, 18, 17),
    Lock(220, 124, 16, 18), Lock(235, 112, 15, 18),
)
# Finer locks break up the part, then follow the nearby larger groups.
CROWN = (
    Lock(-57, 47, -41, 23, 1), Lock(-19, 46, 24, 21, 1),
    Lock(29, 59, 64, 23, 1), Lock(69, 57, 51, 31, 1),
    Lock(121, 56, 37, 33, 1), Lock(170, 66, 28, 32, 1),
    Lock(220, 63, 16, 33, 1), Lock(-90, 54, -23, 27, 1),
)


def hair_forms(body, depsgraph, tier, guides=None, volume=None, knot=False, wave=None, length=None,
               scalp_clearance=0, ribbon_width=1):
    tree = BVHTree.FromObject(body, depsgraph)
    center = Vector((0, -.042, 1.686))
    g = Form()
    g.section = "hair"
    coordinates = []
    sections = guides or (FRINGE, TEMPLES, NAPE, CROWN)
    if tier == -1:
        samples = (0, .14, .29, .45, .59, .73, .86, 1)
    elif tier <= 1:
        samples = (0, .30, .62, 1)
    else:
        samples = (0, .48, 1)
        sections = (*sections[:3], sections[3][::2])
    lanes = (0, .5, 1) if tier <= 0 else (0, 1)
    key = "hair_shadow" if tier == 3 else "hair_ribbon"
    def point(a,p,relief):
        ray=Vector((sin(p)*sin(a), -sin(p)*cos(a), cos(p)))
        hit,_,_,_=tree.ray_cast(center,ray)
        assert hit is not None,(a,p)
        # Neighboring locks share the full silhouette through the crown and temple.
        shape=.006+.013*max(0,cos(p))**.91+.005*max(0,sin(a+.20))*sin(p)**1.35
        if volume:
            shape=volume(shape,a,p)
        margin=scalp_clearance*(.65+.35*max(0,cos(p)))
        return hit+ray*(shape+relief+margin)

    def add_ribbon(rows, reverse=False):
        for a,b in zip(rows,rows[1:]):
            for j in range(len(lanes)-1):
                face=(a[j], b[j], b[j+1], a[j+1])
                g.face(face[::-1] if reverse else face, key)

    for section, guides in enumerate(sections):
        for index, guide in enumerate(guides):
            name = ("Fringe", "Temple.L" if guide.tip_angle>0 else "Temple.R", "Nape", "Crown")[section]
            rows = []
            for v in samples:
                # The change in sweep occurs through the lock, gradually straightening at the tip.
                curve = v**.96 if section>=1 else v**1.21
                angle = guide.tip_angle-guide.sweep*(1-curve)
                drop = guide.root_drop+(guide.tip_drop-guide.root_drop)*(v**.93)
                width = guide.width*(.86+.34*sin(pi*v*.91))*(1.15 if tier>=1 else 1)*ribbon_width
                height = .0012*sin(pi*v)+.0006*cos(index*2.2+v*3)
                if section==0:
                    height+=.0028*sin(pi*v)*(.31+.69*max(0,cos(radians(guide.tip_angle-30))))
                if wave:
                    flutter,bend,lift=wave(section,index,v)
                    angle+=flutter
                    drop+=bend
                    height+=lift
                row = []
                for u in lanes:
                    offset = (u-.5)*2
                    a = radians(angle + offset*width)
                    p = radians(drop + offset*(3.7 if section<2 else 2.7)*v + (v-.4)*sin(index*2.3)*2)
                    pos=point(a,p,height+.0015*sin(pi*u)*sin(pi*v)**.5)
                    row.append(pos)
                    lane = (section + index % 2) % 4
                    coordinates.append((pos, ((lane+.024+.952*u)/4, .025+.95*v), name))
                rows.append(row)
            add_ribbon(rows)
    # Two short cross-part locks continue the fringe over the crown's apex.
    # Their paths cross the apex in a tangent chart so the roots have no pole.
    for index in range(2):
        rows=[]
        for v in samples:
            row=[]
            x=-.255+.545*v
            y=(-.125+index*.206)+.066*sin(v*pi)-.15*v
            for u in lanes:
                offset=(u-.5)*(.239+.082*sin(pi*v))
                q=x-.21*offset
                r=y+offset
                pos=point(atan2(q,r),hypot(q,r),.0021*sin(pi*v)+.0012)
                row.append(pos)
                coordinates.append((pos, ((index+1+.024+.952*u)/4, .025+.95*v), "Crown"))
            rows.append(row)
        add_ribbon(rows,reverse=True)
    if knot:
        steps=8 if tier<=0 else 6
        rows=[]
        for row,(y,r) in enumerate(((.060,.017),(.071,.043),(.098,.040),(.116,.020)) if tier<=0
                                    else ((.065,.024),(.089,.041),(.111,.025))):
            vertices=[]
            for j in range(steps):
                a=j*2*pi/steps
                fold=1-.084*sin(a*3+.61*row)
                q=Vector((r*cos(a)*fold,y+.005*sin(a+row*.66),1.648+r*.82*sin(a)*fold))
                vertices.append(q)
                coordinates.append((q,(.292+.144*j/steps,.19+.12*row),"Nape"))
            rows.append(vertices[::-1])
        g.rings(rows,key,close=True)
    if length=="ponytail":
        rows=[]
        for row,(y,z,r) in enumerate(((.087,1.654,.019),(.117,1.610,.027),(.142,1.55,.022),(.139,1.486,.006))):
            vertices=[]
            for j in range(8):
                a=j*pi/4
                q=Vector((r*cos(a),y+.72*r*sin(a),z))
                vertices.append(q)
                coordinates.append((q,(.268+.205*j/8,.17+.21*row),"Nape"))
            rows.append(vertices)
        g.rings(rows,key,close=True)
    if length=="bob":
        count=8 if tier<=1 else 6
        levels=(0,.37,.72,1) if tier<=1 else (0,.49,1)
        for i in range(count):
            turn=2*i/(count-1)-1
            rows=[]
            for v in levels:
                row=[]
                for u in lanes:
                    rim=u-.5
                    angle=radians(180+turn*(82+26*v)+rim*(36 if tier<=1 else 49))
                    top=point(angle,radians(67+7*abs(turn)),.005)
                    x=(.102+.012*sin(pi*v))*sin(angle)
                    y=-.038-(.104+.013*sin(pi*v))*cos(angle)
                    z=top.z-.135*v+.016*v*(1-abs(turn))+.005*v*rim
                    p=Vector((top.x*(1-v)+x*v,top.y*(1-v)+y*v,z))
                    row.append(p)
                    coordinates.append((p,(((i%4)+.028+.946*u)/4,.13+.84*v),"Nape"))
                rows.append(row)
            add_ribbon(rows)
    if length=="long":
        count=8 if tier<=1 else 6
        for i in range(count):
            side=-1 if i<count//2 else 1
            half=count//2 if side<0 else count-count//2
            track=(i if side<0 else i-count//2)/(half-1)
            path=((.067+.019*track,-.019-.043*track,1.701),
                  (.106+.023*track,-.047-.056*track,1.571),
                  (.134+.025*track,-.119-.037*track,1.445),
                  (.114+.037*track,-.183-.024*track,1.319+.051*track))
            rows=[]
            levels=(0,1,2,3) if tier<=1 else (0,1,3)
            for k in levels:
                x,y,z=path[k]
                v=k/3
                row=[]
                for u in lanes:
                    rim=u-.5
                    width=(.042+.008*sin(i+1))*(1-.31*v)
                    p=Vector((side*(x+rim*width*.62),
                              y+rim*width+.0038*sin(pi*u),
                              z+.011*rim*sin(i+2)))
                    row.append(p)
                    coordinates.append((p,(((i%4)+.028+.946*u)/4,.26+.71*v),
                                        "Length.L" if side>0 else "Length.R"))
                rows.append(row)
            add_ribbon(rows,reverse=side<0)
    return g, coordinates, center
