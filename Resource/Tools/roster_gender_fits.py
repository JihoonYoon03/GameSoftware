"""Body, head and portrait choices for the two fitted versions of each human role."""

from dataclasses import dataclass, replace

from legacy_character_looks import LOOKS, Look
from roster_face_layout import DEFAULT_FACES
from roster_head_forms import HEAD_FORMS, HeadForm


ENGINEER = "Ria_Engineer"


@dataclass(frozen=True)
class CharacterFit:
    look: Look
    head: HeadForm
    face: str


def original_fit(asset):
    return CharacterFit(LOOKS[asset], HEAD_FORMS[asset], DEFAULT_FACES[asset])


def variant(asset, head, face, *, chest, depth, hips, limb):
    look = replace(LOOKS[asset], chest=chest, depth=depth, hips=hips, limb=limb)
    return CharacterFit(look, head, face)


ENGINEER_LOOK = Look("Engineer", 1.00, 1.01, 1.04, .98, (1,1,1),
                     (.65,.83,.91), .012, .036, "swept")

# Retain the original occupations, fabrics and gear. These fits change the
# cross-sections of the clothes while keeping the skeleton and joint lengths.
COUNTERPARTS = {
    "NPC_Pilot": variant("NPC_Pilot", HeadForm("masculine", "lean", .08, jaw=.0005,
                          brow=.0015, nose=.002, neck=.001, chin_setback=.0063), "Hazel",
                          chest=1.13, depth=1.05, hips=1.01, limb=1.03),
    "Player_Explorer": variant("Player_Explorer", HeadForm("feminine", "athletic", .20, jaw=-.001,
                                 cheek=.0015, buccal_depth_adjustment=.0015), "Iris",
                                 chest=1.06, depth=1.08, hips=1.10, limb=1.01),
    "Kain_Guard": variant("Kain_Guard", HeadForm("feminine", "lean", .10, brow=.001,
                            jaw=.0005, buccal_depth_adjustment=.0016), "Gale",
                            chest=1.09, depth=1.10, hips=1.07, limb=1.03),
    "Mara_Medic": variant("Mara_Medic", HeadForm("masculine", "medium", .29, nose=.0015,
                            neck=.002, chin_setback=.0065), "Dune",
                            chest=1.15, depth=1.10, hips=1.08, limb=1.06),
    "NPC_Researcher": variant("NPC_Researcher", HeadForm("feminine", "medium", .27, cheek=.001,
                                 brow=-.001, buccal_depth_adjustment=.0017), "Aster",
                                 chest=1.00, depth=1.03, hips=1.08, limb=.96),
    "NPC_Miner": variant("NPC_Miner", HeadForm("feminine", "full", .79, jaw=.001,
                            neck=.002, buccal_depth_adjustment=.0026), "Ember",
                            chest=1.14, depth=1.20, hips=1.27, limb=1.14),
    "NPC_HeavyCombat": variant("NPC_HeavyCombat", HeadForm("feminine", "muscular", .34,
                                  jaw=.0025, brow=.0015, neck=.004), "Cedar",
                                  chest=1.22, depth=1.21, hips=1.20, limb=1.19),
    "NPC_Civilian": variant("NPC_Civilian", HeadForm("masculine", "full", .84, neck=.003,
                               cheek=.0015, buccal_depth_adjustment=.0021), "Kite",
                               chest=1.21, depth=1.21, hips=1.20, limb=1.14),
}


def gender_for(fit):
    return {"masculine": "Male", "feminine": "Female"}[fit.head.family]


GENDER_FITS = {(asset, gender_for(fit)): fit for asset, fit in COUNTERPARTS.items()}
GENDER_FITS.update({
    (ENGINEER, "Female"): CharacterFit(ENGINEER_LOOK,
        HeadForm("feminine", "medium", .22, cheek=.001, buccal_depth_adjustment=.0015), "Hazel"),
    (ENGINEER, "Male"): CharacterFit(replace(ENGINEER_LOOK, chest=1.16, depth=1.10, hips=1.05,
                                             limb=1.07, hairstyle="crop"),
        HeadForm("masculine", "medium", .26, jaw=.001, nose=.001, chin_setback=.0064), "Bram"),
})
