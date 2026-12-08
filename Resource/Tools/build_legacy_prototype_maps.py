"""Paint the Ria prototype's cloth details, face tint and close-range hair."""

from pathlib import Path
import sys
import numpy as np

from build_colony_textures import blend, normal, rgb, step
from build_shared_effect_textures import noise
from human_sheet_maps import write_png
from ria_workwear_layout import PADDING, PANELS, SIZE

ROOT = Path(__file__).resolve().parents[1]/"Export/Textures/Prototypes"


def save(name, base, relief, rough):
    ones=np.ones_like(relief)
    maps=(("BaseColor",base),("Normal",normal(relief,34)),
          ("ORM",np.stack((ones*.985,ones*rough,ones*0),axis=-1)))
    for kind,pixels in maps:
        write_png(ROOT/f"{name}_{kind}.png",np.clip(pixels,0,1))


def line(distance,width):
    return 1-step(width*.60,width,abs(distance))


def workwear(rng):
    colors = {
        "front": (73, 106, 99), "back": (68, 100, 94), "shoulder": (187, 123, 42),
        "sleeve": (66, 97, 92), "pants_front": (54, 64, 73), "pants_back": (50, 60, 67),
        "trim": (42, 57, 58),
    }
    base=np.zeros((SIZE,SIZE,3),dtype=np.float32)
    relief=np.zeros((SIZE,SIZE),dtype=np.float32)
    roughness=np.zeros((SIZE,SIZE),dtype=np.float32)
    for panel,(x,y,w,h) in PANELS.items():
        # Edge-extruded padding keeps adjacent islands out of filtered seam texels.
        u,v=np.meshgrid(np.clip((np.arange(w)+.5-PADDING)/(w-2*PADDING),0,1),
                        np.clip(1-(np.arange(h)+.5-PADDING)/(h-2*PADDING),0,1))
        micro=noise(rng,u,v,107,133)-.5
        weave=np.sin((u*92+v*77)*2*np.pi)*np.cos((u*91-v*77)*2*np.pi)
        paint=np.clip(rgb(colors[panel])+.019*micro[...,None]+.006*weave[...,None],0,1)
        height=.008*weave+.004*micro
        rough=np.full_like(height,.80)
        if panel=="front":
            tape=line(u-.50,.026)
            teeth=line(u-.50,.009)*step(.36,.65,np.mod(v*77,1))
            seam=line(v-(.419+.38*abs(u-.5)),.009)*step(.14,.20,abs(u-.5))*(1-step(.34,.40,abs(u-.5)))
            tag=line(u-.728,.078)*line(v-.635,.034)
            bars=tag*line(v-.635,.017)*line(u-.728,.052)*step(.45,.57,np.mod((u-.651)*46,1))
            paint=blend(paint,rgb((34,49,47)),np.maximum(.84*tape,.82*seam))
            paint=blend(paint,rgb((113,132,127)),teeth*.81)
            paint=blend(paint,rgb((27,43,45)),tag)
            paint=blend(paint,rgb((200,222,203)),bars)
            height+=.026*teeth-.035*seam+.018*tag
        if panel in ("front","back"):
            welt=1-step(.054,.062,v)
            stitches=line(v-.081,.008)*step(.34,.49,np.mod(u*64,1))
            paint=blend(paint,rgb((42,63,61)),welt*.90)
            paint=blend(paint,rgb((118,149,130)),stitches*.48)
            height+=.018*welt+.012*stitches
        if panel=="shoulder":
            piping=np.maximum(1-step(.025,.041,u),step(.962,.979,u))
            stitch=line(u-.081,.010)+line(u-.924,.010)
            stitch*=step(.30,.46,np.mod(v*56,1))
            # The inset gray tape follows the shoulder's circumferential UV.
            tape=step(.754,.767,u)*(1-step(.814,.832,u))
            paint=blend(paint,rgb((57,67,62)),piping)
            paint=blend(paint,rgb((202,184,118)),stitch*.66)
            paint=blend(paint,rgb((157,171,153)),tape*.87)
            height+=.023*piping+.020*stitch+.016*tape
            rough-=.17*tape
        if panel=="sleeve":
            cuff=step(.89,.904,u)
            linework=line(u-.865,.009)*step(.37,.55,np.mod(v*35,1))
            paint=blend(paint,rgb((37,57,55)),cuff)
            paint=blend(paint,rgb((111,135,116)),linework*.64)
            height+=.015*cuff+.013*linework
        if panel=="pants_front":
            # Reinforced knee panels and thigh pocket welt share the front chart.
            outer=abs(u-.5)
            knee=step(.085,.101,outer)*(1-step(.306,.337,outer))*step(.207,.222,v)*(1-step(.428,.447,v))
            knee_seam=knee*line(v-.421,.013)*step(.38,.53,np.mod(u*75,1))
            pocket=line(v-(.791+.19*outer),.010)*step(.14,.176,outer)*(1-step(.315,.34,outer))
            paint=blend(paint,rgb((43,53,62)),knee*.92)
            paint=blend(paint,rgb((102,111,116)),knee_seam*.59)
            paint=blend(paint,rgb((29,39,45)),pocket*.85)
            height+=.021*knee+.014*knee_seam-.016*pocket
        rect=np.s_[SIZE-y-h:SIZE-y,x:x+w]
        base[rect],relief[rect],roughness[rect]=paint,height,rough
    save("Ria_Workwear",base,relief,roughness)


