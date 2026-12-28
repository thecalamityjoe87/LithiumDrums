#pragma once

#include "KitLibrary.h"
#include "Presets.h"
#include "packs/PackInstaller.h"

// What the Library page shows: every kit library, installed or not, with its
// kits and the sound presets made for them. A preset plays one kit, so it
// belongs to the library that kit comes from; that's how someone new finds
// the presets (pick a kit, see its sounds) and sees what a download brings.

namespace lithium
{

struct LibraryIndex
{
    struct Kit
    {
        KitSummary summary;             // for one that isn't installed, only what the catalog knows
        juce::File folder;              // empty if it isn't installed
        juce::String finish;            // the kit id whose finish it's drawn in (its base kit's, for a kit preset)

        const juce::String& name() const noexcept    { return summary.credits.name; }
    };

    /** One content pack: installed, or one the catalog can download. */
    struct Shelf
    {
        kitlibrary::Pack pack;                            // id "" for the kits that aren't in a pack
        const packs::CatalogPack* missing = nullptr;      // set if it isn't installed
        std::vector<Kit> kits;                            // kits, then kit presets
        juce::StringArray styles;                         // of its factory presets, the commonest first
        int numPresets = 0;

        const Kit* findKit (const juce::String& name) const;
    };

    struct Preset
    {
        presets::Entry entry;
        presets::Details details;
        juce::String key;               // see presets::keyFor()
        int shelf = -1;                 // -1: its kit isn't in any library known here
        juce::String kitName;           // its kit's name on that shelf
        bool available = false;         // its kit is installed, so it can be loaded

        bool hasTag (const juce::String& tag) const    { return details.tags.contains (tag, true); }
        bool inStyle (const juce::String& style) const { return entry.group.equalsIgnoreCase (style) || hasTag (style); }
    };

    std::vector<Shelf> shelves;         // installed ones by name, then the others, the recommended one first
    std::vector<Preset> presets;        // in presets::scan()'s order
    juce::StringArray styles;           // every factory style, by name

    int findShelf (const juce::String& packId) const;             // -1 if there's none
    int findShelfWithKit (const juce::String& kitName) const;
    int findShelfWithKit (const juce::File& kitFolder) const;
    bool anyInstalled() const;

    /** The pack a new user is pointed to: a small download with many presets. */
    static constexpr auto recommendedPack = "basalt-kits";

    /** Reads the kits and presets folders. Message thread. */
    static LibraryIndex read (const juce::File& kitsFolder);

    static LibraryIndex make (const kitlibrary::Library&, const std::vector<presets::Entry>&, const std::vector<packs::CatalogPack>&);
};

} // namespace lithium
