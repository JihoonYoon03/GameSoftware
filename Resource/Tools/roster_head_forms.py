"""Anatomical head sections and regional variants for the HUMAN_7H roster."""

from dataclasses import dataclass
from math import copysign, cos, exp, hypot, sin, tau

import bpy

from build_legacy_prototypes import ramp, skinned
from roster_face_layout import canonical_face_uv, face_uv


@dataclass(frozen=True)
class HeadForm:
    family: str
    build: str
    fullness: float
    jaw: float=0
    brow: float=0
    nose: float=0
    cheek: float=0
    occiput: float=0
    ear_height: float=0
    neck: float=0
    chin_setback: float=.006
    cheek_width_adjustment: float=0
    jaw_width_adjustment: float=0
    buccal_depth_adjustment: float=0


HEAD_FORMS={
    "Player_Explorer":HeadForm("masculine","athletic",.19,jaw=.002,nose=.002,cheek=.002,chin_setback=.0067,
                               cheek_width_adjustment=-.0010,jaw_width_adjustment=.0008,buccal_depth_adjustment=-.0006),
    "Mara_Medic":HeadForm("feminine","medium",.24,brow=-.001,cheek=.003,ear_height=.001,chin_setback=.0052,
                          buccal_depth_adjustment=.0018),
    "Kain_Guard":HeadForm("masculine","lean",.01,jaw=.003,brow=.002,nose=.004,occiput=-.002,chin_setback=.0073,
                          cheek_width_adjustment=-.0020,jaw_width_adjustment=-.0014,buccal_depth_adjustment=-.0017),
    "NPC_Civilian":HeadForm("feminine","full",.94,jaw=.001,cheek=.002,nose=-.001,neck=.002,chin_setback=.0051,
                            cheek_width_adjustment=.0010,jaw_width_adjustment=-.0018,buccal_depth_adjustment=.0021),
    "NPC_HeavyCombat":HeadForm("masculine","muscular",.37,jaw=.006,brow=.003,nose=.002,neck=.007,chin_setback=.0067,
                               cheek_width_adjustment=-.0007,jaw_width_adjustment=.0016),
    "NPC_Miner":HeadForm("masculine","full",.88,jaw=.002,nose=.001,cheek=.001,occiput=.003,neck=.004,chin_setback=.0065,
                         cheek_width_adjustment=.0011,jaw_width_adjustment=-.0017,buccal_depth_adjustment=.0017),
    "NPC_Pilot":HeadForm("feminine","lean",0,jaw=-.002,nose=-.002,occiput=-.002,ear_height=-.0015,chin_setback=.0045,
                         cheek_width_adjustment=-.00015,jaw_width_adjustment=-.0008,buccal_depth_adjustment=.00225),
    "NPC_Researcher":HeadForm("masculine","medium",.28,jaw=-.003,brow=-.002,cheek=.001,ear_height=.002,chin_setback=.0061),
}

# Height, half width, front, lateral center and posterior extent in meters.
# The cervical section flows into the jaw and occiput before the skull widens.
SECTIONS=(
    (1.500,.056,-.056,.004,.061), (1.516,.052,-.050,.005,.059),
    (1.532,.046,-.044,.004,.053), (1.550,.043,-.044,.005,.050),
    (1.566,.044,-.052,.006,.051), (1.580,.047,-.063,.006,.053),
    (1.591,.052,-.090,.005,.055), (1.600,.057,-.116,.004,.058),
    (1.609,.062,-.126,.003,.062), (1.618,.065,-.123,.002,.067),
    (1.629,.068,-.124,.001,.072), (1.639,.070,-.121,-.001,.075),
    (1.652,.072,-.121,-.004,.077), (1.657,.0735,-.122,-.006,.079),
    (1.667,.075,-.123,-.010,.081), (1.677,.076,-.124,-.013,.082),
    (1.687,.0768,-.125,-.014,.083), (1.698,.0774,-.125,-.014,.083),
    (1.709,.078,-.126,-.014,.084), (1.721,.078,-.125,-.013,.085),
    (1.735,.078,-.126,-.011,.084), (1.749,.077,-.123,-.008,.081),
    (1.762,.073,-.113,-.006,.074), (1.774,.065,-.098,-.004,.065),
    (1.785,.053,-.079,-.003,.050), (1.796,.033,-.054,-.002,.033),
)
DETAIL_SECTIONS=(0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25)
MEDIUM_SECTIONS=(0,1,3,5,7,8,10,12,13,14,15,16,17,18,20,22,24,25)
DISTANT_SECTIONS=(0,3,5,7,10,13,15,18,21,23,25)
SHADOW_SECTIONS=(0,3,6,9,13,16,20,23,25)
SKULL_SETBACK=.007

