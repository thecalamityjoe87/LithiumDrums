# The drum machine stage: a drum machine on a desk in a home synth studio, for
# kits of synthesized sounds. Everything is built here from simple objects and
# procedural materials; nothing comes from anywhere else.
#
#   blender -b -P assets/blender-machine.py -- out=<file.png> [scale=0.5] [samples=64] [crop=x0,y0,x1,y1]
#           [lit=1] [keys=<file.json>]
#
# modules=<folder> renders the slot cards' pictures instead (see below).
# lit=1 lights every key and its lamp, for the picture of a key being played;
# without it they're all dark. keys= writes each key's outline in the picture,
# as shares of its width and height from the top left. scripts/make-machine.py
# cuts the app's pictures out of the two.
#
# One unit is 10 cm. The machine is modeled lying flat, its front edge at y = 0
# and its panel at z = 0, then tilted towards the camera on its stand.
import bpy, bmesh, json, math, os, random, sys
from bpy_extras.object_utils import world_to_camera_view
from mathutils import Euler, Matrix, Vector

args = dict(a.split('=', 1) for a in sys.argv if '=' in a)
OUT = args.get('out', '')
SCALE = float(args.get('scale', '0.5'))
SAMPLES = int(args.get('samples', '64'))
LIT = args.get('lit', '0') == '1'
HERE = os.path.dirname(os.path.abspath(__file__))
rnd = random.Random(8)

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
scn.view_settings.exposure = float(args.get('exposure', '0'))
world = bpy.data.worlds.new('W'); scn.world = world; world.use_nodes = True
world.node_tree.nodes['Background'].inputs['Color'].default_value = (0.35, 0.42, 0.6, 1)
world.node_tree.nodes['Background'].inputs['Strength'].default_value = 0.035

# ---------- materials ----------
def mat(name, color, rough=0.5, metal=0.0, coat=0.0, glow=0.0, color2=None, scale=5.0, stretch=(1, 1, 1), bump=0.0):
    m = bpy.data.materials.new(name); m.use_nodes = True
    nt = m.node_tree; p = nt.nodes['Principled BSDF']
    p.inputs['Base Color'].default_value = (*color, 1)
    p.inputs['Roughness'].default_value = rough
    p.inputs['Metallic'].default_value = metal
    p.inputs['Coat Weight'].default_value = coat
    if glow:
        p.inputs['Emission Color'].default_value = (*color, 1)
        p.inputs['Emission Strength'].default_value = glow
    if color2 or bump:
        tc = nt.nodes.new('ShaderNodeTexCoord'); mp = nt.nodes.new('ShaderNodeMapping')
        mp.inputs['Scale'].default_value = stretch
        n = nt.nodes.new('ShaderNodeTexNoise'); n.inputs['Scale'].default_value = scale; n.inputs['Detail'].default_value = 7
        nt.links.new(tc.outputs['Object'], mp.inputs[0]); nt.links.new(mp.outputs[0], n.inputs['Vector'])
        if color2:
            r = nt.nodes.new('ShaderNodeValToRGB')
            r.color_ramp.elements[0].position, r.color_ramp.elements[1].position = 0.32, 0.68
            r.color_ramp.elements[0].color = (*color, 1); r.color_ramp.elements[1].color = (*color2, 1)
            nt.links.new(n.outputs['Fac'], r.inputs[0]); nt.links.new(r.outputs[0], p.inputs['Base Color'])
        if bump:
            b = nt.nodes.new('ShaderNodeBump'); b.inputs['Strength'].default_value = bump; b.inputs['Distance'].default_value = 0.02
            nt.links.new(n.outputs['Fac'], b.inputs['Height']); nt.links.new(b.outputs[0], p.inputs['Normal'])
    return m

M = {
    'case': mat('case', (0.017, 0.017, 0.018), 0.55, bump=0.12, scale=60),
    'panel': mat('panel', (0.024, 0.024, 0.025), 0.46, bump=0.05, scale=90),
    'black': mat('black', (0.012, 0.012, 0.013), 0.5),
    'knob': mat('knob', (0.03, 0.03, 0.032), 0.38),
    'steel': mat('steel', (0.55, 0.55, 0.56), 0.28, 1.0),
    'cream': mat('cream', (0.78, 0.74, 0.63), 0.5),
    'print': mat('print', (0.80, 0.77, 0.68), 0.7),
    'printOrange': mat('printOrange', (0.86, 0.22, 0.03), 0.7),
    'red': mat('red', (0.55, 0.022, 0.014), 0.36, coat=0.15),
    'orange': mat('orange', (0.80, 0.17, 0.012), 0.36, coat=0.15),
    'yellow': mat('yellow', (0.85, 0.52, 0.035), 0.36, coat=0.15),
    'white': mat('white', (0.76, 0.73, 0.65), 0.36, coat=0.15),
    'ledOff': mat('ledOff', (0.16, 0.008, 0.006), 0.25, coat=0.5),
    'ledRed': mat('ledRed', (1.0, 0.05, 0.02), 0.3, glow=7),
    'ledGreen': mat('ledGreen', (0.1, 1.0, 0.2), 0.3, glow=4),
    'ledAmber': mat('ledAmber', (1.0, 0.36, 0.03), 0.3, glow=5),
    'gray': mat('gray', (0.10, 0.105, 0.11), 0.5),
    'silver': mat('silver', (0.33, 0.33, 0.33), 0.4, 0.7),
    'cone': mat('cone', (0.022, 0.022, 0.024), 0.8),
    'ivory': mat('ivory', (0.72, 0.69, 0.60), 0.3, coat=0.3),
    'carpet': mat('carpet', (0.05, 0.022, 0.016), 0.95, color2=(0.08, 0.036, 0.024), scale=30),
    'shade': mat('shade', (0.02, 0.055, 0.04), 0.35, coat=0.4),
    'bulb': mat('bulb', (1.0, 0.62, 0.28), 0.5, glow=30),
}

