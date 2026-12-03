"""Stage 4 road assemblies in Blender coordinates (+X forward, +Z up)."""

from math import cos, sin, tau

from colony_building_forms import Form


def segmented_strip(g, rows, y0, y1, depth, material):
    for j, ((x0, z0), (x1, z1)) in enumerate(zip(rows, rows[1:])):
        lo = [(x0, y0, z0-depth), (x1, y0, z1-depth),
              (x1, y1, z1-depth), (x0, y1, z0-depth)]
        hi = [(x, y, z+depth) for x, y, z in lo]
        g.face(hi, material)
        g.face(lo[::-1], material)
        for k in range(4):
            if (k == 1 and j != len(rows)-2) or (k == 3 and j):
                continue
            n = (k+1) % 4
            g.face((lo[k], lo[n], hi[n], hi[k]), material)


def underpass(tier, width, portal):
    g = Form()
    edge, length = width/2, 5.0 if portal else 16.0
    for side in (-1, 1):
        name = "left" if side == 1 else "right"
        g.section = "retaining_wall_" + name
        g.block(length/2, side*(edge+.25), -3.22, length, .50, 4.36, "bulkhead")
        g.block(length/2, side*(edge+.27), -1.04, length, .54, .22, "armor")
        g.block(length/2, side*(edge+.20), -5.18, length, .38, .23, "dark")
        if portal:
            g.block(.55, side*(edge+.52), -2.70, 1.10, 1.04, 5.40, "bulkhead", .16 if tier < 2 else 0)
            g.block(.26, side*(edge+.53), -2.74, .48, .94, 3.90, "armor", .12 if tier == 0 else 0)
        if tier < 2:
            for j in range(1, 3 if portal else 8, 1 if tier == 0 else 2):
                x = length*j/(3 if portal else 8)
                g.block(x, side*(edge+.03), -3.08, .076, .064, 3.2, "armor")
        if tier < 3:
            g.section = "cyan_guide_" + name
            for j in range((3 if portal else 7) if tier < 2 else 1):
                n = (3 if portal else 7) if tier < 2 else 1
                g.block(length*(j+.5)/n, side*(edge+.013), -3.64, length/n*.87, .035, .079, "cyan")
    g.section = "roof_slab"
    g.block(length/2, 0, -.30, length, width+1.04, 1.0, "bulkhead")
    if portal:
        g.block(.27, 0, -.22, .54, width+1.75, .44, "armor", .14 if tier < 2 else 0)
        for side in (-1, 1):
            g.block(.145, side*(edge*.72), -.45, .29, edge*.44, .14, "oxide_paint")
        if tier < 3:
            g.section = "roof_guide"
            for y in (-edge*.62, 0, edge*.62):
                g.block(.009, y, -.44, .02, edge*.38, .065, "cyan")
    return g


def elevated(tier, parapet=False, ramp=False):
    g = Form()
    for side in (-1, 1):
        name = "left" if side == 1 else "right"
        if parapet:
            rows = [(0, 7.056 if ramp else 8.4), (16, 8.4)]
            g.section = "parapet_" + name
            def rail(a, b, bottom, depth, material):
                y0, y1 = sorted((side*a, side*b))
                segmented_strip(g, [(x, z+bottom+2*depth) for x, z in rows], y0, y1, depth, material)
            rail(8.42, 8.8, 0, .14, "bulkhead")
            rail(8.50, 8.8, .28, .203, "bulkhead")
            rail(8.49, 8.8, .686, .047, "armor")
            if tier < 3:
                for x in (2, 6, 10, 14) if tier < 2 else (4, 12):
                    z = rows[0][1] + (rows[1][1]-rows[0][1])*x/16
                    g.block(x, side*8.484, z+.63, .39, .03, .075, "cyan")
        else:
            g.section = "girder_" + name
            g.block(8, side*5.45, 7.225, 16, 2.49, .35, "armor")
            g.block(8, side*5.45, 7.765, 16, 1.27, .73, "bulkhead")
            g.block(8, side*5.45, 8.265, 16, 2.94, .27, "armor")
            if tier == 0:
                for x in (2.5, 6, 10, 13.5):
                    for offset in (-.68, .68):
                        g.block(x, side*5.45+offset, 7.78, .19, .20, .70, "dark")
            g.section = "pier_" + name
            g.block(8, side*5.45, .27, 2.72, 2.76, .54, "bulkhead", .27 if tier < 2 else 0)
            g.block(8, side*5.45, 3.67, 1.52, 1.57, 6.27, "bulkhead", .18)
            g.block(8, side*5.45, 6.83, 2.26, 2.24, .44, "armor", .23 if tier < 2 else 0)
            if tier < 2:
                g.block(7.227, side*5.45, 4.15, .049, .33, 3.59, "armor")
            if tier < 3:
                g.block(7.194, side*5.45, 4.76, .035, .12, .92, "cyan")
    if not parapet:
        g.section = "girder_crosshead"
        g.block(8, 0, 7.99, 1.20, 10.92, .64, "bulkhead", .19 if tier < 2 else 0)
    return g


