"""Stage 4 story setpieces with independently addressable moving geometry."""

from math import cos, pi, sin, tau
from random import Random

from colony_building_forms import Form


def saga_rock(tier, arka=False):
    g = Form()
    material = "rock_arka" if arka else "rock_nereus"
    rng = Random(831 if arka else 417)
    count = (12, 9, 6, 5)[tier]
    chunks = ((.08,.10,1.72,.62,.42),(-.46,.12,1.08,.47,.33),(.42,-.16,.74,.33,.24)) if arka else (
        (-.16,.03,.73,.91,.57),(.43,-.24,.40,.54,.39))
    for i, (x,y,h,rx,ry) in enumerate(chunks[:(len(chunks) if tier < 2 else 1)]):
        g.section = f"stratum_{i+1}"
        profile = ((0,.82),(.27,1),(.68,.85),(1,.38)) if tier < 2 else ((0,.88),(.43,1),(1,.42))
        outline = [rng.uniform(.83,1.19) for _ in range(count)]
        rings = []
        for z,radius in profile:
            rings.append([(x+z*(.20 if arka else -.08)+cos(j*tau/count)*rx*radius*outline[j],
                           y+sin(j*tau/count)*ry*radius*outline[j],z*h) for j in range(count)])
        g.rings(rings,material)
    return g


def saga_plant(tier, arka=False):
    g = Form()
    foliage = "arka_leaf" if arka else "nereus_leaf"
    n = (9, 7, 5, 4)[tier]
    g.section = "root_and_stalk"
    height = 2.42 if arka else 1.12
    trunk = ((0,.17),(.22,.14),(.49,.083),(.75,.052),(1,.029))
    g.rings([[(cos(j*tau/n)*r+z*z*.19,sin(j*tau/n)*r,z*height) for j in range(n)]
             for z,r in (trunk if tier < 2 else trunk[::2])],"saga_bark")
    for i in range((8,6,4,3)[tier]):
        g.section = f"frond_{i+1}"
        angle = i * 2.39996
        forward = (cos(angle),sin(angle))
        across = (-forward[1],forward[0])
        start = height*(.31+.055*i) if arka else height*(.09+.033*i)
        reach = (1.06 if arka else .81)*(1-.034*i)
        rows = (((.06,.029,0),(.40,.085,.35),(.85,.125,.54),(1,.018,.59)) if arka else
                ((.06,.028,0),(.29,.13,.24),(.60,.20,.55),(.74,.14,.75),(1,.015,.80)))
        if tier >= 2:
            rows = (rows[0],rows[2],rows[-1])
        bands = []
        for along,width,rise in rows:
            curl = along * along * (.08 if arka else .21)
            center = (.05+forward[0]*reach*along+across[0]*curl,
                      forward[1]*reach*along+across[1]*curl,start+rise*height*(.54 if arka else .88))
            bands.append([(center[0]+t*width*across[0],center[1]+t*width*across[1],
                           center[2]+dz) for t,dz in ((-1,0),(0,.045),(1,0),(0,-.025))])
        g.rings(bands,foliage)
    return g


def saga_core(tier, arka=False):
    g = Form()
    count = ((18,12,9,6) if arka else (24,16,12,8))[tier]
    light = "saga_amber_emissive" if arka else "saga_tidal_emissive"
    pedestal = ((0,.82),(.10,.99),(.22,.99),(.41,.68),(.49,.48)) if arka else (
        (0,.79),(.07,.95),(.22,1.04),(.34,1.02),(.44,.85))
    g.section = "grounded_pedestal"
    g.profile(0,0,pedestal if tier < 2 else pedestal[::2],"saga_frame",count)
    supports = 3 if arka or tier >= 2 else 4
    for i in range(supports):
        angle = (i+.5)*tau/supports
        x,y = cos(angle),sin(angle)
        g.section = f"pylon_{i+1}"
        footing, shoulder, tip = ((.76,.18),(.94,1.55),(.43,2.54)) if arka else (
            (.85,.24),(1.05,.87),(.85,1.46))
        g.tube((footing[0]*x,footing[0]*y,footing[1]),(shoulder[0]*x,shoulder[0]*y,shoulder[1]),
               .19,.14,"saga_frame",6 if tier < 2 else 4)
        g.tube((shoulder[0]*x,shoulder[0]*y,shoulder[1]),(tip[0]*x,tip[0]*y,tip[1]),
               .14,.075,"saga_frame",6 if tier < 2 else 4)
    g.section = "emissive_center"
    crystal = ((.48,.14),(1.45,.32),(2.07,.23),(2.45,.025)) if arka else (
        (.59,.08),(.79,.36),(1.04,.45),(1.30,.34),(1.51,.08))
    g.profile(0,0,crystal,light,count)
    if not arka or tier < 2:
        g.section = "containment_collar"
        r, z = (.79,.36) if arka else (.92,1.20)
        collar = ((r-.055,z-.04),(r+.055,z-.035),(r+.055,z+.035),(r-.055,z+.04))
        rings = [[(r2*cos(i*tau/count),r2*sin(i*tau/count),z2) for r2,z2 in collar] for i in range(count)]
        g.rings([*rings,rings[0]],light if arka else "saga_frame",close=False)
    return g


