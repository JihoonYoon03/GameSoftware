"""Surface layouts for the civilian Coupe prototype in metres, +X forward."""

from math import cos, sin, tau

from colony_building_forms import Form


def shell(g, stations, materials, cockpit=False):
    """Loft a section with a flat undertray, rounded haunch and crisp belt line."""
    rows = []
    for x, w, bottom, top in stations:
        outline = [(-.70,0),(.70,0),(.89,.10),(.986,.25),(1,.48),
                   (.974,.68),(.88,.88),(.69,1),(-.69,1),(-.88,.88),
                   (-.974,.68),(-1,.48),(-.986,.25),(-.89,.10)]
        if cockpit:
            fade=min(1.,max(0.,(x+1.04)/.30),max(0.,(.94-x)/.33))
            drop=.123*fade/(top-bottom)
            outline[8:8]=[(.62,1),(.51,1-drop),(-.51,1-drop),(-.62,1)]
        rows.append([(x,y*w,bottom+z*(top-bottom)) for y,z in outline])
    g.face(rows[0][::-1],materials[0])
    for lo,hi in zip(rows,rows[1:]):
        for i in range(len(lo)):
            j=(i+1)%len(lo)
            key=7 if cockpit and 7<=i<12 else i-4 if cockpit and i>=12 else i
            material=materials[0 if key in (0,1,2,11,12,13) else 2 if key in (4,9) else 1]
            if cockpit and i in (8,9,10) and -1.04<(lo[i][0]+hi[i][0])*.5<.94:
                material="undercoat"
            g.face((lo[i],lo[j],hi[j],hi[i]),material)
    g.face(rows[-1],materials[1])


def interval(rows, tier):
    if tier>1 or (tier==1 and len(rows)>7):
        return rows[::2]+[rows[-1]] if len(rows)%2==0 else rows[::2]
    return rows


def canopy(g, tier):
    g.section="canopy"
    # One continuous laminated shell and bonded surround. Stations carry the pillars.
    roof=[(-1.04,.57,.713,.782),(-.93,.574,.720,1.03),(-.72,.564,.726,1.270),
          (-.39,.566,.734,1.358),(-.09,.558,.735,1.373),(.18,.550,.722,1.348),
          (.288,.539,.710,1.309),(.355,.531,.696,1.263),(.57,.537,.662,1.089),
          (.89,.539,.612,.823),(.98,.519,.600,.697)]
    if tier>=2:
        roof=[roof[i] for i in (0,2,4,6,8,10)]
    bands=(-1,-.967,-.87,-.71,-.53,-.275,0,.275,.53,.71,.87,.967,1) if tier<=0 else (
        -1,-.94,-.74,-.42,0,.42,.74,.94,1)
    rows=[[(x,w*u,sill+(peak-sill)*max(0.,1-abs(u)**2.5)**.64) for u in bands]
          for x,w,sill,peak in roof]
    for j,(left,right) in enumerate(zip(rows,rows[1:])):
        for i,(a,b) in enumerate(zip(left,left[1:])):
            outer=i in (0,len(bands)-2)
            pillar=roof[j][0]==.288
            roof_skin=roof[j][0]<.288 and roof[j+1][0]>-.91 and abs((bands[i]+bands[i+1])*.5)<.43
            key="canopy_seal" if outer or pillar else "upper_trim" if roof_skin else "glazing"
            g.face((a,right[i],right[i+1],b),key)
    for row,reverse in ((rows[0],True),(rows[-1],False)):
        g.face(row[::-1] if reverse else row,"canopy_seal")
    if tier<2:
        for side in (-1,1):
            g.beam((.88,side*.484,.724),(.64,side*.447,.831),.015,"canopy_seal")


def bearing_pod(g, tier, front, side):
    x=(1.16 if front else -1.16)
    y=side*.688
    label=("frontpod" if front else "rearpod")+(".L" if side>0 else ".R")
    g.section=label
    profile=[(x-.55,.066,.276,.434),(x-.47,.153,.214,.527),
             (x-.26,.175,.187,.562),(x+.28,.164,.187,.544),
             (x+.47,.136,.207,.500),(x+.54,.071,.261,.430)]
    rows=profile if tier<=0 else [profile[0],profile[2],profile[3],profile[5]]
    shell(g,interval(rows,tier) if tier>=2 else rows,
          ("undercoat","pod_paint","upper_trim"))
    for i,(coords,key) in enumerate(g.sections[label]):
        g.sections[label][i]=([(a,b+y,c) for a,b,c in coords],key)
    g.block(x,side*.615,.423,.46,.252,.20,"upper_trim",.067 if tier<=0 else 0)
    if tier<3:
        # Contained field slots lie inside the pod envelope.
        for a in ((-.26,0,.26) if tier<=0 else (0,)):
            g.block(x+a,y,.193,.158,.207,.024,"lift_lens",.021 if tier<=0 else 0)
    if tier<=0:
        g.block(x+.065,y+side*.166,.345,.46,.017,.054,"canopy_seal",.012)
        g.block(x+.062,y+side*.175,.348,.325,.018,.019,"lift_lens",.006)


