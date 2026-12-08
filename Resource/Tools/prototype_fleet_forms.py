"""Coupe-derived surface and mechanical forms for the legacy fleet."""

from dataclasses import dataclass
from math import cos, sin, tau

from prototype_coupe_forms import shell


@dataclass(frozen=True)
class Bounds:
    low: tuple
    high: tuple

    def axis(self, i, t):
        return self.low[i]+(self.high[i]-self.low[i])*t

    def point(self, x, y, z):
        return tuple(self.axis(i,t) for i,t in enumerate((x,y,z)))

    @property
    def size(self):
        return tuple(b-a for a,b in zip(self.low,self.high))

    def sub(self, x, y, z):
        return Bounds(self.point(x[0],y[0],z[0]),self.point(x[1],y[1],z[1]))


# Rear to front: width, floor and upper belt at each longitudinal station.
HULLS={
    "Shuttle":((.80,.99,1,1,.99,.88,.69),(.19,.07,.01,0,.03,.14,.37),(.80,.97,1,.99,1,.91,.72)),
    "Hauler":((.89,1,1,.98,.98,1,.75),(.18,.035,0,0,.04,.10,.29),(.76,.92,.93,.93,.95,1,.89)),
    "Patrol":((.69,.95,1,.94,.95,1,.61),(.29,.10,.02,0,.10,.18,.42),(.70,.89,.98,1,.97,.85,.72)),
    "JetBike":((.43,.83,1,.83,.73,.89,.53),(.39,.13,.025,0,.09,.30,.53),(.73,.94,.97,.88,.89,1,.95)),
    "Kite_Courier":((.40,.71,.92,1,.99,.83,.24),(.47,.19,.072,0,.09,.24,.56),(.57,.73,.91,1,.88,.72,.60)),
    "Manta_AirTaxi":((.55,.86,1,1,.99,.82,.39),(.49,.22,.08,0,.035,.19,.46),(.70,.88,.98,1,.89,.72,.50)),
    "Mule_Skycrane":((.74,.89,.86,1,1,.94,.65),(.24,.17,.09,0,.065,.21,.54),(.63,.72,.78,1,.97,.79,.68)),
    "Warden_Survey":((.37,.61,.88,1,.96,.79,.33),(.56,.28,.16,0,.035,.24,.42),(.53,.67,.92,1,.88,.69,.54)),
}


def hull(g,b,style,tier,paint):
    widths,bottoms,tops=HULLS[style]
    xs=(0,.11,.29,.48,.66,.84,1)
    indices=(0,1,2,3,4,5,6) if tier<=1 else (0,1,3,5,6)
    shell(g,[(b.axis(0,xs[i]),b.size[1]*.5*widths[i],b.axis(2,bottoms[i]),b.axis(2,tops[i]))
             for i in indices],("undercoat",paint,"belt_trim"))
    if tier<=0:
        # Shoulder lamps run along the nose shoulder and meet its surface at the ends.
        if style in ("Kite_Courier","Manta_AirTaxi","Mule_Skycrane","Warden_Survey"):
            for side in (-1,1):
                a=b.point(.858,.5+side*.337,.616)
                c=b.point(.965,.5+side*.180,.574)
                g.tube(a,c,b.size[2]*.026,b.size[2]*.018,"head_lens",6)


def nose(g,b,body,style,tier,paint,rugged):
    widths,bottoms,tops=HULLS[style]
    w=body.size[1]*.5*widths[-1]
    low,high=body.axis(2,bottoms[-1]),body.axis(2,tops[-1])
    taper={"Shuttle":.69,"Hauler":.77,"Patrol":.48,"JetBike":.42}[style]
    shape=((0,1,0,1),(.19,1.02,.02,.99),(.46,.98,.11,.95),
           (.72,.90,.24,.87),(.9,.72,.40,.77),(1,taper+(.08 if rugged else 0),.53,.67))
    if tier>1:
        shape=shape[::2]+shape[-1:]
    a=body.high[0]-.012
    end=b.high[0]
    shell(g,[(a+x*(end-a),w*scale,low+z*(high-low),low+cap*(high-low)) for x,scale,z,cap in shape],
          ("undercoat",paint,"upper_trim"))
    if tier<3:
        # Lens traces the leading corner, with the back of the strip inside the cowl.
        for side in (-1,1):
            path=((a+.88*(end-a),side*w*.685,low+.62*(high-low)),
                  (end-.001,side*w*(taper+(.08 if rugged else 0))*.86,low+.588*(high-low)),
                  (end+.004,side*w*(taper+(.08 if rugged else 0))*.42,low+.583*(high-low)))
            for r,s in zip(path,path[1:]):
                points=(r,s,(s[0],s[1],s[2]+.014),(r[0],r[1],r[2]+.014))
                g.face(points if side>0 else points[::-1],"head_lens")


