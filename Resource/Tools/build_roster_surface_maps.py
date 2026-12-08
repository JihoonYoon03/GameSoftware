"""Paint the eight fitted uniforms and shared skin, glass, glove and footwear atlases."""

from math import tau
from pathlib import Path

import numpy as np

from build_colony_textures import blend, normal, rgb, step
from build_ria_equipment_maps import box
from build_shared_effect_textures import noise
from human_sheet_maps import write_png
from roster_face_layout import FACES, PADDING, TILE_SIZE
from roster_texture_layout import PANELS, ROSTER, SURFACES

SIZE=1024
ROOT=Path(__file__).resolve().parents[1]/"Export/Textures/Prototypes"

# Torso cloth, reinforced insert, trouser twill, footwear upper, toe shield.
LOOK_COLORS=(
    ((93,123,122),(188,155,83),(76,96,94),(98,110,102),(58,78,77)),
    ((175,191,182),(82,151,143),(73,121,116),(138,162,150),(83,112,105)),
    ((64,90,110),(100,124,137),(56,76,94),(63,83,91),(40,52,61)),
    ((134,86,78),(159,111,90),(101,109,108),(139,109,84),(104,76,59)),
    ((80,89,83),(138,112,75),(72,85,80),(77,84,72),(42,53,49)),
    ((84,103,93),(203,149,58),(83,99,90),(109,96,76),(69,59,49)),
    ((110,137,151),(157,170,176),(75,104,124),(83,113,131),(54,73,92)),
    ((147,136,96),(117,124,91),(100,105,83),(124,108,79),(73,71,52)),
)


def stripe(v,y,w):
    return 1-step(w*.71,w,abs(v-y))


def stitch(s,t,m):
    return m*step(.34,.56,np.mod(s*51,1))*(.74+.26*np.cos(t*90))


def samples(w,h,padding):
    u=np.clip((np.arange(w)+.5-padding)/(w-2*padding),0,1)
    v=np.clip(1-(np.arange(h)+.5-padding)/(h-2*padding),0,1)
    return np.meshgrid(u,v)


def blank():
    return (np.zeros((SIZE,SIZE,3),np.float32),np.zeros((SIZE,SIZE),np.float32),
            np.zeros((SIZE,SIZE,3),np.float32))


def write(name,canvas):
    base,height,orm=canvas
    for channel,data in (("BaseColor",base),("Normal",normal(height,32)),("ORM",orm)):
        write_png(ROOT/f"{name}_{channel}.png",data)