def drive(g, tier, side):
    y=side*.50
    g.section="engine."+("L" if side>0 else "R")
    n=(20,14,9,8)[tier] if tier>=0 else 28
    rows=[(-2.145,.132),(-2.083,.161),(-1.98,.172),(-1.61,.157),(-1.52,.103)]
    def ring(x,r):
        return [(x,y+r*cos(i*tau/n),.415+r*.88*sin(i*tau/n)) for i in range(n)]
    outer=[ring(x,r) for x,r in rows]
    g.rings(outer,"upper_trim",close=False)
    g.face(outer[-1],"undercoat")
    inner=[outer[0],ring(-2.144,.104),ring(-2.043,.082)]
    g.rings(inner,"nozzle_steel",close=False)
    g.face(inner[-1][::-1],"nozzle_dark")
    if tier<3:
        g.rings([ring(-2.057,.086),ring(-2.057,.072)],"lift_lens",close=False)
        if tier<=0:
            g.tube((-2.025,y,.415),(-2.090,y,.415),.041,.029,"upper_trim",8)


def coupe(tier):
    g=Form()
    g.section="chassis"
    rows=[(-2.10,.56,.323,.627),(-2.01,.700,.287,.674),(-1.69,.760,.251,.715),
          (-1.31,.796,.239,.755),(-.89,.786,.235,.748),(-.50,.758,.236,.736),
          (.08,.744,.236,.707),(.53,.750,.235,.682),(1.17,.759,.25,.646),
          (1.39,.737,.270,.622),(1.535,.710,.285,.604)]
    shell(g,interval(rows,tier),("undercoat","coachwork","belt_trim"),cockpit=True)
    g.section="nose"
    shell(g,interval([(1.536,.708,.285,.603),(1.70,.686,.284,.586),(1.90,.649,.314,.559),
             (2.059,.551,.357,.519),(2.15,.420,.395,.480)],tier),
          ("undercoat","coachwork","belt_trim"))
    if tier<3:
        for s in (-1,1):
            # Light lens follows the bumper instead of sitting on a separate block.
            plate=[(2.157,s*.300,.445),(2.102,s*.466,.457),(2.027,s*.544,.473)]
            for a,b in zip(plate,plate[1:]):
                points=(a,b,(b[0],b[1],b[2]+.022),(a[0],a[1],a[2]+.022))
                g.face(points if s>0 else points[::-1],"head_lens")
        g.block(2.142,0,.414,.022,.61,.035,"canopy_seal",.013)
    canopy(g,tier)
    g.section="cargo"
    shell(g,[(-1.966,.457,.643,.729),(-1.88,.546,.661,.755),(-1.52,.551,.665,.753),
             (-1.122,.528,.665,.751),(-1.025,.465,.685,.730)],("undercoat","deck_paint","upper_trim"))
    if tier<2:
        g.block(-1.85,0,.757,.127,.182,.018,"upper_trim",.028)
        g.section="cabin_console"
        g.block(.494,0,.735,.227,.536,.23,"upper_trim",.063)
        g.block(.371,0,.790,.066,.344,.098,"canopy_seal",.027)
        if tier<=0:
            g.block(.329,0,.802,.026,.237,.040,"lift_lens",.014)
        g.block(.258,0,.736,.176,.079,.089,"cabin_textile",.021)
    g.section="undertray"
    g.profile(-.183,0,[(.189,.295),(.221,.351),(.283,.36)],"upper_trim",
              (20,14,10,8)[tier] if tier>=0 else 28,1.31)
    if tier<3:
        g.profile(-.183,0,[(.177,.240),(.19,.258)],"lift_lens",16 if tier<=0 else 10,1.31)
    for side in (-1,1):
        tag="L" if side>0 else "R"
        g.section="sill."+tag
        g.rings([[(x,side*(w+dy),z+dz) for dy,dz in ((-.04,-.033),(.008,-.033),(.025,0),(.006,.043),(-.034,.046))]
                 for x,w,z in ((-.89,.76,.424),(-.59,.755,.408),(.50,.737,.396),(1.06,.742,.393))],
                "upper_trim")
        if tier<3:
            g.block(-1.994,side*.51,.674,.024,.238,.041,"rear_lens",.007)
        if tier<2:
            g.section="cabin_seats"
            seat=.14 if side>0 else -.65
            g.block(seat+.023,0,.704,.28,.399,.10,"cabin_textile",.061)
            g.rings([[(seat+x+slant,y,z) for x,y in ((-.17,-.17),(-.075,-.18),(-.075,.18),(-.17,.17))]
                     for z,slant in ((.714,0),(.849,-.016),(.925,-.024))],"cabin_textile")
        drive(g,tier,side)
        bearing_pod(g,tier,True,side)
        bearing_pod(g,tier,False,side)
    return g
