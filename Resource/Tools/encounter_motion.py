"""Root-fixed poses and events for the encounter families."""
from math import cos, pi, sin, tau

from mathutils import Vector

from civic_motion import Pose, pulse, rx, ry, rz, smooth


# Integer editing frames at 30 fps. GLB is sampled at 60 Hz from the half-frame keys.
GUARDIAN = {
    "Guardian_Awaken":(57,False,{"tell_start":0,"core_visible":.61,"recover":1}),
    "Guardian_Charge_Tell":(30,False,{"tell_start":0,"attack_commit":1}),
    "Guardian_Charge_Loop":(18,True,{"attack_commit":0}),
    "Guardian_Charge_End":(24,False,{"recover":1}),
    "Guardian_Energy_Tell":(60,False,{"tell_start":0,"release":1}),
    "Guardian_Energy_Release":(11,False,{"release":0,"recover":1}),
    "Guardian_Energy_Recover":(30,False,{"recover":1}),
    "Guardian_Volley_Aim":(12,False,{"tell_start":0,"attack_commit":1}),
    "Guardian_Volley_Fire":(9,True,{"recoil_reference_1":0,"recoil_reference_2":.5}),
    "Guardian_Volley_Recover":(25,False,{"recover":1}),
    "Guardian_Absorb_Loop":(120,True,{"tell_start":0,"recover":1}),
    "Guardian_Enrage":(27,False,{"release":.56,"recover":1}),
    "Guardian_Death":(53,False,{"death_settle":.84}),
}
FAUNA={
    "Fauna_Alert_Loop":(62,True,{"tell_start":0}),
    "Fauna_Walk":(35,True,{"foot_contact":0}),
    "Fauna_Pursuit":(22,True,{"foot_contact":0}),
    "Fauna_Melee":(27,False,{"tell_start":0,"attack_commit":.46,"recover":.93}),
    "Fauna_Hit":(11,False,{"recover":1}),
    "Fauna_Death":(34,False,{"death_settle":.86}),
}
DRONE={
    "Drone_Hover_Idle":(60,True,{}),
    "Drone_Aim":(16,False,{"attack_commit":1}),
    "Drone_Fire":(8,False,{"recoil_reference":0}),
    "Drone_Hit":(12,False,{"recover":1}),
    "Drone_Crash":(33,False,{"fall_visual":0,"death_settle":.88}),
}
NEST={
    "Nest_Breathe":(84,True,{}),
    "Nest_Crack":(24,False,{"shell_crack":.31}),
    "Nest_Collapse":(38,False,{"death_settle":.84,"core_visibility_off":.65}),
}