def uniform_patch(index,zone,u,v,rng):
    base_color,accent,pants,*_=LOOK_COLORS[index]
    pigment=pants if zone.startswith("pants") else accent if zone=="shoulder" else base_color
    fine=noise(rng,u,v,99,131)-.5
    weave=np.sin(tau*(u*99+v*82))*np.cos(tau*(u*91-v*80))
    color=rgb(pigment)+(.024*fine+.009*weave)[...,None]
    normal_height=.008*fine+.009*weave
    occlusion=np.full_like(u,.975)
    roughness=np.full_like(u,.79)
    metal=np.zeros_like(u)
    seam=np.zeros_like(u)
    reinforcement=np.zeros_like(u)
    tape=np.zeros_like(u)
    pocket=np.zeros_like(u)
    cx=abs(u-.5)
    if zone in ("front","back"):
        if index==0:
            reinforcement=step(.41,.45,v+.17*cx)*(1-step(.36,.43,cx))
            seam=stripe(v+.17*cx,.43,.010)
        elif index==1:
            reinforcement=step(.31,.36,v)*(1-step(.31,.39,cx))
            seam=stripe(v+.13*cx,.39,.009)
            tape=box(u,v,.74,.71,.26,.091,.020) if zone=="front" else box(u,v,.5,.74,.33,.087,.020)
        elif index==2:
            reinforcement=step(.47,.51,v)*step(.18,.26,cx)
            seam=stripe(v-.46*cx,.38,.010)
            pocket=box(u,v,.75,.51,.17,.09,.017) if zone=="front" else seam*.2
        elif index==3:
            seam=stripe(v-(.77+.38*cx),0,.012)
            reinforcement=step(.75,.79,v-.39*cx)*(1-step(.29,.34,cx))
            pocket=box(u,v,.73,.45,.19,.194,.033) if zone=="front" else seam*0
        elif index==4:
            reinforcement=step(.27,.31,v)*step(.11,.155,cx)
            seam=reinforcement*step(.71,.86,np.cos(tau*(v+.08*cx)*7))
        elif index==5:
            reinforcement=box(u,v,.5,.50,.65,.41,.06)
            tape=stripe(v+.10*cx,.61,.028)
            seam=stripe(v+.16*cx,.29,.012)
        elif index==6:
            reinforcement=step(.54,.57,v+.28*cx)*step(.13,.19,cx)
            seam=stripe(v+.23*cx,.54,.009)+stripe(v-.15*cx,.20,.012)
        else:
            seam=stripe(v+.09*cx,.29,.009)+stripe(v-.11*cx,.72,.010)
            reinforcement=step(.45,.48,v)*step(.23,.30,cx)
            pocket=box(u,v,.73,.27,.235,.161,.025) if zone=="front" else seam*0
        if zone=="front":
            zip_x=(.45,.56,.50,.345,.50,.50,.50,.59)[index]
            zip_center=zip_x+(.13 if index in (3,7) else 0)*(v-.5)
            zip_mask=stripe(u,zip_center,.018)
            teeth=stripe(u,zip_center,.006)*step(.35,.58,np.mod(v*76,1))
            seam=np.maximum(seam,zip_mask*.91)
            tape=np.maximum(tape,teeth*.65)
        seam=np.maximum(seam,stripe(v,.05,.015))
    if zone=="shoulder":
        seam=stripe(u,.07,.016)+stripe(u,.91,.018)
        if index in (0,1,5,6):
            tape=stripe(u,{0:.75,1:.69,5:.76,6:.82}[index],.033 if index==5 else .019)
        if index in (2,4):
            reinforcement=box(u,v,.60,.49,.58,.74,.086)
            seam=np.maximum(seam,reinforcement*step(.79,.88,np.cos(tau*u*6)))
        if index in (3,7):
            seam=np.maximum(seam,stripe(v,.29,.010))
    if zone=="sleeve":
        cuff=(.89,.79,.84,.86,.76,.83,.89,.82)[index]
        reinforcement=step(cuff,cuff+.023,u)
        seam=stripe(u,cuff-.012,.012)
        if index in (4,5):
            tape=stripe(u,cuff-.079,.019)
    if zone.startswith("pants"):
        seam=stripe(u,.50,.008)+stripe(v,.095,.012)
        if zone=="pants_front":
            if index in (0,2,4,5,6):
                height=(.22,.19,.22,.0,.29,.38,.15,.0)[index]
                for side in (-1,1):
                    reinforcement=np.maximum(reinforcement,box(u,v,.5+.215*side,.33,.223,height,.043))
                    pocket=np.maximum(pocket,box(u+.16*(v-.7),v,.5+.215*side,.706,.212,.127,.022))
                seam=np.maximum(seam,pocket*stripe(v,.742,.011))
            elif index in (1,3,7):
                pocket=np.maximum(box(u,v,.27,.79,.17,.060,.016),box(u,v,.73,.79,.17,.060,.016))
                seam=np.maximum(seam,stripe(u,.32,.008)*step(.12,.24,v))
            if index==5:
                tape=stripe(v,.145,.023)*(1-stripe(u,.5,.11))
            if index==6:
                reinforcement=np.maximum(reinforcement,step(.778,.825,v)*step(.19,.232,cx))
    if zone=="trim":
        seam=stripe(v,.12,.018)+stripe(v,.79,.018)
        reinforcement+=.57
    reinforced=rgb(pigment)*np.array((.63,.72,.74))
    if index in (1,3,7) and zone=="front":
        reinforced=rgb(accent)*.91
    edge=np.clip(seam,0,1)
    color=blend(color,reinforced,np.clip(reinforcement,0,1)*.8)
    color=blend(color,rgb(pigment)*.72,pocket*.65)
    color=blend(color,rgb((43,53,51)),edge*.67)
    color=blend(color,rgb((157,176,159) if index!=5 else (199,186,121)),tape*.82)
    sewing=stitch(u,v,edge)
    color=blend(color,rgb((159,161,137)),sewing*.36)
    normal_height+=.022*reinforcement-.037*edge+.019*sewing+.019*tape
    roughness-=.20*tape
    occlusion-=.20*edge
    return color,normal_height,np.stack((occlusion,roughness,metal),axis=-1)


