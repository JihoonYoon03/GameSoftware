"""Build reusable tileable PBR surfaces for legacy game material slots."""

from pathlib import Path
import sys
import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
from build_colony_textures import normal, step
from build_shared_effect_textures import noise
from human_sheet_maps import write_png


OUT = Path(__file__).resolve().parents[1] / "Export/Textures/RuntimeSurfaces"
SIZE = 256
TAU = 2 * np.pi
# Mean albedo, roughness, metal fraction and relief strength. Color comes from
# the existing GLB or vertex tint, so the shared base maps stay nearly neutral.
SURFACES = {
    "PaintedAlloy": (.96, .50, .28, .34),
    "BrushedMetal": (.95, .43, .66, .40),
    "Rubber": (.94, .88, 0, .30),
    "Glass": (.99, .11, .06, .05),
    "Ceramic": (.97, .42, .02, .19),
    "EmissiveHousing": (.99, .38, .07, .08),
    "Concrete": (.94, .87, 0, .52),
    "Asphalt": (.94, .90, 0, .62),
    "MarkingPaint": (.97, .74, 0, .22),
    "Rock": (.94, .82, 0, .58),
    "Cloth": (.94, .86, 0, .34),
    "Skin": (.98, .69, 0, .19),
    "Chitin": (.95, .63, .03, .45),
    "Wood": (.94, .81, 0, .48),
    "Leaf": (.97, .72, 0, .24),
}


def paint(name, data, seed):
    base, rough, metal, relief = data
    t = np.arange(SIZE) / SIZE
    u, v = np.meshgrid(t, t)
    rng = np.random.default_rng(seed)
    broad = noise(rng, u, v, 9, 13) - .5
    grain = noise(rng, u, v, 95, 102) - .5
    brush = np.sin(TAU * (u * 48 + v * 2)) * .22 + noise(rng, u, v, 8, 112) - .5
    speck = step(.10, .46, grain)
    if name == "BrushedMetal":
        texture = .66 * brush + .19 * broad + .15 * grain
    elif name == "Cloth":
        weave = np.sin(TAU * u * 32) * np.sin(TAU * v * 28)
        texture = .26 * weave + .40 * grain + .34 * broad
    elif name in {"Concrete", "Asphalt", "MarkingPaint", "Rock"}:
        texture = .47 * broad + .29 * grain + .24 * speck
    elif name in {"Wood", "Leaf", "Chitin"}:
        vein = np.sin(TAU * (u * 7 + v + broad * .35))
        texture = .18 * vein + .54 * broad + .28 * grain
    else:
        texture = .41 * broad + .37 * grain + .22 * speck
    color = np.clip(base + relief * .13 * texture, 0, 1)
    ortho = np.clip(rough + relief * .19 * texture, .06, .98)
    shadow = np.clip(1 - relief * .20 * np.maximum(0, -texture), 0, 1)
    return (np.repeat(color[..., None], 3, axis=-1), normal(texture, relief * 2.8),
            np.stack((shadow, ortho, np.full_like(color, metal)), axis=-1))


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    for index, (name, data) in enumerate(SURFACES.items()):
        maps = paint(name, data, 5719 + index)
        for channel, pixels in zip(("BaseColor", "Normal", "ORM"), maps):
            write_png(OUT / f"{name}_{channel}.png", pixels)
        if name == "EmissiveHousing":
            write_png(OUT / "EmissiveHousing_Emissive.png", np.clip(maps[0] * .85, 0, 1))


if __name__ == "__main__":
    main()