def wood(name, dark, light, grain='z', size=1.0, rough=0.42, coat=0.15, vary=0.35):
    """Plain-sawn, varnished wood. The grain is the contour lines of a smooth
    noise stretched along the board, which gives the long arches of a real one,
    with fine pores over it. Every object gets its own piece of the tree: a
    different part of the noise, and a slightly lighter or darker tone."""
    m = bpy.data.materials.new(name); m.use_nodes = True
    nt = m.node_tree; p = nt.nodes['Principled BSDF']; link = nt.links.new
    def node(kind, **inputs):
        n = nt.nodes.new('ShaderNode' + kind)
        for k, v in inputs.items(): n.inputs[k].default_value = v
        return n
    def math_(op, a, b):
        n = nt.nodes.new('ShaderNodeMath'); n.operation = op
        for i, v in enumerate((a, b)):
            if isinstance(v, (int, float)): n.inputs[i].default_value = v
            else: link(v, n.inputs[i])
        return n.outputs[0]
    def stretched(across, along):
        mp = node('Mapping'); a, l = across / size, along / size
        mp.inputs['Scale'].default_value = {'x': (l, a, a), 'z': (a, a, l)}[grain]
        link(tc.outputs['Object'], mp.inputs[0]); return mp.outputs[0]
    tc = node('TexCoord'); info = node('ObjectInfo')
    own = math_('MULTIPLY', info.outputs['Random'], 137.0)
    def noise(vector, detail, distortion=0.0):
        n = node('TexNoise', Scale=1.0, Detail=detail, Distortion=distortion); n.noise_dimensions = '4D'
        link(vector, n.inputs['Vector']); link(own, n.inputs['W']); return n.outputs['Fac']
    rings = math_('FRACT', math_('MULTIPLY', noise(stretched(0.75, 0.055), 1.5, 0.15), 15.0), 0)
    ramp = node('ValToRGB'); e = ramp.color_ramp.elements                 # pale early wood, darkening to a thin line of late wood
    e[0].position, e[0].color = 0.0, (*light, 1); e[1].position, e[1].color = 0.86, (*dark, 1)
    mid = ramp.color_ramp.elements.new(0.5); mid.color = (*[l * 0.72 + d * 0.28 for d, l in zip(dark, light)], 1)
    end = ramp.color_ramp.elements.new(1.0); end.color = (*light, 1)
    link(rings, ramp.inputs[0])
    pores = math_('GREATER_THAN', noise(stretched(38, 0.9), 2.0), 0.61)
    streaks = noise(stretched(5, 0.12), 3.0)
    tone = math_('ADD', math_('MULTIPLY', info.outputs['Random'], vary), 1.0 - vary * 0.6)
    tone = math_('MULTIPLY', tone, math_('ADD', math_('MULTIPLY', streaks, 0.7), 0.65))
    tone = math_('MULTIPLY', tone, math_('SUBTRACT', 1.0, math_('MULTIPLY', pores, 0.35)))
    hsv = node('HueSaturation'); link(ramp.outputs[0], hsv.inputs['Color']); link(tone, hsv.inputs['Value'])
    link(hsv.outputs[0], p.inputs['Base Color'])
    link(math_('ADD', math_('MULTIPLY', streaks, 0.25), rough - 0.1), p.inputs['Roughness'])
    p.inputs['Coat Weight'].default_value = coat; p.inputs['Coat Roughness'].default_value = 0.25
    b = node('Bump', Strength=0.25, Distance=0.006); link(math_('SUBTRACT', math_('MULTIPLY', rings, -0.4), pores), b.inputs['Height'])
    link(b.outputs[0], p.inputs['Normal'])
    M[name] = m

wood('paneling', (0.012, 0.013, 0.015), (0.050, 0.052, 0.056), 'x', size=1.2, rough=0.5, coat=0.1, vary=0.3)    # stained near black
wood('desk', (0.21, 0.125, 0.062), (0.36, 0.23, 0.125), 'x', size=0.9, rough=0.45, coat=0.1, vary=0.1)
wood('furniture', (0.21, 0.125, 0.062), (0.36, 0.23, 0.125), size=0.8, vary=0.15)