def uniforms(rng):
    for group in range(2):
        atlas=blank()
        for tile in range(4):
            for zone,(x,y,w,h) in PANELS.items():
                xx=(tile%2)*512+x//2
                yy=(tile//2)*512+y//2
                w,h=w//2,h//2
                patch=uniform_patch(group*4+tile,zone,*samples(w,h,7),rng)
                for target,values in zip(atlas,patch):
                    target[SIZE-yy-h:SIZE-yy,xx:xx+w]=values
        write("Roster_Uniforms_"+("A" if group==0 else "B"),atlas)


def overcoats(rng):
    atlas=blank()
    for i,index in enumerate((1,7)):
        for zone,(x,y,w,h) in PANELS.items():
            yy=i*512+y//2
            h//=2
            u,v=samples(w,h,7)
            patch=uniform_patch(index,zone,u,v,rng)
            if zone in ("front","back"):
                textile=(143,172,160) if i==0 else (143,136,99)
                thread=noise(rng,u,v,105,138)-.5
                weave=np.sin(tau*(u*98+v*87))*np.cos(tau*(u*76-v*112))
                albedo=rgb(textile)+(.021*thread+.009*weave)[...,None]
                side=abs(u-.5)
                lapel=stripe(side,.100+.072*v,.009)*step(.41,.53,v) if zone=="front" else 0*u
                cut=stripe(side,.301+.029*v,.008)
                hem=stripe(v,.044,.014)
                pocket=box(u,v,.722,.297,.145,.148,.023) if zone=="front" else 0*u
                topstitch=stitch(v,u,np.maximum(cut,lapel))
                albedo=blend(albedo,rgb(textile)*.71,pocket*.73)
                albedo=blend(albedo,rgb(textile)*.64,np.maximum(cut,hem)*.72)
                albedo=blend(albedo,rgb(textile)*.56,lapel*.85)
                albedo=blend(albedo,rgb((163,177,155)),topstitch*.30)
                height=.007*thread+.006*weave-.029*cut+.016*topstitch+.012*hem+.016*pocket
                orm=np.stack((.987-.17*cut,.81+.029*thread,np.zeros_like(u)),axis=-1)
                patch=(albedo,height,orm)
            for a,values in zip(atlas,patch):
                a[SIZE-yy-h:SIZE-yy,x:x+w]=values
    write("Roster_Overcoats",atlas)


def footwear(rng):
    atlas=blank()
    for i,(_,_,_,upper,toe) in enumerate(LOOK_COLORS):
        u,v=samples(256,512,7)
        grit=noise(rng,u,v,86,101)-.5
        heel=stripe(u,.25,.13)*(1-step(.56,.64,v))*step(.18,.23,v)
        guard=stripe(u,.75,.22)*(1-step(.39 if i in (4,5) else .29,.43,v))
        welt=1-step(.217,.243,v)
        lug=step(.49,.70,np.cos(tau*u*(9 if i in (0,4,5) else 19)+10*v))
        tread=welt*lug*(1-step(.15,.19,v))
        if i in (2,4,5):
            loops=(stripe(v+.13*abs(u-.75),.59,.033)+stripe(v,.73,.039))*step(.48,.54,v)
        elif i==6:
            loops=stripe(u,.75,.025)*step(.44,.53,v)*(1-step(.83,.88,v))
        elif i==1:
            loops=stripe(u,.67,.029)*step(.48,.53,v)*(1-step(.83,.89,v))
        else:
            loops=stripe(v-.17*abs(u-.75),.67,.020)
        cuff=stripe(v,.89,.034 if i in (1,3,6) else .022)
        laces=box(u,v,.75,.64,.192,.27,.020)*step(.51,.73,np.cos(tau*(v+.16*abs(u-.75))*24)) if i in (0,3,7) else loops*0
        color=rgb(upper)+.029*grit[...,None]
        color=blend(color,rgb(toe),np.clip(guard+heel,0,1))
        color=blend(color,rgb((53,64,58)),np.clip(loops+cuff,0,1)*.83)
        color=blend(color,rgb((33,41,40)),welt)
        color=blend(color,rgb((71,78,68)),tread*.77)
        color=blend(color,rgb((145,147,130)),laces*.57)
        if i in (0,3,7):
            foam=(stripe(v,.194,.025)+stripe(v,.204,.011))*welt
            color=blend(color,rgb((104,120,101) if i==0 else (183,160,128) if i==3 else (116,112,82)),foam*.84)
        if i==5:
            tape=stripe(v,.69,.031)*(1-stripe(u,.75,.16))
            color=blend(color,rgb((180,150,75)),tape)
        relief=.011*grit+.028*guard+.047*tread+.017*laces+.025*loops
        orm=np.stack((.98-.19*tread,.68+.18*welt+.052*grit,np.zeros_like(u)),axis=-1)
        col,row=i%4,i//4
        for canvas,patch in zip(atlas,(color,relief,orm)):
            canvas[SIZE-(row+1)*512:SIZE-row*512,col*256:(col+1)*256]=patch
    write("Roster_Footwear",atlas)


def surfaces(rng):
    atlas=blank()
    for i,key in enumerate(SURFACES):
        u,v=samples(512,512,12)
        grain=noise(rng,u,v,147,151)-.5
        one=np.ones_like(u)
        if key=="skin":
            base=rgb((225,221,218))+.015*grain[...,None]
            height=.006*grain
            occ,rough,metal=.985*one,.72+.036*grain,0*one
        elif key=="visor":
            grad=.34+.56*step(.08,.88,v)
            base=blend(rgb((27,45,52)),rgb((60,114,134)),grad)
            lip=np.maximum(stripe(v,.09,.028),stripe(v,.89,.012))
            base=blend(base,rgb((32,52,59)),lip*.55)
            height=.008*lip+.0009*grain
            occ,rough,metal=.99-.06*lip,.17+.15*lip,.25*one
        elif key=="gloves":
            mesh=np.cos(tau*u*58)*np.sin(tau*v*66)
            zone=box(u,v,.51,.63,.60,.37,.07)
            pads=zone*step(.38,.70,np.cos(tau*v*8))
            welt=stripe(v,.125,.032)
            base=blend(rgb((96,111,108)),rgb((54,68,62)),np.maximum(pads*.68,welt))
            base+=.011*mesh[...,None]
            height=.014*mesh+.048*pads+.025*welt
            occ,rough,metal=.98-.14*welt,.83-.10*pads,0*one
        else:
            fibers=np.cos(tau*(u*91+.14*np.sin(v*8)))
            base=rgb((64,51,44))+.039*fibers[...,None]
            height=.005*fibers+.004*grain
            occ,rough,metal=.98*one,.70+.055*fibers,0*one
        for canvas,patch in zip(atlas,(base,height,np.stack((occ,rough,metal),axis=-1))):
            row,col=i//2,i%2
            canvas[SIZE-(row+1)*512:SIZE-row*512,col*512:(col+1)*512]=patch
    write("Roster_Surfaces",atlas)


def gaussian(u,v,x,y,w,h):
    return np.exp(-((u-x)/w)**2-((v-y)/h)**2)


def contour(x,knots,values):
    """Interpolate anatomical landmarks with continuous tangent directions."""
    knots,values=np.asarray(knots),np.asarray(values)
    slope=np.gradient(values,knots)
    i=np.clip(np.searchsorted(knots,x)-1,0,len(knots)-2)
    dx=knots[i+1]-knots[i]
    t=np.clip((x-knots[i])/dx,0,1)
    return ((2*t**3-3*t*t+1)*values[i]+(t**3-2*t*t+t)*dx*slope[i]
            +(-2*t**3+3*t*t)*values[i+1]+(t**3-t*t)*dx*slope[i+1])


def between(v,lower,upper,feather):
    return step(lower-feather,lower+feather,v)*(1-step(upper-feather,upper+feather,v))


def paint_eye(base,height,tone,u,v,style,side):
    eye=style.eye
    center=.5+side*.060
    t=(side*(u-center)/eye.width)+.5
    # Inner corner, upper tarsal arch, lower lid and external canthus each
    # have separate landmarks. The lateral lift is measured from the tear duct.
    medial=.629
    chord=medial+(eye.lift+side*.0015)*np.clip(t,0,1)
    upper=chord+eye.upper*contour(t,(0,.18,.43,.72,1),(0,.70,1,.62,0))
    lower=chord-eye.lower*contour(t,(0,.23,.54,.80,1),(0,.51,1,.62,0))
    gate=between(t,0,1,.023)
    aperture=between(v,lower,upper,.0026)*gate
    upper_edge=stripe(v,upper,.0050)*gate
    waterline=stripe(v,lower-.002,.0033)*gate
    fold_y=upper+eye.crease+.006*np.sin(np.pi*np.clip(t,0,1))
    fold=stripe(v,fold_y,.0037)*between(t,.12,.94,.105)
    lid_plane=between(v,upper+.004,fold_y+.009,.006)*gate
    complexion=tone*np.array((1.08,.96,.95))
    base=blend(base,complexion,lid_plane*.32)
    base=blend(base,tone*np.array((.80,.62,.61)),fold*.31)
    lash=upper_edge*(.45+.23*np.clip(t,0,1))
    if style.accents=="eye_liner":
        lash=np.maximum(lash,.71*upper_edge)
    base=blend(base,tone*np.array((.36,.27,.25)),lash)
    base=blend(base,tone*np.array((1.12,.84,.78)),waterline*.41)
    sclera=blend(rgb((138,112,106)),rgb((182,170,157)),step(.02,.35,t))
    lid_occlusion=step(.002,.013,upper-v)
    base=blend(base,sclera*(.82+.18*lid_occlusion[...,None]),aperture)

    iris_u=center+side*.0005
    iris_v=medial+eye.lift*.50+.002
    dx,dy=(u-iris_u)/.0105,(v-iris_v)/.0225
    radius=np.hypot(dx,dy)
    angle=np.arctan2(dy,dx)
    fibers=(.53+.22*np.sin(23*angle+7*radius)+.19*np.sin(47*angle-11*radius))
    color=blend(rgb(style.iris)*.62,rgb(style.iris)*1.27,np.clip(fibers,0,1))
    color=blend(rgb(style.iris)*.43,color,(1-step(.81,1,radius))*step(.37,.52,radius))
    base=blend(base,color,(1-step(.93,1.04,radius))*aperture)
    base=blend(base,rgb((23,19,18)),(1-step(.33,.44,radius))*aperture)
    glint=gaussian(u,v,iris_u-.0027,iris_v+.006,.0017,.0033)
    base=blend(base,rgb((219,213,194)),glint*aperture*.67)
    caruncle=gaussian(t,v,.047,medial-.001,.060,.0054)*gate
    base=blend(base,rgb((138,81,75)),caruncle*.62)
    height+=.0032*upper_edge+.0016*waterline-.0018*fold
    return base,aperture


def paint_brow(base,tone,u,v,style,side,rng):
    brow=style.brow
    columns=np.flatnonzero(between(side*(u[0]-.5),.024,.103,.006)>.0)
    rows=np.flatnonzero(between(v[:,0],min(brow.front,brow.tail)-brow.thickness,
                                brow.arch+brow.thickness,.005)>.0)
    patch=(slice(rows[0],rows[-1]+1),slice(columns[0],columns[-1]+1))
    u,v=u[patch],v[patch]
    t=(side*(u-.5)-.024)/.079
    crown=contour(t,(0,brow.peak*.55,brow.peak,1),
                  (brow.front,brow.front+.52*(brow.arch-brow.front),brow.arch,brow.tail))
    body=brow.thickness*contour(t,(0,.14,.53,.78,1),(.33,1,.76,.44,.01))
    mask=between(v,crown-body*.55,crown+body*.45,.0052)*between(t,.025,.975,.065)
    strands=np.zeros_like(u)
    for start in np.linspace(.01,.93,47):
        start+=rng.uniform(-.009,.009)
        strand=.094+.10*start
        along=(t-start)/strand
        rise=(1-np.clip(along,0,1))**1.15
        root=crown-body*(.32+rng.uniform(0,.28))
        strand_y=root+body*(1-rise)*(.90-.40*start)
        hair=between(along,0,1,.08)*stripe(v,strand_y,.0024-.0008*start)
        strands=np.maximum(strands,hair*rng.uniform(.39,.89))
    pigment=tone*np.array((.29,.25,.24))
    base[patch]=blend(base[patch],pigment,mask*(.41+.50*strands))


def paint_nose(base,height,tone,u,v,style):
    nose=style.nose
    # Warm midtones indicate the rounded tip and alar wings. Only the inset
    # nostril apertures take a dark color; the skin below stays a skin midtone.
    tip=gaussian(u,v,.5,.548,.029,.031)
    base=blend(base,tone*np.array((1.11,.94,.91)),tip*.42)
    base=blend(base,tone*np.array((1.09,1.025,1.005)),
               gaussian(u,v,.5,.488,.038,.024)*.34)
    for side in (-1,1):
        width=nose.breadth
        t=(side*(u-.5)-width*.48)/(width*.74)
        chord=.513+nose.wing_lift*np.clip(t,0,1)
        roof=chord+nose.opening*contour(t,(0,.23,.59,1),(0,.56,.42,0))
        floor=chord-nose.opening*contour(t,(0,.23,.60,1),(0,.23,.51,0))
        aperture=between(v,floor,roof,.0034)*between(t,.03,.96,.105)
        wing=gaussian(u,v,.5+side*width,.536,.015,.018)
        base=blend(base,tone*np.array((1.02,.89,.83)),wing*.27)
        base=blend(base,tone*np.array((.51,.35,.33)),aperture*.52)
        rim=stripe(v,roof,.0023)*between(t,.16,.88,.12)
        base=blend(base,tone*np.array((1.10,.94,.88)),rim*.20)
        # The two soft columns descend toward the peaks of the upper lip.
        column=.5+side*(.008+.006*(1-step(.440,.507,v)))
        ridge=gaussian(u,v,column,.476,.005,.022)
        base=blend(base,tone*np.array((1.05,1.01,.97)),ridge*.31)
        height+=.0014*ridge
    return base


def paint_lips(base,height,tone,u,v,style):
    lip=style.lip
    x=(u-.5)/(lip.width*.50*.85)
    a=np.abs(x)
    limit=1-step(.978,1.025,a)
    # The central upper-lip tubercle, paramedian peaks of Cupid's bow and
    # paired lower-lip rolls meet at the same two commissures.
    seam=.416+contour(a,(0,.28,.67,1),(-.002,.002,-.001,lip.corner))
    upper=seam+lip.upper*contour(a,(0,.25,.46,.72,1),(.61,.82,.64,.33,0))
    upper+=lip.bow*contour(a,(0,.25,.47,.74,1),(0,.76,.41,.12,0))
    lower=seam-lip.lower*contour(a,(0,.27,.55,.78,1),(.91,1,.83,.48,0))
    top=between(v,seam,upper,.0044)*limit
    bottom=between(v,lower,seam,.0052)*limit
    lip_color=tone*np.array((1.01,.77,.78))
    if style.accents=="eye_liner":
        lip_color=tone*np.array((.99,.62,.66))
    base=blend(base,lip_color*np.array((.89,.82,.82)),top*.73)
    base=blend(base,lip_color,bottom*.78)
    roll_y=seam-(seam-lower)*.47
    roll=gaussian(a,v,.24,roll_y,.58,.007)*bottom
    base=blend(base,lip_color*np.array((1.14,1.18,1.17)),roll*.52)
    folds=(.5+.5*np.sin((u+.009*np.sin(15*x+63*v))*tau*181))**4
    base=blend(base,lip_color*.72,folds*(top+bottom)*.085)
    parting=stripe(v,seam,.0025)*limit
    base=blend(base,tone*np.array((.57,.38,.38)),parting*(.60-.21*a.clip(0,1)))
    height+=.0027*top+.0038*roll-.0014*parting
    return base,top+bottom


def portrait(style,u,v,rng):
    pores=noise(rng,u,v,157,173)-.5
    tint=noise(rng,u,v,13,19)-.5
    tone=rgb(style.tone)
    base=tone+(.024*pores+.050*tint)[...,None]
    height=.0019*pores
    eye_oil=np.zeros_like(u)
    for side in (-1,1):
        cheek=gaussian(u,v,.5+side*.103,.526,.067,.056)
        base=blend(base,tone*np.array((1.12,.91,.86)),cheek*.34)
        base,eye_mask=paint_eye(base,height,tone,u,v,style,side)
        paint_brow(base,tone,u,v,style,side,rng)
        eye_oil=np.maximum(eye_oil,eye_mask)
    base=paint_nose(base,height,tone,u,v,style)
    base,lip_oil=paint_lips(base,height,tone,u,v,style)

    if style.accents in ("freckles","sunspots","cheek_marks"):
        count={"freckles":73,"sunspots":44,"cheek_marks":9}[style.accents]
        dots=np.zeros_like(u)
        for _ in range(count):
            x=.5+rng.uniform(-.159,.159)
            y=.546+rng.normal(0,.028)-.25*abs(x-.5)
            radius=rng.uniform(.0008,.004 if style.accents=="sunspots" else .0024)
            dots=np.maximum(dots,gaussian(u,v,x,y,radius,radius*2)*rng.uniform(.22,.69))
        base=blend(base,tone*np.array((.63,.49,.45)),dots)
    elif style.accents in ("temple_scar","brow_scar"):
        x,y=(.662,.690) if style.accents=="temple_scar" else (.438,.730)
        scar=gaussian(u,v,x+(v-y)*.26,y,.0032,.070 if x>.5 else .040)
        base=blend(base,tone*np.array((1.24,1.05,1.04)),scar*.61)
        height+=.004*scar
    elif style.accents=="stubble":
        beard=gaussian(u,v,.5,.359,.110,.082)*(1-gaussian(u,v,.5,.421,.060,.023))
        follicles=step(-.12,.33,pores)
        base=blend(base,tone*np.array((.56,.63,.65)),beard*(.22+.32*follicles))
        height+=.006*beard*follicles

    rough=.69+.029*pores-.24*eye_oil-.10*lip_oil
    occlusion=np.full_like(u,.995)
    return base,height,np.stack((occlusion,rough,np.zeros_like(u)),axis=-1)


def portraits():
    rng=np.random.default_rng(4878291)
    u,v=samples(TILE_SIZE,TILE_SIZE,PADDING)
    for group in range(3):
        atlas=blank()
        for slot,style in enumerate(tuple(FACES.values())[group*4:(group+1)*4]):
            x,y=TILE_SIZE*(slot%2),TILE_SIZE*(slot//2)
            patch=portrait(style,u,v,rng)
            for channel,pixels in zip(atlas,patch):
                channel[SIZE-y-TILE_SIZE:SIZE-y,x:x+TILE_SIZE]=pixels
        write(f"Roster_Portraits_{group+1}",atlas)


if __name__=="__main__":
    rng=np.random.default_rng(785643)
    ROOT.mkdir(parents=True,exist_ok=True)
    uniforms(rng)
    footwear(rng)
    surfaces(rng)
    overcoats(rng)
    portraits()
