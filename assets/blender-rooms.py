# Renders the rooms the kit stands in, other than the default studio (which
# tools/roomgen paints), through the same camera as blender-kit.py.
#
#   blender -b -P assets/blender-rooms.py -- room=garage out=<file.png> [scale=0.5] [samples=64]
#
# Rooms: garage, club, warehouse, attic. Each is a set of simple objects with
# procedural materials: no textures or models from anywhere else. The kit
# isn't in the picture; base.png adds its shadow on the floor, so every room
# has a flat floor at z = 0 and nothing standing where the kit does (about
# x -1.6 to 1.4, y -1 to 1.1). The middle of the back wall is behind the kit,
# so what makes a room recognizable goes above it and to its sides.
import bpy, json, math, os, random, sys
import numpy as np
from mathutils import Matrix, Vector, noise

args = dict(a.split('=', 1) for a in sys.argv if '=' in a)
ROOM = args['room']
OUT = args['out']
SCALE = float(args.get('scale', '0.5'))
SAMPLES = int(args.get('samples', '64'))
rnd = random.Random(7)          # the same room every time

bpy.ops.wm.read_factory_settings(use_empty=True)
scn = bpy.context.scene
scn.render.engine = 'CYCLES'
scn.cycles.device = 'CPU'
scn.cycles.samples = SAMPLES
scn.cycles.use_denoising = True
scn.cycles.sample_clamp_indirect = 3.0
scn.cycles.max_bounces = 6
scn.render.resolution_x, scn.render.resolution_y = int(2560 * SCALE), int(1488 * SCALE)
scn.render.image_settings.file_format = 'PNG'
scn.render.image_settings.color_mode = 'RGB'
scn.view_settings.view_transform = 'AgX'
scn.view_settings.look = 'AgX - Medium High Contrast'
world = bpy.data.worlds.new('W'); scn.world = world; world.use_nodes = True
BG = world.node_tree.nodes['Background']

# ---------- materials ----------
def mat(name, color, color2=None, rough=0.7, metal=0.0, scale=6.0, stretch=(1, 1, 1), bump=0.0, contrast=(0.35, 0.65), detail=6.0):
    """A material whose color varies between two, by noise (stretched, for wood grain or drips)."""
    m = bpy.data.materials.new(name); m.use_nodes = True
    nt = m.node_tree; p = nt.nodes['Principled BSDF']
    p.inputs['Metallic'].default_value = metal
    p.inputs['Roughness'].default_value = rough
    p.inputs['Base Color'].default_value = (*color, 1)
    tc = nt.nodes.new('ShaderNodeTexCoord'); mp = nt.nodes.new('ShaderNodeMapping')
    mp.inputs['Scale'].default_value = stretch
    nt.links.new(tc.outputs['Object'], mp.inputs[0])
    n = nt.nodes.new('ShaderNodeTexNoise'); n.inputs['Scale'].default_value = scale; n.inputs['Detail'].default_value = detail
    nt.links.new(mp.outputs[0], n.inputs['Vector'])
    if color2:
        r = nt.nodes.new('ShaderNodeValToRGB')
        r.color_ramp.elements[0].position, r.color_ramp.elements[1].position = contrast
        r.color_ramp.elements[0].color = (*color, 1); r.color_ramp.elements[1].color = (*color2, 1)
        nt.links.new(n.outputs['Fac'], r.inputs[0]); nt.links.new(r.outputs[0], p.inputs['Base Color'])
    if bump:
        b = nt.nodes.new('ShaderNodeBump'); b.inputs['Strength'].default_value = bump; b.inputs['Distance'].default_value = 0.01
        nt.links.new(n.outputs['Fac'], b.inputs['Height']); nt.links.new(b.outputs[0], p.inputs['Normal'])
    return m

def brick_mat(name, a, b, mortar, scale=1.0, width=0.215, row=0.075, joint=0.006):
    """Bricks on a wall that faces the camera (in x and z)."""
    m = bpy.data.materials.new(name); m.use_nodes = True
    nt = m.node_tree; p = nt.nodes['Principled BSDF']; p.inputs['Roughness'].default_value = 0.85
    g = nt.nodes.new('ShaderNodeNewGeometry'); s = nt.nodes.new('ShaderNodeSeparateXYZ'); c = nt.nodes.new('ShaderNodeCombineXYZ')
    add = nt.nodes.new('ShaderNodeMath'); add.operation = 'ADD'       # so side walls get bricks too
    nt.links.new(g.outputs['Position'], s.inputs[0])
    nt.links.new(s.outputs['X'], add.inputs[0]); nt.links.new(s.outputs['Y'], add.inputs[1])
    nt.links.new(add.outputs[0], c.inputs['X']); nt.links.new(s.outputs['Z'], c.inputs['Y'])
    br = nt.nodes.new('ShaderNodeTexBrick')
    br.inputs['Color1'].default_value = (*a, 1); br.inputs['Color2'].default_value = (*b, 1); br.inputs['Mortar'].default_value = (*mortar, 1)
    br.inputs['Scale'].default_value = scale; br.inputs['Brick Width'].default_value = width; br.inputs['Row Height'].default_value = row
    br.inputs['Mortar Size'].default_value = joint; br.inputs['Mortar Smooth'].default_value = 0.3; br.inputs['Bias'].default_value = -0.1
    nt.links.new(c.outputs[0], br.inputs['Vector'])
    n = nt.nodes.new('ShaderNodeTexNoise'); n.inputs['Scale'].default_value = 9; n.inputs['Detail'].default_value = 8
    nt.links.new(g.outputs['Position'], n.inputs['Vector'])
    mx = nt.nodes.new('ShaderNodeMixRGB'); mx.blend_type = 'MULTIPLY'; mx.inputs[0].default_value = 0.7
    nt.links.new(br.outputs['Color'], mx.inputs[1]); nt.links.new(n.outputs['Fac'], mx.inputs[2]); nt.links.new(mx.outputs[0], p.inputs['Base Color'])
    b = nt.nodes.new('ShaderNodeBump'); b.inputs['Strength'].default_value = 0.7; b.inputs['Distance'].default_value = 0.012; b.invert = True
    nt.links.new(br.outputs['Fac'], b.inputs['Height']); nt.links.new(b.outputs[0], p.inputs['Normal'])
    return m

def glow(name, color, strength):
    m = bpy.data.materials.new(name); m.use_nodes = True
    p = m.node_tree.nodes['Principled BSDF']; p.inputs['Base Color'].default_value = (0, 0, 0, 1)
    p.inputs['Emission Color'].default_value = (*color, 1); p.inputs['Emission Strength'].default_value = strength
    return m

# ---------- objects ----------
def finish(o, m, bevel=0.0):
    o.data.materials.append(m)
    if bevel:
        b = o.modifiers.new('b', 'BEVEL'); b.width = bevel; b.segments = 2
    return o

def box(lo, hi, m, bevel=0.0, rot=(0, 0, 0)):
    """From one corner to the opposite one."""
    lo, hi = Vector(lo), Vector(hi)
    bpy.ops.mesh.primitive_cube_add(size=1, location=(lo + hi) / 2, rotation=rot)
    o = bpy.context.object; o.scale = hi - lo
    bpy.ops.object.transform_apply(location=False, rotation=False, scale=True)
    return finish(o, m, bevel)

def rod(a, b, r, m, verts=20):
    a, b = Vector(a), Vector(b)
    bpy.ops.mesh.primitive_cylinder_add(radius=r, depth=(b - a).length, location=(a + b) / 2, vertices=verts)
    o = bpy.context.object; o.rotation_mode = 'QUATERNION'; o.rotation_quaternion = (b - a).to_track_quat('Z', 'Y')
    bpy.ops.object.shade_smooth_by_angle()
    return finish(o, m)

def ball(loc, r, m, scale=(1, 1, 1)):
    bpy.ops.mesh.primitive_uv_sphere_add(radius=r, location=loc, segments=32, ring_count=16)
    o = bpy.context.object; o.scale = scale; bpy.ops.object.shade_smooth()
    return finish(o, m)

def wave(x0, x1, y, z0, z1, m, pitch, depth, steps=8):
    """A sheet that waves toward the camera and back: a curtain."""
    n = int((x1 - x0) / pitch * steps); verts = []
    for i in range(n + 1):
        x = x0 + (x1 - x0) * i / n; t = 2 * math.pi * (x - x0) / pitch
        d = depth * (math.sin(t) + 0.35 * math.sin(2.3 * t + 1))
        verts += [(x, y + d * 0.7, z1), (x + 0.02 * math.sin(t * 0.7), y + d, z0)]
    me = bpy.data.meshes.new('wave'); me.from_pydata(verts, [], [(2 * i, 2 * i + 1, 2 * i + 3, 2 * i + 2) for i in range(n)])
    o = bpy.data.objects.new('wave', me); scn.collection.objects.link(o)
    for p in me.polygons: p.use_smooth = True
    return finish(o, m)

def area(loc, aim, energy, size, color=(1, 1, 1)):
    ld = bpy.data.lights.new('A', 'AREA'); ld.energy = energy; ld.size = size; ld.color = color
    o = bpy.data.objects.new('A', ld); o.location = loc
    o.rotation_mode = 'QUATERNION'; o.rotation_quaternion = (Vector(aim) - Vector(loc)).to_track_quat('-Z', 'Y')
    o.visible_camera = False
    scn.collection.objects.link(o)

def spot(loc, aim, energy, degrees, color=(1, 0.8, 0.55), blend=0.7):
    ld = bpy.data.lights.new('S', 'SPOT'); ld.energy = energy; ld.spot_size = math.radians(degrees); ld.spot_blend = blend
    ld.shadow_soft_size = 0.06; ld.color = color
    o = bpy.data.objects.new('S', ld); o.location = loc
    o.rotation_mode = 'QUATERNION'; o.rotation_quaternion = (Vector(aim) - Vector(loc)).to_track_quat('-Z', 'Y')
    scn.collection.objects.link(o)

def point(loc, energy, color=(1, 0.75, 0.45), size=0.05):
    ld = bpy.data.lights.new('P', 'POINT'); ld.energy = energy; ld.color = color; ld.shadow_soft_size = size
    o = bpy.data.objects.new('P', ld); o.location = loc; scn.collection.objects.link(o)

def shell(left, right, back, height, wall, floor, ceiling, side=None):
    """The floor, walls and ceiling, open behind the camera."""
    box((left - 0.2, -5, -0.1), (right + 0.2, back + 0.2, 0), floor)
    if wall: box((left - 0.2, back, 0), (right + 0.2, back + 0.2, height), wall)
    box((left - 0.2, -5, 0), (left, back, height), side or wall); box((right, -5, 0), (right + 0.2, back, height), side or wall)
    if ceiling: box((left - 0.2, -5, height), (right + 0.2, back + 0.2, height + 0.1), ceiling)

def boards(x0, x1, y0, y1, width, mats, along='y', z=0.0, gap=0.003, thick=0.02):
    """A plank floor."""
    x = x0
    while x < x1:
        y = y0 - rnd.random() * 2
        while y < y1:
            e = y + 1.6 + rnd.random() * 0.8
            box((x + gap / 2, y + gap / 2, z - thick), (min(x + width, x1) - gap / 2, e - gap / 2, z), rnd.choice(mats), 0.0015)
            y = e
        x += width

def rug(x0, x1, y0, y1, field, border, line):
    box((x0, y0, 0), (x1, y1, 0.008), border, 0.003)
    box((x0 + 0.13, y0 + 0.13, 0.002), (x1 - 0.13, y1 - 0.13, 0.0095), line)
    box((x0 + 0.17, y0 + 0.17, 0.002), (x1 - 0.17, y1 - 0.17, 0.011), field)

# ---------- pictures for the walls ----------
class Picture:
    """A small picture, painted from soft-edged shapes. Positions and sizes are
    in units of its height, from the bottom left corner."""
    def __init__(self, aspect, top, bottom, seed, size=420):
        self.h, self.w = size, int(size * aspect); self.rng = np.random.default_rng(seed); self.aspect = aspect
        y, x = np.mgrid[0:self.h, 0:self.w]; self.x, self.y = (x + 0.5) / size, (y + 0.5) / size
        self.px = self.y[..., None] * np.array(top, float) + (1 - self.y[..., None]) * np.array(bottom, float)

    def paint(self, distance, color, soft=0.006, alpha=1.0):
        a = (np.clip(0.5 - distance / soft, 0, 1) * alpha)[..., None]
        self.px = self.px * (1 - a) + np.array(color, float) * a

    def light(self, x, y, r, color, sx=1.0):
        self.px = self.px + np.exp(-(((self.x - x) / sx) ** 2 + (self.y - y) ** 2) / (r * r))[..., None] * np.array(color, float)

    def oval(self, x, y, rx, ry, color, turn=0.0, **k):
        c, s = math.cos(turn), math.sin(turn); u, v = self.x - x, self.y - y
        self.paint((np.hypot((u * c + v * s) / rx, (v * c - u * s) / ry) - 1) * min(rx, ry), color, **k)

    def limb(self, points, r0, r1, color, **k):
        """A line through the points, whose width goes from one radius to the other."""
        d = np.full(self.x.shape, 9.0); n = len(points) - 1
        for i, ((ax, ay), (bx, by)) in enumerate(zip(points, points[1:])):
            t = np.clip(((self.x - ax) * (bx - ax) + (self.y - ay) * (by - ay)) / max((bx - ax) ** 2 + (by - ay) ** 2, 1e-9), 0, 1)
            d = np.minimum(d, np.hypot(self.x - ax - t * (bx - ax), self.y - ay - t * (by - ay)) - (r0 + (r1 - r0) * (i + t) / n))
        self.paint(d, color, **k)

    def shape(self, points, color, **k):
        inside = np.zeros(self.x.shape, bool); d = np.full(self.x.shape, 9.0)
        for (ax, ay), (bx, by) in zip(points, points[1:] + points[:1]):
            if ay != by: inside ^= ((ay > self.y) != (by > self.y)) & (self.x < (bx - ax) * (self.y - ay) / (by - ay) + ax)
            t = np.clip(((self.x - ax) * (bx - ax) + (self.y - ay) * (by - ay)) / max((bx - ax) ** 2 + (by - ay) ** 2, 1e-9), 0, 1)
            d = np.minimum(d, np.hypot(self.x - ax - t * (bx - ax), self.y - ay - t * (by - ay)))
        self.paint(np.where(inside, -d, d), color, **k)

    def material(self, name, tint=(1, 1, 1), grain=0.035, fade=0.45, rough=0.35):
        edge = ((self.x / self.aspect - 0.5) ** 2 + (self.y - 0.5) ** 2)[..., None]
        px = (self.px * (1 - fade * 1.6 * edge) + self.rng.normal(0, grain, (self.h, self.w, 1))) * np.array(tint)
        im = bpy.data.images.new(name, self.w, self.h); im.pixels.foreach_set(np.dstack([np.clip(px, 0, 1), np.ones((self.h, self.w))]).astype(np.float32).ravel()); im.pack()
        m = bpy.data.materials.new(name); m.use_nodes = True; nt = m.node_tree; b = nt.nodes['Principled BSDF']; b.inputs['Roughness'].default_value = rough
        tex = nt.nodes.new('ShaderNodeTexImage'); tex.image = im; nt.links.new(tex.outputs['Color'], b.inputs['Base Color'])
        return m