def grained(name, color, rough, grain, depth):
    """Molded plastic: a pebbled grain pressed into it, and a sheen that isn't
    quite even, as where hands have been."""
    m = M[name] = mat(name, color, rough); nt = m.node_tree; p = nt.nodes['Principled BSDF']; link = nt.links.new
    tc = nt.nodes.new('ShaderNodeTexCoord')
    v = nt.nodes.new('ShaderNodeTexVoronoi'); v.feature = 'SMOOTH_F1'; v.inputs['Scale'].default_value = grain
    n = nt.nodes.new('ShaderNodeTexNoise'); n.inputs['Scale'].default_value = grain * 0.6; n.inputs['Detail'].default_value = 5
    s = nt.nodes.new('ShaderNodeTexNoise'); s.inputs['Scale'].default_value = 2.3; s.inputs['Detail'].default_value = 6
    for q in (v, n, s): link(tc.outputs['Object'], q.inputs['Vector'])
    h = nt.nodes.new('ShaderNodeMath'); h.operation = 'ADD'; link(v.outputs['Distance'], h.inputs[0]); link(n.outputs['Fac'], h.inputs[1])
    b = nt.nodes.new('ShaderNodeBump'); b.inputs['Strength'].default_value = depth; b.inputs['Distance'].default_value = 0.006
    link(h.outputs[0], b.inputs['Height']); link(b.outputs[0], p.inputs['Normal'])
    r = nt.nodes.new('ShaderNodeMapRange'); r.inputs['From Min'].default_value, r.inputs['From Max'].default_value = 0.3, 0.7
    r.inputs['To Min'].default_value, r.inputs['To Max'].default_value = rough - 0.09, rough + 0.09
    link(s.outputs['Fac'], r.inputs[0]); link(r.outputs[0], p.inputs['Roughness'])

grained('shell', (0.040, 0.041, 0.044), 0.50, 105, 0.42)
grained('guide', (0.022, 0.022, 0.024), 0.42, 130, 0.12)

def woven(name, dark, light, pitch):
    """Woven fiber under resin: threads going over and under each other, the
    two directions catching the light differently."""
    m = M[name] = mat(name, light, 0.38, 0.2, coat=0.25); nt = m.node_tree; p = nt.nodes['Principled BSDF']; link = nt.links.new
    def op(kind, a, b=0.0):
        n = nt.nodes.new('ShaderNodeMath'); n.operation = kind
        for i, v in enumerate((a, b)):
            if isinstance(v, (int, float)): n.inputs[i].default_value = v
            else: link(v, n.inputs[i])
        return n.outputs[0]
    tc = nt.nodes.new('ShaderNodeTexCoord'); x = nt.nodes.new('ShaderNodeSeparateXYZ'); link(tc.outputs['Object'], x.inputs[0])
    u, v = (op('DIVIDE', x.outputs[a], pitch) for a in ('X', 'Z'))
    over = op('FLOORED_MODULO', op('ADD', op('FLOOR', u), op('FLOOR', v)), 2.0)
    def thread(c): return op('SINE', op('MULTIPLY', op('FRACT', c), math.pi))      # round across its width
    height = op('ADD', op('MULTIPLY', over, thread(u)), op('MULTIPLY', op('SUBTRACT', 1.0, over), thread(v)))
    tone = op('MULTIPLY', op('ADD', op('MULTIPLY', over, 0.35), 0.65), op('ADD', op('MULTIPLY', height, 0.6), 0.4))
    c = nt.nodes.new('ShaderNodeValToRGB'); c.color_ramp.elements[0].color = (*dark, 1); c.color_ramp.elements[1].color = (*light, 1)
    link(tone, c.inputs[0]); link(c.outputs[0], p.inputs['Base Color'])
    b = nt.nodes.new('ShaderNodeBump'); b.inputs['Strength'].default_value = 0.35; b.inputs['Distance'].default_value = 0.005
    link(height, b.inputs['Height']); link(b.outputs[0], p.inputs['Normal'])

woven('weave', (0.075, 0.077, 0.082), (0.23, 0.235, 0.245), 0.025)
M['cap'] = mat('cap', (0.085, 0.087, 0.092), 0.36, 0.2, bump=0.08, scale=60)
M['surround'] = mat('surround', (0.016, 0.016, 0.017), 0.42)                       # butyl rubber, with a soft sheen
M['silk'] = mat('silk', (0.02, 0.02, 0.022), 0.45, bump=0.2, scale=120)
M['ledWhite'] = mat('ledWhite', (0.75, 0.88, 1.0), 0.3, glow=3)
M['hole'] = mat('hole', (0.002, 0.002, 0.002), 1.0)

if LIT:                                                  # translucent keys with a lamp under them
    for k, strength in (('red', 2.6), ('orange', 1.5), ('yellow', 1.1), ('white', 0.9)):
        q = M[k].node_tree.nodes['Principled BSDF']
        q.inputs['Emission Color'].default_value = q.inputs['Base Color'].default_value
        q.inputs['Emission Strength'].default_value = strength

# ---------- building blocks ----------
parent = None       # what new objects hang from (the tilted machine, a rack...)

def place(o, material):
    o.data.materials.append(M[material])
    if parent: o.parent = parent
    return o

def add(name, build, location, rotation=(0, 0, 0)):
    """A new object from a mesh, made the active one. Made directly rather than
    with bpy.ops, which update the whole scene for every object added."""
    me = bpy.data.meshes.new(name); b = bmesh.new(); build(b); b.to_mesh(me); b.free()
    o = bpy.data.objects.new(name, me); scn.collection.objects.link(o); o.location = location; o.rotation_euler = rotation
    bpy.context.view_layer.objects.active = o
    return o

def empty(location):
    o = bpy.data.objects.new('Empty', None); scn.collection.objects.link(o); o.location = location
    return o

