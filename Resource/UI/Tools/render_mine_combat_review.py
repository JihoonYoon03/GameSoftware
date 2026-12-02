"""Render UI-31 layout proofs and a time-based review of the shared VFX artwork."""
import json
import math
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

UI=Path(__file__).resolve().parents[1]
ROOT=UI.parent
FONT=Path("C:/Windows/Fonts")
INK="#eaf5f7"
MINT="#86dfd8"
GOLD="#ffd185"
RISK="#ff9d6d"


def caption(draw,xy,text,px=19,color=INK,bold=False,max_width=None):
    font=ImageFont.truetype(str(FONT/("malgunbd.ttf" if bold else "malgun.ttf")),px)
    if max_width is not None:
        assert draw.textlength(text,font=font)<=max_width,text
    draw.text(xy,text,fill=color,font=font)


def sprite(image,name,xy,w=None,h=None):
    source=Image.open(UI/f"Export/Components/{name}.png").convert("RGBA")
    if w is not None:
        source=source.resize((w,h),Image.Resampling.LANCZOS)
    image.alpha_composite(source,xy)


def backdrop(w,h):
    image=Image.new("RGBA",(w,h),"#0c1721")
    d=ImageDraw.Draw(image)
    d.polygon(((0,h*.56),(w*.57,h*.20),(w,h*.46),(w,h),(0,h)),fill="#162830")
    d.polygon(((0,h*.56),(w*.57,h*.20),(w*.42,h*.45),(0,h*.83)),fill="#15212c")
    d.polygon(((w*.83,h*.31),(w,h*.47),(w,h*.91),(w*.91,h*.82)),fill="#0b151f")
    for i in range(-5,17):
        x=i*w*.11
        d.line((x,h,x+w*.74,h*.29),fill="#233740",width=1)
        d.line((x,h,x-w*.62,h*.25),fill="#233740",width=1)
    return image


def fill(draw,x,y,w,h,fraction,color):
    size=round(w*min(1,max(0,fraction)))
    if size:
        draw.rectangle((x,y,x+size-1,y+h-1),fill=color)


