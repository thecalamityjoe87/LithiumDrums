# Renders the photographs that hang in the club (see blender-rooms.py): still
# lifes of instruments, lit like stage photographs. blender-rooms.py turns
# them black and white and frames them. Everything is modeled here: no
# textures or models from anywhere else.
#
#   blender -b -P assets/blender-photos.py -- photo=trumpet out=assets/room-photos/trumpet.png [samples=96] [size=640]
#
# Photos: trumpet, piano, microphone. size is the picture's height.
import bpy, math, os, sys
from mathutils import Matrix, Vector

args = dict(a.split('=', 1) for a in sys.argv if '=' in a)
PHOTO = args['photo']; SIZE = int(args.get('size', '640'))

bpy.ops.wm.read_factory_settings(use_empty=True)
scn = bpy.context.scene; scn.render.engine = 'CYCLES'; scn.cycles.device = 'CPU'; scn.cycles.samples = int(args.get('samples', '96')); scn.cycles.use_denoising = True
scn.render.image_settings.file_format = 'PNG'; scn.render.image_settings.color_mode = 'RGB'; scn.view_settings.view_transform = 'AgX'; scn.view_settings.look = 'AgX - Medium High Contrast'
world = bpy.data.worlds.new('W'); scn.world = world; world.use_nodes = True; world.node_tree.nodes['Background'].inputs['Strength'].default_value = 0.10      # a gray room, for the metal to reflect
world.node_tree.nodes['Background'].inputs['Color'].default_value = (0.5, 0.5, 0.5, 1); scn.view_settings.exposure = 0.9

def mat(name, color, rough=0.5, metal=0.0, coat=0.0, bump=0.0, scale=60):
    m = bpy.data.materials.new(name); m.use_nodes = True; nt = m.node_tree; p = nt.nodes['Principled BSDF']
    p.inputs['Base Color'].default_value = (*color, 1); p.inputs['Roughness'].default_value = rough; p.inputs['Metallic'].default_value = metal; p.inputs['Coat Weight'].default_value = coat
    if bump:
        n = nt.nodes.new('ShaderNodeTexNoise'); n.inputs['Scale'].default_value = scale; n.inputs['Detail'].default_value = 8; b = nt.nodes.new('ShaderNodeBump'); b.inputs['Strength'].default_value = bump; b.inputs['Distance'].default_value = 0.002
        nt.links.new(n.outputs['Fac'], b.inputs['Height']); nt.links.new(b.outputs[0], p.inputs['Normal'])
    return m

def finish(o, m, bevel=0.0, smooth=False):
    o.data.materials.append(m)
    if bevel: b = o.modifiers.new('b', 'BEVEL'); b.width = bevel; b.segments = 4
    if smooth: bpy.context.view_layer.objects.active = o; o.select_set(True); bpy.ops.object.shade_smooth_by_angle(); o.select_set(False)
    return o

def box(lo, hi, m, bevel=0.0):
    lo, hi = Vector(lo), Vector(hi); bpy.ops.mesh.primitive_cube_add(size=1, location=(lo + hi) / 2); o = bpy.context.object; o.scale = hi - lo
    bpy.ops.object.transform_apply(location=False, rotation=False, scale=True); return finish(o, m, bevel, bevel > 0)

def rod(a, b, r, m, bevel=0.0):
    a, b = Vector(a), Vector(b); bpy.ops.mesh.primitive_cylinder_add(radius=r, depth=(b - a).length, location=(a + b) / 2, vertices=64); o = bpy.context.object
    o.rotation_mode = 'QUATERNION'; o.rotation_quaternion = (b - a).to_track_quat('Z', 'Y'); return finish(o, m, bevel, True)

def lathe(profile, at, m, n=128):
    """(radius, height) pairs turned around a vertical axis."""
    vs = [(at[0] + r * math.cos(2 * math.pi * k / n), at[1] + r * math.sin(2 * math.pi * k / n), at[2] + h) for r, h in profile for k in range(n)]
    me = bpy.data.meshes.new('lathe'); me.from_pydata(vs, [], [(s * n + k, s * n + (k + 1) % n, (s + 1) * n + (k + 1) % n, (s + 1) * n + k) for s in range(len(profile) - 1) for k in range(n)])
    for f in me.polygons: f.use_smooth = True
    o = bpy.data.objects.new('lathe', me); scn.collection.objects.link(o); return finish(o, m)

