"""Generate the Stage 4 natural material families and effects."""

import json
from pathlib import Path

import numpy as np

from build_colony_textures import blend, normal, rgb, step
from build_shared_effect_textures import flow_texture, noise, verify_texture
from human_sheet_maps import write_png

ROOT = Path(__file__).resolve().parents[1]
DIRECTORY = ROOT / "Export/Textures/OpenWorldV4"
SURFACES = {
    "Rock_Erma": ("basalt", (32, 37, 37), (106, 111, 102), .86),
    "Rock_Seira": ("strata", (88, 44, 31), (197, 140, 91), .88),
    "Rock_Orren": ("shale", (47, 61, 65), (157, 182, 187), .75),
    "Rock_Cliff": ("strata", (69, 46, 36), (172, 141, 115), .91),
    "Terrain_Coast": ("coast", (66, 69, 54), (179, 168, 132), .76),
    "Terrain_Forest": ("forest", (31, 35, 25), (106, 115, 63), .93),
    "Terrain_Alpine": ("alpine", (63, 68, 59), (180, 184, 173), .84),
    "Terrain_Ice": ("ice", (74, 121, 145), (216, 237, 238), .43),
    "Rock_Surface_v4": ("granite", (56, 54, 52), (166, 156, 139), .88),
    "Terrain_SoilDirt_v4": ("soil", (53, 37, 27), (145, 112, 78), .94),
    "Terrain_SnowIce_v4": ("snow", (127, 153, 165), (239, 244, 243), .78),
    "Terrain_CoastalSand_v4": ("sand", (108, 91, 65), (203, 183, 141), .84),
    "Terrain_CliffBasalt_v4": ("basalt", (31, 35, 44), (111, 103, 101), .91),
    "Waterway_ConcreteWeathered": ("waterline", (47, 57, 46), (148, 146, 127), .79),
}


def grid(size):
    samples = (np.arange(size, dtype=np.float32) + .5) / size
    return np.meshgrid(samples, samples)


def write(records, name, pixels, color_space, layout):
    path = DIRECTORY / (name + ".png")
    write_png(path, np.clip(pixels, 0, 1))
    assert path.stat().st_size < (4_000_000 if pixels.shape[2] == 4 else 8_000_000)
    records[name] = dict(file=path.relative_to(ROOT).as_posix(), colorspace=color_space,
                         size=list(pixels.shape[1::-1]), layout=layout)


def surface(style, dark, pale, roughness, seed, u, v):
    rng = np.random.default_rng(seed)
    flow_x = noise(rng,u,v,8,7)-.5
    flow_y = noise(rng,u,v,7,9)-.5
    x_flow = u+.087*flow_x+.021*np.sin(2*np.pi*(v+.5*flow_y))
    y_flow = v+.086*flow_y+.025*np.sin(2*np.pi*(u+.5*flow_x))
    sample = lambda x, y: noise(rng,x_flow,y_flow,x,y)
    broad = sample(6, 6)
    mid = sample(17, 22)
    fine = sample(57, 71)
    grit = sample(211, 217) - .5
    warp = sample(10, 11) - .5
    slabs = sample(15, 13)
    strata = .5 + .5 * np.sin(2 * np.pi * (v * 13 + u * 2 + warp * .62 + .17 * mid))
    faults = (1 - step(.015, .125, abs(slabs + .060*(fine-.5) - .47))) * step(.27, .67, mid)
    tint = .34 * broad + .27 * mid + .24 * fine + .11
    relief = .032 * mid + .018 * fine + .007 * grit
    crease = faults * .35
    if style in {"strata", "shale"}:
        tint += .23 * (strata - .5)
        relief += (.085 if style == "strata" else .050) * (strata ** 2)
        crease += .33 * (1 - strata) ** 7
    elif style in {"basalt", "granite"}:
        flecks = step(.61, .91, fine + grit * .36)
        tint += .29 * flecks - .27 * faults
        relief += .036 * flecks - .068 * faults
        crease += .36 * faults
    elif style in {"ice", "snow", "alpine"}:
        frost = step(.28, .66, broad * .68 + mid * .32)
        tint = .30 + frost * .51 + .10 * fine - .29 * faults
        relief += .047 * frost - .053 * faults
        crease += .24 * faults
    elif style == "waterline":
        streak = sample(93, 6)
        stain = step(.40, .68, .55 * broad + .45 * streak)
        tint += .25 - .68 * stain
        crease += .38 * stain
        relief += .026 * streak - .025 * faults
    elif style == "forest":
        cover = step(.33, .68, broad * .58 + fine * .42)
        tint += .32 * cover
        relief += .064 * cover + .018 * grit
        crease += .28 * (1 - cover) * mid
    else:
        ripples = .5 + .5 * np.cos(2 * np.pi * (v * 18 + u * 5 + warp * .34))
        pebbles = step(.56, .87, fine)
        tint += .14 * ripples + .13 * pebbles
        relief += (.030 if style != "soil" else .010) * ripples + .029 * pebbles
        crease += .17 * pebbles
    relief -= .050 * crease
    color = blend(rgb(dark), rgb(pale), np.clip(tint + .12 * grit, 0, 1))
    if style=="forest":
        litter=step(.55,.85,.38*broad+.62*fine)*(1-.81*cover)
        color=blend(color,rgb((122,93,59)),litter)
    elif style=="coast":
        pebbles=step(.59,.83,.64*mid+.36*fine)
        color=blend(color,rgb((126,132,123)),pebbles*.69)
    orm = np.stack((1 - .60 * crease, roughness + .22 * (mid - .5) + .10 * crease,
                    np.zeros_like(u)), axis=-1)
    return color, normal(relief, 76), np.clip(orm, 0, 1)