def canal_wall(tier):
    g = Form()
    g.section = "stained_retaining_concrete"
    g.block(4, .12, -1.42, 8, .72, 2.76, "water_stain")
    g.block(4, -.11, -2.73, 8, 1.18, .14, "water_stain")
    g.block(4, .12, -.115, 8, .96, .23, "bulkhead")
    if tier < 3:
        g.section = "recessed_drains"
        for x in (2, 6):
            g.block(x, -.275, -1.59, 1.0, .10, .45, "armor", .04)
            g.block(x, -.336, -1.59, .86, .032, .31, "soot")
            for j in range(5 if tier == 0 else 2):
                g.block(x+(j-(2 if tier == 0 else .5))*.16, -.361, -1.59,
                        .038, .047, .27, "armor")
    if tier < 2:
        g.section = "expansion_joint_trim"
        for x in (1, 3, 5, 7):
            g.block(x, -.245, -.85, .07, .042, 1.38, "armor")
    return g


def footbridge(tier):
    g = Form()
    g.section = "walkable_deck"
    g.block(4.60, 0, -.20, 9.2, 2.84, .40, "bulkhead")
    for side in (-1, 1):
        g.section = "rail_left" if side == 1 else "rail_right"
        y = side*1.36
        g.block(4.60, y, -.34, 9.2, .37, .35, "armor")
        g.block(4.60, y, .08, 9.2, .20, .16, "bulkhead")
        g.block(4.60, y, 1.09, 9.2, .12, .105, "armor")
        if tier < 3:
            g.block(4.60, y, .49, 9.2, .056, .060, "dark")
            for x in (1, 3.4, 5.8, 8.2):
                g.block(x, y-side*.093, .137, 1.62, .034, .055, "cyan")
        for x in ((.12,1.6,3.1,4.6,6.1,7.6,9.08) if tier == 0 else (.12,3.1,6.1,9.08)):
            g.block(x, y, .60, .12, .14, 1.02, "armor", .018 if tier == 0 else 0)
    return g


def sluice(tier):
    g = Form()
    g.section = "sluice_frame"
    for sign in (-1, 1):
        y = sign*3.08
        g.block(0, y, .13, 1.68, .89, 5.86, "water_stain", .12 if tier < 2 else 0)
        g.block(.45, y-sign*.32, .15, .61, .25, 5.58, "armor")
        g.block(-.855, y, .73, .045, .26, .69, "amber")
    g.block(0, 0, 2.89, 1.65, 7.0, .42, "bulkhead", .12 if tier < 2 else 0)
    g.block(-.40, 0, 3.31, .72, 2.04, .45, "armor", .11)
    if tier < 2:
        for y in (-1.92, 1.92):
            g.tube((-.31,y,2.98),(-.31,y,4.11),.18,.14,"dark",8 if tier == 0 else 6)
            g.block(-.55, y, 3.05, .10, .29, .18, "cyan")
    g.section = "moving_gate"
    g.block(0, 0, -.86, .26, 5.18, 3.54, "dark")
    for y in ((-2.14,-1.42,-.71,0,.71,1.42,2.14) if tier == 0 else (-2.02,0,2.02)):
        g.block(-.15, y, -.86, .16, .16, 3.22, "armor")
    for z in (-2.49, .72):
        g.block(-.17, 0, z, .20, 5.09, .16, "oxide_paint")
    return g


