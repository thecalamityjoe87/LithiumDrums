#pragma once

#include "engine/StreamingSettings.h"

#include <array>

#include <juce_data_structures/juce_data_structures.h>

// Per-user settings, shared by every Lithium Drums instance and by the
// LithiumImport tool: where the kits live, how they stream from disk, and
// the MIDI map new instances start with, and how the
// plugin window is shown.

namespace lithium
{

/** Per-user settings, shared by every Lithium Drums instance in the process
    (get one through juce::SharedResourcePointer<Settings>). Message thread. */
class Settings
{
public:
    Settings();

    /** The saved kits folder, or the default. The LITHIUM_KITS_FOLDER
        environment variable overrides both (the tests use it). */
    juce::File getKitsFolder() const;
    void setKitsFolder (const juce::File&);

    /** Linux: $XDG_DATA_HOME (or ~/.local/share)/Lithium Drums/Kits
        macOS: ~/Library/Application Support/Lithium Drums/Kits
        Windows: %LOCALAPPDATA%\Lithium Drums\Kits */
    static juce::File getDefaultKitsFolder();

    /** Streaming mode, preload size and cache folder. The environment
        variables LITHIUM_STREAMING and LITHIUM_CACHE_FOLDER override the mode
        and the folder. */
    StreamingSettings getStreaming() const;
    void setStreamingMode (StreamingMode);
    void setPreloadFrames (int);

    /** Linux: $XDG_CACHE_HOME (or ~/.cache)/Lithium Drums/Stream Cache
        macOS: ~/Library/Caches/Lithium Drums/Stream Cache
        Windows: %LOCALAPPDATA%\Lithium Drums\Stream Cache */
    static juce::File getDefaultCacheFolder();

    /** The MIDI map new instances start with, as saved by "Set as default"
        (a map's JSON), or empty for the factory default (Kit default). See
        midimaps::loadDefault(), which also applies LITHIUM_MIDI_MAP. */
    juce::String getDefaultMidiMap() const;
    void setDefaultMidiMap (const juce::String& json);

    /** The size the plugin window opens at, in percent of its designed size. */
    int getWindowSize() const;
    void setWindowSize (int percent);

    /** Whether the UI is drawn with OpenGL (see LithiumDrumsEditor). */
    bool getGpuRendering() const;
    void setGpuRendering (bool);

    /** The update check (see UpdateChecker): whether it's on, when it last
        looked, the latest version it found, and the one the user skipped. */
    bool getCheckForUpdates() const;
    void setCheckForUpdates (bool);
    juce::Time getLastUpdateCheck() const;
    void setLastUpdateCheck (juce::Time);
    juce::String getLatestVersion() const;
    void setLatestVersion (const juce::String&);
    juce::String getSkippedVersion() const;
    void setSkippedVersion (const juce::String&);

    /** The version being installed, from the standalone app quitting for it
        until it opens again (see UpdateInstaller). */
    juce::String getInstallingVersion() const;
    void setInstallingVersion (const juce::String&);

    /** Where saved MIDI maps go: a "MIDI Maps" folder next to the default
        kits folder. LITHIUM_MIDI_MAPS_FOLDER overrides it. */
    static juce::File getMidiMapsFolder();

    /** Where groove packs live: a "Grooves" folder next to the default kits
        folder. LITHIUM_GROOVES_FOLDER overrides it. */
    static juce::File getGroovesFolder();

    /** Where the user's presets go: a "Presets" folder next to the default
        kits folder. LITHIUM_PRESETS_FOLDER overrides it. */
    static juce::File getPresetsFolder();

    /** Where factory presets are installed, read-only: the system-wide data
        folder (/usr/share/lithium-drums/presets on Linux, or for a per-user
        install without it, "Factory Presets" beside the default kits folder;
        /Library/Application Support/Lithium Drums/Presets on macOS,
        %PROGRAMDATA%\Lithium Drums\Presets on Windows).
        LITHIUM_FACTORY_PRESETS_FOLDER overrides it. */
    static juce::File getFactoryPresetsFolder();

    /** The preload sizes offered in the settings, in frames. */
    static constexpr std::array<int, 4> preloadChoices { 8192, 16384, 32768, 65536 };
    static constexpr int defaultPreloadFrames = 16384;

    /** The window's sizes, in percent. */
    static constexpr int minWindowSize = 75, maxWindowSize = 200, defaultWindowSize = 100;

private:
    // Declared before the file, which keeps a pointer to it: members are
    // constructed in declaration order and destroyed in reverse.
    juce::InterProcessLock lock { "LithiumDrumsSettings" };
    std::unique_ptr<juce::PropertiesFile> file;
};

} // namespace lithium