def clouds(size, cumulus):
    half = size // 2
    u, v = grid(half)
    sheet = np.zeros((size, size, 4), dtype=np.float32)
    for index in range(4):
        rng = np.random.default_rng(1215 + index)
        density = np.zeros_like(u)
        for cx in np.linspace(.19, .81, 8):
            cy = .51 + rng.uniform(-.077, .075) + .23 * (cx - .5) * (1 - index * .6)
            sx = rng.uniform(.08, .13)
            sy = rng.uniform(.095, .17) if cumulus else rng.uniform(.045, .09)
            puff = np.exp(-.5 * (((u-cx)/sx)**2 + ((v-cy)/sy)**2))
            density = np.maximum(density, puff * rng.uniform(.55, 1.05))
        detail = .60 * noise(rng, u, v, 13, 12) + .28 * noise(rng, u, v, 29, 33)
        detail += .12 * noise(rng, u, v, 61, 64)
        edge = np.minimum.reduce([u, v, 1-u, 1-v])
        feather = step(.045, .18, edge)
        alpha = feather * step(.17, .85, density * (.58 + .68 * detail))
        tint = np.clip(.43 + .39 * detail + .18 * density, 0, 1)
        color = blend(rgb((171, 202, 215)), rgb((255, 255, 255)), tint)
        y, x = (index // 2) * half, (index % 2) * half
        sheet[y:y+half, x:x+half] = np.dstack((color, alpha))
        assert np.count_nonzero(alpha > .25) > .12 * half * half
        assert not np.any(alpha[:int(.04 * half)])
    return sheet


def effects(records):
    write(records, "Sky_CloudWisps_v4", clouds(512, False), "sRGB color, linear alpha",
          "2x2 clamped, transparent 11px gutter per tile")
    write(records, "Cloud_Cumulus_Soft_Atlas", clouds(1024, True), "sRGB color, linear alpha",
          "2x2 clamped, transparent 22px gutter per tile")
    u, v = grid(512)
    rng = np.random.default_rng(41083)
    stream = .74 * noise(rng, u, v, 6, 17) + .26 * noise(rng, u, v, 13, 33)
    flow = flow_texture(stream)
    flow[:, :, 2] = step(.52, .91, .61 * stream + .39 * noise(rng, u, v, 28, 88))
    warp = flow_texture(noise(rng, u, v, 13, 12) + .28 * noise(rng, u, v, 26, 24))
    opacity = step(.32, .76, .63 * noise(rng, u, v, 9, 10) + .37 * noise(rng, u, v, 34, 30))
    for name, pixels, channels in (
        ("Waterway_FlowRipples_Tex", flow, "RG signed UV (2x-1), B foam"),
        ("LossZone_Distortion_Noise", np.dstack((warp, opacity)),
         "RG signed UV (2x-1), B reserved zero, A opacity"),
    ):
        verify_texture(pixels, pixels.shape[2])
        write(records, name, pixels, "linear", "repeat; " + channels)


def legacy_cache(records):
    """Bake the four procedural cache samples with repeat-safe tile gutters."""
    y, x = np.indices((64,64),dtype="uint32")
    sample = (x*np.uint32(73856093)) ^ (y*np.uint32(19349663))
    grain = ((sample ^ (sample >> 13)) % 29).astype(int)-14
    frames = (215+grain, 175+grain*2, 210+np.trunc(grain/3).astype(int)+(y%3)*5,
              160+x+np.trunc(18*np.sin((x+y).astype(np.float32)*np.float32(.13))).astype(int))
    atlas = np.empty((144,144,4),dtype=float)
    order = {}
    rim = 4
    for index, frame in enumerate(frames):
        if index==2:
            frame[np.ix_([5,58],[5,58])] = 255
        channel = np.clip(np.pad(frame,rim,mode="wrap"),0,255)/255
        start_x,start_y = (index%2)*72,(index//2)*72
        atlas[start_y:start_y+72,start_x:start_x+72] = np.dstack((channel,channel,channel,np.ones_like(channel)))
        order["material-"+str(index)] = [start_x+rim,start_y+rim,64,64]
    name = "LegacyMaterialCache_ReviewAtlas"
    write(records,name,atlas,"linear","top-left XYWH, four 64x64 samples, repeat via tile-local UV")
    records[name]["rects_px"] = order


def main():
    DIRECTORY.mkdir(parents=True, exist_ok=True)
    records = {}
    u, v = grid(1024)
    for index, (name, recipe) in enumerate(SURFACES.items()):
        maps = surface(*recipe, 82147 + index, u, v)
        for suffix, pixels, space in zip(("BaseColor", "Normal", "ORM"), maps,
                                         ("sRGB", "linear", "linear")):
            for axis in (0, 1):
                lines = np.moveaxis(pixels, axis, 0)
                seam = np.mean(abs(lines[0] - lines[-1]))
                typical = np.mean(abs(np.diff(lines, axis=0)), axis=(1, 2))
                assert seam <= 1.20 * np.percentile(typical, 99), (name, suffix, axis)
            write(records, name + "_" + suffix, pixels, space, "repeat UV; ORM=AO/Roughness/Metal")
    effects(records)
    legacy_cache(records)
    (ROOT / "Documentation/openworld_v4_textures.json").write_text(
        json.dumps(records, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")


if __name__ == "__main__":
    main()