def hang(x, z, h, picture, frame, wall, mount=None, border=0.022, margin=0.03, tilt=0.0):
    """A framed picture on the back wall, h its height without the frame and mount."""
    m, aspect = picture; w = h * aspect / 2; h /= 2; g = margin if mount else 0.0; parts = []
    W, H = w + g + border, h + g + border
    for lo, hi in (((-W, -H + border), (-W + border, H - border)), ((W - border, -H + border), (W, H - border)), ((-W, -H), (W, -H + border)), ((-W, H - border), (W, H))):
        parts.append(box((x + lo[0], wall - 0.030, z + lo[1]), (x + hi[0], wall, z + hi[1]), frame, 0.004))
    if mount: parts.append(box((x - w - g, wall - 0.014, z - h - g), (x + w + g, wall - 0.004, z + h + g), mount))
    o = mesh('picture', [(x - w, wall - 0.016, z - h), (x + w, wall - 0.016, z - h), (x + w, wall - 0.016, z + h), (x - w, wall - 0.016, z + h)], [(0, 1, 2, 3)], [m], smooth=False)
    uv = o.data.uv_layers.new()
    for i, c in enumerate(((0, 0), (1, 0), (1, 1), (0, 1))): uv.data[i].uv = c
    parts.append(o); turn = Matrix.Translation((x, 0, z)) @ Matrix.Rotation(tilt, 4, 'Y') @ Matrix.Translation((-x, 0, -z))
    bpy.context.view_layer.update()
    for q in parts: q.matrix_world = turn @ q.matrix_world

SEPIA = (1.2, 1.08, 0.88)

def stage_photo(aspect, seed, glow_at, low=0.05, high=0.34):
    p = Picture(aspect, (low * 1.4,) * 3, (low,) * 3, seed)
    p.light(glow_at[0], glow_at[1], 0.36, (high,) * 3, 1.0)
    return p

def trumpeter():
    p = stage_photo(0.72, 1, (0.44, 0.66), high=0.62); k = (0.03,) * 3; rim = (0.62,) * 3
    p.shape([(0.05, 0), (0.10, 0.40), (0.17, 0.50), (0.30, 0.50), (0.38, 0.38), (0.40, 0)], k)
    p.limb([(0.235, 0.50), (0.25, 0.60)], 0.045, 0.045, k); p.oval(0.265, 0.665, 0.075, 0.095, k, -0.15)
    p.shape([(0.17, 0.70), (0.36, 0.755), (0.355, 0.775), (0.31, 0.77), (0.285, 0.835), (0.185, 0.81), (0.185, 0.735)], k)    # his hat
    p.limb([(0.33, 0.44), (0.47, 0.42), (0.45, 0.60)], 0.05, 0.026, k); p.limb([(0.345, 0.635), (0.62, 0.70)], 0.007, 0.009, (0.85,) * 3)
    p.limb([(0.41, 0.625), (0.53, 0.655)], 0.017, 0.017, (0.70,) * 3); p.shape([(0.60, 0.685), (0.60, 0.707), (0.675, 0.79), (0.71, 0.66)], (0.92,) * 3)
    p.limb([(0.44, 0.59), (0.49, 0.665)], 0.028, 0.022, (0.10,) * 3); p.limb([(0.34, 0.70), (0.335, 0.62)], 0.004, 0.004, rim, alpha=0.6)
    return p.material('trumpeter', SEPIA), 0.72

def saxophonist():
    p = stage_photo(0.72, 2, (0.30, 0.60), high=0.55); k = (0.035,) * 3
    p.shape([(0.33, 0), (0.33, 0.36), (0.38, 0.55), (0.50, 0.58), (0.60, 0.50), (0.66, 0.0)], k)
    p.limb([(0.44, 0.56), (0.41, 0.65)], 0.045, 0.045, k); p.oval(0.40, 0.72, 0.07, 0.092, k, 0.25)
    p.limb([(0.345, 0.665), (0.30, 0.655), (0.285, 0.60)], 0.007, 0.010, (0.85,) * 3); p.limb([(0.285, 0.60), (0.25, 0.26), (0.20, 0.19), (0.13, 0.22), (0.10, 0.34)], 0.013, 0.036, (0.80,) * 3)
    p.oval(0.095, 0.365, 0.062, 0.028, (0.95,) * 3, 0.1); p.oval(0.095, 0.365, 0.044, 0.016, (0.12,) * 3, 0.1)
    for i in range(6): p.oval(0.277 - i * 0.006, 0.54 - i * 0.05, 0.011, 0.011, (0.25,) * 3)
    p.limb([(0.42, 0.50), (0.36, 0.38), (0.27, 0.45)], 0.05, 0.022, k); p.limb([(0.56, 0.46), (0.42, 0.24), (0.25, 0.32)], 0.055, 0.022, k)
    return p.material('saxophonist', SEPIA), 0.72

def pianist():
    p = stage_photo(1.42, 3, (0.42, 0.62), high=0.66); p.light(1.05, 0.62, 0.34, (0.42,) * 3); k = (0.025,) * 3
    p.shape([(0.52, 0.30), (0.52, 0.42), (1.30, 0.42), (1.33, 0.36), (1.30, 0.30)], k); p.shape([(0.70, 0.43), (1.30, 0.44), (1.18, 0.83), (0.92, 0.86)], (0.06,) * 3)
    p.limb([(1.10, 0.43), (1.14, 0.78)], 0.006, 0.006, (0.6,) * 3)
    for x in (0.58, 1.22): p.limb([(x, 0.30), (x, 0.06)], 0.020, 0.012, k)
    p.shape([(0.40, 0.37), (0.40, 0.395), (0.56, 0.395), (0.56, 0.37)], (0.90,) * 3)
    p.shape([(0.13, 0.24), (0.14, 0.52), (0.20, 0.62), (0.29, 0.60), (0.33, 0.46), (0.32, 0.24)], k); p.limb([(0.25, 0.60), (0.275, 0.68)], 0.035, 0.035, k); p.oval(0.295, 0.745, 0.062, 0.078, k, -0.3)
    p.limb([(0.25, 0.55), (0.33, 0.40), (0.47, 0.43)], 0.045, 0.018, k); p.limb([(0.24, 0.26), (0.44, 0.27), (0.45, 0.06)], 0.05, 0.028, k)
    p.shape([(0.08, 0.20), (0.08, 0.25), (0.36, 0.25), (0.36, 0.20)], k); p.limb([(0.12, 0.2), (0.12, 0.05)], 0.012, 0.012, k); p.limb([(0.32, 0.2), (0.32, 0.05)], 0.012, 0.012, k)
    p.shape([(0, 0), (0, 0.06), (1.42, 0.06), (1.42, 0)], (0.20,) * 3)
    return p.material('pianist', SEPIA), 1.42

def kit_photo(name, x0, y0, x1, y1, glow_at, seed):
    """A photograph of a drum kit: part of the stage's own renders (in their pixels, from the top left), in a spotlight."""
    folder = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'render-sources', 'stage'); layout = json.load(open(os.path.join(folder, 'layout.json')))
    aspect = (x1 - x0) / (y1 - y0); p = Picture(aspect, (0.05,) * 3, (0.10,) * 3, seed, size=y1 - y0); p.light(glow_at[0] * aspect, glow_at[1], 0.42, (0.30,) * 3, 1.2)
    px = np.zeros((1116, 1920, 3)); cover = np.zeros((1116, 1920, 1))
    for piece in layout['drawOrderBackToFront']:
        im = bpy.data.images.load(os.path.join(folder, piece + '.png')); w, h = im.size; a = np.empty(w * h * 4, np.float32); im.pixels.foreach_get(a); a = a.reshape(h, w, 4)[::-1]
        x, y = layout['pieces'][piece]['x'], layout['pieces'][piece]['y']; part = (slice(y, y + h), slice(x, x + w)); bpy.data.images.remove(im)
        px[part] = px[part] * (1 - a[..., 3:]) + a[..., :3] * a[..., 3:]; cover[part] = cover[part] * (1 - a[..., 3:]) + a[..., 3:]
    px, cover = px[y0:y1, x0:x1][::-1], cover[y0:y1, x0:x1][::-1]
    gray = (px @ np.array((0.45, 0.40, 0.15)))[..., None]; near = np.exp(-(((p.x / aspect - glow_at[0]) / 0.55) ** 2 + ((p.y - glow_at[1]) / 0.60) ** 2))[..., None]
    p.px = p.px * (1 - cover) + np.repeat(gray, 3, 2) * (0.35 + 0.85 * near)
    return p.material(name, SEPIA), aspect

def night_street():
    p = Picture(1.40, (0.05,) * 3, (0.16,) * 3, 6); r = random.Random(3); x = 0.0
    p.light(0.72, 0.30, 0.45, (0.20,) * 3)
    while x < 1.40:
        w, h = 0.13 + r.random() * 0.12, 0.55 + r.random() * 0.38
        if abs(x + w / 2 - 0.72) < 0.14: h *= 0.62
        v = 0.03 + r.random() * 0.05; p.shape([(x, 0.18), (x, h), (x + w, h), (x + w, 0.18)], (v,) * 3)
        for i in range(int(w / 0.045)):
            for j in range(int((h - 0.36) / 0.07)):
                if r.random() < 0.45: a, b = x + 0.018 + i * 0.045, 0.34 + j * 0.07; p.shape([(a, b), (a, b + 0.035), (a + 0.02, b + 0.035), (a + 0.02, b)], (0.35 + r.random() * 0.55,) * 3)
        x += w + 0.004
    p.shape([(0, 0), (0, 0.18), (1.40, 0.18), (1.40, 0)], (0.09,) * 3)
    p.shape([(0.20, 0.27), (0.23, 0.33), (0.47, 0.33), (0.50, 0.27)], (0.92,) * 3); p.shape([(0.52, 0.30), (0.52, 0.62), (0.58, 0.62), (0.58, 0.30)], (0.95,) * 3)    # an awning and a lit sign
    for i in range(4): p.oval(0.55, 0.35 + i * 0.075, 0.017, 0.022, (0.12,) * 3)
    p.light(0.38, 0.14, 0.13, (0.40,) * 3, 1.5)
    p.shape([(0.84, 0.13), (0.84, 0.19), (0.92, 0.205), (0.97, 0.26), (1.13, 0.26), (1.19, 0.20), (1.27, 0.185), (1.27, 0.13)], (0.015,) * 3); p.shape([(0.965, 0.205), (0.99, 0.245), (1.11, 0.245), (1.14, 0.205)], (0.30,) * 3)
    for x in (0.92, 1.18): p.oval(x, 0.13, 0.034, 0.034, (0.01,) * 3); p.oval(x, 0.13, 0.014, 0.014, (0.4,) * 3)
    p.light(0.83, 0.165, 0.05, (0.8,) * 3); p.light(0.74, 0.10, 0.10, (0.22,) * 3, 2.0)
    return p.material('street', SEPIA), 1.40

def landscape():
    p = Picture(1.45, (0.30, 0.42, 0.52), (0.86, 0.68, 0.44), 11); r = random.Random(5)
    p.light(0.95, 0.62, 0.16, (0.25, 0.18, 0.05))
    p.shape([(0, 0.45), (0, 0.62), (0.22, 0.80), (0.38, 0.66), (0.58, 0.90), (0.80, 0.64), (1.02, 0.76), (1.45, 0.52), (1.45, 0.45)], (0.33, 0.38, 0.46), soft=0.02)
    p.shape([(0.50, 0.80), (0.58, 0.90), (0.67, 0.80), (0.60, 0.82), (0.56, 0.78)], (0.86, 0.80, 0.72), soft=0.015); p.shape([(0.16, 0.75), (0.22, 0.80), (0.27, 0.755), (0.21, 0.76)], (0.80, 0.74, 0.66), soft=0.015)
    p.shape([(0, 0.40), (0, 0.55), (0.3, 0.52), (0.7, 0.47), (1.1, 0.52), (1.45, 0.60), (1.45, 0.40)], (0.16, 0.24, 0.16), soft=0.02)
    p.shape([(0, 0.10), (0, 0.42), (1.45, 0.42), (1.45, 0.10)], (0.42, 0.50, 0.50), soft=0.01); p.light(0.92, 0.30, 0.10, (0.35, 0.24, 0.08), 0.8)
    for i in range(26): x, y = r.random() * 1.45, 0.12 + r.random() * 0.28; p.limb([(x, y), (x + 0.07 + r.random() * 0.12, y)], 0.003, 0.002, (0.62, 0.62, 0.54), alpha=0.55)
    p.shape([(0, 0), (0, 0.24), (0.35, 0.16), (0.8, 0.09), (1.45, 0.15), (1.45, 0)], (0.20, 0.17, 0.07), soft=0.02)
    for x, y, q in ((0.10, 0.18, 0.55), (0.22, 0.15, 0.42), (1.30, 0.11, 0.50)):
        p.limb([(x, y), (x, y + q)], 0.010, 0.004, (0.10, 0.07, 0.04))
        for i in range(6): a = y + q * (0.22 + i * 0.13); b = 0.105 * (1 - i / 7); p.shape([(x - b, a), (x, a + 0.13), (x + b, a)], (0.07 + 0.02 * (i % 2), 0.14, 0.08), soft=0.02)
    return p.material('landscape', (1.15, 1.08, 0.95), grain=0.03, fade=0.35, rough=0.5), 1.45