def tube(points, r, m):
    cu = bpy.data.curves.new('tube', 'CURVE'); cu.dimensions = '3D'; cu.bevel_depth = r; cu.bevel_resolution = 10; cu.use_fill_caps = True
    s = cu.splines.new('POLY'); s.points.add(len(points) - 1); s.use_smooth = True
    for q, p in zip(s.points, points): q.co = (*p, 1)
    o = bpy.data.objects.new('tube', cu); scn.collection.objects.link(o); cu.materials.append(m); return o

def bow(a, b, out, n=24):
    """Half a circle from a to b, bulging along `out`."""
    a, b, out = Vector(a), Vector(b), Vector(out); c = (a + b) / 2; r = (b - a).length / 2
    return [c + (a - c) * math.cos(math.pi * i / n) + out * r * math.sin(math.pi * i / n) for i in range(n + 1)]

def softbox(loc, aim, energy, w, h):
    d = bpy.data.lights.new('L', 'AREA'); d.shape = 'RECTANGLE'; d.size = w; d.size_y = h; d.energy = energy; o = bpy.data.objects.new('L', d); o.location = loc
    o.rotation_mode = 'QUATERNION'; o.rotation_quaternion = (Vector(aim) - Vector(loc)).to_track_quat('-Z', 'Y'); o.visible_camera = False; scn.collection.objects.link(o)

def camera(loc, aim, lens, aspect, focus, stop):
    c = bpy.data.cameras.new('C'); c.lens = lens; c.sensor_fit = 'VERTICAL'; c.sensor_height = 24; c.dof.use_dof = True; c.dof.aperture_fstop = stop; c.dof.focus_distance = (Vector(focus) - Vector(loc)).length
    o = bpy.data.objects.new('C', c); o.location = loc; o.rotation_mode = 'QUATERNION'; o.rotation_quaternion = (Vector(aim) - Vector(loc)).to_track_quat('-Z', 'Y'); scn.collection.objects.link(o); scn.camera = o
    scn.render.resolution_x, scn.render.resolution_y = int(SIZE * aspect), SIZE

def backdrop(y, energy, at):
    """A dark curtain of a wall, with a pool of light on it."""
    box((-4, y, -2), (4, y + 0.05, 4), mat('wall', (0.10, 0.10, 0.10), 0.95, bump=0.4, scale=8)); d = bpy.data.lights.new('B', 'SPOT'); d.energy = energy; d.spot_size = math.radians(60); d.spot_blend = 1.0
    o = bpy.data.objects.new('B', d); o.location = (at[0] + 0.5, y - 1.3, at[1] + 0.9); o.rotation_mode = 'QUATERNION'; o.rotation_quaternion = (Vector((at[0], y, at[1])) - o.location).to_track_quat('-Z', 'Y'); scn.collection.objects.link(o)

