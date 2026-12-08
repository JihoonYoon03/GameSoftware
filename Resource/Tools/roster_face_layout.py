"""Shared portrait UVs and swappable, body-independent face presets."""

from dataclasses import dataclass
from math import atan2, tau


@dataclass(frozen=True)
class EyeContour:
    width: float
    lift: float
    upper: float
    lower: float
    crease: float


@dataclass(frozen=True)
class BrowContour:
    front: float
    arch: float
    tail: float
    peak: float
    thickness: float


@dataclass(frozen=True)
class NoseContour:
    breadth: float
    wing_lift: float
    opening: float


@dataclass(frozen=True)
class LipContour:
    width: float
    upper: float
    lower: float
    bow: float
    corner: float


@dataclass(frozen=True)
class FaceStyle:
    title: str
    tone: tuple
    iris: tuple
    eye: EyeContour
    brow: BrowContour
    nose: NoseContour
    lip: LipContour
    accents: str


# All portraits use the same anatomical landmarks. Differences in the brows,
# eyelids and mouth stay within the region supported by the shared base head.
FACES={
    "Aster":FaceStyle("Aster",(175,117,94),(84,107,88),EyeContour(.061,.016,.019,.011,.011),
                      BrowContour(.704,.744,.716,.68,.018),NoseContour(.020,.012,.010),
                      LipContour(.112,.021,.026,.012,.008),"freckles"),
    "Bram":FaceStyle("Bram",(151,103,83),(78,65,49),EyeContour(.063,.001,.013,.009,.005),
                     BrowContour(.697,.714,.700,.58,.028),NoseContour(.026,.005,.013),
                     LipContour(.121,.012,.018,.006,-.007),"stubble"),
    "Cedar":FaceStyle("Cedar",(122,80,63),(54,46,40),EyeContour(.065,.007,.018,.012,.012),
                      BrowContour(.703,.730,.707,.81,.023),NoseContour(.029,.006,.012),
                      LipContour(.118,.023,.028,.007,.001),"none"),
    "Dune":FaceStyle("Dune",(187,134,108),(96,83,53),EyeContour(.059,-.016,.020,.012,.015),
                     BrowContour(.707,.727,.691,.41,.026),NoseContour(.023,.004,.009),
                     LipContour(.109,.012,.020,.008,-.008),"temple_scar"),
    "Ember":FaceStyle("Ember",(159,105,91),(74,61,43),EyeContour(.066,.005,.021,.015,.012),
                      BrowContour(.705,.727,.702,.58,.018),NoseContour(.022,.010,.011),
                      LipContour(.113,.018,.027,.010,.004),"cheek_marks"),
    "Flint":FaceStyle("Flint",(201,153,126),(92,117,126),EyeContour(.058,-.022,.015,.010,.012),
                      BrowContour(.708,.734,.687,.44,.017),NoseContour(.025,.003,.010),
                      LipContour(.110,.010,.017,.006,-.009),"mature"),
    "Gale":FaceStyle("Gale",(111,72,58),(72,68,46),EyeContour(.061,.019,.014,.009,.009),
                     BrowContour(.696,.724,.734,.77,.024),NoseContour(.029,.011,.012),
                     LipContour(.116,.025,.030,.010,.002),"brow_scar"),
    "Hazel":FaceStyle("Hazel",(179,126,103),(103,91,52),EyeContour(.059,-.007,.023,.014,.018),
                      BrowContour(.709,.744,.714,.52,.021),NoseContour(.022,.007,.009),
                      LipContour(.104,.017,.022,.012,.009),"sunspots"),
    "Iris":FaceStyle("Iris",(206,157,136),(91,112,102),EyeContour(.067,.024,.017,.010,.012),
                     BrowContour(.714,.754,.724,.75,.015),NoseContour(.018,.014,.008),
                     LipContour(.105,.024,.024,.014,.004),"eye_liner"),
    "Jade":FaceStyle("Jade",(141,101,79),(69,72,56),EyeContour(.064,-.010,.012,.012,.008),
                     BrowContour(.698,.714,.690,.66,.024),NoseContour(.027,.007,.012),
                     LipContour(.125,.021,.023,.005,-.003),"mature"),
    "Kite":FaceStyle("Kite",(181,131,109),(63,82,98),EyeContour(.062,.003,.022,.010,.010),
                     BrowContour(.704,.729,.708,.71,.025),NoseContour(.021,.010,.008),
                     LipContour(.106,.012,.018,.009,-.001),"stubble"),
    "Lumen":FaceStyle("Lumen",(165,119,95),(83,70,53),EyeContour(.068,.012,.015,.013,.006),
                      BrowContour(.704,.722,.720,.84,.016),NoseContour(.024,.009,.009),
                      LipContour(.125,.020,.030,.008,.008),"freckles"),
}

DEFAULT_FACES={
    "Player_Explorer":"Dune","Mara_Medic":"Aster","Kain_Guard":"Bram",
    "NPC_Civilian":"Ember","NPC_HeavyCombat":"Gale","NPC_Miner":"Kite",
    "NPC_Pilot":"Cedar","NPC_Researcher":"Flint",
}
TILE_SIZE=512
PADDING=9


def face_atlas(style):
    index=tuple(FACES).index(style)
    return f"Roster_Portraits_{index//4+1}",index%4


def face_uv(style,u,v):
    _,index=face_atlas(style)
    inset=PADDING/TILE_SIZE
    u=inset+(1-2*inset)*min(1,max(0,u))
    v=inset+(1-2*inset)*min(1,max(0,v))
    return (index%2+u)/2,(index//2+v)/2


def uncompressed_height(z,neck_reduction):
    # Undo neck compression so eye and mouth placement agrees across bodies.
    height=max(0,z-1.516)
    amount=min(neck_reduction,height*neck_reduction/(1.588-1.516-neck_reduction))
    return z+amount


def canonical_face_uv(co,neck_reduction):
    x,y,z=co
    angle=atan2(x,-(y+.042))
    # Preserve a frontal texel scale across the nose. Fade into the cylindrical
    # unwrap beyond the cheek so the ears and back of the head retain coverage.
    t=min(1,max(0,(abs(angle)-.43)/.51))
    wrap=t*t*(3-2*t)
    u=.5+(1-wrap)*x/.522+wrap*angle/tau
    return u,(uncompressed_height(z,neck_reduction)-1.505)/.29