def ui_layouts():
    out=UI/"Preview/20261201"
    out.mkdir(parents=True,exist_ok=True)
    contact=Image.new("RGB",(1280,800),"#0c1721")
    rows=(("absorb","피해 흡수","사격 중지",.61,.68,True),
          ("burst","에너지 발산","푸른 원으로 대피",.52,.22,False),
          ("volley","투사체 연사","계속 이동",.29,1,True),
          ("charge","돌진 전조","돌진 경로에서 벗어나세요",.79,0,False))
    for j,(state,phase,prompt,hp,energy,rage) in enumerate(rows):
        im=backdrop(1280,800)
        d=ImageDraw.Draw(im)
        caption(d,(28,26),"주 임무 · 공명 신호 조사",21)
        caption(d,(28,756),"체력  146 / 210",22)
        d.line((602,415,615,415),fill="#b8cdd2",width=1);d.line((665,415,678,415),fill="#b8cdd2",width=1)
        sprite(im,"mine_boss_frame",(411,68),458,122)
        d=ImageDraw.Draw(im)
        caption(d,(428,78),"광산 수호자",23,bold=True,max_width=240)
        if rage:
            sprite(im,"mine_phase_enraged",(765,79),20,20)
            caption(d,(792,79),"광폭화",15,GOLD)
        elif state=="absorb":
            caption(d,(748,79),"흡수 에너지",15,MINT)
        sprite(im,"mine_boss_health_track",(430,115),420,15)
        sprite(im,"mine_boss_absorb_track",(430,137),420,7)
        d=ImageDraw.Draw(im)
        fill(d,432,117,416,11,hp,GOLD if rage else "#cd8185")
        fill(d,432,139,416,3,energy,MINT)
        sprite(im,"mine_phase_"+state,(431,153),24,24)
        caption(d,(463,153),phase,16)
        caption(d,(570,151),prompt,19,GOLD if rage else MINT,True,max_width=272)
        im.save(out/("Guardian_"+state+".png"))
        contact.paste(im.convert("RGB").resize((640,400)),(640*(j%2),400*(j//2)))
    contact.save(out/"Guardian_UI_States.png")

    im=backdrop(1280,800)
    d=ImageDraw.Draw(im)
    d.rounded_rectangle((320,504,960,730),radius=15,fill="#0b1820",outline="#687d87",width=1)
    caption(d,(350,524),"프리즘 광맥 채굴",24,bold=True)
    caption(d,(795,528),"단계 2 / 3",18,MINT)
    sprite(im,"mine_timing_empty_track",(350,579),580,37)
    d=ImageDraw.Draw(im)
    # These measurements are review inputs. The production texture contains only the track.
    track_x,track_w=350,580
    for (start,end),color in (((.57,.73),"#577473"),((.622,.663),"#b98241")):
        left,right=round(track_x+start*track_w),round(track_x+end*track_w)
        assert right>left
        d.rectangle((left,583,right,608),fill=color,outline=GOLD if start>.6 else MINT)
    needle=round(track_x+.615*track_w)
    d.line((needle,574,needle,620),fill=INK,width=3)
    caption(d,(350,632),"누적 실패 2 / 3",17,RISK)
    for j in range(3):
        sprite(im,"mine_strike_failed" if j<2 else "mine_strike_empty",(499+j*29,631))
    caption(d,(350,685),"실패 시 체력 피해 · 경보 · 3회 실패 시 자원 소실",17,GOLD,max_width=570)
    im.save(out/"Mining_Timing_UI.png")


def timing_movie():
    source=json.loads((ROOT/"Documentation/encounter_vfx_v4.json").read_text("utf-8"))
    data=Image.open(ROOT/source["paths"][0]).getchannel("A")
    masks={}
    for key,item in source["tiles"].items():
        x,y,w,h=item["rect_xywh"]
        masks[key]=data.crop((x,y,x+w,y+h))
    w,h=832,480
    base=backdrop(w,h)
    frames=[]
    dt=.05

    def place(image,name,center,dimensions,color,gain=1,angle=0):
        mask=masks[name].resize(tuple(max(2,round(v)) for v in dimensions),Image.Resampling.BILINEAR)
        if angle:
            mask=mask.rotate(angle,expand=True,resample=Image.Resampling.BICUBIC)
        if gain!=1:
            mask=mask.point(lambda i:round(i*max(0,min(gain,1))))
        sprite=Image.new("RGBA",mask.size,color)
        sprite.putalpha(mask)
        image.paste(sprite,(round(center[0]-mask.width/2),round(center[1]-mask.height/2)),sprite)

    def render(label,seconds,operation):
        for i in range(round(seconds/dt)):
            t=i*dt
            im=base.copy()
            operation(im,t)
            d=ImageDraw.Draw(im)
            d.rounded_rectangle((20,16,812,85),radius=9,fill="#0b1722",outline="#557980")
            caption(d,(38,22),label,24,bold=True,max_width=705)
            caption(d,(38,55),f"{t:04.2f} / {seconds:.2f}초",15,MINT)
            fill(d,548,60,235,5,(t+dt)/seconds,MINT)
            frames.append(im.convert("RGB").quantize(colors=96,method=Image.Quantize.MEDIANCUT))

    for j,angle in enumerate((0,-13,12),1):
        origin=(173,299)
        lane_center=(414,299+angle*1.5)
        render(f"돌진 {j} / 3 · 경로 고정",1,lambda im,t,a=angle:place(
            im,"charge_lane",lane_center,(535,93),RISK,.73+.22*math.sin(t*math.pi)**2,-a))
        render(f"돌진 {j} / 3 · 발밑 먼지",.45,lambda im,t,a=angle:(
            place(im,"dust",(origin[0]+920*t,origin[1]+a*t*4),(82+90*t,35+40*t),"#bcb28c",1-t),
            place(im,"trail",(origin[0]+860*t,origin[1]-14+a*t*4),(138,24),"#b887fa",.76)))
    centre=(416,306)
    safe=((289,319),(448,239),(521,346))
    def burst(im,t,release=False):
        place(im,"energy_radius",centre,(650,275),RISK,.95 if release else .64)
        if release:
            place(im,"nest_wave",centre,(95+1200*t,48+700*t),"#ffa568",.86)
        for p in safe:
            place(im,"safe_ring",p,(106,55),MINT)
    render("전방위 발산 전조 · 닫힌 안전 원 3곳",2,burst)
    render("발산 · 안전 원 유지",.35,lambda im,t:burst(im,t,True))
    def volley(im,t):
        for k in range(8):
            age=t-k*.15
            if 0<=age<.84:
                x=199+636*age;y=247+(k%3-1)*45*age
                place(im,"trail",(x-36,y),(93,31),"#b285ed",.4)
                place(im,"projectile",(x,y),(67,29),"#f0ddff",.81)
                if age<.09:
                    place(im,"muzzle",(194,247),(96,96),"#ebbdff",.83)
                if age>.76:
                    place(im,"impact",(x,y),(74,74),"#f4ccff",(age-.76)*11)
    render("연사 · 총구광 / 투사체 / 충돌광",1.65,volley)
    def absorb(im,t):
        place(im,"absorb_inflow",centre,(300,233),"#a587ff",.8,(t*35)%360)
        place(im,"enrage_core",centre,(140,140),"#dfb0ff",.68+.26*math.sin(t*7)**2)
    render("피해 흡수 · 중심핵으로 유입",4,absorb)
    render("광폭화 · 중심핵 점등",.7,lambda im,t:place(im,"enrage_core",centre,(200-55*t,200-55*t),"#ff9662",1))
    render("파편·불꽃 · 광맥과 드론 피격",.65,lambda im,t:(
        place(im,"fragments",(219,315),(100+235*t,60+100*t),"#d7ae81",1-t),
        place(im,"spark",(568,258),(150,150),"#ffd185",1-t)))
    render("둥지 핵 파괴 · 낮은 공명파",.6,lambda im,t:place(im,"nest_wave",centre,(126+390*t,75+100*t),"#a991f7",1-t))
    render("워프 · 동기화와 도착",.85,lambda im,t:place(
        im,"warp_ring" if t<.53 else "warp_arrival",centre,(380,176),"#81f9d4",.58+.30*math.sin(t*9)**2))
    out=ROOT/"Preview/Encounters/Encounter_VFX_Timing.gif"
    out.parent.mkdir(parents=True,exist_ok=True)
    frames[0].save(out,save_all=True,append_images=frames[1:],duration=50,loop=0,optimize=True)
    print("Review frames",len(frames))


if __name__=="__main__":
    ui_layouts()
    timing_movie()
