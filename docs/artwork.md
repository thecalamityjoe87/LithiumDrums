# Re-rendering the kit images

The pictures of the kit live in two trees with the same folders: `assets/render-sources/` holds the PNG originals, and `assets/renders/` the WebP copies (quality 90, about an eighth of the size) that the plugin embeds.

| Folder | What's in it |
|---|---|
| `stage/` | the stage's layers (one per piece, plus `base` for stands and floor), the rooms behind them (`room` is the studio, `room-<name>` the others), and `layout.json` (where each layer sits) |
| `finishes/<kit id>/` | a kit's own finish of its drums, cropped to the same rectangles as the stage layers |
| `slots/` | every slot card's picture: `slot-<piece>` in the default finish and `finish-<kit id>-slot-<piece>` in each kit's finish |
| `mics/` | the mic renders for the Edit page's Mics card, and `mics.json` |

The embedded resources are found by file name alone, so every name has to be unique across the folders (hence the `slot-` and `finish-<kit id>-` prefixes). After changing anything in `render-sources/`, run `scripts/make-webp.sh` (needs ImageMagick) to update `renders/`; both trees are committed, so the build needs neither Blender nor ImageMagick.

`assets/blender-kit.py` built the stage layers and the slot pictures. To render the kit in another finish (the `finish` argument is the shell color in linear RGB), run it with Blender in both modes, then crop the results into place and make the WebP copies:

```
blender -b -P assets/blender-kit.py -- mode=layers scale=0.75 samples=128 finish=0.05,0.1,0.3
blender -b -P assets/blender-kit.py -- mode=pieces scale=2.25 samples=128 finish=0.05,0.1,0.3
python3 assets/crop-layers.py
scripts/make-webp.sh
```

Each kit's drums also come in its own finish (`assets/kit-finishes.json`), so a kit with swapped-in pieces shows each piece in the finish of the kit it came from. To render one, add `kit=<kit id> only=kick,tom1,tom2,floor,snare out=<folder>` to both Blender commands, then run `python3 assets/crop-layers.py --finish <kit id> <folder>` and `scripts/make-webp.sh`. Kits not listed keep the default red. To redo just one drum, add `border=auto`: Blender renders only the part of the frame that drum covers, which is much faster, and the crop is the same.

Scale 0.75 gives the 1.5× renders the UI expects. Some distro Blender packages are built without OpenImageDenoise, so the renders come out grainy; use `samples=512` there instead. The mic renders come from `assets/blender-mics.py`, which writes to `render-sources/mics/`.

The studio room behind the kit doesn't need Blender. `tools/roomgen/RoomGenerator.cpp` paints it through the same camera, so if you move the camera in the Blender script, move it there too. To repaint it (`--preview` also composites the kit over it, for checking):

```
build/release/LithiumRoomGen_artefacts/Release/LithiumRoomGen assets/render-sources/stage --preview room-preview.jpg
scripts/make-webp.sh
```

The other rooms (garage, club, warehouse and attic) are Blender scenes with the same camera, in `assets/blender-rooms.py`. `rooms` in `assets/kit-finishes.json` says which kit stands in which; the rest are in the studio. `roomLight` there gives each room's light, which the plugin puts on the kit, as its layers are all rendered in the same white light. To render one again:

```
blender -b -P assets/blender-rooms.py -- room=garage scale=0.75 samples=80 out=assets/render-sources/stage/room-garage.png
scripts/make-webp.sh
```

Kits of synthesized sounds (`machines` in `assets/kit-finishes.json`) are shown as a drum machine, built in `assets/blender-machine.py`. It's rendered twice, with its keys dark and lit, and `scripts/make-machine.py` (needs Pillow) cuts out each key and writes both the PNG and the WebP files, with the keys' places in `machine.json`. The third render makes the pictures for the slot cards:

```
blender -b -P assets/blender-machine.py -- out=off.png keys=keys.json scale=0.75 samples=110
blender -b -P assets/blender-machine.py -- out=on.png lit=1 crop=0.17,0.17,0.83,0.37 scale=0.75 samples=110
blender -b -P assets/blender-machine.py -- modules=modules scale=0.5 samples=40
python3 scripts/make-machine.py off.png on.png keys.json modules
```
