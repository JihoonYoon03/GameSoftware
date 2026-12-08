"""Texture coordinates shared by the roster meshes and the atlas painter."""

from ria_workwear_layout import PANELS

ROSTER=(
    "Player_Explorer","Mara_Medic","Kain_Guard","NPC_Civilian",
    "NPC_HeavyCombat","NPC_Miner","NPC_Pilot","NPC_Researcher",
)
SURFACES=("skin","visor","gloves","groom_shadow")


def uniform_tile(asset):
    return ROSTER.index(asset)%4


def uniform_map(asset):
    return "Roster_Uniforms_"+("A" if ROSTER.index(asset)<4 else "B")


def tile_uv(index,columns,rows,u,v,padding=.024):
    u=padding+(1-2*padding)*min(1,max(0,u))
    v=padding+(1-2*padding)*min(1,max(0,v))
    return (index%columns+u)/columns,(index//columns+v)/rows


def fabric_uv(asset,u,v):
    return tile_uv(uniform_tile(asset),2,2,u,v,padding=0)


def coat_uv(asset,u,v):
    return tile_uv(int(asset=="NPC_Researcher"),1,2,u,v,padding=0)


def boot_uv(asset,u,v):
    return tile_uv(ROSTER.index(asset),4,2,u,v)


def surface_uv(surface,u,v):
    return tile_uv(SURFACES.index(surface),2,2,u,v)