def glazing(g,name,b,tier,style,armored=False,rear=False):
    """Shared aperture vertices; frame and glazing follow the same surface."""
    bike=style=="JetBike"
    taxi=style in ("Shuttle","Manta_AirTaxi") or rear
    cargo=style in ("Hauler","Mule_Skycrane")
    xspan=(0,.034,.13,.29,.32,.50,.63,.66,.78,.89,.969,1) if tier<=0 else (0,.063,.36,.41,.72,.943,1)
    if tier>=2:
        xspan=(0,.16,.51,.83,1)
    if bike:
        xspan=(0,.11,.39,.68,.89,1) if tier<=1 else (0,.22,.66,1)
    us=(-1,-.978,-.90,-.74,-.52,-.26,-.044,.044,.26,.52,.74,.90,.978,1)
    if armored:
        us=(-1,-.934,-.84,-.65,-.40,-.115,.115,.40,.65,.84,.934,1)
    if tier>1:
        us=(-1,-.77,-.09,.09,.77,1)
    rows=[]
    for t in xspan:
        # Roof rail height and windscreen rake differ with cabin role.
        flare=max(0,sin(t*tau*.50))
        # Finite-rake windscreen and a smooth crown. A rectangular roomier
        # cross-section is reserved for passenger cabins.
        curve=t**(.83 if cargo else 1.11)
        arch=max(.018,sin(curve*tau*.50))**(.94 if taxi or cargo else 1.34)
        width=(.84+.16*flare if taxi or cargo else .68+.32*flare)
        if bike:
            arch=(1-t)**.57
            width=.54+.46*t
        baseline=.018+.028*abs(2*t-1)
        row=[]
        for u in us:
            roof=(max(0,1-abs(u)**(3.7 if taxi or cargo else 2.7)))**.60
            if bike:
                roof=.54+.46*roof
            row.append(b.point(t,.5+.5*u*width,baseline+(.94*arch)*roof))
        rows.append(row)
    for i,(a,c) in enumerate(zip(rows,rows[1:])):
        for j in range(len(us)-1):
            spine=(us[j]<0<us[j+1])
            pillar=not bike and (i in ((3,6) if taxi else (6,)) if tier<=0 else i==2)
            frame=j in (0,len(us)-2) or i in (0,len(rows)-2) or pillar or (spine and armored and not bike)
            g.section=name if frame else name+"_Glazing"
            g.face((a[j],c[j],c[j+1],a[j+1]),"upper_trim" if pillar else "canopy_seal" if frame else "glazing")
    # The seal has its own lower return and is welded to the existing edge.
    g.section=name
    for a,c in zip(rows,rows[1:]):
        for j in (0,-1):
            p,q=a[j],c[j]
            g.face((p,q,(q[0],q[1]*.98,q[2]-.015),(p[0],p[1]*.98,p[2]-.015)),"upper_trim")


def axial(g,b,profiles,n):
    rings=[[(b.axis(0,x),b.axis(1,.5+.5*w*cos(j*tau/n)),b.axis(2,z+.5*h*sin(j*tau/n)))
            for j in range(n)] for x,w,z,h,_ in profiles]
    for i,(a,c) in enumerate(zip(rings,rings[1:])):
        g.rings((a,c),profiles[i][4],close=False)
    g.face(rings[0][::-1],profiles[0][4])
    g.face(rings[-1],profiles[-1][4])


def drive(g,b,tier,paint,boost):
    n=(20,12,10,8)[max(0,tier)]
    profiles=[(.165,.54,.49,.54,"lift_lens"),(.025,.68,.49,.68,"nozzle_dark"),
              (0,.88,.49,.87,"nozzle_steel"),(.042,1,.49,1,paint),
              (.31,.97,.50,.95,paint),(.76,.80 if boost else .68,.54,.73,"upper_trim"),
              (1,.48,.56,.46,"nozzle_dark")]
    if tier>=2:
        profiles=[profiles[i] for i in (0,2,3,5,6)]
    # Profile doubles back at the nozzle rim, forming the recessed exhaust.
    axial(g,b,profiles,n)


