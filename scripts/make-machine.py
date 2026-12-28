#!/usr/bin/env python3
"""Cuts the drum machine stage's pictures out of its two renders: the machine
with every key dark and with every key lit (see assets/blender-machine.py).

Usage: scripts/make-machine.py <dark.png> <lit.png> <keys.json> [<modules folder>]

The lit render may be of a part of the picture only (crop=), with the rest
transparent or missing: it's placed by LIT_CROP. The PNG originals go to
assets/render-sources/ and the WebP copies the plugin embeds to assets/renders/
(at scripts/make-webp.sh's settings). Needs Pillow.
"""
import json, os, sys
from PIL import Image, ImageChops, ImageDraw, ImageFilter

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'assets')
KIT = 'freepats-synth-drums'
LIT_CROP = (0.17, 0.17, 0.83, 0.37)      # the lit render's crop=, from the bottom left
# Each key, left to right: its slot in the Pieces view (KitSlots.cpp) and its hit.
KEYS = [('kick', ''), ('extra1', ''), ('snare', ''), ('snare2', ''), ('extra2', ''), ('tom1', ''), ('tom2', ''), ('tom3', ''),
        ('floor1', ''), ('floor2', ''), ('hihat', 'closed'), ('hihat', 'open'), ('crash1', ''), ('ride', ''), ('extra3', ''), ('extra4', '')]


def save(image, folder, name):
    for tree, ext, options in (('render-sources', 'png', dict(optimize=True)),
                               ('renders', 'webp', dict(quality=90, alpha_quality=100, method=6))):
        path = os.path.join(ROOT, tree, folder)
        os.makedirs(path, exist_ok=True)
        image.save(os.path.join(path, name + '.' + ext), **options)


def outline(size, points, grow=0, blur=0.0):
    """The key's shape as a mask, antialiased, grown and softened by some pixels."""
    big = Image.new('L', (size[0] * 4, size[1] * 4))
    ImageDraw.Draw(big).polygon([(x * 4, y * 4) for x, y in points], fill=255)
    mask = big.resize(size, Image.LANCZOS)
    if grow: mask = mask.filter(ImageFilter.MaxFilter(grow * 2 + 1))
    return mask.filter(ImageFilter.GaussianBlur(blur)) if blur else mask


dark = Image.open(sys.argv[1]).convert('RGB')
w, h = dark.size
part = Image.open(sys.argv[2]).convert('RGB')
lit = dark.copy()
lit.paste(part, (round(LIT_CROP[0] * w), h - round(LIT_CROP[1] * h) - part.height))
keys = []

for i, ((slot, articulation), points) in enumerate(zip(KEYS, json.load(open(sys.argv[3])), strict=True)):
    points = [(x * w, y * h) for x, y in points]
    name = 'machine-key-%d' % (i + 1)
    shape = outline(dark.size, points)
    box = shape.getbbox()
    cut = dark.copy(); cut.putalpha(shape); save(cut.crop(box), 'machine', name)

    # Lit: the key, its lamp just above it, and a little of the light around them.
    mask = outline(dark.size, points, 2, 2.5)
    top = min(y for _, y in points); lamp = [x for x, y in points if y < top + 6]; cx = sum(lamp) / len(lamp)
    d = Image.new('L', dark.size); ImageDraw.Draw(d).ellipse((cx - 13, top - 22, cx + 13, top + 6), fill=255)
    mask = ImageChops.lighter(mask, d.filter(ImageFilter.GaussianBlur(3)))
    litBox = mask.getbbox()
    cut = lit.copy(); cut.putalpha(mask); save(cut.crop(litBox), 'machine', name + '-lit')
    rect = lambda b: [b[0], b[1], b[2] - b[0], b[3] - b[1]]
    keys.append({'slot': slot, 'articulation': articulation, 'picture': name, 'rect': rect(box), 'litRect': rect(litBox)})

save(dark, 'machine', 'machine')
layout = {'renderScale': w / 1280, 'body': [round(v * w / 1280) for v in (222, 280, 836, 398)], 'keys': keys}
for tree in ('render-sources', 'renders'):
    with open(os.path.join(ROOT, tree, 'machine', 'machine.json'), 'w') as f:
        json.dump(layout, f, indent=2); f.write('\n')

if len(sys.argv) > 4:                    # the slot cards' pictures, cropped to their pixels
    for f in sorted(os.listdir(sys.argv[4])):
        image = Image.open(os.path.join(sys.argv[4], f)).convert('RGBA')
        save(image.crop(image.getchannel('A').point(lambda a: 255 if a > 8 else 0).getbbox()), 'slots', 'finish-%s-slot-%s' % (KIT, f[:-4]))
print('Wrote', len(keys), 'keys')