def box(x, y, z, w, d, h, material, bevel=0.0, segments=3):
    """A box by its center and size."""
    o = add('Cube', lambda b: bmesh.ops.create_cube(b, size=1, matrix=Matrix.Diagonal((w, d, h, 1))), (x, y, z))
    if bevel:
        b = o.modifiers.new('b', 'BEVEL'); b.width = bevel; b.segments = segments
        for f in o.data.polygons: f.use_smooth = True
        o.modifiers.new('n', 'WEIGHTED_NORMAL')
    return place(o, material)

def cyl(x, y, z, r, h, material, rot=(0, 0, 0), r2=None, verts=48, bevel=0.0):
    o = add('Cone', lambda b: bmesh.ops.create_cone(b, cap_ends=True, segments=verts, radius1=r, radius2=r if r2 is None else r2, depth=h), (x, y, z), rot)
    if bevel:
        b = o.modifiers.new('b', 'BEVEL'); b.width = bevel; b.segments = 3
    for f in o.data.polygons: f.use_smooth = len(f.vertices) == 4
    return place(o, material)

FONTS = {n: bpy.data.fonts.load(os.path.join(HERE, 'fonts', f)) for n, f in
         (('bold', 'BarlowCondensed-Bold.ttf'), ('semi', 'BarlowCondensed-SemiBold.ttf'))}

def text(s, x, y, size, material='print', font='semi', align='CENTER', z=0.003, spacing=1.0):
    c = bpy.data.curves.new('t', 'FONT'); c.body = s; c.size = size; c.font = FONTS[font]
    c.align_x = align; c.align_y = 'CENTER'; c.space_character = spacing
    o = bpy.data.objects.new('t', c); scn.collection.objects.link(o); o.location = (x, y, z)
    return place(o, material)

def tube(points, r, material):
    c = bpy.data.curves.new('c', 'CURVE'); c.dimensions = '3D'; c.bevel_depth = r; c.bevel_resolution = 4; c.use_fill_caps = True
    s = c.splines.new('NURBS'); s.points.add(len(points) - 1); s.use_endpoint_u = True; s.order_u = 4
    for p, q in zip(s.points, points): p.co = (*q, 1)
    o = bpy.data.objects.new('c', c); scn.collection.objects.link(o)
    return place(o, material)

def knob(x, y, r, turn, cap=None, ticks=True):
    """A knob with a skirt, a ribbed grip and a pointer, turned from -1 to 1 (150 degrees either way)."""
    cyl(x, y, 0.02, r * 1.18, 0.04, 'black', bevel=0.008)
    cyl(x, y, 0.04 + r * 0.6, r, r * 1.2, 'knob', r2=r * 0.88, bevel=r * 0.07)
    top = 0.04 + r * 1.2
    if cap: cyl(x, y, top + 0.004, r * 0.72, 0.014, cap, bevel=0.004)
    a = math.radians(90 - 150 * turn)
    p = box(x + math.cos(a) * r * 0.5, y + math.sin(a) * r * 0.5, top + 0.013, r * 0.86, r * 0.15, 0.012, 'print')
    p.rotation_euler = (0, 0, a)
    if ticks:
        for i in range(11):
            t = math.radians(90 - 150 * (i / 5 - 1))
            m = box(x + math.cos(t) * r * 1.52, y + math.sin(t) * r * 1.52, 0.002, r * 0.24, 0.011, 0.003, 'print')
            m.rotation_euler = (0, 0, t)

# ---------- the slot cards' pictures ----------
# modules=<folder> renders these instead of the stage: each piece alone, as a
# small module cut from the machine: its key or keys, lamps and knobs.
# only=<name,name> renders just those.
MODULES = {'kick': [('KICK', 'red')], 'kick2': [('PUNCH', 'red')], 'snare': [('SNARE', 'red')], 'snare2': [('SNARE 2', 'red')],
           'clap': [('CLAP', 'orange')], 'tom1': [('TOM 1', 'orange')], 'tom2': [('TOM 2', 'orange')], 'tom3': [('TOM 3', 'orange')],
           'floor': [('FLOOR 1', 'yellow')], 'floor2': [('FLOOR 2', 'yellow')], 'hihat': [('CLOSED', 'yellow'), ('OPEN', 'yellow')],
           'crash': [('CYM 1', 'white')], 'ride': [('CYM 2', 'white')], 'shaker': [('SHAKER', 'white')], 'claves': [('CLAVES', 'white')], 'kick3': [('LONG', 'red')], 'snare3': [('CRISP', 'red')]}