def leg_targets(p, count, t, stride=0., lift=0., spread=0.):
    for i in range(count):
        end=f"foot.{i:02}"
        target=p.rest[end].translation.copy()
        side=1 if i%2==0 else -1
        phase=(t+((i%2+i//2)%2)*.5)%1
        target.x+=side*spread
        if stride:
            # Constant backwards stance speed, then a smooth forward swing.
            target.y+=stride*(4*phase-1 if phase<.5 else 1-2*smooth((phase-.5)*2))
            if phase>.5:
                target.z+=lift*sin(pi*(phase-.5)*2)**1.2
        p.chain(f"leg_upper.{i:02}",f"leg_lower.{i:02}",end,target,(side*.60,.38,.12))


def creature_pose(rig,name,t):
    p=Pose(rig)
    phase=tau*t
    is_guardian=name.startswith("Guardian")
    sub=name.split("_",1)[1]
    pitch=drop=sway=jaw=veil=stride=lift=spread=0.
    rise=smooth(t)
    recover=1-rise
    if sub=="Awaken":
        drop=-.36*recover+.026*pulse(t,.28,.65,.93)
        pitch=-.21*recover
        veil=.43*recover-.10*pulse(t,.44,.65,.9)
    elif sub=="Charge_Tell":
        crouch=smooth((t-.09)/.86)
        drop=-.119*crouch
        pitch=-.19*crouch
        jaw=.19*crouch
        veil=.20*crouch
    elif sub in {"Charge_Loop","Walk","Pursuit"}:
        stride,lift={"Charge_Loop":(.265,.148),"Walk":(.133,.076),"Pursuit":(.212,.127)}[sub]
        drop=-.082+.041*sin(phase)**2
        pitch=-(.17 if sub=="Charge_Loop" else .071)
        sway=.048*sin(phase)
        veil=.14 if is_guardian else 0
    elif sub=="Charge_End":
        drop=-.087*recover-.066*pulse(t,0,.32,.67)
        pitch=-.17*recover+.095*pulse(t,.11,.34,.69)
        veil=.14*recover
    elif sub=="Energy_Tell":
        jaw=-.27*rise
        drop=-.068*rise
        pitch=.16*rise
        veil=-.38*rise
    elif sub=="Energy_Release":
        pitch=.16*recover-.21*rise
        drop=-.068-.083*rise
        jaw=-.27
        veil=-.38+.20*rise
    elif sub=="Energy_Recover":
        pitch=-.21*recover
        drop=-.151*recover
        jaw=-.27*recover
        veil=-.18*recover
    elif sub=="Volley_Aim":
        pitch=-.072*rise
        jaw=-.12*rise
        drop=-.05*rise
    elif sub=="Volley_Fire":
        shot=exp_recoil((t*2)%1)
        pitch=-.072+.17*shot
        drop=-.05-.046*shot
        jaw=-.12-.10*shot
        p.relative("weapon_socket",rx(.19*shot))
    elif sub=="Volley_Recover":
        pitch=-.072*recover
        drop=-.05*recover
        jaw=-.12*recover
    elif sub=="Absorb_Loop":
        envelope=sin(pi*t)**2
        drop=-.092*envelope
        veil=.38*envelope+.045*sin(phase*4)*envelope
        pitch=-.043*envelope
    elif sub=="Enrage":
        pulse_up=pulse(t,.10,.60,.96)
        drop=-.073*pulse_up
        veil=-.50*pulse_up
        jaw=-.34*pulse_up
        pitch=.14*pulse_up
    elif sub=="Death":
        settle=smooth((t-.08)/.76)
        drop=-.68*settle
        pitch=-.22*settle
        sway=.26*settle
        veil=.48*settle
        spread=.14*settle
        jaw=-.22*settle
    elif sub=="Alert_Loop":
        pitch=.052*sin(phase)
        sway=.038*sin(phase)
        drop=-.034+.014*sin(phase)
        p.relative("head",rz(.095*sin(phase)))
    elif sub=="Melee":
        compress=pulse(t,0,.23,.42)
        strike=pulse(t,.25,.46,.72)
        drop=-.06*compress-.055*strike
        jaw=-.49*strike
        pitch=.092*compress-.29*strike
        p.translate("body",(0,-.10*strike,0))
    elif sub=="Hit":
        shock=pulse(t,0,.27,.92)
        drop=-.07*shock
        pitch=.21*shock
        sway=.14*shock
    p.translate("body",(0,0,drop))
    p.relative("body",rx(pitch)@ry(sway))
    p.relative("jaw",rx(jaw))
    for k in range(3) if is_guardian else ():
        p.relative(f"veil.{k}",ry((k-1)*veil)@rx(-veil*.56))
    if not is_guardian:
        p.relative("tail.01",rz(.13*sin(phase)*(1 if stride else .45)))
        p.relative("tail.02",rz(.15*sin(phase-.55)*(1 if stride else .45)))
    leg_targets(p,6 if is_guardian else 4,t,stride,lift,spread)
    return p


def exp_recoil(t):
    return pulse(t,0,.13,.77)


def drone_pose(rig,name,t):
    p=Pose(rig)
    sub=name.removeprefix("Drone_")
    q=tau*t
    if sub=="Hover_Idle":
        p.translate("hull",(0,0,.11*sin(q)))
        p.relative("hull",ry(.028*sin(q))@rx(.028*sin(q-.3)))
    elif sub=="Aim":
        p.relative("sensor",ry(-.10*smooth(t)))
    elif sub=="Fire":
        shock=exp_recoil(t)
        p.translate("sensor",(-.16*shock,0,0))
        p.relative("hull",ry(.08*shock))
    elif sub=="Hit":
        shock=pulse(t,0,.26,.93)
        p.relative("hull",rx(.22*shock)@rz(-.13*shock))
    elif sub=="Crash":
        drop=smooth((t-.14)/.72)
        drift=.25*pulse(t,.03,.40,.88)
        p.relative("hull",rx(.54*drop+.16*drift)@ry(.36*drop))
        p.translate("hull",(0,0,.089*drop))
        for suffix,sign in (("L",1),("R",-1)):
            p.relative("wing."+suffix,rx(sign*-.29*drop))
    return p


def nest_pose(rig,name,t):
    p=Pose(rig)
    if name=="Nest_Breathe":
        amount=.065*sin(tau*t)**2
        core=.085*sin(tau*t)
    elif name=="Nest_Crack":
        amount=.21*smooth(t)+.07*pulse(t,.08,.31,.72)
        core=.12*pulse(t,.08,.31,.79)
    else:
        amount=.21+.87*smooth(t/.83)
        core=-.35*smooth(t)
    p.translate("core",(0,0,core))
    for i in range(3):
        a=i*tau/3+.28
        p.relative(f"shell.{i}",rz(a)@ry(amount)@rz(-a))
    return p
