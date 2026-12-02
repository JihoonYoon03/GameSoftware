"""Create the shared encounter opacity and emissive atlas and its placement contract."""
import json
from pathlib import Path

import numpy as np

from human_sheet_maps import write_png

ROOT=Path(__file__).resolve().parents[1]
TILES=("charge_lane","energy_radius","safe_ring","muzzle","projectile","trail","impact",
       "absorb_inflow","enrage_core","settle_glow","dust","fragments","spark","nest_wave",
       "warp_ring","warp_arrival")
PITCH=256
PAD=12
SIZE=PITCH-2*PAD


def line(v,w=.024):
    return np.exp(-(v/w)**2)


def mask(name,x,y,r,theta):
    radius=.84
    if name=="charge_lane":
        arrows=line(abs(y)-.54-.25*((x+.95)% .48)/.48,.031)*(abs(y)<.82)
        borders=line(abs(y)-.91,.031)
        caps=line(abs(x)-.88,.026)*(abs(y)>.69)
        return np.maximum.reduce((borders,caps,.89*arrows))*(abs(x)<.97)
    if name=="energy_radius":
        segments=.34+.66*(np.cos(theta*24)>.04)
        return np.maximum(line(r-radius,.023)*segments,.56*line(r-.73,.014)*(np.cos(theta*36)>.25))
    if name=="safe_ring":
        ticks=(abs(np.cos(4*theta))>.984)*(r>.67)*(r<.79)
        return np.maximum(line(r-radius,.042),ticks*.69)
    if name in {"muzzle","impact"}:
        radial=5 if name=="impact" else 4
        return np.exp(-r*7.0)+.57*np.exp(-r*3.6)*abs(np.cos(radial*theta))**13
    if name in {"projectile","trail"}:
        center=(x+.36)**2 if name=="projectile" else (x-.48)**2
        return np.exp(-(4.5*center+17*y*y))*(1-np.clip(r,0,1))**.47
    if name=="absorb_inflow":
        return abs(np.cos(5*theta+.90*np.log(.12+r)))**14*line(r-.46,.34)
    if name=="enrage_core":
        return np.exp(-r*8)+.6*line(r-.51,.026)*(abs(np.sin(9*theta))<.62)
    if name=="settle_glow":
        return np.exp(-r*4.5)*(1+.18*np.sin(theta*8+r*14))
    if name=="dust":
        n=.54+.16*np.cos(13*x+19*y)+.11*np.cos(31*x-29*y)+.07*np.sin(83*x+58*y)
        return np.exp(-r*r*4.9)*n
    if name=="fragments":
        field=np.zeros_like(x)
        rng=np.random.default_rng(188)
        for i in range(24):
            a=rng.uniform(0,2*np.pi)
            d=rng.uniform(.14,.87)
            u=(x-np.cos(a)*d)*np.cos(a)+(y-np.sin(a)*d)*np.sin(a)
            v=(x-np.cos(a)*d)*np.sin(a)-(y-np.sin(a)*d)*np.cos(a)
            field=np.maximum(field,(abs(u)*.44+abs(v)<rng.uniform(.013,.040))*rng.uniform(.42,1))
        return field
    if name=="spark":
        return abs(np.cos(7*theta))**27*line(r-.41,.38)*(.65+.35*np.cos(r*44+3*theta)**2)
    if name=="nest_wave":
        return line(r-.73-.018*np.sin(theta*8),.040)*(.76+.24*np.sin(theta*6))
    if name in {"warp_ring","warp_arrival"}:
        arcs=line(r-.77,.027)*(.24+.76*(np.cos(theta*10)>.08))
        return np.maximum(arcs,.60*line(r-.67,.018)) if name=="warp_ring" else np.maximum(arcs,np.exp(-r*6))
    raise ValueError(name)


def rule(state, parts, lifetime, anchor, cap, **extra):
    return dict(state=state,sprites=parts,seconds=lifetime,anchor=anchor,instance_cap=cap,
                depth_test=True,depth_write=False,**extra)