if 'modules' in args:
    scn.render.film_transparent = True
    scn.render.image_settings.color_mode = 'RGBA'
    scn.render.resolution_x, scn.render.resolution_y = int(1120 * SCALE), int(960 * SCALE)
    world.node_tree.nodes['Background'].inputs['Color'].default_value = (0.8, 0.85, 1.0, 1)
    world.node_tree.nodes['Background'].inputs['Strength'].default_value = 0.35
    for loc, size, power in (((-2.5, -1.5, 4.0), 1.6, 150), ((3.0, 1.5, 3.0), 1.2, 70), ((0, 3.5, 2.0), 1.5, 60)):
        l = bpy.data.lights.new('a', 'AREA'); l.size = size; l.energy = power; l.color = (1.0, 0.94, 0.86)
        o = bpy.data.objects.new('a', l); scn.collection.objects.link(o); o.location = loc
        o.rotation_euler = (Vector((0, 0.6, 0)) - Vector(loc)).to_track_quat('-Z', 'Y').to_euler()
    cam = bpy.data.cameras.new('cam'); co = bpy.data.objects.new('cam', cam); scn.collection.objects.link(co); scn.camera = co
    co.location = (-0.9, -3.0, 4.7); cam.angle = math.radians(20)
    co.rotation_euler = (Vector((0, 0.72, -0.05)) - co.location).to_track_quat('-Z', 'Y').to_euler()
    fixed = set(scn.collection.all_objects)
    for name, columns in MODULES.items():
        if name not in args.get('only', name).split(','): continue
        box(0, 0.75, -0.10, 0.98, 1.54, 0.18, 'case', 0.05, 4)
        box(0, 0.75, -0.006, 0.89, 1.45, 0.014, 'panel', 0.006)
        n = len(columns)
        for i, (label, color) in enumerate(columns):          # laid out like a column of the machine: key, lamp, name, knobs
            x = (i - (n - 1) / 2) * 0.42
            box(x, 0.45, 0.012, 0.40, 0.74, 0.02, 'black', 0.014)
            box(x, 0.45, 0.095, 0.35, 0.67, 0.17, color, 0.04, 5)
            cyl(x, 0.92, 0.018, 0.032, 0.04, 'ledRed', bevel=0.01)
            text(label, x, 1.08, 0.165 if n == 1 else 0.115, font='bold')
        for x, turn, cap in ((-0.22, -0.3, 'orange'), (0.22, 0.35, 'white')): knob(x, 1.31, 0.085, turn, cap)
        scn.render.filepath = os.path.join(args['modules'], name + '.png')
        bpy.ops.render.render(write_still=True)
        for o in list(scn.collection.all_objects):
            if o not in fixed: bpy.data.objects.remove(o, do_unlink=True)
    sys.stdout.flush(); os._exit(0)

# ---------- the machine ----------
W, D, TILT = 5.4, 3.2, 31
DESK = 7.3
machine = parent = empty((0, -1.5, DESK + 0.62))

box(0, D / 2, -0.33, W, D, 0.62, 'case', 0.07, 4)
box(0, D / 2, -0.008, W - 0.16, D - 0.16, 0.016, 'panel', 0.008)
for sx in (-1, 1):
    for yy in (0.17, D - 0.17):
        cyl(sx * (W / 2 - 0.17), yy, 0.012, 0.045, 0.022, 'steel', bevel=0.008)
        box(sx * (W / 2 - 0.17), yy, 0.024, 0.062, 0.012, 0.004, 'black').rotation_euler = (0, 0, rnd.uniform(0, 3))

SOUNDS = [('KICK', 'red'), ('PUNCH', 'red'), ('SNARE', 'red'), ('SNARE 2', 'red'),
          ('CLAP', 'orange'), ('TOM 1', 'orange'), ('TOM 2', 'orange'), ('TOM 3', 'orange'),
          ('FLOOR 1', 'yellow'), ('FLOOR 2', 'yellow'), ('CLOSED', 'yellow'), ('OPEN', 'yellow'),
          ('CYM 1', 'white'), ('CYM 2', 'white'), ('SHAKER', 'white'), ('CLAVES', 'white')]
PITCH = 0.305
keys = []
def column(i): return (i - 7.5) * PITCH + 0.0

for i, (name, color) in enumerate(SOUNDS):
    x = column(i)
    box(x, 0.50, 0.012, 0.272, 0.52, 0.02, 'black', 0.012)                 # the key's well
    box(x, 0.50, 0.085, 0.236, 0.47, 0.15, color, 0.03, 4)                 # the key
    keys.append(bpy.context.object)
    box(x, 0.86, 0.004, 0.05, 0.05, 0.012, 'black')
    cyl(x, 0.86, 0.018, 0.027, 0.036, 'ledRed' if LIT else 'ledOff', bevel=0.01)
    text(name, x, 1.02, 0.098)
    text(str(i + 1), x, 0.155, 0.085, 'printOrange')
    knob(x, 1.45, 0.078, rnd.uniform(-0.1, 0.55), 'white')
    knob(x, 1.89, 0.078, rnd.uniform(-0.6, 0.6), 'orange')

wide = 16 * PITCH
box(0, 1.15, 0.002, wide, 0.014, 0.003, 'printOrange')
box(0, 2.14, 0.002, wide, 0.014, 0.003, 'printOrange')
for i in (4, 8, 12): box(column(i) - PITCH / 2, 1.645, 0.002, 0.009, 0.94, 0.003, 'printOrange')
for y, s in ((1.45, 'LEVEL'), (1.89, 'TONE')):
    t = text(s, -wide / 2 - 0.05, y, 0.075, 'printOrange'); t.rotation_euler = (0, 0, math.pi / 2)

# The top strip: tempo, the pattern switches, the name and the volume.
knob(-2.12, 2.60, 0.19, 0.1, 'steel'); text('TEMPO', -2.12, 2.245, 0.085)
for i, s in enumerate(('INTRO', 'FILL', 'SWING')):
    x = -1.45 + i * 0.36
    knob(x, 2.66, 0.085, (-0.4, 0.3, -0.1)[i])
    text(s, x, 2.44, 0.075)