def conduit(tier):
    g = Form()
    g.section = "ground_rack"
    for x in (-2.44, 2.44):
        g.block(x, 0, .17, .92, 1.55, .34, "bulkhead", .09)
        g.block(x, 0, .72, .48, .62, 1.01, "armor", .065 if tier == 0 else 0)
    g.block(0, 0, 1.27, 5.58, .84, .38, "dark", .09)
    g.block(0, 0, .93, 1.37, 1.26, 1.48, "armor", .15)
    g.section = "insulators"
    for x in (-1.93, 0, 1.93):
        rows = [(1.40,.19),(2.22,.14)]
        if tier < 2:
            rows = [(1.40,.19)]
            for z in (1.51,1.73,1.95,2.17) if tier == 0 else (1.62,1.98):
                rows.extend(((z,.126),(z+.05,.259),(z+.10,.15)))
            rows.append((2.30,.14))
        g.profile(x, 0, rows, "ceramic", (12,8,8,6)[tier])
    g.section = "cutoff_bus"
    for y in (-.15,.15):
        g.tube((-2.81,y,2.31), (2.81,y,2.31), .089, .089, "armor", (12,8,8,6)[tier])
    g.section = "status_emissive"
    if tier < 3:
        g.block(.711, 0, 1.14, .048, .56, .133, "cyan")
        g.block(.711, 0, .84, .048, .23, .093, "amber")
    return g


def station(tier):
    g = Form()
    g.section = "bunker_shell"
    g.block(0, 0, .16, 7.80, 8.4, .32, "bulkhead", .31)
    g.block(0, 0, 3.36, 7.66, 8.15, .63, "armor", .45 if tier < 2 else .2)
    g.block(-3.55, 0, 1.72, .63, 7.93, 2.80, "bulkhead")
    for side in (-1,1):
        g.block(0, side*3.77, 1.72, 7.47, .56, 2.80, "bulkhead")
        g.block(3.52, side*2.65, 1.72, .60, 2.57, 2.8, "bulkhead")
        g.block(3.794, side*1.46, 1.68, .37, .27, 2.75, "armor", .05 if tier == 0 else 0)
        g.block(3.987, side*1.459, 1.84, .038, .09, 1.42, "cyan")
        if tier < 2:
            g.block(3.828, side*2.79, 2.15, .11, 1.57, .73, "dark")
            g.block(3.891, side*2.79, 2.15, .032, 1.39, .56, "glass")
            for x in (-2.31, -.40, 1.59):
                g.block(x, side*4.08, 1.49, .22, .16, 2.34, "armor")
    g.section = "entrance_threshold"
    g.block(4.23, 0, .12, .91, 2.66, .24, "armor")
    g.block(3.62, 0, 2.94, .51, 2.91, .25, "armor")
    g.section = "comms_array"
    g.block(-1.79, 2.42, 3.88, 1.74, 1.62, .44, "dark", .09)
    n = (12, 10, 8, 6)[tier]
    g.profile(-1.79, 2.42, [(4,.22),(4.35,.20),(6.36,.109)], "armor", n)
    g.tube((-1.79,2.42,5.33),(-.50,1.95,5.91),.091,.047,"armor",n)
    g.tube((-1.79,2.42,5.71),(-2.60,2.15,6.28),.071,.034,"armor",n)
    if tier < 3:
        g.profile(-1.79,2.42,[(6.36,.11),(6.49,.04)],"amber",n)
    return g


def threshold(tier):
    g = Form()
    g.section = "gate_arch"
    n = (28, 20, 16, 12)[tier]
    # In the YZ plane. The open bottom runs below floor level.
    angles = [pi*.249 - i*pi*1.498/n for i in range(n+1)]
    def arch(a, b, front, back, material):
        for i in range(n):
            p, q = angles[i:i+2]
            def pt(x, r, t):
                return (x,r*cos(t),3.10-r*sin(t))
            for x, reverse in ((front,False),(back,True)):
                points = (pt(x,a,p),pt(x,b,p),pt(x,b,q),pt(x,a,q))
                g.face(points[::-1] if reverse else points, material)
            for r, reverse in ((a,True),(b,False)):
                points = (pt(back,r,p),pt(back,r,q),pt(front,r,q),pt(front,r,p))
                g.face(points[::-1] if reverse else points, material)
            if i == 0:
                g.face((pt(back,a,p),pt(back,b,p),pt(front,b,p),pt(front,a,p)), material)
            if i == n-1:
                g.face((pt(front,a,q),pt(front,b,q),pt(back,b,q),pt(back,a,q)), material)
    arch(3.42, 4.18, .43, -.43, "obsidian")
    if tier < 3:
        g.section = "energy_rim"
        arch(3.44, 3.54, .458, .432, "aqua")
    g.section = "gate_base"
    for side in (-1,1):
        g.block(0, side*3.79, .35, 1.8, 1.34, .70, "basalt", .23)
    return g