def family():
    p = Picture(1.30, (0.55,) * 3, (0.42,) * 3, 12); r = random.Random(2)
    p.shape([(0.0, 0.34), (0.0, 0.86), (1.3, 0.86), (1.3, 0.34)], (0.46,) * 3); p.shape([(0.52, 0.34), (0.52, 0.80), (0.76, 0.80), (0.76, 0.34)], (0.16,) * 3)    # a house behind them
    for i in range(9): p.limb([(0, 0.38 + i * 0.055), (1.3, 0.38 + i * 0.055)], 0.002, 0.002, (0.36,) * 3)
    for x, h, w, c, skirt in ((0.20, 0.74, 0.075, 0.10, 0), (0.42, 0.70, 0.07, 0.62, 1), (0.63, 0.47, 0.05, 0.30, 0), (0.83, 0.52, 0.052, 0.70, 1), (1.05, 0.76, 0.078, 0.18, 0)):
        p.shape([(x - w * (1.2 if skirt else 0.8), 0.06), (x - w, h - 0.17), (x - w * 0.6, h - 0.11), (x + w * 0.6, h - 0.11), (x + w, h - 0.17), (x + w * (1.2 if skirt else 0.8), 0.06)], (c,) * 3)
        p.oval(x, h - 0.045, 0.036, 0.048, (0.66,) * 3); p.oval(x, h - 0.012, 0.040, 0.026, (0.10 + 0.1 * r.random(),) * 3)
    return p.material('family', (1.15, 0.92, 0.62), fade=0.6), 1.30

def sailboat():
    p = Picture(0.78, (0.62,) * 3, (0.80,) * 3, 13); p.shape([(0, 0), (0, 0.34), (0.78, 0.34), (0.78, 0)], (0.34,) * 3); p.limb([(0.40, 0.30), (0.40, 0.88)], 0.007, 0.005, (0.1,) * 3)
    p.shape([(0.42, 0.36), (0.42, 0.86), (0.66, 0.38)], (0.95,) * 3); p.shape([(0.38, 0.38), (0.38, 0.78), (0.18, 0.40)], (0.86,) * 3); p.shape([(0.14, 0.32), (0.20, 0.24), (0.60, 0.24), (0.68, 0.32)], (0.08,) * 3)
    for i in range(9): p.limb([(0.05 + 0.07 * i, 0.20 - 0.017 * i), (0.15 + 0.07 * i, 0.20 - 0.017 * i)], 0.004, 0.002, (0.62,) * 3)
    return p.material('sailboat', (1.1, 0.90, 0.62), fade=0.6), 0.78

# The world's coasts, roughly: longitude, latitude pairs.
LAND = {
    'north america': (-168,66, -162,70, -156,71, -141,70, -128,70, -115,68, -108,68, -96,68, -94,72, -85,69, -82,67, -87,64, -94,61, -94,58, -88,56.5, -82,55, -82,52, -79,51.5, -79,55, -77,57, -78,62, -73,62, -69,59, -65,60, -61,56, -56,52, -60,50, -67,50, -65,48, -61,46, -66,44, -70,43.5, -70,41.5, -74,40.5, -76,37, -76,35, -81,31.5, -80,27, -81,25, -83,29, -85,30, -90,29.5, -95,29, -97.5,26, -97.5,22, -95,18.5, -91,18.5, -90,21, -87,21.5, -88,16, -83,15, -83.5,11, -81,9, -77.5,8.5, -79,7.5, -83,8.5, -86,11.5, -88,13, -94,16, -100,17, -105.5,20, -106,23, -109,26, -112.5,30, -114.5,31.5, -112,27, -109.8,23, -112,25, -115,29, -117,32.5, -120.5,34.5, -124,40, -124,47, -123,49, -128,51.5, -131,55, -137,58.5, -145,60, -151,60, -156,57, -163,54.7, -158,58, -165,61, -161,64, -168,66),
    'greenland': (-73,78, -62,81.5, -35,83, -20,81, -19,76, -22,71, -33,68, -40,65, -43,60, -49,61.5, -53,66, -54,70, -60,75.5, -73,78),
    'baffin': (-88,73, -80,73.5, -72,71, -62,66.5, -66,62.5, -73,64.5, -78,69, -88,71), 'ellesmere': (-90,77, -88,81, -70,83, -63,82, -78,77), 'victoria': (-117,70, -115,73, -106,73, -102,69, -113,68.8),
    'south america': (-77.5,8.5, -72,12, -64,10.5, -60,8.5, -52,5, -50,0, -44,-2.5, -37,-4.5, -35,-8, -39,-13, -39,-18, -41,-22, -48,-26, -49,-29, -53,-33.5, -58,-34.5, -57,-38, -62,-39, -65,-42, -66,-46, -69,-51, -65.5,-55, -71,-54.5, -75,-50, -74,-43, -73.5,-37, -71.5,-30, -70.3,-18.5, -76,-14, -81,-5.5, -80,-2, -80,1, -77.5,4, -77.5,8.5),
    'africa': (-6,35.8, 3,37, 11,37, 10.5,34, 15.5,32.3, 20,31, 22,33, 29,31, 34,31.2, 32.6,29.5, 35.5,24, 37.5,20, 39.5,15.5, 43,12, 44,10.5, 51,12, 49,7, 46,2.5, 41,-2, 39,-6.5, 40.5,-11, 40.5,-15, 35,-20, 35.5,-24, 32.8,-26, 32,-29, 27,-33.7, 20,-34.8, 18,-33, 15.5,-27, 12,-18, 13.8,-11, 12,-5, 9,-1, 9.5,4, 5.5,4.5, 1,6, -4,5.2, -8,4.4, -13,8.5, -17,14.5, -16.3,20, -17,21, -13,27.8, -9.7,30, -6,35.8), 'madagascar': (49.3,-12, 50.5,-16, 47,-25, 44,-25, 43.5,-21, 44.5,-16.3),
    'eurasia': (-9,43, -9,37, -5.5,36, -1,37, 0,39.5, 3,42, 5,43.3, 9,44.3, 12.5,41.5, 16,38, 18.3,40, 13.7,43.5, 13.5,45.7, 19,42, 21,37, 24,38, 23.5,40.5, 27,40.7, 26.5,37.5, 30,36.3, 36,36.5, 34.5,31.3, 35,28.5, 39,21, 43,13, 52,16, 59.5,22.5, 56.5,26, 51.5,24.5, 48,30, 51,28, 57,26.7, 61.5,25, 67,25, 70,21, 73,18, 76.5,9, 78,8.2, 80,13, 81,16, 87,21, 91.5,22.5, 94.3,16, 97.5,16.5, 98.7,9, 101,3, 104,1.4, 103,5, 100,9.5, 100.5,13.4, 105,8.8, 109,12, 106,18.5, 109,21.5, 114,22.3, 119,25.5, 122,30, 119.5,35, 122,37, 118,39, 122,40.5, 125,39.5, 126.5,34.5, 129.3,35.5, 127.7,39.8, 132,43, 140,48.5, 141,53, 136,54.5, 143,59.3, 155,59.3, 163,62, 156.5,57.5, 156.8,51, 162,55.5, 163.5,59.8, 170,60, 179,62.5, 180,68.8, 171,70, 160,69.7, 141,72.8, 129,71, 113,74, 104,77.6, 87,75, 80,72.5, 72,72.5, 68,68.5, 54,68.5, 44,66.5, 40,66, 41,67.5, 33,69.5, 25,71, 15,68.5, 11,64, 5,61.5, 6,58.2, 10.7,59, 13,55.5, 16.5,57, 18.5,60, 17.5,62, 24,65.8, 21.5,61, 28,60, 23,59, 21,55.5, 14,54, 10.5,57.5, 8.2,56.5, 8.5,53.7, 4,52, -1.5,49.5, -4.5,48.4, -1.2,46, -1.5,43.5, -9,43),
    'britain': (-5,50, 1.3,51.3, 0,54, -2,57.5, -5,58.5, -3,54, -5,52), 'ireland': (-10,52, -6.3,52.3, -6,55, -10,54), 'iceland': (-24,65.5, -15,66.3, -14,64.5, -20,63.4), 'novaya zemlya': (52,71, 57,75, 68,77, 57,71), 'sri lanka': (80,9.5, 82,7, 80.3,6),
    'japan': (130,32, 131,34, 136,36, 140,40.5, 141.5,45, 145,43.5, 141.5,41, 141,37, 139.5,35, 135,33.7), 'sakhalin': (142,54, 143.7,50, 142.5,46), 'taiwan': (120,23, 122,25, 121,22),
    'sumatra': (95.3,5.5, 104,-2, 105.7,-5.8, 100.5,-1), 'java': (105.5,-6.5, 114.5,-7.7, 114,-8.7, 106,-7.5), 'borneo': (109,1.5, 113,3.3, 117,7, 119,5, 117.5,1, 116,-4, 110.5,-3), 'sulawesi': (119.3,-5.5, 120,1, 125,1.5, 121,-1, 123,-5), 'philippines': (120.3,16, 122,18.5, 122,14, 126,9, 125.5,6, 122,7.5), 'new guinea': (131,-1, 138,-1.7, 145,-4.5, 150.5,-10.5, 144,-7.8, 138,-8.3, 133,-4),
    'australia': (113.5,-22, 122,-18, 129,-15, 132,-11.5, 136.8,-12, 135.5,-15, 140,-17.6, 142.3,-10.8, 146,-19, 153,-25.5, 153,-31, 150,-37.5, 146,-39, 140.5,-38, 137.5,-33, 135.5,-34.8, 131,-31.5, 124,-33.5, 118,-35, 115,-34, 115.5,-31), 'tasmania': (144.7,-41, 148.3,-41, 147,-43.6),
    'new zealand north': (172.7,-34.5, 178.5,-37.8, 175.5,-41.6, 174,-39.5), 'new zealand south': (172.7,-40.6, 174.2,-41.8, 170.5,-46, 166.5,-46), 'cuba': (-85,22, -80,23, -74.5,20.2, -78,20), 'hispaniola': (-74,19.8, -68.5,18.6, -74,18),
}

def world_map():
    """An old wall map, on Miller's projection: faded paper, tinted land and dark coasts."""
    aspect = 2.0; p = Picture(aspect, (0.66, 0.63, 0.49), (0.62, 0.58, 0.44), 14); ink = (0.17, 0.11, 0.06); sea = (0.07, 0.93, 0.08, 1.93)      # the map's bottom, top, left and right
    miller = lambda lat: 1.25 * math.log(math.tan(math.pi / 4 + 0.4 * math.radians(lat))); low, high = miller(-57), miller(83.5)
    at = lambda lon, lat: (sea[2] + (sea[3] - sea[2]) * (lon + 180) / 360, sea[0] + (sea[1] - sea[0]) * (miller(lat) - low) / (high - low))
    p.shape([(sea[2], sea[0]), (sea[2], sea[1]), (sea[3], sea[1]), (sea[3], sea[0])], (0.45, 0.52, 0.45), soft=0.004)
    for lon in range(-150, 180, 30): p.limb([at(lon, -57), at(lon, 83.5)], 0.0010, 0.0010, ink, alpha=0.30)
    for lat in (-30, 0, 30, 60): p.limb([at(-180, lat), at(180, lat)], 0.0010, 0.0010, ink, alpha=0.30)
    tint = {'north america': (0.70, 0.52, 0.27), 'south america': (0.58, 0.60, 0.33), 'africa': (0.76, 0.62, 0.32), 'madagascar': (0.76, 0.62, 0.32), 'australia': (0.72, 0.43, 0.25), 'tasmania': (0.72, 0.43, 0.25), 'greenland': (0.80, 0.75, 0.60)}
    for name, c in LAND.items():
        q = [at(*c[k:k + 2]) for k in range(0, len(c), 2)]; q = q[:-1] if q[0] == q[-1] else q
        p.shape(q, tint.get(name, (0.71, 0.63, 0.39)), soft=0.004); p.limb(q + q[:1], 0.0016, 0.0016, ink, soft=0.004, alpha=0.85)
    for name in ((26.5,45, 28,41.3, 36,41, 41,41.5, 38,44, 36,45.3, 33,46, 30.5,46.3), (47,45, 51,47, 53.5,45, 50.5,44, 53.5,40, 53.5,37, 49.5,37.5, 49,41)):       # the Black Sea and the Caspian
        q = [at(*name[k:k + 2]) for k in range(0, len(name), 2)]; p.shape(q, (0.45, 0.52, 0.45), soft=0.004); p.limb(q + q[:1], 0.0014, 0.0014, ink, soft=0.004, alpha=0.8)
    p.limb([(sea[2], sea[0]), (sea[3], sea[0]), (sea[3], sea[1]), (sea[2], sea[1]), (sea[2], sea[0])], 0.004, 0.004, ink)
    for k in (1, 2, 3): p.limb([(aspect * k / 4, 0), (aspect * k / 4, 1)], 0.005, 0.005, (0.42, 0.34, 0.20), alpha=0.28)       # folds
    return p.material('map', (1.05, 0.93, 0.72), grain=0.02, fade=0.45, rough=0.75), aspect