def ground_pod(g,b,tier,paint,rugged,side,style):
    profiles=[(0,.40,.23,.66),(.075,.68,.13,.82),(.24,.95,.025,.98),(.40,1,0,1),
              (.72,.92,.06,.91),(.91,.69 if rugged else .60,.16,.78),(1,.38,.30,.64)]
    if tier==1:
        profiles=[profiles[i] for i in (0,1,3,4,6)]
    elif tier>=2:
        profiles=[profiles[i] for i in (0,2,4,6)]
    cy=b.axis(1,.5)-side*b.size[1]*.09
    section=g.section
    first=len(g.sections.get(section,()))
    shell(g,[(b.axis(0,t),b.size[1]*.51*w,b.axis(2,z),b.axis(2,top)) for t,w,z,top in profiles],
          ("undercoat",paint,"upper_trim"))
    for i in range(first,len(g.sections[section])):
        verts,key=g.sections[section][i]
        g.sections[section][i]=([(x,y+cy,z) for x,y,z in verts],key)
    # The attachment neck crosses the sill, with the pod body proud of the hull.
    x,y,z=b.point(.48,.5,.69)
    beam_width=b.size[1]*(1.37 if style=="JetBike" else 1.04)
    g.block(x,y-side*beam_width*.41,z,b.size[0]*(.45 if rugged else .38),
            beam_width,b.size[2]*.47,"upper_trim",b.size[1]*.10 if tier<=0 else 0)
    if tier<2:
        y=.87 if side>0 else .13
        g.tube(b.point(.35,y,.44),b.point(.71,y-side*.042,.47),b.size[2]*.031,b.size[2]*.027,"lift_lens",6)


