<p align="center"><img src="assets/icon/icon-128.png" alt="Lithium Drums icon" width="96"></p>

<h1 align="center">Lithium Drums</h1>

**A free, open-source acoustic drum sampler.** Real multi-mic recordings of real kits, a mixer and effects to shape them, and 1,150 grooves played by human drummers, in your DAW or on its own.

![The Kit page: a drum kit on stage in a studio room, with the selected piece and the groove player in the corners](docs/images/kit.jpg)

VST3, CLAP, AU and a standalone app · Linux, Windows and macOS · Version 1.1.0 · Free software, [GNU AGPLv3](LICENSE)

By Isaac Joseph ([Calamity Audio](https://github.com/thecalamityjoe87)).

## What it is

Lithium Drums plays sampled acoustic drums the way a real kit is recorded: every hit was captured by close mics on each drum plus overheads and room mics, at many velocities and with several takes of each, so no two hits sound quite the same. You decide how much of each mic you hear, shape each drum, and mix the result like a studio session.

The sounds come from twelve free drum libraries made by other people, seventeen kits in all, from a hand-made vintage Polish kit to metal kits recorded with seventeen mics. Lithium Drums downloads and converts them for you, so there's nothing to unzip or import. Large kits stream from disk: DRSKit takes about 360 MB of RAM instead of 3 GB.

Projects and presets you make now will keep working in later 1.x versions. If something doesn't work, please [open an issue](../../issues).

## What it can do

### Start in the Library

![The Library page: kit libraries and styles on the left, a picture of the chosen kit with its description and credits in the middle, and its sound presets on the right](docs/images/library.png)

Pick a kit and its presets are right beside it. Click a drum in the picture to hear the kit, or a preset to load it, and keep trying others with the arrow keys while a groove plays. You can also look by style (every Jazz or Metal preset, whichever kit it plays), or search everything at once. Libraries you haven't downloaded yet are there too, with the presets they come with and a Download button, so you know what you'll get. The back button at the top left (or Esc) takes you to the page you came from.

### Play a kit

The Kit page shows the loaded kit on a stage. Click any drum or cymbal to hear it and select it (the closer to its top you click, the harder the hit), then set its level or jump to its settings from the card in the corner. The groove card in the other corner plays a groove through the kit without leaving the page. Sixteen kits come from the libraries, plus eighteen kit presets that reuse their recordings with other pieces, tunings or mics, and sound presets grouped by style (Rock, Jazz, Funk, Metal, EDM, Lo-Fi and more). The synth drums aren't a drum kit, so they get a drum machine in a home studio instead, with a key for each sound.

![The Kit page with the synth drums loaded: a drum machine between two studio monitors, with a colored key for each sound and the kick selected](docs/images/machine.jpg)

### Build your own kit

![The Pieces view: a grid of 24 piece slots, each with a picture of the drum, its level and its source kit](docs/images/slots.png)

Click Pieces on the Kit page and every kit becomes the same grid of 24 slots; the back button (or Esc, or clicking Kit again) returns to the whole kit. Swap any piece for the same kind of piece from any kit you have installed (a different snare, a bigger floor tom, another ride), fill the empty slots with extra toms, cymbals or percussion, and save the result as a preset. "Ambience follows piece" brings the swapped piece's own overhead and room sound along with it.

In each slot's list, the play button beside a piece lets you hear it before you change anything. The button in the slot's corner opens the piece browser: a window with a picture of every piece your kits have for that slot, kit by kit, where you can search, play each of its hits (a snare's center, rimshot and side stick, a hi-hat's open and closed) and use the one you like. Where the real make, model and size of a drum or cymbal are known, they're under its name here and on the slots; [docs/kit-gear.md](docs/kit-gear.md) has them all, with their sources.

### Shape every drum

![The Edit page: velocity, pitch, tone and envelope controls for the snare, its mics on a picture of the drum, and its compressor](docs/images/edit.png)

The Edit page works on one drum at a time: how it responds to velocity, its tuning and a pitch bend on each hit, a tone filter, its attack, hold and decay, and a transient shaper, saturation and compressor. Its mics are drawn around a picture of the drum, so you set how much the close mic, overheads and room each hear it. A kit recorded without overheads or a room mic can have them emulated from its other mics.

### Mix it

![The Mixer page: the selected channel's EQ with a live spectrum, its pan, width and sends, and a row of channel strips below](docs/images/mixer.png)

Every drum gets its own channel, plus the overhead and room mics, three effect returns and the master. Selecting a channel shows its EQ over a live spectrum of the channel, its pan, stereo width and sends. In a DAW, sixteen stereo aux outputs let you send any channel to its own track.

### Add effects

![The FX page: Room, Plate and Delay returns on top, the master bus chain below, and the master EQ in detail](docs/images/fx.png)

Three effect returns every channel can send to: Room, a convolution reverb with 14 spaces (rooms from a booth to a cathedral, two plates, a gated and a reverse reverb, and two springs); Plate, an algorithmic reverb; and a Delay that syncs to your project's tempo. Each return can duck out of the way while the drums play. The master bus has an EQ, glue and crush compressors, saturation, a transient shaper, Heat & Air for the lows and highs, and a limiter. The glue has four styles and the saturation five, and the saturation can be focused on one range.

### Play grooves

![The Grooves page: style chips, a list of grooves, phrase and fill tiles with their hits drawn in, and the full MIDI of the selected bars](docs/images/grooves.png)

The Grooves page has 1,150 recorded performances by real drummers in styles from rock and funk to Latin, jazz and Afro-Cuban, cut into phrases and fills. Click a tile to hear it on the loaded kit, in time with your project, then drag it onto a track to get its MIDI. Or press Rec and play your own.

### Play it from an e-kit or a keyboard

![The MIDI panel: the input monitor, the velocity curve, the list of articulations with their notes, and a keyboard showing what each note plays](docs/images/midi.png)

Every kit plays from the same MIDI map, so switching kits never changes what your notes play. The MIDI panel shows what every note plays, lets you learn any articulation from a pad or key, and has velocity curves for the whole kit, each drum and each hit. Maps for Roland V-Drums and Alesis kits are built in.

![The E-Drums view: hi-hat pedal setup with its openness zones, positional sensing for snare, ride and toms, and a live MIDI monitor](docs/images/edrums.png)

For electronic kits, the hi-hat follows the pedal continuously, with chicks and foot splashes, and snare, ride and tom hits follow positional sensing. The E-Drums view calibrates the pedal and pads, with a monitor of the MIDI coming in.

## Install

Download the installer for your system from the [Releases](../../releases) page:

- **Linux:** unpack the `.tar.gz` and double-click "Install Lithium Drums". It installs into your home folder (no password) and adds Lithium Drums to your app menu. Run it again to update or remove it.
- **Windows:** run `Lithium_Drums-<version>-windows-x86_64-setup.exe`.
- **macOS:** open `Lithium_Drums-<version>-macos-universal.pkg`.

Each installer lets you pick the standalone app and the plugin formats. The installers aren't signed yet, so Windows may show a SmartScreen warning ("More info", then "Run anyway") and macOS may refuse to open it as coming from an unidentified developer (allow it under System Settings › Privacy & Security, Open Anyway). Signing for Windows is coming; see the [Code signing policy](#code-signing-policy).

Then open Lithium Drums (in your DAW, rescan plugins and add it to an instrument track), and download a kit in the **Library** (the button beside the preset box; it opens there the first time). The Basalt Kits are a good start: 90 MB, with 22 presets. For rock and metal, get CrocellKit or Naked Drums.

To play the standalone app from an electronic kit or MIDI keyboard, choose your audio output and MIDI input under Options › Audio/MIDI Settings. On Linux it can use ALSA or JACK (including PipeWire's JACK support); on Windows, WASAPI, DirectSound or ASIO (your interface's own ASIO driver, or ASIO4ALL) for the lowest latency; on macOS, Core Audio.

## The kits

The kits and grooves aren't in this repository; they're free libraries by other people, and Lithium Drums downloads them for you. The Library page lists every one that isn't installed yet under Get more, with a Download button. It fetches the library from its authors' site, converts it and deletes the download again, so there's nothing to unzip or keep around. The Grooves tab does the same for the grooves. From a terminal, `LithiumImport --list-packs` lists them and `LithiumImport --install <id>` (or `all`) installs one. How it works is in [docs/packs.md](docs/packs.md).

| Library | Download | License |
|---|---|---|
| DRSKit 2.1 (DrumGizmo) | 2.8 GB | CC BY 4.0 |
| MuldjordKit 3 (DrumGizmo) | 2.5 GB | CC BY 4.0 |
| CrocellKit 1.1 (DrumGizmo), metal and rock | 5.6 GB | CC BY 4.0 |
| Naked Drums (Wilkinson Audio), metal and hard rock | 2.5 GB | CC BY 4.0 |
| Virtuosity Drums 0.925 | 1.2 GB | CC0 |
| Big Rusty Drums 1.100 (Karoryfer) | 620 MB | CC0 |
| SM Drums 1.2 | 2.4 GB | free to use in your productions; no license text |
| The Open Source Drum Kit (Real Music Media), with a gong | 530 MB | public domain |
| AVL Drumkits, as the Basalt Kits | 90 MB | CC BY-SA 3.0 |
| Salamander Drumkit | 360 MB | CC BY-SA 3.0 |
| Tchimera Drum Kit (Tchackpoum's Ludwig Black Cortex recordings), made for e-kits | 800 MB | CC BY-SA 4.0 (music made with it: CC0) |
| FreePats Synth Drums, a synthesized drum machine kit (with a long 808-style kick and a crisp snare of our own) | 2 MB | CC0 |
| Groove MIDI Dataset (Google Magenta) | 3 MB | CC BY 4.0 |

Kits go into your kits folder: `~/.local/share/Lithium Drums/Kits` on Linux, `~/Library/Application Support/Lithium Drums/Kits` on macOS, `%LOCALAPPDATA%\Lithium Drums\Kits` on Windows. You can change it in the plugin's settings (Settings, in the menu at the top right). Grooves go into a Grooves folder next to it.

If you've downloaded a library yourself, `LithiumImport <folder>` converts it from the unpacked folder (for CrocellKit, the `CrocellKit` folder inside the zip; for The Open Source Drum Kit, the `the-open-source-drumkit-master` folder). On the same drive, the audio is hard-linked rather than copied, so the kits take no extra space, and deleting the download afterwards is fine.

The kits' authors ask to be credited when you publish music made with them; the About dialog (About and credits, in the menu at the top right) shows the credits of every installed pack. SM Drums has no license beyond its author's "use it in your productions", so don't pass that converted kit on. The Basalt Kits (from the AVL Drumkits), the Salamander kits and the Tchimera Drum Kit are share-alike: music you make with them is yours to license, but the converted kits themselves may only be passed on under the same license, which is why each library is kept in a pack of its own.

## Using it

The Library page is where to choose a sound: a kit library, a style, your own presets, favorites or collections on the left, and the presets for it on the right. The box in the middle of the header is a quick way to switch from any page: pick one of your kits, then load it as it comes or with one of its presets. It has your favorites and your own presets too. The arrows either side step through them, the crossing arrows in the box load one at random from the kits you have, and an asterisk shows when the sound has changed since it was saved. The two buttons to its left undo and redo changes to the sound: controls, kits, presets and swapped pieces, up to 100 steps (also Ctrl+Z and Ctrl+Shift+Z, or Cmd on a Mac, when the plugin has the keyboard; in a DAW the host often keeps those keys). Save your own with Save as...; presets go in a `Presets` folder next to the kits folder, one `.lithiumpreset` file each. In a DAW, the factory presets are also in the host's own preset (program) list, as "Rock: Arena Thunder" and so on, after "Custom", which stands for any other sound.

On the Library page, the search looks through every preset and kit, and the tags under it narrow the list down by sound, such as Dry, Punchy or Warm. The up and down arrow keys load presets one after another, so you can compare them while a groove plays (the drop-down does this too). Click the ? beside a preset to read what it sounds like, its style and the kit it plays. The star next to it marks a favorite. Right-click a preset to put it in a collection ("Live set", "My album") or, for your own presets, to rename, tag or delete it; right-click a collection to pin, rename or delete it.

Every kit plays from the same MIDI map, Lithium Standard: General MIDI plus a fixed note for every other kind of hit. Cymbals are choked by notes 85-92, also the same on every kit. The MIDI panel (MIDI mapping, in the menu at the top right of the header; the menu button flashes as notes arrive) also offers each library's own map, General MIDI and the e-kit maps. Learn remaps any articulation; Save as keeps the map for other projects, and Set as default (in the ... menu beside the map) starts every new instance with it. E-kit settings belong to the MIDI map, not to presets, so loading a preset never changes your hardware setup.

On the Grooves page, pick a style and a groove, then click any phrase or fill tile to hear it. The crossing arrows beside the search field play a random one from the grooves listed. With the tempo on Host it follows your project's tempo and stays in step while the project plays. Drag a tile (or the Drag MIDI handle) onto a track to get its MIDI, written in the notes of whichever MIDI map you use. Rec records your own playing, with a count-in and a click, and keeps each take under My Takes with the other grooves. Import, next to Rescan, adds a folder of your own MIDI grooves (or a pack from elsewhere) to the page, styled by its folders ([docs/grooves.md](docs/grooves.md)).

For mixing in a DAW, enable the plugin's sixteen stereo aux outs in the host, then pick an output for each channel in the Mixer; several can share one, such as all the toms on Aux 4. The plugin adds no latency unless you switch on the limiter's lookahead on the FX page, which adds 2 ms and tells the host.

Kits over 512 MB stream from disk. The first time one streams, its audio is decoded into a stream cache (`~/.cache/Lithium Drums/Stream Cache` on Linux, `~/Library/Caches/...` on macOS, `%LOCALAPPDATA%\Lithium Drums\Stream Cache` on Windows), which takes a few seconds and about as much disk space as the kit takes in RAM. The header says "Caching" while that happens; after that the kit loads in a fraction of a second. Settings (in the menu at the top right of the header) has the streaming mode, the preload size, a button to clear the cache, and the kits folder. Muting a mic for a couple of seconds unloads it from memory.

## License and credits

Lithium Drums is Copyright (C) 2026 Isaac Joseph. It is free software: you can redistribute it and change it under the terms of the GNU Affero General Public License, version 3, in [LICENSE](LICENSE). It comes with no warranty.

The packages also carry `THIRD-PARTY-NOTICES.txt`, the copyright notices and licenses of the code built into the program (JUCE and the libraries it includes, the VST3 SDK, CLAP, the LZMA SDK) and of the fonts. `scripts/third-party-notices.py` writes it from the license files of the downloaded dependencies, so it follows their versions.

The grooves are the Groove MIDI Dataset's drummers', under CC BY 4.0; the About dialog credits them. The Room reverb's Seminar Room IR is from the HOMULA-RIR dataset (Politecnico di Milano, CC BY 4.0); its other IRs are synthesized by `tools/irgen` and are CC0. The fonts (Barlow, Barlow Condensed, IBM Plex Mono) are under the SIL Open Font License; see `assets/fonts/`. JUCE is dual-licensed under the AGPLv3 and a commercial license. The kits are their authors', under the licenses in the table above.

## Code signing policy

Free code signing provided by [SignPath.io](https://about.signpath.io), certificate by [SignPath Foundation](https://signpath.org).

This covers the Windows releases: the installer, the standalone app, the VST3 and CLAP plugins and `LithiumImport`. They are built from this repository by GitHub Actions (`.github/workflows/release.yml`), and only those builds are signed. Every release is approved by hand before it is signed.

Team roles:

- Committers and reviewers: [Isaac Joseph](https://github.com/thecalamityjoe87)
- Approvers: [Isaac Joseph](https://github.com/thecalamityjoe87)

Privacy: Lithium Drums sends no information about you or your use of it. It connects to the internet only when you ask it to: to download a kit or groove library from its authors' site (Download, in the Library, or `LithiumImport --install`), and to open a link in your web browser.

## Development

How it works inside is described in the docs: the kit format, kit presets, piece swapping, content packs and the importers in [docs/kit-format.md](docs/kit-format.md), streaming in [docs/streaming.md](docs/streaming.md), shaping and mixing in [docs/mixer.md](docs/mixer.md), the effects in [docs/fx.md](docs/fx.md), MIDI maps and e-kits in [docs/midi.md](docs/midi.md), grooves in [docs/grooves.md](docs/grooves.md), and the pack downloads in [docs/packs.md](docs/packs.md).

### Building

You need CMake 3.25+, Ninja and a C++20 compiler. JUCE, the CLAP extensions and the LZMA SDK (for unpacking 7z downloads) are downloaded by CMake on the first configure.

On Linux, install JUCE's dependencies first (Debian/Ubuntu package names):

```
sudo apt install build-essential cmake ninja-build libasound2-dev libjack-jackd2-dev \
    libfreetype-dev libfontconfig1-dev libx11-dev libxcomposite-dev libxcursor-dev \
    libxext-dev libxinerama-dev libxrandr-dev libxrender-dev libxi-dev libgl-dev libcurl4-openssl-dev
```

Then:

```
scripts/build.sh release      # or: debug
```

The script just runs `cmake --preset <name>` and `cmake --build --preset <name>`. Output lands in `build/<preset>/`. The build runs one compile per 2.5 GB of RAM, since JUCE's sources take a lot of memory to compile and a compile per core can run a machine out of it. On Windows, run the same presets from a Visual Studio developer prompt. On macOS, install Ninja with Homebrew.

To try a build, run the standalone app from `build/release/LithiumDrums_artefacts/Release/Standalone/`. To use the plugin in a DAW, point the DAW at the build folder, or copy (or symlink) `VST3/Lithium Drums.vst3` into `~/.vst3` and `CLAP/Lithium Drums.clap` into `~/.clap`. Configuring with `-DLITHIUM_COPY_PLUGINS=ON` makes the build copy them for you.

### Packaging and installers

Each system gets a graphical installer that shows the two ways to use Lithium Drums (as a plugin in a DAW, or as a standalone app) and lets the user pick the standalone app, VST3, CLAP (and AU on macOS):

| System | Installer | Built by | Installs to |
|---|---|---|---|
| Linux | `Lithium_Drums-<version>-linux-x86_64.tar.gz`: unpack, double-click "Install Lithium Drums" (its own window, `tools/installer/`) | `scripts/package.sh` | the home folder, no password: `~/.vst3`, `~/.clap`, `~/.local/lib/lithium-drums` plus an app-menu entry |
| Windows | `Lithium_Drums-<version>-windows-x86_64-setup.exe` (Inno Setup, `packaging/windows/LithiumDrums.iss`) | `scripts/package.ps1` (needs Inno Setup 6 or 7) | `Program Files`, `Common Files\VST3`, `Common Files\CLAP` |
| macOS | `Lithium_Drums-<version>-macos-universal.pkg` (the Installer app, `packaging/macos/`) | `scripts/package.sh` | `/Applications`, `/Library/Audio/Plug-Ins/{VST3,CLAP,Components}` |

Running the Linux installer again offers Update and Remove; Remove deletes only what it installed (it keeps a list in `~/.local/lib/lithium-drums/install.json`), never kits, presets or settings. It also runs from a terminal: `./"Install Lithium Drums" --install` (or `--remove`).

`.github/workflows/release.yml` builds all three on GitHub's machines: run it from the Actions tab, or push a version tag (`v1.0.0`) to get a draft release with the installers attached. Signing is optional, and the workflow's comments list the secrets and variables that turn it on; without them the installers are built unsigned. On Windows, SignPath Foundation signs the programs and then the installer for free (see the [Code signing policy](#code-signing-policy)); `package.ps1 -StageOnly` and `-FromStaging` leave room for that between building and packaging, `packaging/windows/signpath.ps1` moves the files, and `packaging/windows/signpath-artifact-configuration.xml` is the configuration to give SignPath. On macOS, signing and notarization need a paid Apple Developer account; with it, the app, the plugins and `LithiumImport` in both the .pkg and the .zip are signed, and both files are notarized.

The icon and the installers' artwork (`assets/icon/`) are drawn from the same code as the header's logo (`src/ui/Logo.cpp`); after changing it, run `scripts/make-icons.sh` (needs ImageMagick).

### Tests

```
build/release/LithiumDrumsTests                    # engine, loader, streaming, presets, the importers, processor and UI hit-testing
build/release/LithiumHostSmokeTest_artefacts/Release/LithiumHostSmokeTest   # loads the VST3 like a host
build/release/LithiumDrumsTests --measure-kit "<kit folder>"   # plays a real kit and reports its memory use
build/release/LithiumDrumsTests --measure-kit "<kit folder>" --stream --stress 30 --cold   # streams it, under load, from a cold cache
build/release/LithiumDrumsTests --measure-kit "<kit folder>" --stream --stress 30 --offline  # as fast as it can, like a DAW export: must have 0 dropouts
build/release/LithiumDrumsTests --measure-kit "<kit folder>" --stress 30 --full-mix       # with every effect and all the shaping switched on
build/release/LithiumDrumsTests --measure-kit "<kit folder>" --map roland-vdrums           # through the Roland map, sweeping the hi-hat pedal and snare position
build/release/LithiumDrumsTests --midi-audit                                               # every installed kit against every MIDI map, and every articulation played once
build/release/LithiumDrumsTests --swap-audit                                               # every installed kit's pieces swapped into every other kit, then a few played
build/release/LithiumDrumsTests --fx-cost                                                  # what each effect costs, as a share of a core
build/release/LithiumDrumsTests --emulation-compare "<kit folder>" [--out <folder>]        # emulated overheads and room against a kit's real ones
```

The tests use a small synthesized kit that the build generates, so they don't need the real kits.

To build and run them on Windows without a Windows machine, start `.github/workflows/windows-tests.yml` ("Windows tests") from the Actions tab. It's separate from the release workflow, which doesn't build the tests on Windows.

[pluginval](https://github.com/Tracktion/pluginval) checks the plugin the way hosts use it. The release workflow runs it at strictness 10 on every system, on the VST3 and on macOS also on the AU, and stops if it fails. To run it here:

```
pluginval --strictness-level 10 --validate "build/release/LithiumDrums_artefacts/Release/VST3/Lithium Drums.vst3"
```

### Re-rendering the kit images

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