def guitar(x, z, wall, tilt=0.0):
    """A sunburst acoustic guitar hanging by its head; z is the bottom of its body."""
    # the top: spruce, amber in the middle and nearly black at the edge (each point's color says how near it is)
    top = bpy.data.materials.new('sunburst'); top.use_nodes = True; nt = top.node_tree; b = nt.nodes['Principled BSDF']; b.inputs['Roughness'].default_value = 0.32
    b.inputs['Coat Weight'].default_value = 0.8; b.inputs['Coat Roughness'].default_value = 0.10
    at = nt.nodes.new('ShaderNodeAttribute'); at.attribute_name = 'edge'; ramp = nt.nodes.new('ShaderNodeValToRGB'); e = ramp.color_ramp.elements
    e[0].position, e[0].color = 0.0, (0.010, 0.005, 0.003, 1); e[1].position, e[1].color = 1.0, (0.30, 0.125, 0.030, 1)
    for q, c in ((0.16, (0.030, 0.010, 0.004, 1)), (0.42, (0.13, 0.036, 0.009, 1)), (0.70, (0.24, 0.085, 0.020, 1))): n = e.new(q); n.color = c
    tc = nt.nodes.new('ShaderNodeTexCoord'); mp = nt.nodes.new('ShaderNodeMapping'); mp.inputs['Scale'].default_value = (110, 1, 1.5); no = nt.nodes.new('ShaderNodeTexNoise'); no.inputs['Scale'].default_value = 1.0
    mx = nt.nodes.new('ShaderNodeMixRGB'); mx.blend_type = 'MULTIPLY'; mx.inputs[0].default_value = 0.45
    nt.links.new(tc.outputs['Object'], mp.inputs[0]); nt.links.new(mp.outputs[0], no.inputs['Vector']); nt.links.new(at.outputs['Fac'], ramp.inputs[0])
    nt.links.new(ramp.outputs[0], mx.inputs[1]); nt.links.new(no.outputs['Fac'], mx.inputs[2]); nt.links.new(mx.outputs[0], b.inputs['Base Color'])
    side = mat('mahogany', (0.045, 0.014, 0.007), (0.075, 0.026, 0.012), rough=0.25, scale=5, stretch=(2, 2, 8)); rosewood = mat('rosewood', (0.022, 0.010, 0.007), (0.040, 0.018, 0.011), rough=0.42, scale=30, stretch=(6, 1, 1))
    wire = mat('string', (0.55, 0.50, 0.42), rough=0.3, metal=1); bone = mat('bone', (0.42, 0.37, 0.27), rough=0.45); guard = mat('guard', (0.012, 0.008, 0.007), rough=0.12)
    before = set(bpy.data.objects); front, rear = wall - 0.112, wall - 0.012
    # the outline: half widths up the body, through a smooth curve
    key = np.array(((0, 0), (0.012, 0.085), (0.045, 0.145), (0.10, 0.186), (0.155, 0.197), (0.21, 0.183), (0.265, 0.150), (0.31, 0.131), (0.35, 0.130), (0.395, 0.141), (0.435, 0.141), (0.468, 0.116), (0.488, 0.064), (0.494, 0)))
    pts = []
    for i in range(len(key) - 1):
        a, b_, c, d = key[max(i - 1, 0)], key[i], key[i + 1], key[min(i + 2, len(key) - 1)]
        if i == 0: a = np.array((key[1][0], -key[1][1]))
        if i == len(key) - 2: d = np.array((key[-2][0], -key[-2][1]))
        for u in np.linspace(0, 1, 14, endpoint=False): pts.append(0.5 * (2 * b_ + (c - a) * u + (2 * a - 5 * b_ + 4 * c - d) * u * u + (3 * b_ - a - 3 * c + d) * u ** 3))
    pts.append(key[-1]); half = [(max(q[1], 0.0), q[0]) for q in pts]; ring = half + [(-w, h) for w, h in half[-2:0:-1]]; n = len(ring)
    # the top in rings that shrink toward the middle, arched a little, rounding over into the sides
    rings = ((1.0, 0.004), (0.985, 0.0008), (0.95, 0.0), (0.88, -0.0012), (0.78, -0.0025), (0.64, -0.0035), (0.48, -0.0042), (0.30, -0.0046), (0.12, -0.0048)); verts, edge = [], []
    spine = lambda h: min(max(h, 0.15), 0.40)
    for q, d in rings:
        for w, h in ring: c = spine(h); verts.append((w * q, front + d, c + (h - c) * q)); edge.append(min(1.0, (1 - q) / 0.52))
    faces = [(s * n + i, s * n + (i + 1) % n, (s + 1) * n + (i + 1) % n, (s + 1) * n + i) for s in range(len(rings) - 1) for i in range(n)] + [tuple(range((len(rings) - 1) * n, len(rings) * n))]
    o = mesh('guitar top', verts, faces, [top]); at = o.data.attributes.new('edge', 'FLOAT', 'POINT'); at.data.foreach_set('value', edge)
    mesh('guitar side', [(w, front + 0.004, h) for w, h in ring] + [(w * 1.004, front + 0.010, h) for w, h in ring] + [(w, rear, h) for w, h in ring], [(s * n + i, (s + 1) * n + i, (s + 1) * n + (i + 1) % n, s * n + (i + 1) % n) for s in (0, 1) for i in range(n)], [side])
    for i in range(n): w, h = ring[i]; w2, h2 = ring[(i + 1) % n]; rod((w * 0.992, front + 0.0022, 0.247 + (h - 0.247) * 0.993), (w2 * 0.992, front + 0.0022, 0.247 + (h2 - 0.247) * 0.993), 0.0016, bone, 6)    # its binding
    f = front - 0.0046; hole = 0.335
    for r, c, d in ((0.0600, rosewood, 0.0002), (0.0575, bone, 0.0004), (0.0560, rosewood, 0.0006), (0.0510, BLACK, 0.0008)): rod((0, f + 0.004, hole), (0, f - d, hole), r, c, 96)
    pg = [(0.056 * math.cos(a), hole + 0.056 * math.sin(a)) for a in np.linspace(math.radians(18), math.radians(-88), 24)] + [(0.018, 0.232), (0.050, 0.205), (0.086, 0.208), (0.104, 0.236), (0.100, 0.275), (0.082, 0.318), (0.066, 0.350)]
    mesh('guard', [(a, f - 0.0010, h) for a, h in pg], [tuple(range(len(pg)))], [guard], smooth=False)
    # the bridge, wide and low with a saddle and pins; the neck, narrower to the nut; the head
    mesh('bridge', [(a, y, h) for y in (f + 0.002, f - 0.008) for a, h in ((-0.078, 0.147), (-0.030, 0.138), (0.030, 0.138), (0.078, 0.147), (0.078, 0.158), (0.030, 0.170), (-0.030, 0.170), (-0.078, 0.158))], [tuple(range(8, 16))] + [(i, (i + 1) % 8, 8 + (i + 1) % 8, 8 + i) for i in range(8)], [rosewood], smooth=False)
    box((-0.036, f - 0.011, 0.1595), (0.036, f - 0.007, 0.1625), bone)
    for i in range(6): ball((-0.0265 + i * 0.0106, f - 0.009, 0.150), 0.0028, bone)
    def slab(name, w0, z0, w1, z1, y0, y1, m): mesh(name, [(-w0, y0, z0), (w0, y0, z0), (w1, y0, z1), (-w1, y0, z1), (-w0, y1, z0), (w0, y1, z0), (w1, y1, z1), (-w1, y1, z1)], [(0, 1, 2, 3), (7, 6, 5, 4), (0, 4, 5, 1), (1, 5, 6, 2), (2, 6, 7, 3), (3, 7, 4, 0)], [m], smooth=False)
    nut = 0.812; slab('neck', 0.027, 0.47, 0.0215, nut, f - 0.001, f + 0.020, side); slab('fingerboard', 0.0275, 0.392, 0.0215, nut, f - 0.007, f - 0.001, rosewood)
    for i in range(1, 20): q = nut - 0.650 * (1 - 2 ** (-i / 12)); w = 0.0215 + 0.006 * (nut - q) / 0.42; box((-w, f - 0.0082, q - 0.0008), (w, f - 0.007, q + 0.0008), wire)
    for i in (3, 5, 7, 9, 12): q = nut - 0.650 * (1 - (2 ** (-i / 12) + 2 ** (-(i - 1) / 12)) / 2); rod((0, f - 0.007, q), (0, f - 0.0075, q), 0.0028, bone, 16)
    box((-0.0215, f - 0.0095, nut), (0.0215, f - 0.001, nut + 0.004), bone)
    head = [(-0.023, nut + 0.004), (0.023, nut + 0.004), (0.034, nut + 0.030), (0.0375, nut + 0.165), (0.026, nut + 0.180), (0.0, nut + 0.186), (-0.026, nut + 0.180), (-0.0375, nut + 0.165), (-0.034, nut + 0.030)]; k = len(head)
    mesh('head', [(a, f + 0.001 + (h - nut) * 0.12, h) for a, h in head] + [(a, f + 0.016 + (h - nut) * 0.12, h) for a, h in head], [tuple(range(k)), tuple(range(2 * k - 1, k - 1, -1))] + [(i, k + i, k + (i + 1) % k, (i + 1) % k) for i in range(k)], [guard, side], [0, 1] + [1] * k, smooth=False)
    for i in range(6):
        u = -0.0265 + i * 0.0106; v = -0.0175 + i * 0.007; sgn = -1 if i < 3 else 1; q = nut + 0.045 + ((i if i < 3 else 5 - i)) * 0.045; y = f + (q - nut) * 0.12
        rod((u, f - 0.0115, 0.161), (v, f - 0.0100, nut + 0.004), 0.00055, wire, 6); rod((v, f - 0.0100, nut + 0.004), (sgn * 0.022, y - 0.004, q), 0.00055, wire, 6)
        rod((sgn * 0.022, y + 0.004, q), (sgn * 0.022, y - 0.007, q), 0.0035, STEEL, 16); rod((sgn * 0.034, y + 0.010, q), (sgn * 0.050, y + 0.010, q), 0.0022, STEEL, 12); ball((sgn * 0.054, y + 0.010, q), 0.0075, STEEL, (0.9, 0.45, 1.0))
    # a hook in the wall, its two arms under the head
    for q in (-1, 1): rod((q * 0.027, wall, nut + 0.012), (q * 0.027, f - 0.012, nut + 0.012), 0.0045, BLACK)
    bpy.context.view_layer.update(); turn = Matrix.Translation((x, 0, z + nut)) @ Matrix.Rotation(tilt, 4, 'Y') @ Matrix.Translation((0, 0, -nut))
    for o in set(bpy.data.objects) - before: o.matrix_world = turn @ o.matrix_world

def clock(x, z, r, wall, rim):
    face = mat('face', (0.55, 0.49, 0.36), (0.62, 0.56, 0.43), rough=0.5, scale=8)
    rod((x, wall, z), (x, wall - 0.035, z), r, rim, 96); rod((x, wall - 0.035, z), (x, wall - 0.037, z), r * 0.86, face, 96)
    for i in range(12):
        a = math.pi * i / 6; q = 0.60 if i % 3 == 0 else 0.68; rod((x + r * q * math.sin(a), wall - 0.038, z + r * q * math.cos(a)), (x + r * 0.78 * math.sin(a), wall - 0.038, z + r * 0.78 * math.cos(a)), 0.0045 if i % 3 == 0 else 0.0025, BLACK, 8)
    for a, q, w in ((math.radians(305), 0.42, 0.005), (math.radians(60), 0.64, 0.0035)): rod((x, wall - 0.041, z), (x + r * q * math.sin(a), wall - 0.041, z + r * q * math.cos(a)), w, BLACK, 8)
    ball((x, wall - 0.042, z), 0.008, rim)

def oval_mirror(x, z, rx, rz, wall, frame):
    """In a molded frame, its glass a little aged and tipped up, so it shows the roof."""
    glass = mat('glass', (0.62, 0.60, 0.55), (0.74, 0.72, 0.67), rough=0.02, metal=1.0, scale=7); n = 96
    prof = ((0.000, 0.012), (0.004, 0.024), (0.012, 0.030), (0.018, 0.024), (0.022, 0.026), (0.030, 0.020), (0.034, 0.0)); verts = []
    for g, d in prof:
        for k in range(n): a = 2 * math.pi * k / n; verts.append((x + (rx + g) * math.cos(a), wall - d, z + (rz + g) * math.sin(a)))
    mesh('mirror frame', verts, [(q * n + k, q * n + (k + 1) % n, (q + 1) * n + (k + 1) % n, (q + 1) * n + k) for q in range(len(prof) - 1) for k in range(n)], [frame])
    mesh('mirror', [(x + rx * 1.01 * math.cos(2 * math.pi * k / n), wall - 0.013 + 0.009 * math.sin(2 * math.pi * k / n), z + rz * 1.01 * math.sin(2 * math.pi * k / n)) for k in range(n)], [tuple(range(n))], [glass], smooth=False)

