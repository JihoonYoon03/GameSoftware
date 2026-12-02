"""Articulated mineral creatures, observation drone and broken resources."""
from math import cos, sin, tau
from random import Random

from colony_building_forms import ARMOR, BLUE, DARK, GLASS, OXIDE, STONE, TRIM, Form

ROCK, EDGE, HIDE, SEAM, CORE = "resonant_rock", "resonant_edge", "fauna_hide", "resonant_seam", "resonance_core"
SENSOR, BURNT = "drone_sensor", "scorched"
GUARDIAN_CORE_OFFSET = (0,-.595,-.312)


def part(g,bone,role):
    g.section=bone+" | "+role


def hull(g,center,radius,mat,tier,seed=7):
    x,y,z=center
    rx,ry,rz=radius
    rng=Random(seed)
    n=(12,8,6,5)[tier]
    planes=((-1,.34),(-.58,.82),(0,1),(.56,.78),(1,.25))
    if tier==1:
        planes=((-1,.36),(-.43,.88),(.30,.95),(1,.34))
    elif tier>=2:
        planes=((-1,.40),(0,1),(1,.36))
    variation=[rng.uniform(.92,1.08) for i in range(n)]
    rows=[[(x+rx*r*variation[i]*cos(tau*i/n+.33),y+ry*r*variation[(i+3)%n]*sin(tau*i/n+.33),z+rz*v)
           for i in range(n)] for v,r in planes]
    g.rings(rows,mat)


def shard(g,a,b,width,mat,tier):
    g.tube(a,b,width,.018,mat,(6,5,4,4)[tier])


def creature(rig,kind,tier):
    g=Form()
    fauna=kind=="fauna"
    boss=kind=="boss"
    shell=HIDE if fauna else ROCK
    body=rig.data.bones["body"].head_local
    z=body.z
    part(g,"body","chassis")
    hull(g,(0,.04,z),(.41 if fauna else .49,.59 if fauna else .58,.29 if fauna else .35),shell,tier)
    if tier<2:
        hull(g,(0,.15,z+.235),(.36,.43,.15),EDGE,tier,15)
        for s in (-1,1):
            shard(g,(s*.26,.03,z+.22),(s*.43,-.35,z+.33),.108,shell,tier)
            if boss:
                hull(g,(s*.41,-.12,z+.16),(.160,.35,.22),shell,tier,83)
                shard(g,(s*.43,-.22,z+.28),(s*.53,-.43,z+.14),.082,EDGE,tier)
        if fauna:
            for i in range(4 if tier==0 else 2):
                y=-.26+i*.20
                shard(g,(0,y,z+.235),(.045,y+.17,z+.50-i*.035),.060,EDGE,tier)
    for k in range(4 if fauna else 6):
        upper=f"leg_upper.{k:02}"
        lower=f"leg_lower.{k:02}"
        foot=f"foot.{k:02}"
        a,b,c=(rig.data.bones[k_].head_local for k_ in (upper,lower,foot))
        sign=1 if c.x>0 else -1
        part(g,upper,"femur")
        g.tube(a,b,.153 if boss else .129,.087,shell,(8,6,5,4)[tier])
        if tier<2:
            hull(g,tuple(b),(.119,.125,.12),shell if fauna else EDGE,tier,20+k)
        part(g,lower,"shin")
        g.tube(b,c,.10,.056,EDGE if fauna else shell,(8,6,5,4)[tier])
        if tier==0:
            shard(g,b,(b.x+.06*sign,b.y+.09,b.z+.16),.07,EDGE,1)
        part(g,foot,"split claw")
        g.block(c.x,c.y-.055,.055,.161,.241,.11,shell,.036 if tier==0 else 0)
        if tier<2:
            for s in (-1,1):
                shard(g,(c.x+.047*s,c.y-.106,.057),(c.x+.043*s,c.y-.244,.032),.038,EDGE,2)
    part(g,"head","brow and sensory lens")
    hull(g,(0,-.49,z+.107),(.25,.285,.173),shell,tier,32)
    for s in (-1,1):
        if tier<3:
            hull(g,(s*.147,-.681,z+.144),(.045,.051,.035),SEAM,2)
        if tier<2:
            shard(g,(s*.169,-.43,z+.246),(s*(.31 if boss else .25),-.30,z+.44),.099,EDGE,tier)
    part(g,"jaw","lower mandible")
    hull(g,(0,-.647,z-.026),(.156,.177,.067),HIDE if fauna else EDGE,max(1,tier),42)
    if tier==0:
        for s in (-1,1):
            shard(g,(s*.114,-.743,z-.035),(s*.105,-.811,z+.029),.033,EDGE,2)
    if fauna:
        for i,name in enumerate(("tail.01","tail.02")):
            bone=rig.data.bones[name]
            part(g,name,"segmented tail")
            shard(g,bone.head_local,bone.tail_local,.095-.025*i,shell,tier)
        return g
    part(g,"body","chest resonance core")
    if tier!=3:
        c=GUARDIAN_CORE_OFFSET
        hull(g,(c[0],c[1],z+c[2]),(.208 if boss else .151,.157,.145),CORE,tier,16)
        for s in (-1,1):
            shard(g,(s*.27,-.46,z-.038),(s*.20,-.66,z-.34),.089,EDGE,tier)
    elif boss:
        g.block(0,-.50,z+.03,.29,.18,.29,ROCK,.03)
    for i in range(3):
        s=(i-1)
        y=.22 if i==1 else .03
        part(g,f"veil.{i}","dorsal mineral plate")
        root=(s*.23,y,z+.241)
        tip=(s*(.49 if boss else .39),y+.25,z+(.754 if boss else .687)-abs(s)*.075)
        shard(g,root,tip,.153 if boss else .103,EDGE,tier)
        if tier==0:
            shard(g,(root[0]*.96,y-.057,z+.31),(tip[0]*.97,tip[1]-.06,tip[2]-.09),.046,SEAM,1)
    return g