def roundabout(tier, lanes):
    g = Form()
    outer, inner, width = (13, 7, 6) if lanes == 1 else (20.5, 11, 12.8)
    segments = (64, 36, 24, 16)[tier]
    def ring(a, b, z, material, dash=False):
        for j in range(segments):
            if dash and j % 4 >= 2:
                continue
            points = [(r*cos(i*tau/segments), r*sin(i*tau/segments), z)
                      for r, i in ((a,j),(b,j),(b,j+1),(a,j+1))]
            g.face(points, material)
    g.section = "asphalt_ring"
    ring(inner, outer, 0, "road")
    if tier < 3:
        g.section = "lane_markings"
        ring(inner+.18, inner+.29, .007, "paint")
        if lanes == 2:
            ring((inner+outer)/2-.065, (inner+outer)/2+.065, .009, "paint", True)
    g.section = "central_island"
    g.profile(0, 0, [(0, inner), (.16, inner), (.22, inner-.23)], "bulkhead", segments)
    if tier < 2:
        g.profile(0, 0, [(.206, inner-.54), (.245, inner-.60)], "terrain", 24 if tier == 0 else 16)
    end, half = outer+7.0, width/2
    for i in range(4):
        angle = i*tau/4
        def points(x, y):
            return x*cos(angle)-y*sin(angle), x*sin(angle)+y*cos(angle)
        def quad(x0, x1, y0, y1, z, mat):
            g.polygon([points(x0,y0), points(x1,y0), points(x1,y1), points(x0,y1)], z, mat)
        g.section = f"approach_{i+1}_asphalt"
        # Flat overlap runs under the ring to support independently rotated approaches.
        quad(outer-2.35, end, -half, half, -.001, "road")
        g.section = f"approach_{i+1}_sidewalk"
        for side in (-1, 1):
            y0, y1 = sorted((side*half, side*(half+2.4)))
            g.prism([points(outer+.80,y0), points(end,y0), points(end,y1), points(outer+.80,y1)],
                    0, .145, "bulkhead")
        g.prism([points(outer+.92,0), points(outer+3.6,-.44), points(outer+3.8,.61)],
                0, .13, "armor")
        if tier < 3:
            g.section = f"approach_{i+1}_crosswalk"
            stripes = (8 if lanes == 1 else 16) if tier < 2 else (4 if lanes == 1 else 8)
            for j in range(stripes):
                start = -half+(j+.20)*width/stripes
                quad(end-2.23, end-.92, start, start+.55*width/stripes, .006, "paint")
            if tier < 2:
                for j in range(4 if lanes == 1 else 7):
                    y = half*(j+.3)/(4 if lanes == 1 else 7)
                    g.polygon([points(outer+.43,y-.22), points(outer+.43,y+.22),
                               points(outer+.02,y)], .009, "paint")
    return g


def road_end(tier):
    g = Form()
    g.section = "transition_surface"
    g.polygon([(0,-5.35),(5.8,-5.35),(8,-4.47),(9.8,-2.92),(8.8,-1.31),
               (10.1,1.29),(8.6,3.9),(6.7,5.35),(0,5.35)], 0, "road")
    g.polygon([(6,-5.35),(11.2,-4.82),(16,-3.50),(16,3.50),(10.8,4.72),(6.7,5.35)],
              -.013, "terrain")
    if tier < 2:
        for side in (-1, 1):
            g.polygon([(0,side*4.55),(0,side*4.67),(5.3,side*4.67),(5.7,side*4.55)], .007, "paint")
    g.section = "temporary_barriers"
    for side in (-1,1):
        for j in range(2 if tier < 2 else 1):
            x, y = 7.75 + 2.6*j, side*(5.3-.4*j)
            g.block(x, y, .20, 1.62, .50, .40, "armor", .09 if tier == 0 else 0)
            g.block(x, y, .49, 1.49, .37, .22, "oxide_paint")
            if tier < 3:
                g.block(x-.76, y, .49, .044, .29, .10, "amber")
    return g