def main():
    directory=ROOT/"Export/Textures/SharedEffects"
    out=ROOT/"Documentation"/"encounter_vfx_v4.json"
    values=(np.arange(SIZE)+.5)*2/SIZE-1
    x,y=np.meshgrid(values,values)
    r=np.hypot(x,y)
    t=np.arctan2(y,x)
    alpha=np.zeros((1024,1024,4),np.float32)
    alpha[:,:,:3]=1
    emission=np.zeros((1024,1024,3),np.float32)
    tiles={}
    for i,name in enumerate(TILES):
        row,col=divmod(i,4)
        x0,y0=col*PITCH+PAD,row*PITCH+PAD
        fx=np.clip(mask(name,x,y,r,t),0,1)
        if name!="charge_lane":
            fx*=np.clip((.985-r)/.05,0,1)
        area=(slice(y0,y0+SIZE),slice(x0,x0+SIZE))
        alpha[area[0],area[1],3]=fx
        emission[area]=np.square(fx)[...,None]*(.1 if name=="dust" else .83)
        tiles[name]={"rect_xywh":[x0,y0,SIZE,SIZE],"center_uv":[(x0+SIZE/2)/1024,(y0+SIZE/2)/1024]}
    files=("Encounter_Opacity.png","Encounter_Emissive.png")
    for name,data in zip(files,(alpha,emission)):
        write_png(directory/name,data)
        assert (directory/name).stat().st_size<4_000_000
    for i in range(4):
        for j in range(4):
            top,left=i*PITCH,j*PITCH
            for a in (alpha[...,3],emission[...,0]):
                cell=a[top:top+PITCH,left:left+PITCH]
                assert not np.any(cell[:PAD]) and not np.any(cell[-PAD:])
                assert not np.any(cell[:,:PAD]) and not np.any(cell[:,-PAD:])
    effects={
        "charge_warning":rule("ChargeWindup",["charge_lane"],1.0,"patternOrigin → patternTarget",1,
              trigger="tell_start",stop="attack_commit",placement="ground, endpoints and half-width supplied each charge",
              half_width_world={"elite":.7,"boss":.95}, tint="#ff8a50"),
        "charge_motion":rule("Charge",["dust","settle_glow"],.31,"planted foot / body",16,
              trigger="attack_commit",stop="charge phase exit",far_cap=4),
        "energy_warning":rule("EnergyWindup",["energy_radius","safe_ring"],2.0,"enemy centre / safeZones[3]",4,
              trigger="tell_start",stop="release",danger_radius_world=8.,safe_radius_world=1.25,safe_ring_count=3,
              safe_tint="#71F7EE",danger_tint="#ff754d"),
        "energy_release":rule("EnergyBurst",["energy_radius","safe_ring"],.35,"same anchors as energy_warning",4,
              trigger="release",stop="recover",preserve_safe_outline=True),
        "volley":rule("Volley",["muzzle","projectile","trail","impact"],.18,"muzzle / projectile position and velocity / contact",48,
              trigger="actual shot spawn",stop="actual contact or projectile removal",shot_interval_seconds=.15,
              lifetime_by_sprite={"muzzle":.10,"impact":.18,"projectile":"actual entity lifetime","trail":"follow projectile velocity"},
              far_cap=16,emission_gain=.48),
        "absorb":rule("Absorb",["absorb_inflow","enrage_core"],4.0,"hit point → resonance_core",12,
              trigger="tell_start and received hit",stop="recover or death",far_cap=4,
              core_tint="#A48CFF",shell_seam_tint="#7566E1"),
        "enrage":rule("enemy.enraged",["enrage_core","settle_glow"],.45,"resonance_core",2,
              trigger="threshold edge",stop="death_settle",continuous_core=True,
              core_tint="#FF8B55",shell_seam_tint="#FF6233"),
        "defeat":rule("health == 0",["settle_glow","fragments"],.72,"resonance_core",12,trigger="death_settle"),
        "resource_fail":rule("failed extraction or lock timing",["spark","fragments","dust"],.48,"resource node",14,
              trigger="failed attempt",final_attempt="swap failed vein or charred cache; no damage-radius decal",far_cap=4),
        "nest":rule("damage / destroyed / wave spawn",["nest_wave","fragments","settle_glow"],.65,"core / actual hatch direction",14,
              trigger="damage / death_settle / actual wave emission",far_cap=4),
        "drone":rule("hit / crash / settled",["spark","impact","dust"],.46,"impact point / actual ground contact",12,
              trigger="damage or crash",far_cap=4),
        "warp":rule("prepare / transmit / cancel / arrival",["warp_ring","warp_arrival"],.65,"Warp_Station_v4 origin",3,
              trigger="phase entered",stop="cancel or phase exit",keep_camera_and_prompt_clear=True),
    }
    meta=dict(schema="erma.encounter-vfx.v4",atlas_size=[1024,1024],padding_per_tile_px=PAD,
              opacity="linear alpha, white straight RGB",emission="linear RGB, runtime tint",
              paths=["Export/Textures/SharedEffects/"+f for f in files],
              tiles=tiles,effects=effects)
    out.write_text(json.dumps(meta,indent=2)+"\n",encoding="utf-8")
    print("ENCOUNTER FX",len(tiles),len(effects))


if __name__=="__main__":
    main()