def drone(tier):
    g=Form()
    part(g,"hull","arched sensor hull")
    hull(g,(-.30,0,1.31),(2.02,2.20,1.12),ARMOR,tier,61)
    hull(g,(-.34,0,2.11),(1.31,1.49,.62),BLUE,max(1,tier),71)
    part(g,"sensor","gimbal and barrel")
    hull(g,(1.46,0,1.22),(.63,.91,.56),DARK,tier,46)
    for sign in (-1,1):
        g.tube((1.64,sign*.42,1.38),(2.24,sign*.42,1.38),.236,.162,TRIM,(10,8,6,4)[tier])
    g.tube((1.91,0,1.20),(2.33,0,1.20),.385,.31,SENSOR if tier<3 else ARMOR,(12,8,6,5)[tier])
    for suffix,sign in (("L",1),("R",-1)):
        part(g,"wing."+suffix,"lift-field housing")
        hull(g,(-.45,sign*2.58,1.13),(1.14,.63,.55),ARMOR,tier,53)
        if tier!=3:
            g.block(-.34,sign*2.95,.94,1.28,.285,.13,BLUE,.07 if tier<2 else 0)
        part(g,"engine."+suffix,"covered exhaust")
        g.tube((-1.66,sign*1.32,1.23),(-2.49,sign*1.57,1.21),.365,.271,DARK,(10,7,5,4)[tier])
        if tier<=1:
            g.tube((-2.42,sign*1.55,1.21),(-2.51,sign*1.58,1.21),.233,.180,SENSOR,8)
            if tier==0:
                for i in range(3):
                    g.block(-1.81+i*.235,sign*1.51,1.57,.081,.42,.084,TRIM,.025)
    part(g,"hull","landing pads")
    for x in (-1.36,1.05):
        g.block(x,0,.079,.62,1.1,.158,DARK,.08 if tier<2 else 0)
    return g


def nest(tier):
    g=Form()
    part(g,"root","mineral footing")
    g.profile(0,0,[(0,.68),(.25,.95),(.61,.80)],ROCK,(12,8,6,5)[tier])
    part(g,"core","membrane and core")
    hull(g,(0,0,1.15),(.53,.51,.76),CORE if tier<3 else ROCK,tier,4)
    for i in range(3):
        a=i*tau/3+.28
        d=(cos(a),sin(a))
        part(g,f"shell.{i}","hinged carapace")
        g.tube((d[0]*.53,d[1]*.53,.33),(d[0]*.60,d[1]*.60,1.48),.304,.225,ROCK,(9,6,4,4)[tier])
        shard(g,(d[0]*.60,d[1]*.60,1.32),(d[0]*.24,d[1]*.24,2.40-.06*i),.245,EDGE,tier)
        if tier<2:
            shard(g,(d[0]*.80,d[1]*.80,.80),(d[0]*.74,d[1]*.74,1.69),.06,SEAM,tier)
    return g


def failure(kind,tier):
    g=Form()
    part(g,"static","collapsed deposit" if kind=="vein" else "destroyed container")
    if kind=="vein":
        g.profile(0,0,[(0,.56),(.12,.68),(.24,.54),(.30,.34)],ROCK,(11,8,6,5)[tier])
        for i in range((7,5,3,3)[tier]):
            q=i*2.399
            x,y=.44*cos(q),.44*sin(q)
            shard(g,(x*.72,y*.72,.20),(x*1.31,y*1.31,.28+i%3*.12),.084,BURNT if i%2 else EDGE,tier)
        if tier==0:
            shard(g,(.52,.28,.018),(.64,.33,.05),.068,EDGE,1)
    else:
        g.block(0,0,.12,.79,.60,.24,DARK,.06 if tier<2 else 0)
        for s in (-1,1):
            g.block(0,.263*s,.23,.73,.059,.195,ARMOR,.022 if tier<2 else 0)
        g.block(.36,0,.20,.062,.51,.186,BURNT,.02 if tier<2 else 0)
        g.block(-.36,0,.21,.062,.51,.205,BURNT,.02 if tier<2 else 0)
        rows=[[(-.35,-.28,.25),(.02,-.28,.28),(.01,.27,.305),(-.36,.26,.275)],
              [(-.31,-.29,.58),(.034,-.28,.416),(.043,.24,.46),(-.35,.25,.66)]]
        g.rings(rows,BURNT)
        if tier<2:
            g.block(.17,0,.251,.23,.37,.035,OXIDE,.016)
            shard(g,(.12,-.148,.277),(.31,.104,.305),.021,BURNT,3)
    return g
