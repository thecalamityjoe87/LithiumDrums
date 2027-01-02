# Using Lithium Drums

- [Choosing a sound](#choosing-a-sound)
- [Swapping pieces](#swapping-pieces)
- [Shaping a drum](#shaping-a-drum)
- [Mixing and effects](#mixing-and-effects)
- [Grooves](#grooves)
- [MIDI and electronic kits](#midi-and-electronic-kits)
- [Audio settings in the standalone app](#audio-settings-in-the-standalone-app)
- [Installing kits](#installing-kits)
- [Memory and streaming](#memory-and-streaming)
- [Window size and GPU rendering](#window-size-and-gpu-rendering)
- [Updates](#updates)
- [Where files are kept](#where-files-are-kept)

"The menu" below means the one at the top right of the header.

## Choosing a sound

![The Library page](images/library.png)

Open the **Library** with the button beside the preset box. Pick a kit, a style, or one of your own lists on the left, and its presets appear on the right.

- Click a preset to load it. The up and down arrow keys load the next one, so you can compare presets while a groove plays.
- Click a drum in the picture to hear the kit.
- Search looks through every kit and preset. The tags under it narrow the list by sound, such as Dry, Punchy or Warm.
- The **?** beside a preset describes it. The star marks it as a favorite.
- Right-click a preset to add it to a collection. You can also rename, tag or delete your own presets there.
- Right-click a collection to pin, rename or delete it.
- The back button or Esc returns to the page you came from.

The preset box in the header switches sounds from any page. The arrows beside it step through presets, and the crossing arrows inside it pick one at random. An asterisk means the sound has changed since it was saved.

**Save as...** saves your own preset. In a DAW, the factory presets are also in the host's preset list; "Custom" there stands for any other sound.

The undo and redo buttons cover controls, kits, presets and swapped pieces, up to 100 steps. The shortcuts are Ctrl+Z and Ctrl+Shift+Z (Cmd on a Mac), though many DAWs keep those keys for themselves.

## Swapping pieces

![The Pieces view](images/slots.png)

On the Kit page, click a drum to hear and select it. Clicking nearer its top plays a harder hit.

Click **Pieces** to see the kit as 24 slots. You can replace any piece with the same kind of piece from another installed kit, or fill empty slots with extra toms, cymbals or percussion.

- The play button in a slot's list lets you hear a piece before you use it.
- The button in a slot's corner opens the piece browser, with pictures, search and every hit a piece has.
- **Ambience follows piece** also brings the piece's own overhead and room sound.

The real make, model and size are shown where they're known. [kit-gear.md](kit-gear.md) lists them all.

## Shaping a drum

![The Edit page](images/edit.png)

The Edit page works on the selected drum: velocity response, tuning, pitch bend, tone filter, envelope, transient shaper, saturation and compressor.

The Mics card sets how much the close, overhead and room mics hear that drum. If a kit was recorded without overheads or a room mic, they can be emulated from its other mics.

## Mixing and effects

![The Mixer page](images/mixer.png)

Every drum has a mixer channel, and so do the overheads, the room mics, the effect returns and the master. Select a channel to see its EQ, pan, width and sends.

To send drums to separate tracks in a DAW, enable the plugin's 16 stereo aux outputs in the host, then choose an output for each channel in the Mixer. Several channels can share one.

![The FX page](images/fx.png)

Any channel can send to three effects:

- **Room:** a convolution reverb with 14 spaces, including rooms, plates, springs, and gated and reverse reverbs.
- **Plate:** an algorithmic reverb.
- **Delay:** can sync to the project tempo.

Each can duck while the drums play. The master bus has an EQ, glue and crush compressors, saturation, a transient shaper, Heat & Air and a limiter.

The plugin adds no latency unless you turn on the limiter's lookahead, which adds 2 ms and reports it to the host.

## Grooves

![The Grooves page](images/grooves.png)

Pick a style and a groove, then click a phrase or fill to hear it on the loaded kit. The crossing arrows beside the search field play a random one.

- Set the tempo to **Host** to follow your project.
- Drag a tile, or the **Drag MIDI** handle, onto a track to get its MIDI. It's written for the MIDI map you're using.
- **Rec** records your own playing, with a count-in and click. Takes are kept under My Takes.
- **Import** adds a folder of your own MIDI grooves. See [grooves.md](grooves.md).

## MIDI and electronic kits

![The MIDI panel](images/midi.png)

Every kit uses the same MIDI map, Lithium Standard, so switching kits never changes what your notes play. It's General MIDI plus fixed notes for the other hits. Notes 85-92 choke the cymbals.

Open **MIDI mapping** in the menu to:

- see what each note plays
- switch to General MIDI, a library's own map, or a map for Roland V-Drums or Alesis kits
- use **Learn** to assign a hit to a pad or key
- set velocity curves for the whole kit, a drum or a single hit
- save a map, or make it the default for new instances (in the ... menu beside the map)

![The E-Drums view](images/edrums.png)

The E-Drums view calibrates the hi-hat pedal and pads. Lithium Drums supports continuous hi-hat opening, foot chicks and splashes, and positional sensing on snare, ride and toms.

E-kit settings belong to the MIDI map, so loading a preset never changes them. More detail is in [midi.md](midi.md).

## Audio settings in the standalone app

Choose your audio output and MIDI input under Options › Audio/MIDI Settings.

- **Linux:** ALSA or JACK, including PipeWire's JACK support.
- **Windows:** WASAPI, DirectSound or ASIO. ASIO has the lowest latency; use your interface's own driver, or ASIO4ALL.
- **macOS:** Core Audio.

## Installing kits

In the Library, kits you don't have yet are under **Get more**. Click **Download** and Lithium Drums fetches the kit from its authors' site, converts it and deletes the download. The Grooves page does the same for the grooves.

You can also do it from a terminal:

```
LithiumImport --list-packs
LithiumImport --install <id>      # or: all
```

If you've already downloaded a library, unpack it and run `LithiumImport <folder>`. For CrocellKit, use the `CrocellKit` folder inside the zip. For Open Source Drum Kit, use `the-open-source-drumkit-master`. If the download and your kits folder are on the same drive, the kit takes no extra space, and you can delete the download afterwards.

[packs.md](packs.md) explains how downloads work.

## Memory and streaming

Kits over 512 MB stream from disk. The first time you load one, the header says "Caching" for a few seconds while its audio is decoded. The cache takes about as much disk space as the whole kit would take in RAM. After that, the kit loads almost immediately.

**Settings** in the menu has the streaming mode, the preload size and a button to clear the cache. Muting a mic for a couple of seconds unloads it from memory. [streaming.md](streaming.md) has the details.

## Window size and GPU rendering

Open **Display** in the menu and drag **Size**, in steps of 5% from 75% to 200%, or as large as your screen allows. New windows open at that size. Dragging the window's corner changes only that window.

On Linux, **GPU rendering** draws the window with OpenGL, which takes less CPU and looks smoother. It's off to start with. If it doesn't work on your computer, it switches itself off again. On Windows the GPU is always used.

## Updates

When a new version is out, the menu button gets a dot and the menu starts with **Update available**. Click it, then **Update**, to download it and update the standalone app and the plugins together:

- **Standalone app:** it closes, updates and opens again.
- **In a DAW, on Linux:** it's installed right away. Restart your DAW to use it.
- **In a DAW, on Windows or macOS:** the installer opens. On Windows, close your DAW before you click Install in it; on macOS, restart your DAW afterwards.

On macOS, Apple's installer opens for the last step. If you use a zip or a build of your own, you get the download page instead. **Skip** hides the update until the next version.

Lithium Drums looks for a new version at most once a day, when its window opens. To stop that, turn off **Check for updates** in Settings.

## Where files are kept

| | Kits | Stream cache |
|---|---|---|
| Linux | `~/.local/share/Lithium Drums/Kits` | `~/.cache/Lithium Drums/Stream Cache` |
| macOS | `~/Library/Application Support/Lithium Drums/Kits` | `~/Library/Caches/Lithium Drums/Stream Cache` |
| Windows | `%LOCALAPPDATA%\Lithium Drums\Kits` | `%LOCALAPPDATA%\Lithium Drums\Stream Cache` |

You can change the kits folder in Settings. The `Grooves` and `Presets` folders sit next to it. Each preset is one `.lithiumpreset` file.