def induction(g,b,tier,paint,thin=False):
    n=(24,16,12,12)[max(0,tier)]
    profile=((.97,.28),(1,.51),(.93,.87),(.87,1),(.67,1),(.61,.74),
             (.60,.32),(.66,.09),(.80,0),(.94,.12))
    if tier==1:
        profile=tuple(profile[i] for i in (0,1,3,4,6,8))
    if tier>=2:
        profile=tuple(profile[i] for i in (1,3,4,6,8))
    if thin:
        profile=tuple(profile[i] for i in (0,1,3,4,6,8)) if len(profile)>=9 else profile
        n=12 if tier<=0 else 8
    for i in range(n):
        mat="lift_lens" if i % (n//4) not in (0,) else "nozzle_dark"
        def point(radius,height,j):
            a=j*tau/n
            return b.point(.5+.5*radius*cos(a),.5+.5*radius*sin(a),height)
        for j,(a,c) in enumerate(zip(profile,(*profile[1:],profile[0]))):
            surface=mat if a[0]<.91 and c[0]<.91 and (a[1]<.79 or c[1]<.79) else paint if j<3 else "nozzle_dark"
            g.face((point(*a,i),point(*a,i+1),point(*c,i+1),point(*c,i)),surface)


def wing(g,b,tier,paint,side,style,fields):
    """Root fitting, swept airfoil and supported induction-field attachment."""
    rows=[]
    spans=(0,.16,.43,.74,.91,1) if tier<=0 else (0,.23,.64,1)
    inner=min(abs(field.axis(1,.50))-field.size[1]*.47 for field in fields)
    root=abs(b.low[1] if side>0 else b.high[1])
    span=max(.52,min(1,(inner-root)/(b.size[1])))
    for s in spans:
        # On the taxi and skycrane the field support continues along the wing tip.
        wide=style in ("Manta_AirTaxi","Mule_Skycrane")
        back=(.02+.09*s if wide else .05+.22*s**1.9)
        front=(1-.25*s+.065*sin(s*tau*.50) if wide else 1-.55*s**1.28)
        if style=="Warden_Survey":
            front=1-.32*s**1.5
            back=.06+.21*s
        y=s*span if side>0 else 1-s*span
        outline=((0,.45),(.34,.18),(.73,.06),(.91,.20),(1,.56),(.91,.85),(.66,.96),(.30,.79))
        row=[b.point(back+(front-back)*x,y,.49+(z-.49)*(1-.46*s)) for x,z in outline]
        rows.append(row[::-1] if side>0 else row)
    for (a,c) in zip(rows,rows[1:]):
        for j in range(len(a)):
            k=(j+1)%len(a)
            index=(len(a)-2-j) % len(a) if side>0 else j
            g.face((a[j],a[k],c[k],c[j]),"undercoat" if index<3 else "upper_trim" if index==7 else paint)
    g.face(rows[0][::-1],"upper_trim")
    g.face(rows[-1],"upper_trim")
    for field in fields:
        cx,cy,cz=field.point(.50,.50,.33)
        radius=min(field.size[:2])*.5
        root_y=b.axis(1,.31 if side>0 else .69)
        end_y=cy-side*radius*.90
        x=b.axis(0,min(.84,max(.12,(cx-b.low[0])/b.size[0])))
        z=b.axis(2,.57)
        g.tube((x,root_y,z),(cx,end_y,cz),radius*.18,radius*.20,"upper_trim",8 if tier<=0 else 5)


def skid(g,b,tier,side):
    ds=b.size
    base_y=.81 if side>0 else .19
    beam=b.sub((0,1),(base_y-.17,base_y+.17),(0,.22))
    axial(g,beam,[(0,.36,.62,.61,"nozzle_dark"),(.10,.85,.47,.87,"nozzle_steel"),
                  (.32,1,.44,.88,"nozzle_steel"),(.81,1,.44,.88,"upper_trim"),
                  (.94,.71,.55,.70,"upper_trim"),(1,.31,.66,.42,"nozzle_dark")],8 if tier<=0 else 6)
    for t in (.27,.72):
        a=b.point(t,base_y,.14)
        c=b.point(t-.06,.08 if side>0 else .92,.97)
        g.tube(a,c,ds[1]*.13,ds[1]*.16,"upper_trim",8 if tier<=0 else 5)


def shaped_panel(g,b,tier,paint,shape="panel"):
    x,y,z=b.point(.50,.50,.50)
    dx,dy,dz=b.size
    edge=min(dx,dy)*(.22 if tier<2 else .09)
    if shape=="seat":
        count=2 if dy>.63 else 1
        for i in range(count):
            cy=b.axis(1,(i+.5)/count)
            w=dy/count*.84
            g.block(x,cy,b.axis(2,.19),dx*.98,w,dz*.38,"cabin_textile",min(w,dx)*.18)
            g.block(b.axis(0,.14),cy,b.axis(2,.60),dx*.29,w*.88,dz*.80,"cabin_textile",min(w,dx)*.13)
            if tier<2:
                g.block(b.axis(0,.17),cy,b.axis(2,.39),dx*.22,w*1.04,dz*.56,paint,min(w,dx)*.12)
        return
    if shape=="fin":
        root=b.point(.71,.18 if y>0 else .82,.04)
        tip=b.point(.25,.87 if y>0 else .13,.98)
        thickness=dy*.088
        for offset,mat in ((0,paint),(.055,"upper_trim")) if tier<=0 else ((0,paint),):
            a=(root[0]-dx*offset,*root[1:])
            c=(tip[0]-dx*offset,*tip[1:])
            g.tube(a,c,thickness,thickness*.55,mat,5)
        out=b.point(.08,.80 if y>0 else .20,.86)
        tail=b.point(.04,.20 if y>0 else .80,.035)
        normal=(0,thickness,0)
        lower=[tuple(p[i]-normal[i] for i in range(3)) for p in (root,tip,out,tail)]
        g.rings(((root,tip,out,tail),lower),paint)
        return
    if shape=="beam":
        axial(g,b,[(0,.50,.50,.50,"undercoat"),(.09,1,.50,1,paint),(.91,1,.50,1,paint),
                  (1,.50,.50,.50,"upper_trim")],8 if tier<=0 else 6)
        return
    if shape=="cargo":
        stations=((0,.75,.15,.83),(.07,.94,.04,.96),(.18,1,0,1),(.83,1,0,1),(.95,.91,.05,.91),(1,.72,.16,.77))
        if tier>=2:
            stations=tuple(stations[i] for i in (0,2,3,5))
        first=len(g.sections.get(g.section,()))
        shell(g,[(b.axis(0,t),dy*.5*w,b.axis(2,z),b.axis(2,top)) for t,w,z,top in stations],
              ("undercoat",paint,"upper_trim"))
        for i in range(first,len(g.sections[g.section])):
            verts,key=g.sections[g.section][i]
            g.sections[g.section][i]=([(px,py+y,pz) for px,py,pz in verts],key)
        if tier<=0 and dz>.25:
            g.block(x,y,b.axis(2,.995),dx*.54,dy*.61,dz*.024,"deck_paint",edge*.55)
        return
    g.block(x,y,z,dx,dy,dz,paint,edge)
    if shape=="saddle":
        g.block(b.axis(0,.36),y,b.axis(2,.96),dx*.62,dy*.83,dz*.33,"cabin_textile",edge*.71)
    elif shape=="hatch" and tier<2:
        if dx<dy*.28 and dx<dz:
            g.block(b.axis(0,.012),y,b.axis(2,.59),dx*.24,dy*.62,dz*.35,"upper_trim",edge*.45)
        else:
            g.block(x,y,b.axis(2,.96),dx*.62,dy*.73,dz*.24,"upper_trim",edge*.45)
    elif shape=="sensor":
        g.block(b.axis(0,.92),y,z,dx*.20,dy*.71,dz*.58,"canopy_seal",edge*.65)
        g.block(b.axis(0,1.01),y,z,dx*.04,dy*.49,dz*.32,"head_lens",edge*.55)
