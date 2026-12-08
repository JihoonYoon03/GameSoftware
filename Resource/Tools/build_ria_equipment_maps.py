"""Paint the shared PBR trim atlas for Ria's workshop equipment."""

from math import tau
from pathlib import Path
import sys

import numpy as np

from build_colony_textures import blend, normal, rgb, step
from build_shared_effect_textures import noise
from human_sheet_maps import write_png
from ria_equipment_layout import EQUIPMENT, PADDING, SIZE

ROOT=Path(__file__).resolve().parents[1]/"Export/Textures/Prototypes"

STENCIL={
    "R":("110","101","110","101","101"), "P":("110","101","110","100","100"),
    "W":("101","101","111","111","101"), "S":("111","100","111","001","111"),
    "V":("101","101","101","101","010"), "0":("111","101","101","101","111"),
    "2":("111","001","111","100","111"), "4":("101","101","111","001","001"),
    "-":("000","000","111","000","000"),
}


def box(u,v,x,y,w,h,r=.012):
    dx=np.maximum(0,abs(u-x)-w/2+r)
    dy=np.maximum(0,abs(v-y)-h/2+r)
    return 1-step(r*.83,r,np.hypot(dx,dy))


def label(u,v,text,x,y,sx,sy):
    signal=np.zeros_like(u)
    for i,letter in enumerate(text):
        for j,row in enumerate(STENCIL[letter]):
            for k,value in enumerate(row):
                if value=="1":
                    signal=np.maximum(signal,box(u,v,x+(4*i+k+.5)*sx,y-(j+.5)*sy,sx*.99,sy*.99,
                                                 min(sx,sy)*.22))
    return signal


def accents(u,v,points):
    ring=np.zeros_like(u)
    recess=np.zeros_like(u)
    for x,y in points:
        r=np.hypot(u-x,(v-y)*1.25)
        ring=np.maximum(ring,1-step(.024,.027,r))
        recess=np.maximum(recess,(1-step(.015,.017,r))*(1-step(.005,.007,abs(v-y+.37*(u-x)))))
    return ring,recess


