# LithiumPacks: downloading kits and grooves from the app

Lithium Drums knows where each of its free libraries can be downloaded. A
library that isn't installed is in the Library, under Get more, with its
picture, its credits and the presets that play it; and the Grooves tab shows the
groove dataset when no grooves are installed. Download fetches it from
its authors' site, unpacks it, converts it with the same importers
`LithiumImport` uses, and deletes the downloads again. Cancel stops it; trying
again carries on an interrupted download where it stopped.

The same thing works from a terminal:

```
LithiumImport --list-packs
LithiumImport --install drumgizmo-drskit      # or --install all
```

## The catalog

`assets/packs/catalog.json` is built into the plugin. Each pack has its id
(the id of the content pack the import writes, which is how the app knows it's
installed), its name, author, license and description, the kits and kit presets it
becomes (to show them before it's installed), its picture (`finish`: the kit id
whose finish the drums are drawn in; `without`: the pieces on the stage the kit
doesn't have), its downloads, and how much it takes on disk
unpacked:

```json
{
  "id": "drumgizmo-crocellkit",
  "name": "CrocellKit",
  "type": "kits",
  "license": { "name": "CC BY 4.0", "url": "https://creativecommons.org/licenses/by/4.0/" },
  "picture": { "finish": "crocellkit-full", "without": [] },
  "kits": ["CrocellKit Full"],
  "presets": ["CrocellKit", "CrocellKit Small", "CrocellKit Tiny"],
  "downloads": [ { "url": "https://drumgizmo.org/kits/CrocellKit/CrocellKit1_1.zip", "size": 5646502341 } ],
  "unpackedSize": 9016575637,
  "importFrom": "CrocellKit"
}
```

A download's `size` is checked when it finishes; 0 means the server doesn't
say (GitHub's zips of a repository), in which case `approximateSize` is used
for the progress bar and the disk space check. `file` names the saved file
where the URL doesn't end in one. `importFrom` is the folder inside the
unpacked archives to import; without it, the importer starts at the top,
stepping into an archive's single top folder. A pack with several downloads
(the AVL Drumkits come as five zips and a license PDF) has them all unpacked
into one folder.

## What happens on Download

The installer runs on a thread of its own, one per process, so every plugin
instance shows the same progress, and an install carries on when the editor
is closed.

1. **Space.** It checks there's room for the downloads still to come plus the
   unpacked files, and stops with a message if not.
2. **Download**, into `.downloads/<pack id>/` in the kits folder, as a `.part`
   file renamed when complete. An interrupted download is resumed with an HTTP
   range request where the server allows it.
3. **Unpack** zip (including Zip64, which the larger kits need), tar and 7z,
   with every zip entry's checksum verified. Entries that would land outside
   the folder (`..`, absolute paths) and links are skipped. A 7z holding one
   LZMA or LZMA2 stream (with or without 7-Zip's delta filter, which FreePats
   uses), like the Salamander Drumkit's `.tar.7z`, is decoded as
   it's read, straight into the tar reader, so it never sits in memory whole.
4. **Import** with the DrumGizmo, SFZ or Groove MIDI Dataset importer. The
   pack replaces one already installed.
5. **Clean up.** The imported audio is hard-linked from the unpacked files
   (they're on the same drive, being inside the kits folder), so deleting them
   frees their space while the kits keep their audio.

A damaged download is deleted so the next try fetches it afresh. A failed or
canceled install keeps what it downloaded, so trying again doesn't start
over. Two Lithium Drums processes never install the same pack at once.

## The Extended Articulations expansion

Most kits were recorded without some strokes a drummer expects: MuldjordKit's
snare has no rimshot or sidestick in any published version, and hardly any
library has tom rimshots. The Extended Articulations expansion adds rimshots,
sidesticks and edge hits to the snares and toms of 17 kits. Nothing is
downloaded: each user's own copy of Lithium Drums makes them from the kit's
recordings (`src/importer/ModeledStrokes.h`), only when asked for, with Add on
the kit's page in the Library or on the expansion's own page, under Expansions.
That takes from a few seconds to about a minute for a kit.

They aren't recordings, so they're kept apart from the kit:

```
MuldjordKit/                      the pack
  MuldjordKit/kit.json, audio/    the kit, never changed
  Extended Articulations/MuldjordKit/
                                  strokes.json, LICENSE.txt and the audio
```

When a kit is loaded, `strokes.json` is laid over its `kit.json`: its
articulations, named "(modeled)", go after the piece's recorded ones, and its
notes replace those of the kit's own MIDI map. Pieces swapped into another kit
bring theirs along. A kit preset gets each stroke whose `from` it plays, even if
it lists its articulations, and its notes where the preset's own map has the
same as the kit's. If a file is missing or damaged, the kit loads
without them, with a warning. Remove deletes the folder, and
the kit is as it was. Factory presets can't rely on these strokes, since most
users won't have them.

`assets/import-maps/ModeledStrokes.json` says what to make for which kit:

```json
{ "kit": "muldjordkit", "name": "MuldjordKit", "pack": "drumgizmo-muldjordkit", "version": 2, "diskMB": 303,
  "pieces": [
    { "piece": "snare", "name": "Snare", "from": "center", "closeMic": "snare_top", "roundRobins": 4,
      "strokes": [ { "id": "rimshot", "name": "Rimshot" }, { "id": "sidestick", "name": "Sidestick" } ],
      "notes": { "37": "sidestick", "39": "rest", "40": "rimshot" } },
    { "piece": "tom1", "name": "Tom 1", "from": "center", "closeMic": "tom1", "tom": true, "roundRobins": 3,
      "strokes": [ { "id": "rimshot", "name": "Rimshot" }, { "id": "edge", "name": "Edge" } ],
      "notes": { "21": "rimshot", "26": "edge" } } ] }
```

The model learns two things from the hits of `from` (up to 64 of them, more
than a kit usually has): how the sound at `closeMic` reaches each of the other
mics, and which frequencies the drum rings at. `closeMic` can be a stereo mic,
for kits without close ones; the louder side is used.

- A **rimshot** is a recorded hit reshaped, with the rim's ring and crack added.
- An **edge** hit is a recorded hit with less of the drum's lowest note (about
  10 dB on a tom, 4 dB on a snare) and more ring from the ones above it. The
  amounts were measured on kits recorded both ways.
- A **sidestick** (snares only) is a stick click and the drum's damped
  overtones, with the wires of the kit's quiet hits.

All of them play on every mic, in the velocity zones of `from` (at most 8:
neighbors are joined), with up to `roundRobins` hits each. They're 24-bit FLAC,
in several files where a kit has more channels than FLAC's 8. A stroke the kit
already has is never modeled. Raise `version` when a kit's strokes should be
made again; the Library then offers an update.

From a terminal:

```
LithiumImport --model-strokes <kit folder>
LithiumImport --remove-strokes <kit folder>
```

## Dependencies

On Linux, JUCE downloads over HTTPS through libcurl
(`libcurl4-openssl-dev`); Windows and macOS use their own networking. 7z
archives are read with the LZMA SDK, the public-domain C part of 7-Zip,
fetched by CMake like JUCE.