def trumpet():
    """Standing on its bell on a wooden stool. Its length goes up; its valves lie across it."""
    brass = mat('brass', (0.80, 0.56, 0.24), 0.13, 1.0); silver = mat('silver', (0.80, 0.80, 0.78), 0.12, 1.0); pearl = mat('pearl', (0.82, 0.80, 0.76), 0.2, coat=0.5); before = set(bpy.data.objects)
    top, low, by, ly = 0.0, 0.066, -0.017, 0.017; r = 0.0058        # the upper and lower lines of tubing, and which side the bell and the leadpipe are on
    flare = [(0.0615, 0.0), (0.0622, 0.0012), (0.0612, 0.0022)] + [(0.0060 + 0.0552 * (1 - q) ** 3.6 / (1 + 3.2 * q), 0.0022 + 0.215 * q) for q in [i / 60 for i in range(1, 61)]]
    lathe(flare, (top, by, 0), brass); lathe([(a * 0.985, b + 0.0006) for a, b in flare[2:]], (top, by, 0), brass)
    tube([(top, by, 0.21), (top, by, 0.375)] + bow((top, by, 0.375), (low, by * 0.3, 0.375), (0, 0, 1)) + [(low, by * 0.2, 0.305)], r, brass)                 # the bell's tube, its rear bow, and back to the first valve
    tube([(top, ly, 0.435), (top, ly, 0.105)] + bow((top, ly, 0.105), (low, ly * 0.6, 0.105), (0, 0, -1)) + [(low, ly * 0.4, 0.215)], r, brass)                # the leadpipe, the tuning slide, and back to the third
    for x, y, z in ((top, ly, 0.150), (low, ly * 0.55, 0.150), (top, ly, 0.118), (low, ly * 0.6, 0.118), (top, ly, 0.425), (top, by, 0.352), (low, by * 0.3, 0.352)): rod((x, y, z - 0.007), (x, y, z + 0.007), r + 0.0014, silver, 0.0006)
    lathe([(0.0046, -0.030), (0.0050, -0.012), (0.0068, 0.0), (0.0062, 0.010), (0.0078, 0.022), (0.0125, 0.032), (0.0136, 0.040), (0.0136, 0.044), (0.0122, 0.0465), (0.0098, 0.0455), (0.0085, 0.040), (0.004, 0.028)], (top, ly, 0.455), silver)      # the mouthpiece
    for i, z in enumerate((0.226, 0.2575, 0.289)):                      # the valves: casings with caps, stems and pearl finger buttons
        rod((-0.030, 0, z), (0.098, 0, z), 0.0122, brass)
        for a, b, q in ((-0.040, -0.028, 0.0142), (0.094, 0.108, 0.0142), (0.108, 0.113, 0.0075), (0.020, 0.024, 0.0136), (0.050, 0.054, 0.0136)): rod((a, 0, z), (b, 0, z), q, silver if q > 0.014 or q < 0.01 else brass, 0.001)
        up = 0.0 if i != 1 else 0.012; rod((-0.040, 0, z), (-0.062 + up, 0, z), 0.0030, silver); rod((-0.0625 + up, 0, z), (-0.066 + up, 0, z), 0.0095, silver, 0.001); rod((-0.066 + up, 0, z), (-0.0672 + up, 0, z), 0.0078, pearl, 0.0005)
    for z, s, x in ((0.289, 1, 0.030), (0.226, -1, 0.044)): tube([(x, 0.008 * s, z)] + [(x, 0.030 * s, z)] + [(x, 0.030 * s + 0.012 * s * math.sin(a), z - 0.012 * (1 - math.cos(a)) * s) for a in [math.pi / 2 * k / 8 for k in range(1, 9)]], 0.0050, brass)
    tube([(0.036, 0.013, 0.222), (0.036, 0.018, 0.120)] + bow((0.036, 0.018, 0.120), (0.058, 0.024, 0.120), (0, 0, -1)) + [(0.058, 0.022, 0.222)], 0.0050, brass)      # the third valve's slide
    tube([(0.030, -0.012, 0.293), (0.030, -0.020, 0.330)] + bow((0.030, -0.020, 0.330), (0.050, -0.020, 0.330), (0, 0, 1)) + [(0.050, -0.012, 0.293)], 0.0050, brass)
    for z in (0.176, 0.335): tube([(top, by, z), (top, 0, z + 0.004), (top, ly, z)], 0.0022, silver); rod((top, by, z), (low, by * 0.3, z), 0.0020, silver) if z > 0.3 else rod((top, ly, z), (low, ly * 0.5, z), 0.0020, silver)
    tube([(-0.006, ly, 0.205)] + bow((-0.006, ly, 0.205), (-0.006, ly, 0.180), (-1, 0, 0)), 0.0022, silver)                                                  # the finger hook
    for o in set(bpy.data.objects) - before: o.matrix_world = Matrix.Translation((0, 0, 0)) @ Matrix.Rotation(math.radians(28), 4, 'Z') @ o.matrix_world
    wood = mat('wood', (0.045, 0.024, 0.014), 0.30, coat=0.4, bump=0.15, scale=30); rod((0.02, 0, -0.03), (0.02, 0, -0.0005), 0.19, wood, 0.006); backdrop(1.6, 48, (0.10, 0.42))
    softbox((-0.75, -0.55, 0.65), (0.02, 0, 0.22), 9, 0.40, 0.9); softbox((0.85, 0.25, 0.55), (0.02, 0, 0.22), 11, 0.12, 0.8); softbox((0.1, -0.3, 1.3), (0.02, 0, 0.1), 4, 0.4, 0.4)
    camera((-0.10, -1.45, 0.40), (0.018, 0, 0.232), 58, 0.72, (0, -0.02, 0.25), 4.0)