box(-0.24, 2.62, 0.05, 0.34, 0.20, 0.09, 'cream', 0.02); text('START', -0.24, 2.44, 0.085)
box(0.17, 2.62, 0.05, 0.34, 0.20, 0.09, 'gray', 0.02); text('STOP', 0.17, 2.44, 0.085)
text('LITHIUM', 1.17, 2.68, 0.36, 'print', 'bold', spacing=1.08)
text('DRUM MACHINE', 1.17, 2.44, 0.105, 'printOrange', spacing=1.5)
knob(2.22, 2.60, 0.15, 0.25, 'steel'); text('VOLUME', 2.22, 2.31, 0.075)

machine.rotation_euler = (math.radians(TILT), 0, 0)
parent = None

# Its stand: two wooden wedges under the ends of the case.
rise = math.sin(math.radians(TILT)); run = math.cos(math.radians(TILT))
for sx in (-1, 1):
    x0, x1 = sx * (W / 2 - 0.9) - 0.09, sx * (W / 2 - 0.9) + 0.09
    y0, y1 = -1.05, -1.5 + D * run * 0.98
    h = lambda y: DESK + 0.62 + (y + 1.5) * math.tan(math.radians(TILT)) - 0.64 / run
    v = [(x, y, z) for x in (x0, x1) for y, z in ((y0, DESK), (y1, DESK), (y1, h(y1)), (y0, max(DESK + 0.02, h(y0))))]
    me = bpy.data.meshes.new('wedge'); me.from_pydata(v, [], [(0, 1, 2, 3), (7, 6, 5, 4), (0, 4, 5, 1), (1, 5, 6, 2), (2, 6, 7, 3), (3, 7, 4, 0)])
    o = bpy.data.objects.new('wedge', me); scn.collection.objects.link(o); place(o, 'furniture')

# ---------- the desk ----------
box(0, 0.6, DESK - 0.15, 19, 6.6, 0.3, 'desk', 0.05)
tube([(1.6, 1.3, 9.0), (1.7, 2.0, 8.9), (2.0, 2.5, 7.5), (3.2, 3.1, 7.36), (4.6, 3.9, 7.36), (5.0, 4.4, 5)], 0.035, 'black')
tube([(1.3, 1.3, 9.0), (1.3, 2.1, 8.8), (1.6, 2.7, 7.5), (2.6, 3.4, 7.36), (4.2, 4.0, 7.36), (4.6, 4.6, 5)], 0.03, 'black')

def lathe(x, z, y, profile, material, steps=96, wide=None):
    """A round part facing the camera (-y): its profile as (radius, how far it stands out).
    wide = how much each ring of the profile is stretched sideways."""
    n = len(profile); v = []; f = []
    for i in range(steps):
        a = 2 * math.pi * i / steps
        v += [(x + math.cos(a) * r * (wide[k] if wide else 1), y - out, z + math.sin(a) * r) for k, (r, out) in enumerate(profile)]
    for i in range(steps):
        j = (i + 1) % steps
        f += [(i * n + k, i * n + k + 1, j * n + k + 1, j * n + k) for k in range(n - 1)]
    me = bpy.data.meshes.new('lathe'); me.from_pydata(v, [], f)
    o = bpy.data.objects.new('lathe', me); scn.collection.objects.link(o)
    for q in me.polygons: q.use_smooth = True
    return place(o, material)

def arc(r0, r1, height, base, steps=12):
    """A half-roll from radius r0 to r1."""
    c, w = (r0 + r1) / 2, (r1 - r0) / 2
    return [(c - math.cos(math.pi * i / steps) * w, base + math.sin(math.pi * i / steps) * height) for i in range(steps + 1)]

def monitor(x, y, turn):
    """A modern two-way studio monitor: a molded cabinet with round edges and no
    visible screws, a wide waveguide around the tweeter, a woven cone with its
    dust cap, and a slot port with a light bar under it."""
    global parent
    parent = e = empty((x, y, DESK))
    w, d, h, foot = 1.75, 1.6, 2.9, 0.05
    box(0, 0, foot / 2, w - 0.4, d - 0.4, foot, 'surround')
    box(0, 0, foot + h / 2, w, d, h, 'shell', 0.15, 8); shell = bpy.context.object
    front = -d / 2; wz, tz, WIDE = 1.27, 2.36, 1.42
    def cut(o):
        c = shell.modifiers.new('hole', 'BOOLEAN'); c.operation = 'DIFFERENCE'; c.object = o; c.solver = 'EXACT'
        shell.modifiers.move(len(shell.modifiers) - 1, 1); o.hide_render = True
    cyl(0, front, wz, 0.655, 0.6, 'guide', (math.pi / 2, 0, 0), verts=128); cut(bpy.context.object)
    cyl(0, front, tz, 0.40, 0.5, 'guide', (math.pi / 2, 0, 0), verts=128); o = bpy.context.object
    o.scale = (WIDE, 1, 1); cut(o)
    box(0, front, 0.36, 1.02, 0.7, 0.13, 'guide', 0.06, 6); cut(bpy.context.object)
    box(0, front + 0.33, 0.36, 1.1, 0.02, 0.2, 'hole')
    c = shell.modifiers.new('edges', 'EDGE_SPLIT'); c.split_angle = math.radians(25)       # keeps the front flat up to its holes
    shell.modifiers.move(len(shell.modifiers) - 1, len(shell.modifiers) - 2)

    # The woofer, from the outside in: a slim metal ring, half-roll surround, cone, dust cap.
    lathe(0, wz, front, [(0.657, -0.05), (0.657, 0.006), (0.648, 0.012), (0.636, 0.006), (0.63, -0.02)], 'silver')
    lathe(0, wz, front, [(0.632, -0.012)] + arc(0.515, 0.625, 0.062, -0.018)[::-1] + [(0.505, -0.022)], 'surround')
    lathe(0, wz, front, [(0.51 - i / 24 * 0.33, -0.02 - 0.19 * (i / 24) ** 0.75) for i in range(25)], 'weave')
    lathe(0, wz, front, [(0.20 * math.cos(i * math.pi / 24), -0.205 + 0.10 * math.sin(i * math.pi / 24)) for i in range(13)], 'cap')

    # The tweeter's waveguide, an ellipse at its mouth and round at the silk dome.
    rings = [(0.402, 0.0)] + [(0.395 - 0.265 * i / 20, -0.15 * math.sin(i / 20 * math.pi / 2) ** 1.3) for i in range(21)]
    lathe(0, tz, front, rings, 'guide', 128, [WIDE] + [1 + (WIDE - 1) * (1 - i / 20) for i in range(21)])
    lathe(0, tz, front, arc(0.10, 0.132, 0.014, -0.15)[::-1], 'surround')
    lathe(0, tz, front, [(0.102 * math.cos(i * math.pi / 20), -0.15 + 0.06 * math.sin(i * math.pi / 20)) for i in range(11)], 'silk')

    box(0, front - 0.001, 0.205, 0.30, 0.012, 0.018, 'ledWhite', 0.004)
    e.rotation_euler = (0, 0, turn); parent = None