def skateboard(x, y, lean, turn=0.0):
    """Standing on its tail against a wall, its underside and wheels out."""
    # the underside: a faded print, red to black along the board, scraped to the wood at both ends and across the middle
    under = bpy.data.materials.new('deck'); under.use_nodes = True; nt = under.node_tree; b = nt.nodes['Principled BSDF']; b.inputs['Roughness'].default_value = 0.38
    def attribute(name): a = nt.nodes.new('ShaderNodeAttribute'); a.attribute_name = name; return a.outputs['Fac']
    ramp = nt.nodes.new('ShaderNodeValToRGB'); e = ramp.color_ramp.elements; e[0].position, e[0].color = 0.15, (0.30, 0.022, 0.012, 1); e[1].position, e[1].color = 0.85, (0.014, 0.012, 0.014, 1)
    tc = nt.nodes.new('ShaderNodeTexCoord'); mp = nt.nodes.new('ShaderNodeMapping'); mp.inputs['Scale'].default_value = (1, 1, 0.45); no = nt.nodes.new('ShaderNodeTexNoise'); no.inputs['Scale'].default_value = 34; no.inputs['Detail'].default_value = 9
    add = nt.nodes.new('ShaderNodeMath'); add.operation = 'ADD'; edge = nt.nodes.new('ShaderNodeMapRange'); edge.inputs['From Min'].default_value = 0.92; edge.inputs['From Max'].default_value = 1.06
    mx = nt.nodes.new('ShaderNodeMixRGB'); mx.inputs[2].default_value = (0.30, 0.175, 0.085, 1)
    nt.links.new(attribute('along'), ramp.inputs[0]); nt.links.new(tc.outputs['Object'], mp.inputs[0]); nt.links.new(mp.outputs[0], no.inputs['Vector']); nt.links.new(no.outputs['Fac'], add.inputs[0]); nt.links.new(attribute('wear'), add.inputs[1])
    nt.links.new(add.outputs[0], edge.inputs[0]); nt.links.new(edge.outputs[0], mx.inputs[0]); nt.links.new(ramp.outputs[0], mx.inputs[1]); nt.links.new(mx.outputs[0], b.inputs['Base Color'])
    ply = mat('ply', (0.34, 0.20, 0.10), (0.20, 0.10, 0.05), rough=0.6, scale=20); alloy = mat('alloy', (0.42, 0.42, 0.43), rough=0.38, metal=1.0); wheel = mat('urethane', (0.62, 0.58, 0.48), (0.48, 0.43, 0.34), rough=0.45, scale=14); rubber = mat('bushing', (0.36, 0.05, 0.02), rough=0.5)
    before = set(bpy.data.objects); L, W, T = 0.80, 0.102, 0.0115; N, M = 120, 24; verts, faces, which = [], [], []
    def bend(h): q = max(0.0, 0.165 - h, h - (L - 0.165)); return 0.42 * q * q / (q + 0.045)          # the nose and tail kick up, away from the wheels
    for side in (0, 1):
        for i in range(N + 1):
            h = L * (1 - math.cos(math.pi * i / N)) / 2; e = min(h, L - h); w = W * (max(0.0, 1 - (1 - e / 0.115) ** 2.3) ** (1 / 2.3) if e < 0.115 else 1.0)
            for k in range(M + 1): u = -1 + 2 * k / M; verts.append((w * u, bend(h) + 0.009 * u * u * min(1, e / 0.15) + side * T, h))
    R = (N + 1) * (M + 1)
    for i in range(N):
        for k in range(M): a = i * (M + 1) + k; q = (a, a + 1, a + M + 2, a + M + 1); faces += [q, tuple(c + R for c in reversed(q))]; which += [0, 1]
        for k in (0, M): a = i * (M + 1) + k; faces.append((a, a + M + 1, a + M + 1 + R, a + R)); which.append(2)
    o = mesh('deck', verts, faces, [under, BLACK, ply], which)
    o.data.attributes.new('along', 'FLOAT', 'POINT').data.foreach_set('value', [v[2] / L for v in verts])
    o.data.attributes.new('wear', 'FLOAT', 'POINT').data.foreach_set('value', [max(0.60 - min(v[2], L - v[2]) * 5.0, 0.42 - abs(v[2] - 0.40) * 3.2, 0.28) for v in verts])
    for h, d in ((0.205, 1), (0.595, -1)):                # the trucks, their kingpins toward the middle
        box((-0.028, -0.009, h - 0.042), (0.028, 0.001, h + 0.042), alloy, 0.003)
        for a in (-0.0205, 0.0205):
            for c in (-0.033, 0.033): rod((a, -0.012, h + c), (a, -0.008, h + c), 0.004, BLACK, 16)
        rod((0, -0.006, h + d * 0.026), (0, -0.050, h + d * 0.012), 0.0045, alloy); rod((0, -0.010, h + d * 0.025), (0, -0.024, h + d * 0.020), 0.0135, rubber, 32); rod((0, -0.031, h + d * 0.018), (0, -0.041, h + d * 0.015), 0.0115, rubber, 32); rod((0, -0.041, h + d * 0.015), (0, -0.048, h + d * 0.0125), 0.0075, alloy, 6)
        rod((0, -0.006, h - d * 0.030), (0, -0.030, h - d * 0.014), 0.009, alloy)                     # the pivot
        ax = -0.052; rod((-0.0675, ax, h), (0.0675, ax, h), 0.0115, alloy, 32)                         # the hanger: a barrel around the axle, and webs down to the kingpin
        q0, q1 = h - 0.012, h + d * 0.030; lo, hi = min(q0, q1), max(q0, q1)
        o = mesh('hanger', [(-0.064, ax - 0.004, h - 0.009), (0.064, ax - 0.004, h - 0.009), (0.064, ax - 0.004, h + 0.009), (-0.064, ax - 0.004, h + 0.009), (-0.022, -0.022, lo), (0.022, -0.022, lo), (0.022, -0.026, hi), (-0.022, -0.026, hi)],
                 [(3, 2, 1, 0), (4, 5, 6, 7), (0, 1, 5, 4), (1, 2, 6, 5), (2, 3, 7, 6), (3, 0, 4, 7)], [alloy], smooth=False); b = o.modifiers.new('b', 'BEVEL'); b.width = 0.004; b.segments = 3
        rod((-0.106, ax, h), (0.106, ax, h), 0.004, STEEL)
        for q in (-1, 1):
            prof = ((0.0690, 0.011), (0.0690, 0.019), (0.0715, 0.0245), (0.0765, 0.0268), (0.0945, 0.0268), (0.0990, 0.0245), (0.1015, 0.0195), (0.1010, 0.0125), (0.0985, 0.011)); n = 48
            mesh('wheel', [(q * a, ax + r * math.cos(2 * math.pi * k / n), h + r * math.sin(2 * math.pi * k / n)) for a, r in prof for k in range(n)], [(s * n + k, s * n + (k + 1) % n, (s + 1) * n + (k + 1) % n, (s + 1) * n + k) for s in range(len(prof) - 1) for k in range(n)], [wheel])
            rod((q * 0.070, ax, h), (q * 0.0988, ax, h), 0.011, STEEL, 32); rod((q * 0.0988, ax, h), (q * 0.1065, ax, h), 0.0062, STEEL, 6)
    bpy.context.view_layer.update(); m = Matrix.Translation((x, y, 0.003)) @ Matrix.Rotation(turn, 4, 'Z') @ Matrix.Rotation(-lean, 4, 'X')
    for o in set(bpy.data.objects) - before: o.matrix_world = m @ o.matrix_world

BLACK = mat('black', (0.012, 0.012, 0.014), rough=0.5)
STEEL = mat('steel', (0.32, 0.33, 0.35), rough=0.35, metal=1.0)

# ---------- the rooms ----------
def grime(name, base, dirt, rust, rough=0.6, metal=0.0, rust_at=0.60, streaks=0.6, scale=1.7, floor_dirt=0.5):
    """A worn surface: patches of dirt, streaks running down, rust or bare
    material showing through, and darker toward the floor."""
    m = bpy.data.materials.new(name); m.use_nodes = True
    nt = m.node_tree; N = nt.nodes.new; L = nt.links.new; p = nt.nodes['Principled BSDF']
    pos = N('ShaderNodeNewGeometry').outputs['Position']
    def noise(sc, stretch, lo, hi, detail=10, rough=0.6):
        mp = N('ShaderNodeMapping'); mp.inputs['Scale'].default_value = stretch; L(pos, mp.inputs[0])
        n = N('ShaderNodeTexNoise'); n.inputs['Scale'].default_value = sc; n.inputs['Detail'].default_value = detail; n.inputs['Roughness'].default_value = rough
        L(mp.outputs[0], n.inputs['Vector'])
        r = N('ShaderNodeMapRange'); r.inputs['From Min'].default_value = lo; r.inputs['From Max'].default_value = hi; L(n.outputs['Fac'], r.inputs[0])
        return r.outputs[0]
    def mix(fac, a, b, amount=1.0):
        k = N('ShaderNodeMath'); k.operation = 'MULTIPLY'; k.inputs[1].default_value = amount; L(fac, k.inputs[0])
        x = N('ShaderNodeMixRGB'); L(k.outputs[0], x.inputs[0])
        for i, c in ((1, a), (2, b)):
            if isinstance(c, tuple): x.inputs[i].default_value = (*c, 1)
            else: L(c, x.inputs[i])
        return x.outputs[0]
    color = mix(noise(scale, (1, 1, 1), 0.40, 0.68), base, dirt)
    color = mix(noise(9, (1, 1, 0.07), 0.50, 0.72), color, tuple(c * 0.35 for c in dirt), streaks)
    patches = noise(scale * 1.9, (1, 1, 0.8), rust_at, rust_at + 0.035, 14, 0.68)
    color = mix(patches, color, mix(noise(24, (1, 1, 1), 0.35, 0.65), rust, tuple(c * 0.4 for c in rust)))
    z = N('ShaderNodeSeparateXYZ'); L(pos, z.inputs[0])
    low = N('ShaderNodeMapRange'); low.inputs['From Min'].default_value = 0.75; low.inputs['From Max'].default_value = 0.0; L(z.outputs['Z'], low.inputs[0])
    color = mix(low.outputs[0], color, tuple(c * 0.22 for c in dirt), floor_dirt)
    L(color, p.inputs['Base Color'])
    r = N('ShaderNodeMapRange'); r.inputs['To Min'].default_value = rough; r.inputs['To Max'].default_value = 0.95; L(patches, r.inputs[0]); L(r.outputs[0], p.inputs['Roughness'])
    if metal: p.inputs['Metallic'].default_value = metal
    b = N('ShaderNodeBump'); b.inputs['Strength'].default_value = 0.35; b.inputs['Distance'].default_value = 0.008; b.invert = True
    L(patches, b.inputs['Height']); L(b.outputs[0], p.inputs['Normal'])
    return m

def mesh(name, verts, faces, mats, face_mats=None, smooth=True):
    me = bpy.data.meshes.new(name); me.from_pydata(verts, [], faces)
    for m in mats: me.materials.append(m)
    for k, f in enumerate(me.polygons):
        f.use_smooth = smooth
        if face_mats: f.material_index = face_mats[k]
    o = bpy.data.objects.new(name, me); scn.collection.objects.link(o)
    return o

def on_floor(verts, x, y, z, turn, tip=0.0):
    """Points tipped over and turned, resting on a surface at height z."""
    m = Matrix.Rotation(turn, 4, 'Z') @ Matrix.Rotation(tip, 4, 'X')
    vs = [m @ Vector(v) for v in verts]; low = min(v.z for v in vs)
    return [(v.x + x, v.y + y, v.z - low + z + 0.0005) for v in vs]

def cup(x, y, z, red, white, turn=0.0, tip=0.0, crush=0.0):
    """A plastic party cup: red, white inside, with a rolled rim and a step in its side."""
    side = [(0.0, 0.004), (0.028, 0.004), (0.030, 0.0), (0.0315, 0.003), (0.0365, 0.048), (0.0385, 0.050), (0.0445, 0.113), (0.0470, 0.1145), (0.0475, 0.117), (0.0465, 0.119), (0.0445, 0.118),
            (0.0432, 0.113), (0.0372, 0.051), (0.0352, 0.048), (0.030, 0.006), (0.0, 0.006)]
    n = 48; verts = []
    for r, h in side:
        for k in range(n):
            a = 2 * math.pi * k / n; c = crush * (h / 0.119)
            q = r * (1 + 0.10 * c * math.sin(5 * a + 60 * h))
            verts.append((q * math.cos(a) * (1 + 0.28 * c), q * math.sin(a) * (1 - 0.62 * c), h - 0.012 * c * math.cos(2 * a)))
    faces, which = [], []
    for s in range(len(side) - 1):
        for k in range(n):
            faces.append((s * n + k, s * n + (k + 1) % n, (s + 1) * n + (k + 1) % n, (s + 1) * n + k)); which.append(0 if s < 9 else 1)
    mesh('cup', on_floor(verts, x, y, z, turn, tip), faces, [red, white], which)

def crumple(x, y, z, r, m, flat=0.8, seed=0):
    """A sheet crumpled into a ball: flat facets, with creases between them."""
    bpy.ops.mesh.primitive_ico_sphere_add(subdivisions=5, radius=1); o = bpy.context.object
    r2 = random.Random(seed); planes = []                  # each facet is a cut through the ball
    for _ in range(26):
        d = Vector((r2.gauss(0, 1), r2.gauss(0, 1), r2.gauss(0, 1))).normalized(); planes.append((d, 0.70 + 0.24 * r2.random()))
    verts = []
    for v in o.data.vertices:
        p = v.co.normalized(); s = min([1.0] + [h / p.dot(d) for d, h in planes if p.dot(d) > 0.05])
        s += 0.05 * noise.noise(p * 3.5 + Vector((seed, 0, 0))) - 0.07 * max(0.0, 1 - 9 * abs(noise.noise(p * 2.1 + Vector((0, seed, 0)))))
        verts.append((p.x * s * r, p.y * s * r, p.z * s * r * flat))
    faces = [tuple(f.vertices) for f in o.data.polygons]; bpy.data.objects.remove(o)
    mesh('crumple', on_floor(verts, x, y, z, seed), faces, [m], smooth=False)

