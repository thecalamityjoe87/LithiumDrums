<p align="center"><img src="assets/icon/icon-128.png" alt="Lithium Drums icon" width="96"></p>

<h1 align="center">Lithium Drums</h1>

A free, open-source drum sampler with real recorded kits, a full mixer and 1,150 grooves played by human drummers.

VST3, CLAP, AU and standalone · Linux, Windows and macOS

[Features](#features) · [Install](#install) · [Get started](#get-started) · [User guide](#user-guide) · [Kits and grooves](#kits-and-grooves) · [Building](#building-from-source) · [License](#license) · [Privacy](#privacy)

![The Kit page, with a drum kit on stage in a studio](docs/images/kit.jpg)

## Features

- **19 kits from 14 free libraries**, downloaded from inside the app. Nearly all are multi-mic acoustic recordings; one is a synthesized drum machine.
- **Build your own kit** by swapping in a snare, tom or cymbal from any other kit.
- **Shape each drum** with tuning, envelope, tone, compression and its own mic balance.
- **Mix inside the plugin** with an EQ on every channel, reverbs, delay and a master chain, or send drums to 16 stereo outputs in your DAW.
- **Drag grooves into your project** as MIDI, or record your own.
- **Play it from an electronic kit**, with maps for Roland V-Drums and Alesis, continuous hi-hat and positional sensing.

| | |
|---|---|
| ![Swapping pieces](docs/images/slots.png) | ![The Mixer page](docs/images/mixer.png) |
| ![The Edit page](docs/images/edit.png) | ![The Grooves page](docs/images/grooves.png) |

## Install

Download the installer for your system from [Releases](../../releases):

- **Linux:** unpack the `.tar.gz` and double-click "Install Lithium Drums". No password needed.
- **Windows:** run the `.exe`. If SmartScreen warns you, click "More info", then "Run anyway".
- **macOS:** open the `.pkg`. If macOS blocks it, go to System Settings › Privacy & Security and click "Open Anyway".

The warnings appear because the installers aren't signed.

## Get started

1. Open the standalone app, or rescan plugins in your DAW and add Lithium Drums to an instrument track.
2. Download a kit in the **Library**, which opens the first time you run it. The Basalt Kits are a good first choice: 90 MB, with 22 presets. For rock and metal, try CrocellKit or Naked Drums.
3. Click a drum, play a groove, or connect a MIDI keyboard or e-kit.

If something doesn't work, please [open an issue](../../issues).

## User guide

- [Choosing a sound](docs/guide.md#choosing-a-sound)
- [Swapping pieces](docs/guide.md#swapping-pieces)
- [Shaping a drum](docs/guide.md#shaping-a-drum)
- [Mixing and effects](docs/guide.md#mixing-and-effects)
- [Grooves](docs/guide.md#grooves)
- [MIDI and electronic kits](docs/guide.md#midi-and-electronic-kits)
- [Audio settings](docs/guide.md#audio-settings-in-the-standalone-app)
- [Installing kits](docs/guide.md#installing-kits)
- [Memory and streaming](docs/guide.md#memory-and-streaming)
- [Where files are kept](docs/guide.md#where-files-are-kept)

## Kits and grooves

These libraries are other people's work, and they're not in this repository. Lithium Drums downloads them from their authors' sites. If you've already downloaded one yourself, [convert it with LithiumImport](docs/guide.md#installing-kits).

| Library | Download | License |
|---|---|---|
| Aasimonster 2.1 (DrumGizmo) | 2.4 GB | CC BY 4.0 |
| AVL Drumkits, as the Basalt Kits | 90 MB | CC BY-SA 3.0 |
| Big Rusty Drums 1.100 (Karoryfer) | 620 MB | CC0 |
| CrocellKit 1.1 (DrumGizmo) | 5.6 GB | CC BY 4.0 |
| DRSKit 2.1 (DrumGizmo) | 2.8 GB | CC BY 4.0 |
| FreePats Synth Drums | 2 MB | CC0 |
| MuldjordKit 3 (DrumGizmo) | 2.5 GB | CC BY 4.0 |
| Naked Drums (Wilkinson Audio) | 2.5 GB | CC BY 4.0 |
| Open Source Drum Kit (Real Music Media) | 530 MB | Public domain |
| Salamander Drumkit | 360 MB | CC BY-SA 3.0 |
| ShittyKit 1.2 (DrumGizmo) | 370 MB | CC BY 4.0 |
| SM Drums 1.2 | 2.4 GB | No license text; free to use in your productions |
| Tchimera Drum Kit (Tchackpoum) | 800 MB | CC BY-SA 4.0 |
| Virtuosity Drums 0.925 | 1.2 GB | CC0 |
| Groove MIDI Dataset (Google Magenta) | 3 MB | CC BY 4.0 |

**Using them in your music:** the kits' authors ask for credit when you publish music made with them. You'll find the credits under **About and credits** in the menu. The share-alike (BY-SA) licenses apply to the kits themselves, not to your music.

**Sharing the converted kits:** pass BY-SA kits on only under the same license, and don't pass on SM Drums.

## Building from source

You need CMake 3.25+, Ninja and a C++20 compiler. On Linux, [install JUCE's dependencies](docs/development.md) first.

```
scripts/build.sh release
```

The result is in `build/release/`. More for developers:

- [Building, packaging and testing](docs/development.md)
- [Kit format and importers](docs/kit-format.md)
- [Streaming](docs/streaming.md)
- [Mixer](docs/mixer.md) and [effects](docs/fx.md)
- [MIDI maps and e-kits](docs/midi.md)
- [Grooves](docs/grooves.md)
- [Library downloads](docs/packs.md)
- [Rendering the kit pictures](docs/artwork.md)

## License

Copyright (C) 2026 Isaac Joseph ([Calamity Audio](https://github.com/thecalamityjoe87)). Lithium Drums is free software under the [GNU AGPLv3](LICENSE), and comes with no warranty.

Also included:

- The Seminar Room reverb is from the HOMULA-RIR dataset (Politecnico di Milano, CC BY 4.0). The other reverb spaces are our own, under CC0.
- The fonts, Barlow, Barlow Condensed and IBM Plex Mono, are under the SIL Open Font License.
- Licenses for JUCE and the other built-in code are in `THIRD-PARTY-NOTICES.txt`, which comes with each download.

Product and company names, such as Ludwig, Zildjian, Roland and Alesis, are trademarks of their respective owners. They're used only to identify the recorded gear and compatible hardware. Lithium Drums isn't affiliated with or endorsed by these companies.

## Privacy

Lithium Drums sends no information about you or your use of it. It connects to the internet when you download a kit or groove library from its authors' site, when you open a link in your web browser, when you click Update to download a new version from GitHub, and, at most once a day, to ask GitHub whether there is one. You can turn that check off in Settings.