def piano():
    """Along the keys, close, with the far ones out of focus."""
    ivory = mat('ivory', (0.74, 0.71, 0.63), 0.16, coat=0.6); ebony = mat('ebony', (0.010, 0.010, 0.011), 0.22, coat=0.5); lacquer = mat('lacquer', (0.006, 0.006, 0.007), 0.06, coat=1.0); felt = mat('felt', (0.10, 0.012, 0.012), 0.95)
    w = 0.0235
    for i in range(-26, 26):
        dip = 0.008 if i in (-3, 1) else 0.0                             # two keys held down
        box((i * w + 0.0005, 0, -0.022 - dip), ((i + 1) * w - 0.0005, 0.150, -dip), ivory, 0.0011)
        if i % 7 in (0, 1, 3, 4, 5):
            x = (i + 1) * w + {0: -0.0022, 1: 0.0022, 3: -0.0030, 4: 0.0, 5: 0.0030}[i % 7]
            vs = [(x + a, y, z) for a, y, z in ((-0.0055, 0.050, 0.0), (0.0055, 0.050, 0.0), (0.0055, 0.150, 0.0), (-0.0055, 0.150, 0.0), (-0.0044, 0.056, 0.0118), (0.0044, 0.056, 0.0118), (0.0044, 0.150, 0.0118), (-0.0044, 0.150, 0.0118))]
            me = bpy.data.meshes.new('black'); me.from_pydata(vs, [], [(3, 2, 1, 0), (4, 5, 6, 7), (0, 1, 5, 4), (1, 2, 6, 5), (2, 3, 7, 6), (3, 0, 4, 7)]); o = bpy.data.objects.new('black', me); scn.collection.objects.link(o); finish(o, ebony, 0.0014, True)
    box((-0.75, 0.148, -0.02), (0.75, 0.153, 0.004), felt); box((-0.75, 0.153, -0.02), (0.75, 0.175, 0.16), lacquer, 0.004); box((-0.75, -0.030, -0.06), (0.75, -0.002, -0.012), lacquer, 0.004); box((-0.75, -0.002, -0.06), (0.75, 0.15, -0.035), ebony)
    softbox((0.9, 0.35, 0.75), (0.0, 0.05, 0), 9, 0.7, 0.25); softbox((-0.6, -0.7, 0.8), (0.0, 0.05, 0), 3.2, 0.5, 0.5); backdrop(2.0, 14, (0.6, 0.5))
    camera((-0.30, -0.200, 0.155), (0.035, 0.078, 0.004), 40, 1.42, (-0.085, 0.045, 0.004), 2.4)

