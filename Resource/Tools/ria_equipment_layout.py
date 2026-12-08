"""Shared equipment atlas layout and projection for Ria's three socket props."""

from math import atan2, tau

from ria_workwear_layout import PADDING, SIZE

EQUIPMENT = {
    "pack_cover": (0, 400, 384, 624),
    "scanner_cover": (384, 720, 368, 304),
    "tool_case": (752, 720, 272, 304),
    "scanner_screen": (384, 480, 368, 240),
    "pack_screen": (752, 560, 272, 160),
    "tool_latch": (752, 400, 272, 160),
    "canister": (0, 0, 384, 400),
    "webbing": (384, 0, 208, 480),
    "alloy": (592, 0, 208, 400),
    "polymer": (800, 0, 224, 400),
    "gasket": (592, 400, 160, 80),
}


def equipment_uv(panel,u,v):
    x,y,w,h=EQUIPMENT[panel]
    return ((x+PADDING+min(1,max(0,u))*(w-2*PADDING))/SIZE,
            (y+PADDING+min(1,max(0,v))*(h-2*PADDING))/SIZE)


def centered(p,first,second):
    a,x,w=first
    b,y,h=second
    return .5+(p[a]-x)/w,.5+(p[b]-y)/h


def panel_for(role,surface,face):
    """Choose UV islands based on the modeled functional surfaces."""
    if role=="forearm_scanner":
        if surface=="lift_lens" and face.normal.z>.72:
            return "scanner_screen",((0,.532,.074),(1,-.060,.027))
        if surface=="scanner_cover" and face.normal.z>.64:
            return "scanner_cover",((0,.534,.134),(1,-.054,.061))
    if role=="field_pack":
        # The visible pack cover faces the back of the character.
        if surface=="work_ochre" and face.normal.y>.64:
            return "pack_cover",((0,0,-.190),(2,1.231,.235))
        if surface=="lift_lens" and face.normal.y>.72:
            return "pack_screen",((0,0,-.098),(2,1.264,.012))
        if surface=="scanner_cover" and abs(face.normal.z)<.78:
            return "canister",None
    if role=="belt_pouch":
        if surface=="work_ochre" and face.normal.y<-.64:
            return "tool_case",((0,-.163,.103),(2,1.008,.124))
        if surface=="scanner_cover" and face.normal.y<-.72:
            return "tool_latch",((0,-.173,.049),(2,1.033,.034))
    return {
        "pack_canvas":"webbing",
        "hardware":"alloy",
        "scanner_cover":"polymer",
        "work_ochre":"polymer",
        "canopy_seal":"gasket",
        "lift_lens":"gasket",
    }[surface],None


def map_equipment(obj,role,material):
    mesh=obj.data
    uv=mesh.uv_layers.active.data
    material_names=[m.name.removeprefix("Colony_") for m in mesh.materials]
    for face in mesh.polygons:
        panel,projection=panel_for(role,material_names[face.material_index],face)
        points=[mesh.vertices[mesh.loops[i].vertex_index].co for i in face.loop_indices]
        if panel=="canister":
            around=[(atan2(p.y-.150,p.x-.126)/tau)%1 for p in points]
            if max(around)-min(around)>.5:
                # The cylinder wrap seam follows an existing longitudinal edge.
                around=[a+1 if a<.5 else a for a in around]
            values=[(u,(p.z-1.095)/.147) for u,p in zip(around,points)]
        elif projection:
            values=[centered(p,*projection) for p in points]
        else:
            major=max(range(3),key=lambda axis:abs(face.normal[axis]))
            a,b=((1,2),(0,2),(0,1))[major]
            # Continuous locally projected tile for case edges, seals and straps.
            lo=[min(p[i] for p in points) for i in (a,b)]
            base=[(x*4)%0.32 for x in lo]
            values=[(.17+base[0]+(p[a]-lo[0])*2,.17+base[1]+(p[b]-lo[1])*2) for p in points]
        for index,(u,v) in zip(face.loop_indices,values):
            uv[index].uv=equipment_uv(panel,u,v)
        face.material_index=0
    mesh.materials.clear()
    mesh.materials.append(material)