# The side drawing places the break beneath the tip in a short span, with a
# nearly straight dorsum between the tip and the recessed nasal root.
NASAL_RELIEF=(
    (1.641,0), (1.652,.0050), (1.657,.0272), (1.667,.0318),
    (1.677,.0242), (1.687,.0166), (1.698,.0084), (1.709,.0018), (1.720,0),
)


def lobe(value,center,spread):
    return exp(-((value-center)/spread)**2)


def nasal_profile(z):
    if z<=NASAL_RELIEF[0][0] or z>=NASAL_RELIEF[-1][0]:
        return 0
    for (low,a),(high,b) in zip(NASAL_RELIEF,NASAL_RELIEF[1:]):
        if z<=high:
            return a+(b-a)*(z-low)/(high-low)


def section_point(row,angle,form):
    z,width,front,center,back=row
    vault=SKULL_SETBACK*ramp(1.704,1.765,z)
    across=sin(angle)
    depth=cos(angle)
    lateral=abs(across)
    masculine=form.family=="masculine"
    full=form.fullness
    jaw=(.0048 if masculine else -.0037)+form.jaw
    jaw_zone=lobe(z,1.618,.039)*lateral**1.4
    neck_zone=1-ramp(1.515,1.598,z)
    cheek_zone=lobe(z,1.641,.051)*lateral**1.6
    width+=jaw*jaw_zone+.0072*full*cheek_zone
    width+=neck_zone*((.0035 if masculine else -.0025)+form.neck+full*.003)
    width+=(.001 if masculine else -.001)*lobe(z,1.728,.041)
    width+=(0 if masculine else .0009)*lobe(z,1.669,.029)*lateral**2
    x=width*across
    if depth>=0:
        rounding=.33-.22*ramp(1.710,1.790,z)
        y=center+(front-center)*depth*(1+rounding*(1-depth))
        # Orbital rim and cheek form are lateral to the bridge. The eyelids
        # project slightly within the wider, recessed orbit.
        cheek=lobe(abs(x),.055,.023)*lobe(z,1.669,.027)
        buccal=lobe(abs(x),.046,.027)*lobe(z,1.640,.032)
        orbit=lobe(abs(x),.033,.019)*lobe(z,1.688,.014)
        lid=lobe(abs(x),.033,.017)*lobe(z,1.687,.006)
        brow=lobe(abs(x),.030,.034)*lobe(z,1.709,.010)
        frontal_plane=.0046*lobe(z,1.713,.017)+.0026*lobe(z,1.737,.020)
        nose_width=.019-.0055*ramp(1.661,1.704,z)
        nose=nasal_profile(z)*(1+form.nose/.027)*lobe(x,0,nose_width)
        ala=(.0085+.005*full)*lobe(abs(x),.017,.010)*lobe(z,1.655,.010)
        lip=.006*lobe(x,0,.029)*lobe(z,1.625,.0105)
        below_lip=.0046*lobe(x,0,.034)*lobe(z,1.617,.0054)
        chin=(.0060 if masculine else .0035)*lobe(x,0,.033 if masculine else .024)*lobe(z,1.603,.012)
        ridge=(.0118 if masculine else .0074)+form.brow
        y+=depth*(.009*orbit-.0048*lid-ridge*brow-frontal_plane-nose-ala-lip+below_lip-chin)
        y-=depth*((.0062+.56*form.cheek)*cheek+(.001+.008*full)*buccal)
        mental=ramp(1.578,1.599,z)*(1-ramp(1.609,1.620,z))
        y+=form.chin_setback*mental*depth**1.65*lobe(x,0,.049)
        # The fuller chin retains volume at its tip. Beneath it, the neck
        # recedes behind a raised submandibular plane that meets the jaw.
        chin_pad=ramp(1.598,1.606,z)*lobe(z,1.590,.017)
        y-=.007*full*depth*chin_pad*(.38+.62*lateral)
        jaw_floor=ramp(1.566,1.586,z)*(1-ramp(1.593,1.609,z))
        mental_height=ramp(1.566,1.603,z)*(1-ramp(1.609,1.625,z))
        z+=.0135*jaw_floor*depth**.65-.015*mental_height*depth**.95*lobe(x,0,.058)
    else:
        y=center+(back-center)*(-depth)**.87
        # Keep sagittal length in proportion to chin-to-crown height. The
        # deepest part of the occiput sits above the nuchal transition.
        y-=.020*(-depth)**1.3*ramp(1.568,1.658,z)*(1-.40*ramp(1.771,1.800,z))
        y+=(-depth)*((.006+form.occiput)*lobe(z,1.739,.044)+.003*full*lobe(z,1.555,.034))
        z-=.004*(-depth)**1.6*lobe(z,1.616,.040)
    gonion=(.011+(.003 if masculine else 0)-.003*full+form.jaw*.45)
    z+=gonion*lobe(z,1.612,.023)*lateral**2.1
    return x,y+vault,z