def interior_floor(tier):
    g = Form()
    g.section = "floor_tile"
    if tier == 1:
        g.block(0, 0, -.16, 4, 4, .32, "obsidian")
    elif tier>1:
        g.polygon([(-2,-2),(2,-2),(2,2),(-2,2)],0,"obsidian")
    else:
        g.block(0,0,-.161,4,4,.318,"obsidian")
        def panel(x0,x1,y0,y1,material):
            g.polygon([(x0,y0),(x1,y0),(x1,y1),(x0,y1)],0,material)
        panel(-2,2,-1.40,1.40,"obsidian")
        edges = (-2,-1.42,-1.08,-.97,-.50,.50,.97,1.08,1.42,2)
        for y0,y1 in ((-1.7,-1.4),(1.4,1.7)):
            for index,(x0,x1) in enumerate(zip(edges,edges[1:])):
                panel(x0,x1,y0,y1,"aqua" if index in (2,6) else "armor")
        for y0,y1 in ((-2,-1.7),(1.7,2)):
            panel(-2,2,y0,y1,"obsidian")
    return g


def pylon(tier):
    g = Form()
    n = (12, 10, 8, 6)[tier]
    g.section = "pylon_plinth"
    g.profile(0, 0, [(0,1.97),(.21,1.97),(.48,1.65),(.68,1.41)], "obsidian", n)
    g.profile(0, 0, [(.56,1.34),(.86,1.12),(4.80,.85),(5.49,.64),(6,.33)], "obsidian", n)
    for i in range(4):
        a = (i+.5)*tau/4
        d = cos(a),sin(a)
        g.beam((d[0]*1.14,d[1]*1.14,.59),(d[0]*.80,d[1]*.80,4.51),.25,"armor")
    if tier < 3:
        g.section = "idle_emissive"
        g.profile(0,0,[(.675,1.43),(.735,1.42),(.795,1.35)],"aqua",n)
        g.section = "absorption_emissive"
        for i in range(4 if tier < 2 else 2):
            a = i*tau/4
            x,y = cos(a),sin(a)
            g.tube((x*1.13,y*1.13,1.04),(x*.81,y*.81,4.74),.057,.042,"resonance",8 if tier == 0 else 6)
        g.profile(0,0,[(5.50,.639),(5.60,.602),(5.66,.544)],"resonance",n)
    return g


def angular_rock(g, x, y, z, sx, sy, height, rng, edges, material):
    outline = [(cos(i*tau/edges)*rng.uniform(.73,1.13), sin(i*tau/edges)*rng.uniform(.77,1.13))
               for i in range(edges)]
    rows = []
    for f, radius, dx in ((0,.80,0),(.33,1,0),(1,.52,.11)):
        rows.append([(x+sx*(px*radius+dx),y+sy*py*radius,z+height*f) for px,py in outline])
    for lo, hi in zip(rows, rows[1:]):
        for j in range(edges):
            k = (j+1)%edges
            g.face((lo[j],lo[k],hi[k]),material)
            g.face((lo[j],hi[k],hi[j]),material)
    g.polygon([(p[0],p[1]) for p in rows[0]][::-1], z, material)
    g.polygon([(p[0],p[1]) for p in rows[-1]], z+height, material)


