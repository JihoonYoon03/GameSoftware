"""Art direction and authored grooming guides for the original civilian roster."""

from dataclasses import dataclass, replace
from math import cos, pi, sin

from ria_hair_forms import CROWN, FRINGE, NAPE, TEMPLES, Lock


@dataclass(frozen=True)
class Look:
    label: str
    chest: float
    depth: float
    hips: float
    limb: float
    hair_tint: tuple
    hardware: tuple
    hem: float
    neck: float
    hairstyle: str


LOOKS={
    "Player_Explorer":Look("Explorer",1.19,1.15,1.07,1.15,(.60,.47,.36),
                        (.75,.86,.92),.018,.032,"swept"),
    "Mara_Medic":Look("Mara / Medic",1.02,1.05,1.13,.96,(.97,.65,.42),
                       (.83,1,.93),.075,.034,"knot"),
    "Kain_Guard":Look("Kain / Guard",1.25,1.15,1.03,1.14,(.36,.34,.30),
                       (.62,.78,1),.005,.033,"crop"),
    "NPC_Civilian":Look("Civilian",1.12,1.19,1.31,1.11,(.61,.42,.35),
                         (.93,.73,.68),.041,.028,"tucked_bob"),
    "NPC_HeavyCombat":Look("Heavy Combat",1.37,1.28,1.20,1.29,(.58,.51,.43),
                            (.76,.83,.72),-.004,.033,"helmet"),
    "NPC_Miner":Look("Miner",1.28,1.26,1.24,1.22,(.69,.51,.32),
                      (1,.78,.47),.024,.029,"hardhat"),
    "NPC_Pilot":Look("Pilot",.97,1.02,1.04,.94,(.46,.39,.36),
                      (.68,.88,1),-.006,.032,"helmet"),
    "NPC_Researcher":Look("Survey Researcher",1.11,1.10,1.03,1.03,(.75,.65,.58),
                           (.84,.92,.87),.146,.036,"long"),
}


def hair_style(kind):
    sections=(FRINGE,TEMPLES,NAPE,CROWN)
    if kind in ("knot","ponytail"):
        fringe=tuple(replace(g,tip_drop=49+abs(g.tip_angle)*.28,
                              sweep=g.sweep*.73+12) for g in FRINGE)
        temples=tuple(replace(g,tip_drop=g.tip_drop*.87,sweep=g.sweep*.88) for g in TEMPLES)
        crown=(CROWN[2],CROWN[5],CROWN[7])
        return dict(guides=(fringe,temples,NAPE,crown),knot=kind=="knot",
                    length="ponytail" if kind=="ponytail" else None,
                    volume=lambda shape,a,p:shape*.61+.004*cos(a-.70)**2*sin(p)**2)
    if kind in ("crop","hardhat"):
        lengths=(.87,.87,.92,.88) if kind=="crop" else (.78,.85,.87,.85)
        fringe=tuple(Lock(a,58+abs(a)*.18+(3 if a>0 else 0),a*.12,22,3)
                     for a in (-65,-46,-27,-10,8,25,43,62))
        guides=(fringe,*sections[1:])
        return dict(guides=tuple(tuple(replace(lock,tip_drop=lock.tip_drop*lengths[i],
                                                sweep=lock.sweep*.24,width=lock.width*1.10)
                                       for lock in group) for i,group in enumerate(guides)),
                    volume=lambda shape,a,p:shape*(.41 if kind=="crop" else .33))
    if kind in ("tucked_bob","long"):
        part=tuple(replace(g,tip_drop=51+abs(g.tip_angle)*.37,
                           sweep=g.tip_angle*.55-6,width=g.width*1.26) for g in FRINGE[::2])
        temples=tuple(replace(g,tip_drop=g.tip_drop*.92,width=g.width*1.12) for g in TEMPLES)
        back=tuple(replace(g,tip_drop=g.tip_drop*.85,width=g.width*1.21) for g in NAPE)
        crown=CROWN[::2]
        return dict(guides=(part,temples,back,crown),length="bob" if kind=="tucked_bob" else "long",
                    volume=lambda shape,a,p:shape*1.04+.004*sin(p)**2,
                    wave=lambda s,i,v:(3*cos(i*.67)*v*v,0,0))
    if kind=="curls":
        def curl(g,i):
            return replace(g,tip_drop=g.tip_drop+8*sin(i*2.5)+5,
                           sweep=g.sweep*.49+9*cos(i*2.2),width=g.width*1.15)
        return dict(guides=tuple(tuple(curl(g,i) for i,g in enumerate(group)) for group in sections),
                    volume=lambda shape,a,p:shape*1.34+.007*(.60+.40*sin(a*7+p*6))*sin(p*.91)**2,
                    wave=lambda s,i,v:(8*sin(v*7+i*.63)*sin(pi*v),4*cos(v*6+i*2)*v,.004*sin(v*8+i*.62)**2*v))
    if kind=="bob":
        fringe=tuple(replace(g,tip_drop=47+abs(g.tip_angle)*.41,sweep=g.tip_angle*.57+8) for g in FRINGE)
        temples=tuple(replace(g,tip_drop=g.tip_drop*1.16,sweep=g.sweep*.83,width=g.width*1.07) for g in TEMPLES)
        back=tuple(replace(g,tip_drop=g.tip_drop*1.067) for g in NAPE)
        return dict(guides=(fringe,temples,back,CROWN),volume=lambda shape,a,p:shape*.97+.005*sin(p)**2,
                    wave=lambda s,i,v:(4*sin(i*.82)*v**2,0,0))
    # Explorer's high crest and longer front sweep terminate toward the left temple.
    def sweep(g,i):
        return replace(g,tip_angle=-g.tip_angle,sweep=-g.sweep*(1.13 if i<2 else .81),
                       tip_drop=g.tip_drop+(5 if g.tip_angle>4 and i==0 else -3))
    return dict(guides=tuple(tuple(sweep(g,i) for g in group) for i,group in enumerate(sections)),
                volume=lambda shape,a,p:shape*.92+.008*cos(a+.74)**2*max(0,cos(p))**1.3,
                wave=lambda s,i,v:(-5*sin(pi*v) if s==0 else 0,0,.002*sin(pi*v)))