def head_geometry(form,tier):
    indices=DETAIL_SECTIONS if tier<=0 else (MEDIUM_SECTIONS,DISTANT_SECTIONS,SHADOW_SECTIONS)[tier-1]
    steps=48 if tier<0 else (36,24,12,12)[tier]
    vertices=[]
    faces=[]
    for index in indices:
        for j in range(steps):
            regular=j*tau/steps
            angle=regular-.30*sin(regular)
            point=list(section_point(SECTIONS[index],angle,form))
            if tier==3 and index in (13,16):
                point[0]+=.009*sin(angle)**9
            vertices.append(tuple(point))
    ear_first,ear_last=indices.index(13),indices.index(18) if tier!=3 else -1
    ear_centers=(round(steps*.285),round(steps*.715))
    ear_columns={j for center in ear_centers for j in (center-1,center)}
    for row in range(len(indices)-1):
        for j in range(steps):
            if ear_first<=row<ear_last and j in ear_columns:
                continue
            k=(j+1)%steps
            faces.append((row*steps+j,row*steps+k,(row+1)*steps+k,(row+1)*steps+j))
    faces.append(tuple(reversed(range(steps))))
    pole=len(vertices)
    vertices.append((0,.001+form.occiput*.25+SKULL_SETBACK,1.805))
    start=(len(indices)-1)*steps
    faces.extend((start+j,start+(j+1)%steps,pole) for j in range(steps))

    if tier!=3:
        for center,side in zip(ear_centers,(1,-1)):
            first,last=center-1,center+1
            rim=[ear_first*steps+j for j in range(first,last+1)]
            rim.extend(row*steps+last for row in range(ear_first+1,ear_last+1))
            rim.extend(ear_last*steps+j for j in range(last-1,first-1,-1))
            rim.extend(row*steps+first for row in range(ear_last-1,ear_first,-1))
            loft_ear(vertices,faces,rim,side,form,tier)
    return vertices,faces


def loft_ear(vertices,faces,rim,side,form,tier):
    attach=[vertices[i] for i in rim]
    cy=sum(p[1] for p in attach)/len(attach)+.003
    cz=sum(p[2] for p in attach)/len(attach)
    lateral=max(abs(p[0]) for p in attach)+.0015
    max_y=max(abs(p[1]-cy) for p in attach)
    max_z=max(abs(p[2]-cz) for p in attach)
    last=rim
    # Round the attachment into a continuous oval, then roll the helix over
    # the recessed concha. The lobule narrows and sits nearer to the skull.
    sections=((1.08,1.06,.002),(.98,1.0,.015),(.64,.70,.012),(.31,.43,.006)) if tier<=0 else (
        (1.00,1.01,.012),(.57,.63,.006)) if tier==1 else ((.91,.95,.011),)
    for radius_y,radius_z,projection in sections:
        start=len(vertices)
        for x,y,z in attach:
            across,up=(y-cy)/max_y,(z-cz)/max_z
            magnitude=hypot(across,up)
            across,up=across/magnitude,up/magnitude
            lobe_width=.75+.25*ramp(-1,.23,up)
            free_rim=(.26+.74*max(0,1-up*up)**.65)*(.52+.48*ramp(-.96,.46,across))
            vertices.append((side*(lateral+projection*free_rim),
                             cy+.005+.007*up+across*.0175*radius_y*lobe_width,
                             cz+up*.028*radius_z+form.ear_height))
        current=list(range(start,start+len(attach)))
        for j,k in enumerate(current):
            after=(j+1)%len(current)
            faces.append((last[j],last[after],current[after],k))
        last=current
    faces.append(tuple(last))