def tire(x, y, z, turn, tip, m, R=0.29, width=0.185):
    """A car tire without its wheel, lying down: tread blocks around it, ribbed sidewalls, a bead and a hollow middle."""
    h = width / 2; half = []
    for k in range(45): half.append((R, -0.80 * h + 1.60 * h * k / 44, True))                             # the tread, bottom to top
    side = [(R - 0.003, 0.88), (R - 0.010, 0.95), (R - 0.020, 1.0), (R - 0.030, 1.03), (R - 0.033, 1.07), (R - 0.037, 1.07), (R - 0.040, 1.05), (R - 0.055, 1.08), (R - 0.066, 1.08), (R - 0.068, 1.055),
            (R - 0.080, 1.04), (R - 0.082, 1.065), (R - 0.086, 1.065), (R - 0.088, 1.02), (R - 0.098, 0.93), (R - 0.106, 0.86), (R - 0.108, 0.90), (R - 0.114, 0.90), (R - 0.120, 0.84), (R - 0.121, 0.74), (R - 0.112, 0.70)]
    inside = [(R - 0.085, 0.80), (R - 0.050, 0.88), (R - 0.026, 0.74), (R - 0.018, 0.40)]
    ring = half + [(r, f * h, False) for r, f in side + inside] + [(r, -f * h, False) for r, f in reversed(side + inside)]
    n = 840; verts = []
    for k in range(n):
        a = 2 * math.pi * k / n; c, s = math.cos(a), math.sin(a)
        for r, v, tread in ring:
            if tread:
                f = v / h; cut = any(abs(f - g) < 0.045 for g in (-0.44, 0.0, 0.44))                      # grooves around it
                lane = 0 if abs(f) < 0.44 else 1
                phase = (a * (70 if lane else 56) / (2 * math.pi) + (abs(f) * 1.5 if lane else f * 1.1)) % 1.0     # and across it, at a slant
                if cut or phase < 0.20: r -= 0.0085
            elif abs(v) > 0.87 * h and r > R - 0.025: r -= 0.004 * (((a * 70 / (2 * math.pi) + 1.25) % 1.0) < 0.20)
            verts.append((r * c, r * s, v))
    w = len(ring); faces = [(k * w + j, ((k + 1) % n) * w + j, ((k + 1) % n) * w + (j + 1) % w, k * w + (j + 1) % w) for k in range(n) for j in range(w)]
    o = mesh('tire', on_floor(verts, x, y, z, turn, tip), faces, [m])
    bpy.context.view_layer.objects.active = o; o.select_set(True); bpy.ops.object.shade_smooth_by_angle(angle=math.radians(35)); o.select_set(False)