monitor(-4.55, 2.5, math.radians(14))
monitor(4.55, 2.5, math.radians(-14))

# ---------- the room behind ----------
WALL = 14.0
PANEL_W, PANEL_H = 3.2, 1.3                              # laid like subway tile: all one size, each row shifted by half
for row in range(19):
    for i in range(-7, 8):
        box((i + (row % 2) / 2) * PANEL_W + 0.6, WALL, (row + 0.5) * PANEL_H, PANEL_W - 0.06, 0.2, PANEL_H - 0.06, 'paneling', 0.02)
for i in range(29): rnd.random()                         # keeps everything placed after the wall where it was
box(0, WALL + 0.2, 11, 44, 0.1, 24, 'black')
box(0, 4, -0.1, 46, 40, 0.2, 'carpet')

def keyboard(x, y, z, w, case, octaves, tilt):
    """A synthesizer: a case with wooden ends, a slanted panel of knobs and a keyboard."""
    global parent
    parent = e = empty((x, y, z))
    box(0, 0.4, 0, w, 3.0, 0.7, case, 0.05)
    for s in (-1, 1): box(s * (w / 2 + 0.06), 0.4, 0.06, 0.14, 3.1, 0.95, 'furniture', 0.04)
    n = octaves * 7; k = (w - 1.3) / n
    for i in range(n):
        box(-w / 2 + 1.1 + (i + 0.5) * k, -0.45, 0.42, k * 0.93, 1.35, 0.16, 'ivory', 0.015)
        if i % 7 not in (2, 6): box(-w / 2 + 1.1 + (i + 1) * k, -0.2, 0.55, k * 0.5, 0.85, 0.16, 'black', 0.015)
    for i in range(int(w / 0.42) - 1):
        for yy in (0.75, 1.25):
            if rnd.random() < 0.82: cyl(-w / 2 + 0.42 + i * 0.42, yy, 0.45, 0.09, 0.2, 'knob' if case != 'black' else 'silver')
    for i in range(4): cyl(w / 2 - 0.4 - i * 0.25, 1.62, 0.37, 0.03, 0.05, rnd.choice(('ledRed', 'ledRed', 'ledAmber')))
    e.rotation_euler = (math.radians(tilt), 0, 0); parent = None

keyboard(-7.0, 9.2, 8.7, 9.0, 'silver', 5, 8)
keyboard(-7.0, 10.0, 11.3, 8.0, 'black', 4, 16)
for x in (-10.4, -3.7):                                  # the stand's uprights and arms
    box(x, 11.7, 6.2, 0.28, 0.28, 12.4, 'black', 0.03)
    for z in (8.2, 10.8): box(x, 10.2, z, 0.2, 3.2, 0.2, 'black', 0.03)