def neck_fit(point,reduction):
    x,y,z=point
    amount=min(reduction,max(0,z-1.516)*reduction/.072)
    return x,y+.020,z-amount


# The lining of every roster jacket meets this same neck ring.
COLLAR_HEIGHT=1.502
COLLAR_CENTER_Y=-.004
COLLAR_RADII=(.038,.038)


def fit_neck_to_collar(obj):
    neck=obj.vertex_groups["neck"]
    for vertex in obj.data.vertices:
        p=vertex.co
        z=p.z
        amount=1-ramp(1.516,1.546,z)
        if amount<=0:
            continue
        p.x*=1-.19*amount
        p.y+=(COLLAR_CENTER_Y+(p.y-.022)*.74-p.y)*amount
        p.z-=.010*(1-ramp(1.500,1.516,z))
        weights={g.group:g.weight*(1-amount) for g in vertex.groups}
        weights[neck.index]=weights.get(neck.index,0)+amount
        for index,weight in weights.items():
            group=obj.vertex_groups[index]
            if weight>.0001:
                group.add([vertex.index],weight,"REPLACE")
            else:
                group.remove([vertex.index])
    obj.data.update()
    obj["common_collar_fit"]=True


def refine_head_point(point,form):
    """Refine the crown-to-jaw proportions and blend the skull into the nape."""
    x,y,z=point
    medium=form.build=="medium"
    feminine=form.family=="feminine"
    if medium:
        cheek=ramp(.035,.071,abs(x))*lobe(z,1.672,.050)*(1-ramp(.002,.035,y))
        cheek*=ramp(1.585,1.622,z)*(1-ramp(1.707,1.746,z))
        x*=1-.039*cheek
    # Follow the frontal cheek width below the ears with a gradual return into
    # the temples and lower jaw. The central features and rear skull keep shape.
    if feminine:
        face_width=(.070-.014*form.fullness)*ramp(1.618,1.655,z)*(1-ramp(1.668,1.705,z))
    else:
        face_width=.022*ramp(1.630,1.649,z)*(1-ramp(1.671,1.707,z))
    width_edge=ramp(.034,.063,abs(x))*(1-ramp(.009,.052,y))*(1-ramp(.078,.098,abs(x)))
    x*=1-face_width*width_edge
    # Fit the lean, athletic, muscular and full profiles independently. Keep
    # buccal depth in front of the lower jaw and away from the mouth and ears.
    cheek_flank=ramp(.045,.065,abs(x))*(1-ramp(.011,.046,y))
    cheek_adjustment=form.cheek_width_adjustment*lobe(z,1.649,.021)
    jaw_adjustment=form.jaw_width_adjustment*lobe(z,1.613,.021)
    x+=copysign(1,x)*cheek_flank*(cheek_adjustment+jaw_adjustment)
    buccal=(ramp(.021,.042,abs(x))*(1-ramp(.051,.073,abs(x)))*
            lobe(z,1.643,.020)*(1-ramp(-.077,-.037,y)))
    y-=form.buccal_depth_adjustment*buccal
    # Ease the upper cranium into an oval and taper the lower face toward the
    # chin. The jaw narrowing fades behind the mandibular corner.
    crown=ramp(1.681,1.724,z)*(1-ramp(1.771,1.805,z))
    x*=1-(.034 if medium else .018)*crown
    jaw=ramp(1.564,1.599,z)*(1-ramp(1.624,1.658,z))
    jaw*=ramp(.023,.050,abs(x))*(1-ramp(.003,.042,y))
    x*=1-(.079 if medium else .047)*jaw
    lower_jaw=ramp(1.571,1.602,z)*(1-ramp(1.626,1.652,z))
    chin_front=1-ramp(-.078,-.046,y)
    upper_neck=ramp(1.519,1.554,z)*(1-ramp(1.591,1.625,z))
    # Set the neck just below the jaw independently of the collar and crown.
    x*=1+(-.096 if feminine else .085)*upper_neck
    jaw_height=0.0
    if feminine:
        # Keep a small rounded tip and let the cheek-to-jaw line taper toward it.
        edge=ramp(.021,.052,abs(x))*(1-ramp(.003,.039,y))
        x*=1-(.116-.033*form.fullness)*lower_jaw*edge
        jaw_height=.0050*lower_jaw*ramp(.006,.031,abs(x))*chin_front
        chin_tip=ramp(1.571,1.586,z)*(1-ramp(1.598,1.616,z))
        jaw_height-=.0040*chin_tip*(1-ramp(.006,.033,abs(x)))*chin_front
    else:
        # Give the flatter chin edge a little more width and round its corners.
        corner=ramp(.011,.037,abs(x))*(1-ramp(.042,.064,abs(x)))
        chin_corner=lower_jaw*corner*chin_front
        x*=1+.079*chin_corner
        jaw_height=-.0044*chin_corner
    # Fill only the center between the nasal base and the upper lip. The
    # underside of the tip and the turn into the nostrils keep their depth.
    philtrum=ramp(1.629,1.639,z)*(1-ramp(1.639,1.650,z))
    philtrum*=(1-ramp(.007,.030,abs(x)))*(1-ramp(-.094,-.065,y))
    y-=.0063*philtrum
    # Retain the occipital crown and the lower collar. The trim tapers just
    # below the ear and wraps toward the posterolateral jaw/neck junction.
    nape=ramp(1.531,1.583,z)*(1-ramp(1.613,1.659,z))
    side=ramp(.005,.047,y)
    x*=1-.055*nape*side
    rear=ramp(.002,.044,y)
    y-=.0142*nape*rear
    # Extend the front chin without moving the mouth or pulling down the neck.
    chin=ramp(1.569,1.588,z)*(1-ramp(1.599,1.625,z))
    chin*=(1-ramp(.022,.063,abs(x)))*(1-ramp(-.071,-.043,y))
    # Fill the last ring under the crown so the frontal cap turns more gently.
    z+=.0027*lobe(z,1.796,.008)-.0015*ramp(1.797,1.805,z)
    z+=jaw_height-.0070*chin
    return x,y,z