def garage():
    BG.inputs['Color'].default_value = (0.5, 0.65, 0.9, 1); BG.inputs['Strength'].default_value = 0.03
    # an oil-stained, cracked slab
    floor = grime('slab', (0.17, 0.162, 0.15), (0.085, 0.078, 0.07), (0.018, 0.016, 0.014), rough=0.5, rust_at=0.565, streaks=0, scale=0.95, floor_dirt=0)
    wall = brick_mat('cinder', (0.30, 0.285, 0.25), (0.22, 0.21, 0.185), (0.10, 0.095, 0.085), width=0.40, row=0.20, joint=0.012)
    shell(-2.7, 2.5, 2.3, 2.75, wall, floor, mat('deck', (0.05, 0.034, 0.022), rough=0.9))
    # a dented, dirty roll-up door (no rust on it: red-brown patches there looked like blood)
    door = grime('door', (0.31, 0.32, 0.30), (0.17, 0.155, 0.13), (0.17, 0.155, 0.13), rough=0.55, rust_at=2.0, streaks=0.8)
    frame = grime('frame', (0.10, 0.10, 0.10), (0.06, 0.05, 0.04), (0.06, 0.05, 0.04), rust_at=2.0)
    trim = grime('trim', (0.10, 0.10, 0.10), (0.06, 0.05, 0.04), (0.15, 0.05, 0.018), rust_at=0.55)
    x0, x1, top = -1.55, 1.35, 2.28
    for a, b in (((x0 - 0.1, 2.22, 0), (x0, 2.31, top + 0.1)), ((x1, 2.22, 0), (x1 + 0.1, 2.31, top + 0.1)), ((x0 - 0.1, 2.22, top), (x1 + 0.1, 2.31, top + 0.1))): box(a, b, frame, 0.004)
    h = top / 4; dusk = glow('dusk', (0.10, 0.20, 0.42), 0.8); boarded = mat('ply', (0.16, 0.10, 0.05), (0.25, 0.16, 0.08), rough=0.9, scale=5, stretch=(1, 1, 8))
    for r in range(4):
        box((x0, 2.27, r * h + 0.004), (x1, 2.31, (r + 1) * h - 0.004), door, 0.006)
        for c in range(5):
            w = (x1 - x0) / 5; a = x0 + c * w + 0.05; lo, hi = (a, 2.255, r * h + 0.08), (a + w - 0.1, 2.272, (r + 1) * h - 0.08)
            if r < 3:
                box(lo, hi, door, 0.012, (rnd.uniform(-0.02, 0.02), 0, rnd.uniform(-0.012, 0.012))); continue
            box(lo, hi, frame, 0.004)
            box((lo[0] + 0.025, 2.25, lo[2] + 0.025), (hi[0] - 0.025, 2.258, hi[2] - 0.025), boarded if c in (1, 4) else dusk)
    for x in (x0 - 0.05, x1 + 0.05): rod((x, 2.2, 0.05), (x, 2.2, top), 0.018, frame)
    # joists, bare bulbs on slack cords, and a string of colored lights
    wood = mat('pine', (0.10, 0.06, 0.032), (0.19, 0.115, 0.06), rough=0.85, scale=5, stretch=(6, 0.5, 6), bump=0.2)
    for i in range(6): box((-2.7, -1.6 + i * 0.75, 2.57), (2.5, -1.55 + i * 0.75, 2.75), wood, 0.004)
    for x, y, z in ((-1.78, 1.55, 1.98), (1.62, 1.5, 2.02)):
        rod((x + 0.04, y, 2.58), (x, y, z + 0.12), 0.005, BLACK); rod((x, y, z + 0.12), (x, y, z + 0.05), 0.018, BLACK)
        ball((x, y, z), 0.034, glow('bulb', (1, 0.58, 0.24), 32), (1, 1, 1.25)); point((x, y, z - 0.06), 36, (1, 0.64, 0.32))
    fairy = [glow('fairy%d' % i, c, 16) for i, c in enumerate(((1, 0.10, 0.05), (1, 0.45, 0.08), (0.10, 0.55, 0.16), (0.08, 0.22, 1)))]; last = None
    for i in range(49):
        t = i / 48; q = Vector((x0 - 0.15 + (x1 - x0 + 0.3) * t, 2.19, 1.80 - 0.13 * abs(math.sin(math.pi * 4 * t)) + 0.0))
        if last: rod(last, q, 0.0035, BLACK, 6)
        if i % 3 == 1: ball(q - Vector((0, 0.005, 0.02)), 0.014, fairy[(i // 3) % 4], (1, 1, 1.5))
        last = q
    # left: a steel shelf of junk
    junk = [mat('junk%d' % i, c, tuple(v * 0.45 for v in c), rough=0.85, scale=6) for i, c in enumerate([(0.22, 0.14, 0.07), (0.17, 0.105, 0.055), (0.24, 0.045, 0.025), (0.04, 0.085, 0.11), (0.09, 0.10, 0.075), (0.22, 0.17, 0.06)])]
    X0, X1, Y0, Y1 = -2.68, -2.28, 0.1, 1.75
    for x in (X0, X1 - 0.035):
        for y in (Y0, Y1 - 0.035): box((x, y, 0), (x + 0.035, y + 0.035, 1.95), trim)
    for z in (0.12, 0.68, 1.24, 1.80):
        box((X0, Y0, z), (X1, Y1, z + 0.025), trim); y = Y0 + 0.04
        while y < Y1 - 0.2:
            w = 0.13 + rnd.random() * 0.22; hh = 0.12 + rnd.random() * 0.28
            if y + w > Y1: break
            k = rnd.random()
            if k < 0.35: rod((X0 + 0.2, y + w / 2, z + 0.025), (X0 + 0.2, y + w / 2, z + 0.15 + rnd.random() * 0.1), min(w / 2, 0.085), rnd.choice(junk + [trim, STEEL]))
            else: box((X0 + 0.03, y, z + 0.025), (X1 - 0.03, y + w, z + 0.025 + hh), rnd.choice(junk), 0.006, (0, 0, rnd.uniform(-0.15, 0.15)))
            y += w + 0.03
    # worn tires, stacked a little crooked, the top one sliding off
    rubber = mat('tire', (0.016, 0.016, 0.017), (0.058, 0.053, 0.046), rough=0.78, scale=5, contrast=(0.42, 0.80), detail=10, bump=0.06)
    tire(-1.965, 1.985, 0.0, 0.3, 0.0, rubber); tire(-1.945, 1.965, 0.199, 1.4, 0.0, rubber); tire(-1.975, 1.94, 0.392, 2.2, math.radians(5), rubber)
    # right: a battered amp stack, crates and cans
    tolex = mat('tolex', (0.016, 0.016, 0.017), (0.045, 0.042, 0.038), rough=0.7, scale=14, contrast=(0.55, 0.7)); grille = mat('grille', (0.045, 0.043, 0.04), (0.085, 0.078, 0.065), rough=0.95, scale=120)
    def cab(x, y, z, w, d, hh, turn, cones=True):
        o0 = set(scn.objects); box((x - w / 2, y - d / 2, z), (x + w / 2, y + d / 2, z + hh), tolex, 0.018); box((x - w / 2 + 0.03, y - d / 2 - 0.006, z + 0.03), (x + w / 2 - 0.03, y - d / 2 + 0.01, z + hh - 0.03), grille, 0.003)
        for cx in (-1, 1):
            for cz in (-1, 1):
                box((x + cx * (w / 2 - 0.025) - 0.03, y - d / 2 - 0.004, z + hh / 2 + cz * (hh / 2 - 0.025) - 0.03), (x + cx * (w / 2 - 0.025) + 0.03, y - d / 2 + 0.03, z + hh / 2 + cz * (hh / 2 - 0.025) + 0.03), trim, 0.012)
        return o0
    cab(2.03, 1.86, 0.0, 0.70, 0.36, 0.70, 0)
    box((1.70, 1.70, 0.70), (2.36, 2.0, 0.95), tolex, 0.015); box((1.74, 1.692, 0.735), (2.32, 1.705, 0.82), mat('panel', (0.30, 0.25, 0.14), rough=0.4, metal=0.6), 0.002)
    for i in range(7): rod((1.80 + i * 0.07, 1.70, 0.778), (1.80 + i * 0.07, 1.665, 0.778), 0.014, BLACK)
    ball((2.28, 1.69, 0.778), 0.009, glow('pilot', (1, 0.05, 0.02), 25))
    def crate(x, y, z, m, turn):
        s, hh, t = 0.17, 0.27, 0.012
        for a, b in (((-s, -s), (s, -s + t)), ((-s, s - t), (s, s)), ((-s, -s), (-s + t, s)), ((s - t, -s), (s, s))):
            for lo, hi in ((0, 0.05), (0.09, 0.14), (0.18, hh)): box((x + a[0], y + a[1], z + lo), (x + b[0], y + b[1], z + hi), m, 0.002)
        for cx in (-s, s - 0.03):
            for cy in (-s, s - 0.03): box((x + cx, y + cy, z), (x + cx + 0.03, y + cy + 0.03, z + hh), m)
        box((x - s, y - s, z), (x + s, y + s, z + 0.01), m)
    crate(2.25, 1.18, 0, junk[3], 0); crate(2.22, 1.20, 0.275, junk[2], 0)
    # what's left of last night: party cups, a pizza box and paper
    red = mat('cupred', (0.46, 0.012, 0.012), rough=0.32); white = mat('cupwhite', (0.62, 0.60, 0.56), rough=0.4)
    cup(1.86, 1.84, 0.95, red, white); cup(2.02, 1.80, 0.95, red, white, 1.0); cup(2.24, 1.88, 0.95, red, white, 0.4, math.radians(83))
    for x, y, turn, tip, crush in ((1.70, 1.52, 0.6, 97, 0), (1.52, 1.72, 0, 0, 0), (1.98, 0.92, 2.4, 97, 0.9), (1.64, 0.42, -0.7, 97, 0), (-1.70, 1.62, 0, 0, 0), (-1.52, 1.40, 2.2, 97, 0),
                                   (-1.98, 0.62, -1.0, 97, 1.0), (-1.80, 0.30, 0.5, 97, 0), (0.30, 1.75, 1.3, 97, 0)):
        cup(x, y, 0, red, white, turn, math.radians(tip), crush)
    card = mat('pizza', (0.40, 0.27, 0.15), (0.25, 0.15, 0.075), rough=0.9, scale=7, contrast=(0.45, 0.75))
    box((1.58, 0.92, 0), (1.92, 1.26, 0.035), card, 0.003, (0, 0, 0.35)); box((1.585, 0.94, 0.043), (1.925, 1.28, 0.047), card, 0.001, (0, 0, 0.42))
    rod((1.755, 1.11, 0.047), (1.755, 1.11, 0.0478), 0.105, mat('print', (0.30, 0.03, 0.02), (0.40, 0.27, 0.15), rough=0.9, scale=16, contrast=(0.55, 0.75)), 64)
    paper = mat('scrap', (0.50, 0.47, 0.41), (0.34, 0.31, 0.26), rough=0.95, scale=12)
    for k, (x, y, r, m) in enumerate(((1.60, 1.62, 0.040, paper), (1.44, 0.98, 0.034, paper), (2.02, 0.55, 0.042, paper), (1.80, 0.12, 0.030, paper), (-1.84, 0.92, 0.046, paper), (-1.62, 1.18, 0.036, paper),
                                      (-1.96, 0.05, 0.040, paper), (-1.70, -0.35, 0.032, paper), (1.95, 1.42, 0.038, paper))): crumple(x, y, 0, r, m, seed=k + 1)
    # a cable trailing over the floor from the amp
    last = None
    for i in range(70):
        t = i / 69; q = Vector((2.0 - 0.45 * t + 0.16 * math.sin(9 * t), 1.6 - 2.1 * t, 0.009 + 0.0))
        if last: rod(last, q, 0.007, BLACK, 8)
        last = q
    # a threadbare rug, stained like the rest
    rug(-1.6, 1.3, -0.95, 1.05, grime('worn', (0.115, 0.035, 0.026), (0.06, 0.028, 0.021), (0.15, 0.12, 0.085), rough=1, rust_at=0.60, streaks=0, scale=2.2, floor_dirt=0), grime('worn2', (0.045, 0.035, 0.035), (0.03, 0.02, 0.018), (0.12, 0.10, 0.075), rough=1, rust_at=0.62, streaks=0, scale=2.5, floor_dirt=0), mat('worn3', (0.17, 0.125, 0.075), (0.08, 0.05, 0.033), rough=1, scale=4))
    area((-1.4, -2.2, 2.3), (0.1, 1.7, 0.8), 38, 1.3, (1, 0.90, 0.76))
    return -0.15

def club():
    BG.inputs['Strength'].default_value = 0.0
    brick = brick_mat('brick', (0.24, 0.075, 0.045), (0.13, 0.042, 0.03), (0.075, 0.062, 0.055))
    planks = [mat('st%d' % i, (0.12 * f, 0.06 * f, 0.03 * f), (0.22 * f, 0.115 * f, 0.06 * f), rough=0.34, scale=4, stretch=(14, 0.8, 1), bump=0.04) for i, f in enumerate((0.75, 0.9, 1.0, 1.2))]
    shell(-2.9, 2.7, 2.2, 3.2, brick, BLACK, mat('ceil', (0.01, 0.009, 0.009)))
    boards(-2.9, 2.7, -3.5, 2.2, 0.12, planks, z=0.004)   # just over the black base
    # the curtain behind the kit, on a brass rail, brick showing either side
    velvet = mat('velvet', (0.19, 0.006, 0.012), (0.27, 0.012, 0.018), rough=0.8, scale=20)
    velvet.node_tree.nodes['Principled BSDF'].inputs['Sheen Weight'].default_value = 0.6
    velvet.node_tree.nodes['Principled BSDF'].inputs['Sheen Tint'].default_value = (1, 0.25, 0.2, 1)
    wave(-1.45, 1.25, 2.06, 0.02, 2.62, velvet, 0.17, 0.045)
    brass = mat('brass', (0.55, 0.33, 0.10), rough=0.25, metal=1)
    rod((-1.6, 2.06, 2.64), (1.4, 2.06, 2.64), 0.02, brass); ball((-1.62, 2.06, 2.64), 0.035, brass); ball((1.42, 2.06, 2.64), 0.035, brass)
    # wall lamps, and framed photographs of the people who played here
    shade = glow('shade', (1.0, 0.50, 0.17), 5.5)
    for x in (-2.12, 1.92):
        box((x - 0.04, 2.13, 1.62), (x + 0.04, 2.2, 1.82), brass, 0.008); rod((x, 2.13, 1.72), (x, 2.05, 1.76), 0.01, brass)
        bpy.ops.mesh.primitive_cone_add(radius1=0.10, radius2=0.06, depth=0.15, location=(x, 2.04, 1.86), vertices=48, end_fill_type='NOTHING')
        bpy.ops.object.shade_smooth(); finish(bpy.context.object, shade)
        point((x, 2.0, 2.0), 13, (1, 0.60, 0.28), 0.06); point((x, 2.0, 1.72), 9, (1, 0.60, 0.28), 0.06)
    dark = mat('frame', (0.02, 0.014, 0.01), rough=0.35); walnut = mat('walnut', (0.10, 0.042, 0.018), (0.15, 0.065, 0.028), rough=0.35, scale=5, stretch=(2, 2, 6)); gilt = mat('gilt', (0.42, 0.25, 0.08), rough=0.35, metal=1)
    paper = mat('mount', (0.42, 0.38, 0.30), rough=0.6); wall = 2.2
    hang(-2.66, 1.33, 0.29, trumpeter(), dark, wall, paper); hang(-2.60, 1.79, 0.20, night_street(), walnut, wall, paper, margin=0.022); hang(-2.05, 1.20, 0.23, pianist(), dark, wall, paper)
    hang(1.92, 1.20, 0.25, kit_photo('kit', 400, 270, 1450, 1010, (0.5, 0.6), 4), walnut, wall, paper); hang(2.43, 1.32, 0.28, kit_photo('snare', 1000, 330, 1370, 844, (0.55, 0.6), 5), dark, wall, paper); hang(2.41, 1.78, 0.21, saxophonist(), dark, wall, paper, margin=0.022)
    # a gold record in a frame
    x, z = -1.68, 1.55; box((x - 0.14, wall - 0.025, z - 0.14), (x + 0.14, wall, z + 0.14), dark, 0.004); box((x - 0.122, wall - 0.027, z - 0.122), (x + 0.122, wall - 0.02, z + 0.122), mat('velvet2', (0.03, 0.006, 0.01), rough=0.9))
    for r, m, d in ((0.105, mat('gold', (0.62, 0.36, 0.08), rough=0.45, metal=0.55), 0.030), (0.036, mat('gold label', (0.30, 0.03, 0.02), rough=0.6), 0.031), (0.004, BLACK, 0.032)): rod((x, wall - 0.02, z), (x, wall - d, z), r, m, 96)
    # small round tables with candles, at the sides
    cloth = mat('cloth', (0.03, 0.028, 0.03), rough=0.9)
    for x, y in ((-2.35, 1.35), (2.2, 1.25)):
        rod((x, y, 0.70), (x, y, 0.725), 0.30, cloth, 64); rod((x, y, 0.0), (x, y, 0.70), 0.025, BLACK); rod((x, y, 0), (x, y, 0.02), 0.18, BLACK, 48)
        rod((x, y, 0.725), (x, y, 0.80), 0.032, glow('candle', (1, 0.36, 0.08), 6)); point((x, y, 0.88), 2.2, (1, 0.5, 0.2), 0.02)
    # stage lamps above, out of frame, and one light can in view
    spot((-0.9, 0.2, 3.1), (-0.75, 2.06, 1.2), 75, 46, (1, 0.62, 0.36)); spot((0.7, 0.2, 3.1), (0.55, 2.06, 1.2), 75, 46, (1, 0.62, 0.36))
    spot((-0.1, -1.8, 3.1), (-0.1, 0.2, 0), 110, 62, (1, 0.72, 0.45))
    rug(-1.6, 1.3, -0.95, 1.05, mat('persian', (0.10, 0.012, 0.014), (0.16, 0.03, 0.025), rough=1, scale=26, bump=0.3, contrast=(0.45, 0.55)), mat('persian2', (0.025, 0.028, 0.06), (0.10, 0.02, 0.02), rough=1, scale=40, bump=0.3, contrast=(0.45, 0.55)), mat('persian3', (0.30, 0.20, 0.09), rough=1))
    return 0.8

def warehouse():
    BG.inputs['Color'].default_value = (0.55, 0.72, 1, 1); BG.inputs['Strength'].default_value = 0.05
    concrete = mat('concrete', (0.075, 0.078, 0.082), (0.17, 0.173, 0.18), rough=0.32, scale=1.1, bump=0.1, contrast=(0.3, 0.7), detail=12)
    brick = brick_mat('paintedbrick', (0.15, 0.155, 0.165), (0.105, 0.11, 0.12), (0.06, 0.063, 0.07))
    back = 4.6; left, right, height = -4.2, 4.0, 4.6
    shell(left, right, back, height, brick, concrete, mat('deck', (0.03, 0.032, 0.036), rough=0.7))
    # tall steel windows of small panes, with cold daylight behind them
    sky = bpy.data.materials.new('sky'); sky.use_nodes = True; nt = sky.node_tree; p = nt.nodes['Principled BSDF']
    p.inputs['Base Color'].default_value = (0, 0, 0, 1); p.inputs['Emission Color'].default_value = (0.42, 0.62, 0.95, 1)
    g = nt.nodes.new('ShaderNodeNewGeometry'); n = nt.nodes.new('ShaderNodeTexNoise'); n.inputs['Scale'].default_value = 1.4
    mr = nt.nodes.new('ShaderNodeMapRange'); mr.inputs['To Min'].default_value = 0.7; mr.inputs['To Max'].default_value = 2.6
    nt.links.new(g.outputs['Position'], n.inputs['Vector']); nt.links.new(n.outputs['Fac'], mr.inputs[0]); nt.links.new(mr.outputs[0], p.inputs['Emission Strength'])
    frame = mat('sash', (0.018, 0.02, 0.023), rough=0.5)
    for cx in (-2.75, -0.1, 2.55):
        w, z0, z1 = 1.9, 1.0, 3.9
        box((cx - w / 2, back - 0.02, z0), (cx + w / 2, back + 0.01, z1), sky)
        for i in range(6): box((cx - w / 2 + i * w / 5 - 0.016, back - 0.06, z0), (cx - w / 2 + i * w / 5 + 0.016, back - 0.01, z1), frame)
        for i in range(8): box((cx - w / 2, back - 0.055, z0 + i * (z1 - z0) / 7 - 0.014), (cx + w / 2, back - 0.01, z0 + i * (z1 - z0) / 7 + 0.014), frame)
        box((cx - w / 2 - 0.1, back - 0.12, z0 - 0.1), (cx + w / 2 + 0.1, back, z0), concrete, 0.01)
        area((cx, back - 0.2, 2.6), (cx * 0.6, 0.5, 0), 95, 1.7, (0.62, 0.78, 1))
    # steel columns with flanges, and beams across
    steel = mat('ibeam', (0.055, 0.06, 0.068), (0.12, 0.07, 0.045), rough=0.5, metal=0.3, scale=3, contrast=(0.52, 0.72), bump=0.1)
    def ibeam(a, b, axis, s=0.11):
        a, b = Vector(a), Vector(b); f = 0.018
        if axis == 'z':
            box((a.x - s, a.y - s, a.z), (a.x + s, a.y - s + f, b.z), steel); box((a.x - s, a.y + s - f, a.z), (a.x + s, a.y + s, b.z), steel); box((a.x - f / 2, a.y - s, a.z), (a.x + f / 2, a.y + s, b.z), steel)
        else:
            box((a.x, a.y - s, a.z - s), (b.x, a.y + s, a.z - s + f), steel); box((a.x, a.y - s, a.z + s - f), (b.x, a.y + s, a.z + s), steel); box((a.x, a.y - f / 2, a.z - s), (b.x, a.y + f / 2, a.z + s), steel)
    for x in (-2.35, 2.15):
        ibeam((x, 2.3, 0), (x, 2.3, height), 'z'); box((x - 0.18, 2.12, 0), (x + 0.18, 2.48, 0.03), steel, 0.004)
    for y, z in ((2.3, 3.05), (0.4, 3.35)): ibeam((left, y, z), (right, y, z), 'x', 0.13)
    # flight cases, a big duct and hanging lamps
    case = mat('case', (0.014, 0.015, 0.018), (0.022, 0.023, 0.027), rough=0.45, scale=30)
    def flight(x0, y0, z0, w, d, h):
        box((x0, y0, z0), (x0 + w, y0 + d, z0 + h), case, 0.006)
        for x in (x0, x0 + w):
            for z in (z0, z0 + h): rod((x, y0 - 0.002, z), (x, y0 + d, z), 0.013, STEEL)
            rod((x, y0, z0), (x, y0, z0 + h), 0.013, STEEL)
        for z in (z0, z0 + h, z0 + h * 0.7): rod((x0, y0, z), (x0 + w, y0, z), 0.012, STEEL)
        for x in (x0 + w * 0.25, x0 + w * 0.75): box((x - 0.045, y0 - 0.012, z0 + h * 0.64), (x + 0.045, y0, z0 + h * 0.76), STEEL, 0.004)
    flight(-3.6, 2.7, 0.0, 1.05, 0.6, 0.72); flight(-3.45, 2.75, 0.74, 0.8, 0.5, 0.5); flight(2.5, 2.6, 0.0, 0.95, 0.6, 0.95); flight(3.0, 1.7, 0.0, 0.8, 0.6, 0.6)
    rod((left, 3.7, 4.15), (right, 3.7, 4.15), 0.24, mat('duct', (0.30, 0.31, 0.33), rough=0.4, metal=1), 48)
    for x in (-1.75, 1.55):
        rod((x, 1.7, height), (x, 1.7, 2.72), 0.006, BLACK)
        bpy.ops.mesh.primitive_cone_add(radius1=0.20, radius2=0.05, depth=0.17, location=(x, 1.7, 2.62), vertices=64, end_fill_type='NOTHING')
        bpy.ops.object.shade_smooth(); finish(bpy.context.object, BLACK)
        ball((x, 1.7, 2.57), 0.04, glow('lamp', (1, 0.78, 0.5), 22)); spot((x, 1.7, 2.55), (x, 1.7, 0), 60, 110, (1, 0.8, 0.56))
    rug(-1.6, 1.3, -0.95, 1.05, mat('gray', (0.028, 0.03, 0.034), (0.045, 0.047, 0.052), rough=1, scale=90, bump=0.4), mat('gray2', (0.016, 0.017, 0.02), rough=1), mat('gray3', (0.09, 0.095, 0.105), rough=1))
    area((-1.6, -2.2, 3.0), (0, 1.5, 0.4), 40, 2.0, (0.85, 0.92, 1))
    return -0.5

def attic():
    BG.inputs['Color'].default_value = (1, 0.8, 0.55, 1); BG.inputs['Strength'].default_value = 0.03
    pale = [mat('pw%d' % i, (0.20 * f, 0.105 * f, 0.048 * f), (0.33 * f, 0.19 * f, 0.09 * f), rough=0.62, scale=4, stretch=(1.0, 9, 9), bump=0.12) for i, f in enumerate((0.8, 0.95, 1.05, 1.2))]
    upright = [mat('up%d' % i, (0.19 * f, 0.10 * f, 0.046 * f), (0.32 * f, 0.18 * f, 0.085 * f), rough=0.62, scale=4, stretch=(9, 9, 0.9), bump=0.12) for i, f in enumerate((0.8, 0.95, 1.05, 1.2))]
    floor = [mat('fl%d' % i, (0.10 * f, 0.05 * f, 0.024 * f), (0.19 * f, 0.10 * f, 0.05 * f), rough=0.42, scale=4, stretch=(10, 0.7, 1), bump=0.08) for i, f in enumerate((0.75, 0.95, 1.1, 1.25))]
    back, knee, ridge, half = 2.4, 0.95, 3.0, 2.75
    cx = -0.1
    box((-3.6, -5, -0.2), (3.4, back + 0.3, -0.025), BLACK); boards(cx - half, cx + half, -3.5, back, 0.17, floor)
    # the gable wall, of upright boards, around a window
    wx, wz0, wz1 = 0.42, 1.42, 2.3
    x = cx - half
    while x < cx + half - 0.01:
        a, b = x + 0.002, min(x + 0.145, cx + half) - 0.002
        if b > cx - wx and a < cx + wx: box((a, back, 0), (b, back + 0.03, wz0), rnd.choice(upright), 0.002); box((a, back, wz1), (b, back + 0.03, 3.3), rnd.choice(upright), 0.002)
        else: box((a, back, 0), (b, back + 0.03, 3.3), rnd.choice(upright), 0.002)
        x += 0.145
    white = mat('sash', (0.45, 0.41, 0.33), rough=0.6)
    box((cx - wx, back + 0.10, wz0), (cx + wx, back + 0.12, wz1), glow('evening', (1.0, 0.56, 0.24), 3.4))
    for a, b in (((cx - wx - 0.07, back - 0.03, wz0 - 0.07), (cx - wx, back + 0.1, wz1 + 0.07)), ((cx + wx, back - 0.03, wz0 - 0.07), (cx + wx + 0.07, back + 0.1, wz1 + 0.07)),
                 ((cx - wx - 0.07, back - 0.03, wz1), (cx + wx + 0.07, back + 0.1, wz1 + 0.07)), ((cx - wx - 0.11, back - 0.08, wz0 - 0.07), (cx + wx + 0.11, back + 0.1, wz0)),
                 ((cx - 0.018, back + 0.03, wz0), (cx + 0.018, back + 0.07, wz1)), ((cx - wx, back + 0.03, 1.85), (cx + wx, back + 0.07, 1.885))): box(a, b, white, 0.004)
    # knee walls and the roof slopes, with rafters
    for side in (-1, 1):
        kx = cx + side * half
        for i in range(6): box((min(kx, kx + side * 0.03), -3.5, i * knee / 6 + 0.002), (max(kx, kx + side * 0.03), back, (i + 1) * knee / 6 - 0.002), rnd.choice(pale), 0.002)
        run, rise = half, ridge - knee; length = math.hypot(run, rise); n = 21
        for i in range(n):                                # boards along the roof, from the wall up
            t = (i + 0.5) / n; px, pz = kx - side * run * t, knee + rise * t
            bpy.ops.mesh.primitive_cube_add(size=1, location=(px, (back - 3.5) / 2, pz)); o = bpy.context.object
            o.scale = (length / n - 0.004, back + 3.5, 0.02); bpy.ops.object.transform_apply(location=False, rotation=False)
            o.rotation_euler = (0, side * math.atan2(rise, run), 0)
            m = rnd.choice(pale); finish(o, m, 0.002)
        beam = mat('rafter%d' % side, (0.075, 0.038, 0.018), (0.13, 0.068, 0.032), rough=0.7, scale=5, stretch=(1, 8, 8), bump=0.2)
        for y in (-0.9, 0.2, 1.3, 2.33):
            bpy.ops.mesh.primitive_cube_add(size=1, location=(kx - side * run / 2 , y, knee + rise / 2 - 0.07)); o = bpy.context.object
            o.scale = (length, 0.075, 0.13); bpy.ops.object.transform_apply(location=False, rotation=False)
            o.rotation_euler = (0, side * math.atan2(rise, run), 0); finish(o, beam, 0.006)
    tie = mat('tie', (0.075, 0.038, 0.018), (0.13, 0.068, 0.032), rough=0.7, scale=5, stretch=(1, 8, 8), bump=0.2)
    box((cx - 1.5, 1.25, 2.42), (cx + 1.5, 1.35, 2.56), tie, 0.006)
    # a string of lights along the tie beam
    bulb = glow('fairy', (1, 0.55, 0.2), 30); last = None
    for i in range(25):
        t = i / 24; p = Vector((cx - 1.3 + 2.6 * t, 1.22, 2.40 - 0.16 * abs(math.sin(math.pi * 3 * t))))
        if last: rod(last, p, 0.003, BLACK, 8)
        if i % 2: ball(p - Vector((0, 0, 0.02)), 0.013, bulb)
        last = p
    # left: a trunk, stacked books, an armchair-height lamp; right: records and an old amp
    leather = mat('trunk', (0.085, 0.036, 0.017), (0.13, 0.06, 0.028), rough=0.5, scale=8, bump=0.1); strap = mat('strap', (0.03, 0.016, 0.01), rough=0.5); brass = mat('brass', (0.5, 0.31, 0.11), rough=0.3, metal=1)
    box((-2.7, 1.5, 0), (-1.95, 2.0, 0.42), leather, 0.02); box((-2.71, 1.49, 0.42), (-1.94, 2.01, 0.55), leather, 0.035)
    for x in (-2.55, -2.13): box((x, 1.48, 0), (x + 0.05, 2.02, 0.555), strap, 0.004)
    box((-2.37, 1.475, 0.37), (-2.28, 1.495, 0.47), brass, 0.004)
    z = 0.555
    for i, c in enumerate(((0.16, 0.03, 0.025), (0.04, 0.08, 0.07), (0.24, 0.18, 0.09), (0.03, 0.04, 0.10))):
        h = 0.03 + rnd.random() * 0.025; dx = rnd.random() * 0.04; box((-2.6 + dx, 1.62, z), (-2.32 + dx, 1.83, z + h), mat('book%d' % i, c, rough=0.7), 0.004); z += h
    rod((-2.12, 1.72, 0.555), (-2.12, 1.72, 0.80), 0.022, brass); rod((-2.12, 1.72, 0.555), (-2.12, 1.72, 0.57), 0.07, brass, 48)
    bpy.ops.mesh.primitive_cone_add(radius1=0.15, radius2=0.09, depth=0.20, location=(-2.12, 1.72, 0.90), vertices=64, end_fill_type='NOTHING')
    bpy.ops.object.shade_smooth(); finish(bpy.context.object, glow('lampshade', (1, 0.52, 0.2), 4.0)); point((-2.12, 1.72, 0.92), 14, (1, 0.62, 0.32), 0.05)
    # right: an old chest of drawers with a record player on it, and records beside it
    drawer = mat('drawer', (0.085, 0.034, 0.014), (0.15, 0.065, 0.028), rough=0.38, scale=4, stretch=(1, 8, 8), bump=0.05)
    x0, x1, y0, y1 = 1.62, 2.40, 1.62, 2.04
    box((x0, y0, 0.08), (x1, y1, 0.70), drawer, 0.006); box((x0 - 0.025, y0 - 0.03, 0.70), (x1 + 0.025, y1, 0.73), drawer, 0.008)
    for x in (x0 + 0.01, x1 - 0.06): box((x, y0 + 0.01, 0), (x + 0.05, y0 + 0.06, 0.08), drawer, 0.004)
    for i in range(3):
        z = 0.11 + i * 0.195; box((x0 + 0.03, y0 - 0.014, z), (x1 - 0.03, y0 + 0.01, z + 0.175), drawer, 0.007)
        for x in (x0 + 0.20, x1 - 0.20): ball((x, y0 - 0.028, z + 0.088), 0.016, brass)
    # the player: a wooden plinth, a platter with a record on it, and an arm
    px, py = 1.86, 1.82; box((px - 0.20, py - 0.16, 0.73), (px + 0.20, py + 0.16, 0.80), tie, 0.006); box((px - 0.19, py - 0.15, 0.80), (px + 0.19, py + 0.15, 0.804), BLACK)
    rod((px - 0.04, py, 0.804), (px - 0.04, py, 0.818), 0.142, STEEL, 96); rod((px - 0.04, py, 0.818), (px - 0.04, py, 0.821), 0.138, mat('vinyl', (0.008, 0.008, 0.009), rough=0.18), 96)
    rod((px - 0.04, py, 0.821), (px - 0.04, py, 0.8216), 0.046, mat('label', (0.45, 0.10, 0.03), rough=0.6), 64); rod((px - 0.04, py, 0.82), (px - 0.04, py, 0.832), 0.003, STEEL)
    rod((px + 0.15, py + 0.10, 0.804), (px + 0.15, py + 0.10, 0.845), 0.016, STEEL); rod((px + 0.15, py + 0.10, 0.842), (px + 0.055, py - 0.075, 0.830), 0.0045, STEEL); box((px + 0.043, py - 0.092, 0.822), (px + 0.063, py - 0.066, 0.836), BLACK, 0.002)
    # records standing beside it, against a block
    box((2.355, 1.66, 0.73), (2.38, 1.96, 0.96), tie, 0.004); x = 2.14
    while x < 2.35:
        c = rnd.choice(((0.30, 0.05, 0.03), (0.05, 0.10, 0.13), (0.33, 0.24, 0.10), (0.05, 0.05, 0.06), (0.34, 0.31, 0.25), (0.10, 0.13, 0.06)))
        box((x, 1.645 + rnd.random() * 0.012, 0.73), (x + 0.0085, 1.955, 1.035 + rnd.random() * 0.008), mat('sleeve', c, tuple(v * 0.6 for v in c), rough=0.65, scale=14)); x += 0.0105
    # on the wall: a painting, old photographs, a clock, a map, a guitar and a mirror, where the kit leaves them in view
    dark = mat('frame', (0.02, 0.014, 0.01), rough=0.35); gilt = mat('gilt', (0.42, 0.25, 0.08), rough=0.4, metal=1); paper = mat('mount', (0.45, 0.40, 0.31), rough=0.6)
    hang(-1.62, 1.36, 0.24, landscape(), gilt, back, None, 0.032, tilt=0.012); hang(-1.10, 1.70, 0.17, family(), dark, back, paper, 0.016, 0.022); hang(-1.14, 1.37, 0.20, sailboat(), drawer, back, None, 0.02, tilt=-0.03)
    clock(-0.80, 1.42, 0.115, back, drawer); hang(0.76, 1.60, 0.27, world_map(), drawer, back, None, 0.018, tilt=-0.01)
    guitar(1.24, 0.66, back, 0.03)
    oval_mirror(1.76, 1.07, 0.125, 0.165, back, gilt)
    # what the mirror shows is the low wall and rafters on the right, nearer than the picture's edge: a trace of light on them, no brighter than the wall around the mirror
    area((1.75, -0.45, 1.25), (2.65, -0.45, 1.0), 0.8, 0.5, (1, 0.70, 0.42))
    # a skateboard, standing flat against the wall by the trunk
    skateboard(-1.83, back - 0.095, math.radians(2))
    area((1.2, 0.6, 2.0), (1.45, back, 1.0), 5, 0.7, (1, 0.72, 0.45))    # a little light on that side's wall
    rug(-1.6, 1.3, -0.95, 1.05, mat('old', (0.14, 0.03, 0.02), (0.20, 0.07, 0.035), rough=1, scale=22, bump=0.3, contrast=(0.44, 0.56)), mat('old2', (0.05, 0.055, 0.06), (0.15, 0.05, 0.03), rough=1, scale=36, bump=0.3, contrast=(0.44, 0.56)), mat('old3', (0.32, 0.24, 0.13), rough=1))
    area((cx, back - 0.05, 1.9), (cx, 0, 0.2), 32, 0.8, (1, 0.62, 0.32)); area((-1.6, -2.2, 1.9), (0, 1.5, 1.0), 30, 1.5, (1, 0.85, 0.66))
    return 0.5

scn.view_settings.exposure = {'garage': garage, 'club': club, 'warehouse': warehouse, 'attic': attic}[ROOM]() + float(args.get('exposure', '0'))

# ---------- the kit's camera (blender-kit.py) ----------
cd = bpy.data.cameras.new('C'); cd.lens = 31
cam = bpy.data.objects.new('C', cd); scn.collection.objects.link(cam); scn.camera = cam
cam.location = (-0.12, -3.4, 2.05)
cam.rotation_mode = 'QUATERNION'; cam.rotation_quaternion = (Vector((-0.12, 0.25, 0.74)) - cam.location).to_track_quat('-Z', 'Y')
scn.render.filepath = OUT
bpy.ops.render.render(write_still=True)
