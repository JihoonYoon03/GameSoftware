"""UV rectangles shared by Ria's cloth projections and texture painter."""

SIZE = 1024
PADDING = 12
# Pixel origins are measured from the bottom left, like Blender UVs.
PANELS = {
    "front": (0, 384, 448, 640),
    "back": (448, 384, 288, 640),
    "shoulder": (736, 672, 288, 352),
    "sleeve": (736, 384, 288, 288),
    "pants_front": (0, 0, 352, 384),
    "pants_back": (352, 0, 352, 384),
    "trim": (704, 0, 320, 384),
}


def panel_uv(panel, u, v):
    x, y, width, height = PANELS[panel]
    u, v = min(1, max(0, u)), min(1, max(0, v))
    return ((x + PADDING + u*(width-2*PADDING))/SIZE,
            (y + PADDING + v*(height-2*PADDING))/SIZE)