def paint_panel(name,u,v,rng):
    colors={
        "pack_cover":(164,107,44), "scanner_cover":(154,107,57), "tool_case":(133,90,41),
        "scanner_screen":(16,32,37), "pack_screen":(14,31,34), "tool_latch":(69,79,77),
        "canister":(79,96,96), "webbing":(43,61,57), "alloy":(92,113,112),
        "polymer":(49,65,60), "gasket":(24,37,39),
    }
    grit=noise(rng,u,v,111,137)-.5
    macro=noise(rng,u,v,12,23)
    age=step(.78,.98,macro*.58+grit*.66+.19)
    albedo=rgb(colors[name])+.029*grit[...,None]
    height=.006*grit
    ao=np.full_like(u,.98)
    metal=np.full_like(u,.09)
    rough=np.full_like(u,.62)
    emission=np.zeros((*u.shape,3),dtype=np.float32)
    if name in ("pack_cover","tool_case","scanner_cover"):
        # The worn perimeter reveals the anodized substrate on painted housings.
        boundary=np.minimum.reduce((u,1-u,v,1-v))
        welt=1-step(.024,.048,boundary)
        scuffs=welt*step(.37,.74,macro)*(.36+age*.8)
        albedo=blend(albedo,rgb((91,107,103)),scuffs)
        metal+=.65*scuffs
        rough-=.26*scuffs
        ao-=.11*welt
        height+=.022*welt-.013*scuffs
        bolts,drive=accents(u,v,((.085,.105),(.915,.105),(.085,.895),(.915,.895)))
        albedo=blend(albedo,rgb((148,160,154)),bolts*.88)
        albedo=blend(albedo,rgb((33,44,44)),drive)
        ao-=.28*drive
        metal+=.70*bolts
        rough-=.26*bolts
        height+=.076*bolts-.084*drive
    if name=="pack_cover":
        access=box(u,v,.50,.435,.74,.31,.035)
        seal=access-box(u,v,.50,.435,.70,.282,.025)
        albedo=blend(albedo,rgb((106,83,46)),access*.66)
        albedo=blend(albedo,rgb((35,48,47)),seal*.94)
        ao-=.24*seal
        height-=.050*seal
        group=box(u,v,.50,.192,.532,.11,.025)
        slots=group*step(.62,.79,np.cos(tau*(u-.031)*18))
        albedo=blend(albedo,rgb((29,41,42)),slots*.89)
        rough+=.13*slots
        ao-=.40*slots
        height-=.092*slots
        print_mask=label(u,v,"PWR",.208,.54,.021,.021)
        print_mask=np.maximum(print_mask,label(u,v,"R-04",.21,.875,.030,.021))
        albedo=blend(albedo,rgb((219,222,188)),print_mask*.89)
    if name=="scanner_cover":
        lip=box(u,v,.49,.406,.79,.23,.026)
        slots=lip*step(.55,.77,np.cos(tau*u*11))
        albedo=blend(albedo,rgb((66,76,71)),lip)
        albedo=blend(albedo,rgb((26,39,41)),slots*.77)
        ao-=.31*slots
        height-=.065*slots
        print_mask=label(u,v,"SV-2",.24,.944,.029,.014)
        albedo=blend(albedo,rgb((215,222,189)),print_mask*.93)
    if name=="tool_case":
        bumper=box(u,v,.5,.25,.81,.25,.047)
        ribs=bumper*step(.55,.75,np.cos(tau*u*8))
        albedo=blend(albedo,rgb((45,55,49)),bumper*.87)
        albedo=blend(albedo,rgb((70,80,72)),ribs)
        height+=.036*ribs-.025*bumper
        rough+=.19*bumper
        albedo=blend(albedo,rgb((214,203,161)),label(u,v,"04",.362,.114,.035,.016))
    if name in ("scanner_screen","pack_screen"):
        window=box(u,v,.50,.50,.93,.84,.06)
        rough=.36-.07*window
        metal*=.04
        albedo=blend(albedo,rgb((29,57,63)),window*.57)
        if name=="scanner_screen":
            grid=window*step(.90,1,np.cos(tau*u*9))*box(u,v,.36,.54,.57,.58,.018)
            wave=.52+.115*np.sin(u*24)+.055*np.sin(u*59)
            signal=(1-step(.013,.025,abs(v-wave)))*box(u,v,.38,.52,.61,.63,.013)
            for i in range(4):
                signal=np.maximum(signal,box(u,v,.77+i*.050,.39+i*.049,.024,.17+i*.09,.009))
            signal=np.maximum(signal,label(u,v,"R-04",.107,.90,.018,.021))
            albedo=blend(albedo,rgb((85,178,180)),signal*.79)
            emission=rgb((74,225,220))*(.93*signal+.10*grid)[...,None]
        else:
            cells=box(u,v,.46,.5,.78,.47,.06)*step(.32,.59,np.cos(tau*(u+.02)*7))
            signal=cells*(1-step(.70,.73,u))
            albedo=blend(albedo,rgb((64,165,159)),signal*.88)
            emission=rgb((74,208,190))*(.89*signal)[...,None]
            lamp=box(u,v,.893,.5,.050,.36,.018)
            emission+=rgb((233,167,76))*lamp[...,None]*.72
    if name=="canister":
        seals=np.maximum(1-step(.065,.085,v),step(.91,.929,v))
        collar=box(u,v,.50,.59,1.05,.235,.013)
        albedo=blend(albedo,rgb((190,139,61)),collar*.95)
        albedo=blend(albedo,rgb((37,51,50)),seals)
        albedo=blend(albedo,rgb((26,38,39)),label(u,v,"R-02",.21,.655,.029,.027))
        height+=.031*seals-.010*collar
        metal=.68-.60*np.maximum(collar,seals)
        rough=.37+.31*seals+.15*collar
        ao-=.16*seals
    if name=="alloy":
        brush=noise(rng,u,v,15,148)-.5
        albedo+=.066*brush[...,None]
        height+=.008*brush
        metal[:]=.87
        rough=.39+.07*grit
    if name in ("webbing","gasket","polymer"):
        ribs=np.sin(tau*u*48)*np.sin(tau*v*59)
        factor=.018 if name=="webbing" else .007
        albedo+=factor*ribs[...,None]
        height+=factor*ribs
        metal[:]=0
        rough[:]=.85 if name=="webbing" else .74
    if name=="tool_latch":
        center=box(u,v,.49,.50,.75,.65,.12)
        ridges=center*step(.44,.59,np.cos(tau*v*5))
        albedo=blend(albedo,rgb((114,128,119)),ridges*.79)
        height+=.034*ridges
        metal[:]=.70
        rough[:]=.41
    return albedo,height,np.stack((ao,rough,metal),axis=-1),emission


def main(neutral=False):
    ROOT.mkdir(parents=True,exist_ok=True)
    base=np.zeros((SIZE,SIZE,3),dtype=np.float32)
    relief=np.zeros((SIZE,SIZE),dtype=np.float32)
    orm=np.zeros_like(base)
    emissive=np.zeros_like(base)
    rng=np.random.default_rng(94013)
    for name,(x,y,w,h) in EQUIPMENT.items():
        u,v=np.meshgrid(np.clip((np.arange(w)+.5-PADDING)/(w-2*PADDING),0,1),
                        np.clip(1-(np.arange(h)+.5-PADDING)/(h-2*PADDING),0,1))
        rect=np.s_[SIZE-y-h:SIZE-y,x:x+w]
        albedo,height,packed,light=paint_panel(name,u,v,rng)
        if neutral and name not in ("scanner_screen","pack_screen"):
            gray=.045+albedo@np.array((.30,.57,.13))
            albedo=np.repeat(gray[...,None],3,axis=-1)
        base[rect],relief[rect],orm[rect],emissive[rect]=albedo,height,packed,light
    atlas="Roster_Equipment" if neutral else "Ria_Equipment"
    for kind,data in (("BaseColor",base),("Normal",normal(relief,35)),("ORM",orm),("Emissive",emissive)):
        write_png(ROOT/f"{atlas}_{kind}.png",data)


if __name__=="__main__":
    main(neutral="--roster" in sys.argv)