def hair_maps(rng,u,v):
    lane=np.floor(4*u).astype(int)
    across=4*u-lane
    drift=.022*np.sin(7*v+lane*.68)+.008*np.sin(19*v+lane)
    curved=across-drift
    individual=np.floor(curved*83)/83
    seeds=noise(rng,individual,(lane+.5)/4,81,5)
    strand=.5+.5*np.cos(2*np.pi*curved*83)
    clumps=.5+.5*np.sin((curved*12+lane*.17+.13*np.sin(v*7))*2*np.pi)
    brown=blend(rgb((34,26,23)),rgb((93,70,53)),.18+.29*strand+.20*clumps+.17*seeds)
    root_shade=.69+.31*step(.01,.25,v)
    brown*=root_shade[...,None]
    # Adjacent wide roots overlap while the strand lengths separate into a soft tip.
    width=(.507-.097*step(.76,1,v))*(1-.07*np.sin(v*5+lane)**2)
    edge=1-step(.91,1.031,abs(curved-.50)/width+.035*np.sin(v*29+lane))
    tip=1-step(.79+.188*seeds,.87+.146*seeds,v)
    wisps=.48+.52*step(.13,.51,strand+.23*clumps)
    alpha=edge*tip*wisps
    save("Ria_HairRibbon",np.dstack((brown,alpha)),.004*strand+.0024*clumps,.70)


def main():
    ROOT.mkdir(parents=True,exist_ok=True)
    coords=(np.arange(1024)+.5)/1024
    u,v=np.meshgrid(coords,1-coords)
    rng=np.random.default_rng(1729)
    grain=noise(rng,u,v,233,241)-.5
    workwear(rng)

    face_maps(u,v,grain)
    hair_maps(rng,u,v)


def face_maps(u,v,grain,masculine=False):
    # Coordinates match the canonical jaw/eye/forehead face projection.
    skin=blend(rgb((144,97,82)),rgb((186,131,112)),.57+.12*grain)
    for x in (.322,.678):
        gate=np.exp(-((u-x)/.114)**2)
        lid=np.exp(-((v-.578-.10*(u-x))/.045)**2)*gate
        brow=np.exp(-((v-.660-.15*(u-x))/(.024 if masculine else .017))**2)*gate
        white=np.clip(1-((u-x)/.085)**2-((v-.572-.10*(u-x))/.024)**2,0,1)
        iris=np.clip(1-((u-x-.009)/.028)**2-((v-.571)/.030)**2,0,1)
        skin=blend(skin,rgb((106,66,57)),lid*.42)
        skin=blend(skin,rgb((63,43,40)),brow*.73)
        skin=blend(skin,rgb((208,182,153)),np.sqrt(white)*.76)
        skin=blend(skin,rgb((55,66,56)),np.sqrt(iris)*np.sqrt(white))
    lips=np.exp(-((u-.50)/.145)**4-((v-.280+.055*abs(u-.5))/.027)**2)
    skin=blend(skin,rgb((127,67,64)),lips*(.49 if masculine else .67))
    if masculine:
        jaw=step(.096,.169,abs(u-.5))*(1-step(.270,.345,abs(u-.5)))*(1-step(.274,.424,v))
        chin=line(v-.204,.064)*line(u-.5,.222)
        follicles=step(-.12,.25,grain)
        skin=blend(skin,rgb((122,92,77)),np.maximum(jaw,chin)*(.22+.21*follicles))
    save("Roster_Face" if masculine else "Ria_Face",skin,.003*grain,.71)


if __name__=="__main__":
    if "--roster" in sys.argv:
        ROOT.mkdir(parents=True,exist_ok=True)
        s=(np.arange(SIZE)+.5)/SIZE
        u,v=np.meshgrid(s,1-s)
        face_maps(u,v,noise(np.random.default_rng(1729),u,v,233,241)-.5,masculine=True)
    else:
        main()
