# Building Lithium Drums

How to build, package and test it. For the kit pictures, see [artwork.md](artwork.md).

## Building

You need CMake 3.25+, Ninja and a C++20 compiler. JUCE, the CLAP extensions and the LZMA SDK (for unpacking 7z downloads) are downloaded by CMake on the first configure.

On Linux, install JUCE's dependencies first (Debian/Ubuntu package names):

```
sudo apt install build-essential cmake ninja-build libasound2-dev libjack-jackd2-dev \
    libfreetype-dev libfontconfig1-dev libx11-dev libxcomposite-dev libxcursor-dev \
    libxext-dev libxinerama-dev libxrandr-dev libxrender-dev libxi-dev libgl-dev libegl-dev libcurl4-openssl-dev
```

Then:

```
scripts/build.sh release      # or: debug
```

The script just runs `cmake --preset <name>` and `cmake --build --preset <name>`. Output lands in `build/<preset>/`. The build runs one compile per 2.5 GB of RAM, since JUCE's sources take a lot of memory to compile and a compile per core can run a machine out of it. On Windows, run the same presets from a Visual Studio developer prompt. On macOS, install Ninja with Homebrew.

To try a build, run the standalone app from `build/release/LithiumDrums_artefacts/Release/Standalone/`. To use the plugin in a DAW, point the DAW at the build folder, or copy (or symlink) `VST3/Lithium Drums.vst3` into `~/.vst3` and `CLAP/Lithium Drums.clap` into `~/.clap`. Configuring with `-DLITHIUM_COPY_PLUGINS=ON` makes the build copy them for you.

## Packaging and installers

Each system gets a graphical installer that shows the two ways to use Lithium Drums (as a plugin in a DAW, or as a standalone app) and lets the user pick the standalone app, VST3, CLAP (and AU on macOS):

| System | Installer | Built by | Installs to |
|---|---|---|---|
| Linux | `Lithium_Drums-<version>-linux-x86_64.tar.gz`: unpack, double-click "Install Lithium Drums" (its own window, `tools/installer/`) | `scripts/package.sh` | the home folder, no password: `~/.vst3`, `~/.clap`, `~/.local/lib/lithium-drums` plus an app-menu entry |
| Windows | `Lithium_Drums-<version>-windows-x86_64-setup.exe` (Inno Setup, `packaging/windows/LithiumDrums.iss`) | `scripts/package.ps1` (needs Inno Setup 6 or 7) | `Program Files`, `Common Files\VST3`, `Common Files\CLAP` |
| macOS | `Lithium_Drums-<version>-macos-universal.pkg` (the Installer app, `packaging/macos/`) | `scripts/package.sh` | `/Applications`, `/Library/Audio/Plug-Ins/{VST3,CLAP,Components}` |

Running the Linux installer again offers Update and Remove; Remove deletes only what it installed (it keeps a list in `~/.local/lib/lithium-drums/install.json`), never kits, presets or settings. It also runs from a terminal: `./"Install Lithium Drums" --install` (or `--remove`).

`.github/workflows/release.yml` builds all three on GitHub's machines: run it from the Actions tab, or push a version tag (`v1.0.0`) to get a draft release with the installers attached. The Windows installer is unsigned. On macOS, signing and notarization are optional and need a paid Apple Developer account; the workflow's comments list the secrets that turn them on. With them, the app, the plugins and `LithiumImport` in both the .pkg and the .zip are signed, and both files are notarized.

The icon and the installers' artwork (`assets/icon/`) are drawn from the same code as the header's logo (`src/ui/Logo.cpp`); after changing it, run `scripts/make-icons.sh` (needs ImageMagick).

## Tests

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
