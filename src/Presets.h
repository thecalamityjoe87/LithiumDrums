#pragma once

#include "Settings.h"
#include "engine/PieceSwap.h"

#include <juce_data_structures/juce_data_structures.h>

#include <vector>

// Presets: the whole sound of the plugin saved under a name. A preset holds
// the kit (by id, with its folder as a fallback), the pieces swapped in from
// other kits, and every parameter: the mixer, the reverb and each piece's
// shaping. It doesn't hold the MIDI map (that's the player's setup, not the
// sound) or the Grooves page's state.
//
// Presets are files, one per preset, named after the preset:
//
//   <user presets folder>/Rock Room.lithiumpreset
//   <factory presets folder>/Rock/Arena Thunder.lithiumpreset   (read-only)
//
// Factory presets are grouped by style in subfolders; the folder's name is
// the group. They're built from recipes by tools/presetgen. The file is XML,
// so it can be read and diffed by hand.

namespace lithium::kitlibrary
{
struct Library;
}

namespace lithium::presets
{

inline constexpr auto fileExtension = ".lithiumpreset";
// 2: a kit preset's own changes (its levels, pans, tunings and decays) are
//    in the parameters, where the kit starts them; version 1 files played
//    them inside the kit, under the parameters (see params::addKitStarts).
// 3: the piece parameters are in the Kit tab's order (1.0); earlier files
//    have them in the kit's own order (see params::moveFromLegacyOrder).
inline constexpr int formatVersion = 3;

struct Entry
{
    juce::String name;
    juce::File file;
    bool factory = false;
    juce::String group;                    // a factory preset's style ("Rock"), from its subfolder
};

/** Every preset: the user's sorted by name, then the factory ones sorted by
    group and then name. */
std::vector<Entry> scan();

/** What a preset file holds. */
struct Contents
{
    juce::String kitId, kitPath, kitName;
    juce::String description;              // optional: what the preset is for
    juce::StringArray tags;                // optional: what it sounds like ("Dry", "Punchy")
    PieceSwaps swaps;
    juce::ValueTree parameters;            // the parameters' state, as the APVTS keeps it
    int version = formatVersion;           // the format the file was saved in
};

juce::Result read (const juce::File&, Contents&);
juce::Result write (const juce::File&, const Contents&);

/** The kit a preset plays, as saved in it. */
struct KitRef
{
    juce::String id, path, name;
};

/** Reads just the kit a preset plays (only the file's outer element, so it's
    quick enough to call for every preset when listing them). Empty if the
    file isn't a preset. */
KitRef readKit (const juce::File&);

/** What the preset menu shows and filters by, from the outer element too. */
struct Details
{
    KitRef kit;
    juce::String description;
    juce::StringArray tags;
};

Details readDetails (const juce::File&);

/** Tags as the user types them ("Dry, punchy") or as a file holds them:
    trimmed, without empty ones or repeats (whatever their case). */
juce::StringArray parseTags (const juce::String& commaSeparated);

/** Changes only the tags of one of the user's presets. */
juce::Result writeTags (const juce::File&, const juce::StringArray& tags);

/** Whether the kit a preset plays, found the way loading the
    preset finds it. */
bool isKitInstalled (const KitRef&, const kitlibrary::Library&);

/** The preset's name: its file name. */
juce::String nameOf (const juce::File&);

/** Whether a preset is a factory one (and so can't be renamed, overwritten or deleted). */
bool isFactory (const juce::File&);

/** The file a user preset of this name is saved to. The name is made safe
    for a file name; empty if nothing is left of it. */
juce::File userFileFor (const juce::String& name);

} // namespace lithium::presets