def coupling(tier, broken):
    g = Form()
    n = (12, 10, 8, 6)[tier]
    g.section = "node_socket"
    g.profile(0,0,[(0,.83),(.19,.83),(.39,.63)],"obsidian",n)
    if broken:
        g.section = "fractured_tower"
        rng = Random(8233)
        for x,y,h in ((-.22,-.1,.65),(.29,.20,.48),(.53,-.48,.16)):
            angular_rock(g,x,y,.28 if h>.3 else .01,.32,.29,h,rng,max(4,n//2),"obsidian")
        if tier < 3:
            g.section = "damaged_status"
            g.block(-.16,-.29,.51,.23,.14,.16,"amber",.037)
    else:
        g.section = "coupling_tower"
        g.profile(0,0,[(.35,.60),(.67,.53),(1.45,.43),(1.64,.57),(1.81,.36)],"obsidian",n)
        if tier < 3:
            g.section = "active_status"
            g.profile(0,0,[(1.50,.472),(1.56,.511),(1.60,.542)],"aqua",n)
    return g


def monolith(tier):
    g = Form()
    g.section = "rotating_monolith"
    g.rings([[(-.54,-1.01,.45),(.47,-1.01,.45),(.54,1.01,.45),(-.47,1.01,.45)],
             [(-.61,-1.18,1.31),(.61,-1.18,1.31),(.61,1.11,1.31),(-.61,1.11,1.31)],
             [(-.48,-.73,4.34),(.59,-.73,4.34),(.59,.86,4.34),(-.48,.86,4.34)],
             [(-.35,-.41,4.87),(.47,-.41,4.87),(.47,.48,4.87),(-.35,.48,4.87)]],"obsidian")
    if tier < 3:
        # Shallow inset-like strip retained in the same moving mesh.
        g.face(((.614,-.23,1.40),(.614,-.149,1.40),(.591,.46,4.23),(.591,.37,4.23)),"resonance")
    return g


def void_edge(tier):
    g = Form()
    g.section = "cut_asphalt"
    g.block(4, 1.27, -.115, 8, 2.54, .23, "road")
    g.section = "sheared_basalt"
    for i in range((8, 4, 2, 2)[tier]):
        count = (8, 4, 2, 2)[tier]
        a, b = i*8/count, (i+1)*8/count
        def bottom(x):
            return (.12+.17*sin(pi*x/4)**2, -2.8-.29*sin(pi*x/8)**2)
        ya, za = bottom(a)
        yb, zb = bottom(b)
        g.face(((a,0,-.227),(a,ya,za),(b,yb,zb),(b,0,-.227)),"basalt")
        g.face(((b,yb,zb),(a,ya,za),(a,2.54,za),(b,2.54,zb)),"basalt")
    for x in (0,8):
        y,z = bottom(x)
        pts = ((x,0,-.23),(x,2.54,-.23),(x,2.54,z),(x,y,z))
        g.face(pts if x==0 else pts[::-1], "basalt")
    g.section = "safety_trace"
    if tier < 3:
        g.block(4,.047,-.028,8,.092,.054,"resonance")
        for x in (1,3,5,7) if tier < 2 else (2,6):
            g.polygon([(x-.37,.35),(x+.34,.35),(x+.53,.53),(x-.18,.53)],.004,"oxide_paint")
    return g


def beacon(tier):
    g = Form()
    n = (12,10,8,6)[tier]
    g.section = "tripod"
    for i in range(3):
        a = i*tau/3
        x,y = .76*cos(a),.76*sin(a)
        g.beam((x,y,.10),(x*.17,y*.17,1.21),.13,"armor")
        g.block(x,y,.076,.29,.29,.152,"dark",.042)
    g.section = "sensor_head"
    g.profile(0,0,[(1.01,.19),(1.35,.28),(1.53,.37),(1.78,.32),(1.88,.19)],"armor",n)
    if tier < 3:
        g.section = "warning_emissive"
        g.profile(0,0,[(1.545,.379),(1.601,.375),(1.646,.355)],"amber",n)
        g.tube((.28,0,1.42),(.46,0,1.42),.12,.085,"resonance",n)
    return g


def frame(tier, width, depth):
    g = Form()
    half_x, half_y = width/2, depth/2
    xs = (-half_x+.19, half_x-.19) if width == 8 else (-half_x+.19, 0, half_x-.19)
    raised = (3.38, 6.72) if width == 8 else (3.38, 6.72, 10.06)
    g.section = "foundation"
    g.block(0,0,.11,width,depth,.22,"bulkhead")
    for x in xs:
        for y in (-half_y+.19, half_y-.19):
            g.block(x,y,.29,.74,.74,.35,"bulkhead",.08)
    g.section = "primary_steel_frame"
    for x in xs:
        for y in (-half_y+.19, half_y-.19):
            g.block(x,y,(raised[-1]+.25)/2,.37,.37,raised[-1]-.25,"armor")
        for z in raised:
            g.block(x,0,z,.31,depth-.37,.43,"oxide_paint")
    for z in raised:
        for y in (-half_y+.19,half_y-.19):
            g.block(0,y,z,width-.38,.31,.43,"armor")
        if tier < 2:
            for x in (-half_x*.53, half_x*.53):
                g.block(x,0,z+.12,.19,depth-.72,.19,"dark")
    g.section = "bracing"
    for j,z in enumerate(raised):
        side = -1 if j==1 else 1
        g.beam((xs[0],side*(half_y-.19),z-3.02),(xs[1],side*(half_y-.19),z-.12),.19,"armor")
        g.beam((xs[1],side*(half_y-.19),z-3.02),(xs[0],side*(half_y-.19),z-.12),.19,"armor")
    g.section = "partial_deck"
    g.block(-width*.25,0,raised[0]+.25,width*.46,depth-.38,.14,"grating")
    if width > 8:
        g.block(width*.22,0,raised[1]+.25,width*.47,depth-.38,.14,"grating")
    if tier < 2:
        g.section = "temporary_edge_rails"
        g.block(-width*.26,-half_y+.21,raised[0]+.81,width*.46,.08,.10,"oxide_paint")
        for x in (-width*.44,-width*.25,-.32):
            g.block(x,-half_y+.21,raised[0]+.56,.105,.10,.62,"armor")
    return g


def rubble(tier, pattern):
    g = Form()
    g.section = "excavated_earth"
    rng = Random(909 + pattern)
    footprints = [(2.05,1.29,.49), (1.64,1.17,.78), (2.47,1.33,.38)]
    sx, sy, height = footprints[pattern]
    angular_rock(g,0,0,0,sx,sy,height,rng,(10,8,6,6)[tier],"terrain")
    layouts = [
        [(-1.08,.28,.73),(.53,-.28,.56),(-.2,.34,.86),(1.24,.29,.29),(.81,.19,.66)],
        [(0,-.12,1.10),(-.53,.12,.61),(.60,.29,.62),(-.91,-.39,.32),(.87,-.22,.38)],
        [(-.81,.18,.56),(.62,.12,.46),(1.39,-.27,.62),(-1.37,-.36,.31),(.0,-.48,.39)],
    ]
    g.section = "broken_stone"
    for x,y,h in layouts[pattern][:(5,4,3,2)[tier]]:
        angular_rock(g,x,y,height*.29,.49+h*.42,.34+h*.30,h,rng,(8,6,5,4)[tier],"basalt")
    if tier == 0:
        for _ in range(5):
            x = rng.uniform(-.86,.86)*sx
            y = rng.choice((-1,1))*rng.uniform(.61,.88)*sy
            angular_rock(g,x,y,.04,.25,.18,.19,rng,5,"basalt")
    return g


def aircraft_pad(tier):
    g = Form()
    n = (40,28,20,16)[tier]
    g.section = "landing_deck"
    g.profile(0,0,[(-.32,6.45),(-.14,6.70),(0,6.70)],"armor",n)
    g.profile(0,0,[(-.02,6.20),(.002,6.14)],"pad",n)
    g.block(7.05,0,-.12,2.31,3.33,.24,"bulkhead",.22)
    g.section = "boarding_gate"
    for y in (-1.45,1.45):
        g.block(7.64,y,.24,.60,.53,.48,"dark",.10)
        g.block(7.64,y,1.37,.33,.28,2.30,"armor",.07)
        if tier < 3:
            g.block(7.462,y,1.34,.040,.091,1.03,"cyan")
    g.block(7.64,0,2.54,.36,3.19,.29,"armor",.08)
    if tier < 3:
        g.block(7.439,0,2.53,.040,2.01,.107,"cyan")
        g.section = "approach_lights"
        for i in range((20,16,12)[tier]):
            a = (i+.5)*tau/(20,16,12)[tier]
            pts = [(r*cos(a+da),r*sin(a+da)) for r,da in ((5.65,-.063),(5.94,-.063),(5.94,.063),(5.65,.063))]
            g.polygon(pts,.005,"cyan")
        for x in (-2.39,2.39):
            g.polygon([(x-.16,-1.45),(x+.16,-1.45),(x+.16,1.45),(x-.16,1.45)],.004,"paint")
        g.polygon([(-2.27,-.14),(2.27,-.14),(2.27,.14),(-2.27,.14)],.004,"paint")
    return g


def raider(tier):
    g = Form()
    g.section = "armored_chassis"
    hull = [(-2.78,-1.21),(-2.41,-1.58),(1.48,-1.55),(2.72,-.98),
            (3.12,-.62),(3.12,.62),(2.72,.98),(1.48,1.55),(-2.41,1.58),(-2.78,1.21)]
    g.prism(hull, .54, 1.21, "dark", "armor")
    g.block(1.10,0,1.33,3.57,2.25,.54,"oxide_paint",.27)
    g.block(2.63,0,1.50,1.13,1.73,.54,"armor",.25)
    g.section = "crew_cab"
    rows = [
        [(-.63,-1.20,1.59),(2.51,-1.02,1.59),(2.51,1.02,1.59),(-.63,1.20,1.59)],
        [(-.63,-.90,2.42),(1.21,-.81,2.42),(1.21,.81,2.42),(-.63,.90,2.42)],
        [(-.67,-.84,2.57),(1.14,-.74,2.57),(1.14,.74,2.57),(-.67,.84,2.57)],
    ]
    g.rings(rows,"armor")
    if tier < 3:
        g.face(((2.34,.88,1.691),(2.34,-.88,1.691),(1.35,-.72,2.346),(1.35,.72,2.346)),"glass")
        for side in (-1,1):
            g.face(((-.43,side*1.151,1.764),(1.86,side*1.026,1.764),
                    (1.01,side*.844,2.291),(-.43,side*.963,2.291)) if side == -1 else
                   ((-.43,side*.963,2.291),(1.01,side*.844,2.291),
                    (1.86,side*1.026,1.764),(-.43,side*1.151,1.764)),"glass")
    g.section = "rear_bay"
    g.block(-1.60,0,2.31,2.28,2.64,.29,"armor",.12)
    for side in (-1,1):
        g.block(-1.67,side*1.283,1.76,2.28,.19,1.06,"oxide_paint",.07)
        g.block(-1.60,side*.96,1.41,1.79,.44,.14,"dark",.05)
        if tier < 2:
            g.block(-1.67,side*1.395,1.85,1.55,.078,.26,"dark",.06)
            for x in (-2.22,-1.84,-1.46,-1.06):
                g.block(x,side*1.446,1.85,.10,.07,.26,"armor")
    # Ramp is closed in the authored pose. Its origin is the hinge on the lower edge.
    g.section = "rear_ramp"
    g.block(-2.828,0,1.74,.14,2.13,1.062,"armor",.07)
    g.block(-2.911,0,1.68,.042,1.81,.76,"dark")
    if tier < 3:
        for y in (-.80,.80):
            g.block(-2.945,y,1.71,.035,.085,.56,"amber")
        if tier < 2:
            for j in range(5):
                g.block(-2.934,0,1.34+j*.14,.037,1.38,.040,"grating")
    g.section = "rear_ramp_extension"
    g.block(-2.74,0,1.80,.095,1.86,.84,"armor",.055 if tier<2 else 0)
    if tier<2:
        for y in (-.80,.80):
            g.block(-2.689,y,1.80,.028,.10,.72,"dark")
    for side in (-1,1):
        label = "left" if side == 1 else "right"
        for x, axle in ((1.92,"front"),(-1.91,"rear")):
            g.section = axle+"_wheel_"+label
            n = (18,14,12,10)[tier]
            ys = sorted((side*1.26,side*1.75))
            profiles = [(ys[0],.57),(ys[0]+.09,.681),(ys[1]-.09,.681),(ys[1],.57)]
            g.rings([[(x+r*cos(i*tau/n),y,.681-r*sin(i*tau/n)) for i in range(n)]
                     for y,r in profiles],"soot")
            if tier < 3:
                g.tube((x,side*1.72,.681),(x,side*1.80,.681),.40,.34,"armor",n)
            if tier == 0:
                g.tube((x,side*1.80,.681),(x,side*1.84,.681),.166,.117,"oxide_paint",n)
    if tier < 3:
        g.section = "front_position_lights"
        for y in (-.52,.52):
            g.block(3.197,y,1.45,.038,.38,.13,"cyan")
    return g