def head_mesh(group,form,tier,neck_reduction,material=None,style=None,rig=None):
    points,polygons=head_geometry(form,tier)
    surface=[refine_head_point(p,form) for p in points]
    mesh=bpy.data.meshes.new("Anatomical head" if rig else "Scalp fitting surface")
    mesh.from_pydata([neck_fit(p,neck_reduction) for p in surface] if rig else surface,[],polygons)
    mesh.update()
    obj=bpy.data.objects.new(mesh.name,mesh)
    group.objects.link(obj)
    if rig is None:
        return obj
    mesh.materials.append(material)
    chart=mesh.uv_layers.new(name="Portrait UV").data
    for face in mesh.polygons:
        face.use_smooth=True
        uv=[canonical_face_uv(points[i],0) for i in face.vertices]
        seam=max(u for u,_ in uv)-min(u for u,_ in uv)>.5
        back=round(sum(u for u,_ in uv)/len(uv))
        for j,(u,v) in zip(face.loop_indices,uv):
            chart[j].uv=face_uv(style,back if seam and abs(u-back)>.5 else u,v)
    mesh.update()
    normals=[]
    for vertex,(x,y,z) in zip(mesh.vertices,points):
        normal=vertex.normal.copy()
        # Soften the shading across the small subnasal turn while keeping
        # its profile edge and the volume of the alae.
        under_tip=lobe(z,1.655,.009)*lobe(x,0,.028)*(1-ramp(-.108,-.074,y))
        normal.z-=min(0,normal.z)*under_tip*.62
        normals.append(normal.normalized())
    mesh.normals_split_custom_set_from_vertices(normals)
    head,neck,chest=[obj.vertex_groups.new(name="mixamorig:"+bone) for bone in ("Head","Neck","Spine2")]
    for vertex,point in zip(mesh.vertices,points):
        _,y,z=point
        ahead=1-ramp(-.061,.016,y)
        upper=ramp(1.536,1.605,z+.019*ahead)
        lower=(1-upper)*(1-ramp(1.499,1.536,z))*.76
        for group,weight in ((head,upper),(neck,1-upper-lower),(chest,lower)):
            if weight>.0001:
                group.add([vertex.index],weight,"REPLACE")
    obj["head_family"]=form.family
    obj["head_build"]=form.build
    obj["face_style"]=style
    return skinned(obj,rig)