def microphone():
    """The kind with chrome ribs over a rounded head, on a stand."""
    chrome = mat('chrome', (0.78, 0.78, 0.79), 0.10, 1.0); dark = mat('cloth', (0.012, 0.012, 0.013), 0.9); before = set(bpy.data.objects)
    H, W, D = 0.082, 0.029, 0.036                                       # half its height, width and depth
    def shell(t, s): c, q = math.cos(t), math.sin(t); f = lambda v, e: math.copysign(abs(v) ** e, v); return f(c, 0.62) * s, f(q, 0.80) * s       # a rounded outline, front to back and up
    n = 72; inner = bpy.data.meshes.new('inner'); vs, fs = [], []; rows = 24
    for j in range(rows + 1):
        u = -1 + 2 * j / rows; s = (1 - abs(u) ** 3.2) ** (1 / 3.2) if abs(u) < 1 else 0.0; k_ = 0.35 + 0.65 * s
        for i in range(n): y, z = shell(2 * math.pi * i / n, 0.945 * k_); vs.append((u * W * 0.97, y * D, z * H))
    for j in range(rows):
        for i in range(n): fs.append((j * n + i, j * n + (i + 1) % n, (j + 1) * n + (i + 1) % n, (j + 1) * n + i))
    inner.from_pydata(vs, [], fs + [tuple(range(n)), tuple(range(rows * n, (rows + 1) * n))]); o = bpy.data.objects.new('inner', inner); scn.collection.objects.link(o); finish(o, dark, 0, True)
    for j in range(-3, 4):                                              # the upright ribs, over the front, top and back
        u = j / 3.45; s = (1 - abs(u) ** 3.2) ** (1 / 3.2); k_ = 0.35 + 0.65 * s; tube([(u * W, shell(2 * math.pi * i / 96, k_)[0] * D, shell(2 * math.pi * i / 96, k_)[1] * H) for i in range(97)], 0.0030 if j else 0.0042, chrome)
    def band(z0, z1, grow):                                             # a solid band around it
        vs, fs = [], []; m = 96
        for z in (z0, z0 + 0.002, z1 - 0.002, z1):
            g = grow - (0.0012 if z in (z0, z1) else 0); v = max(0.0, 1 - abs(z / H) ** 2.5) ** 0.248
            for i in range(m): a = 2 * math.pi * i / m; f = lambda q, e: math.copysign(abs(q) ** e, q); vs.append((f(math.cos(a), 0.60) * (W + g), f(math.sin(a), 0.60) * (D * v + g), z))
        for q in range(3):
            for i in range(m): fs.append((q * m + i, q * m + (i + 1) % m, (q + 1) * m + (i + 1) % m, (q + 1) * m + i))
        me = bpy.data.meshes.new('band'); me.from_pydata(vs, [], fs + [tuple(range(m)), tuple(range(3 * m, 4 * m))]); o = bpy.data.objects.new('band', me); scn.collection.objects.link(o); finish(o, chrome, 0, True)
    band(-0.012, 0.000, 0.0042); band(0.004, 0.009, 0.0036); band(-0.021, -0.016, 0.0036)
    box((-0.010, -D - 0.0075, -0.0105), (0.010, -D - 0.002, -0.0015), chrome, 0.001)
    rod((0, 0.004, -H * 1.02), (0, 0.004, -H - 0.020), 0.0130, chrome, 0.002); rod((-0.018, 0.004, -H - 0.026), (0.018, 0.004, -H - 0.026), 0.0100, chrome, 0.002); rod((0.018, 0.004, -H - 0.026), (0.026, 0.004, -H - 0.026), 0.0065, chrome, 0.002)
    for o in set(bpy.data.objects) - before: o.matrix_world = Matrix.Rotation(math.radians(-20), 4, 'Z') @ Matrix.Rotation(math.radians(-10), 4, 'X') @ o.matrix_world
    rod((0, 0.02, -H - 0.030), (0, 0.02, -H - 0.055), 0.0125, chrome, 0.002); rod((0, 0.02, -H - 0.05), (0, 0.02, -0.6), 0.0080, chrome)
    backdrop(1.3, 26, (0.10, 0.05)); softbox((-0.5, -0.45, 0.35), (0, 0, 0), 3.6, 0.28, 0.7); softbox((0.55, 0.10, 0.25), (0, 0, 0), 4.5, 0.10, 0.6); softbox((0, -0.1, 0.8), (0, 0, 0), 1.6, 0.35, 0.35)
    camera((0.02, -0.80, -0.03), (0.006, 0, -0.024), 62, 0.72, (0, -0.035, 0), 5.6)

{'trumpet': trumpet, 'piano': piano, 'microphone': microphone}[PHOTO]()
scn.render.filepath = os.path.abspath(args['out'])
bpy.ops.render.render(write_still=True)