def rack(x, y):
    """A wooden rack of outboard gear, each unit 1U to 3U high."""
    box(x, y, 6.4, 5.6, 3.6, 12.8, 'furniture', 0.05); box(x, y - 1.8, 6.5, 5.0, 0.06, 12.2, 'black')
    z = 12.4; f = y - 1.88; r = (math.pi / 2, 0, 0)
    for u, face, kind in ((1, 'black', 'meters'), (2, 'silver', 'knobs'), (1, 'gray', 'digits'), (1, 'black', 'knobs'), (2, 'gray', 'faders'), (2, 'black', 'knobs'), (2, 'silver', 'knobs')):
        h = u * 0.62; c = z - h / 2; z -= h + 0.03
        box(x, f, c, 4.82, 0.08, h, face, 0.015)
        for sx in (-2.28, 2.28): cyl(x + sx, f - 0.05, c, 0.045, 0.03, 'steel', r)
        if kind == 'meters':
            for i in range(20): box(x - 1.6 + i * 0.12, f - 0.05, c, 0.08, 0.02, 0.16, ('ledGreen' if i < 8 else 'ledAmber' if i < 11 else 'ledOff'))
        elif kind == 'knobs':
            for i in range(9): cyl(x - 1.8 + i * 0.45, f - 0.12, c + (0.12 if u > 1 and i % 2 else 0), 0.11, 0.16, 'knob' if face != 'black' else 'silver', r)
            cyl(x + 2.02, f - 0.05, c - h * 0.25, 0.035, 0.03, 'ledRed', r)
        elif kind == 'digits':
            box(x - 1.2, f - 0.045, c, 1.1, 0.02, 0.36, 'black')
            t = text('2.4', x - 1.2, 0, 0.34, 'ledRed', 'bold'); t.rotation_euler = r; t.location = (x - 1.2, f - 0.065, c)
            for i in range(6): box(x + 0.1 + i * 0.3, f - 0.06, c, 0.2, 0.05, 0.16, 'cream', 0.01)
        else:
            for i in range(14):
                box(x - 1.95 + i * 0.3, f - 0.045, c, 0.03, 0.02, h * 0.7, 'black')
                box(x - 1.95 + i * 0.3, f - 0.08, c + math.sin(i * 0.7) * 0.22, 0.13, 0.08, 0.09, 'cream', 0.01)

rack(8.3, 9.8)

# A lamp with a green shade on a small table between them, out of the machine's way.
box(2.6, 11.6, 7.6, 4.2, 2.6, 0.2, 'furniture', 0.04); box(2.6, 11.8, 3.8, 3.8, 2.0, 7.4, 'furniture', 0.04)
cyl(2.6, 11.5, 7.78, 0.62, 0.14, 'silver', bevel=0.04)
cyl(2.6, 11.5, 9.0, 0.07, 2.4, 'silver')
cyl(2.6, 11.5, 10.5, 1.15, 1.1, 'shade', r2=0.55)
bpy.context.object.modifiers.new('s', 'SOLIDIFY').thickness = 0.03
cyl(2.6, 11.5, 9.93, 0.9, 0.02, 'bulb')

# ---------- light ----------
def area(loc, target, size, power, color):
    l = bpy.data.lights.new('a', 'AREA'); l.size = size; l.energy = power; l.color = color
    o = bpy.data.objects.new('a', l); scn.collection.objects.link(o); o.location = loc
    o.rotation_euler = (Vector(target) - Vector(loc)).to_track_quat('-Z', 'Y').to_euler()

def point(loc, power, color, r=0.3):
    l = bpy.data.lights.new('p', 'POINT'); l.energy = power; l.color = color; l.shadow_soft_size = r
    o = bpy.data.objects.new('p', l); scn.collection.objects.link(o); o.location = loc

area((-4.5, -3.5, 16), (0, 0, 8.5), 3.0, 560, (1.0, 0.93, 0.84))        # the ceiling lamp over the desk
area((6, 3, 15.5), (0, 0.5, 8.5), 2.0, 200, (1.0, 0.86, 0.72))
area((-7, 4, 19), (-7, 10.5, 10), 3.0, 380, (1.0, 0.88, 0.75))           # on the keyboards
area((8, 3, 18), (8.3, 9, 10), 2.0, 220, (1.0, 0.88, 0.75))              # on the rack
point((2.6, 11.5, 9.6), 110, (1.0, 0.70, 0.42), 0.4)                      # the table lamp
point((2.6, 11.5, 11.6), 45, (1.0, 0.70, 0.42), 0.3)

# ---------- camera ----------
cam = bpy.data.cameras.new('cam'); co = bpy.data.objects.new('cam', cam); scn.collection.objects.link(co); scn.camera = co
co.location = (0, -10.6, 11.9)
target = Vector((0, 0.3, 9.1))
co.rotation_euler = (target - co.location).to_track_quat('-Z', 'Y').to_euler()
cam.angle = math.radians(47)
cam.dof.use_dof = True; cam.dof.focus_distance = (Vector((0, 0, 8.8)) - co.location).length; cam.dof.aperture_fstop = float(args.get('fstop', '0.55'))

if 'crop' in args:                                       # crop=x0,y0,x1,y1 in shares of the picture, from the bottom left
    scn.render.use_border = scn.render.use_crop_to_border = True
    scn.render.border_min_x, scn.render.border_min_y, scn.render.border_max_x, scn.render.border_max_y = (float(c) for c in args['crop'].split(','))
scn.render.filepath = OUT

if 'keys' in args:
    bpy.context.view_layer.update()
    graph = bpy.context.evaluated_depsgraph_get(); outlines = []
    for o in keys:
        e = o.evaluated_get(graph)
        flat = [world_to_camera_view(scn, co, e.matrix_world @ v.co) for v in e.data.vertices]
        b = bmesh.new()
        for q in flat: b.verts.new((q.x, 1 - q.y, 0))
        hull = bmesh.ops.convex_hull(b, input=b.verts)
        c = [v.co for v in hull['geom'] if isinstance(v, bmesh.types.BMVert)]
        mx, my = sum(v.x for v in c) / len(c), sum(v.y for v in c) / len(c)
        c.sort(key=lambda v: math.atan2(v.y - my, v.x - mx))
        outlines.append([[round(v.x, 5), round(v.y, 5)] for v in c])
    json.dump(outlines, open(args['keys'], 'w'))
bpy.ops.render.render(write_still=True)
