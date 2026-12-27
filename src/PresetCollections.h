#pragma once

#include <juce_core/juce_core.h>

#include <functional>
#include <vector>

// The user's own ways of sorting presets: favorites, and named collections
// ("My album", "Live set"). They hold your presets and factory ones alike,
// so they can't be folders; they're lists of preset keys in one JSON file,
// Collections.json in the user presets folder. Tags are different: they
// describe the sound, so they're saved in the presets themselves (Presets.h).

namespace lithium::presets
{

struct Collection
{
    juce::String name;
    bool pinned = false;            // listed before the others
    juce::StringArray keys;         // see keyFor()

    bool operator== (const Collection&) const = default;
};

struct Collections
{
    juce::StringArray favorites;    // preset keys
    std::vector<Collection> list;   // pinned ones first, each part by name

    bool isFavorite (const juce::String& key) const         { return favorites.contains (key); }
    void setFavorite (const juce::String& key, bool);

    Collection* find (const juce::String& name);

    /** Adds an empty collection. False if the name is empty or taken
        (whatever its case). */
    bool add (const juce::String& name);
    bool rename (const juce::String& name, const juce::String& newName);
    void remove (const juce::String& name);
    void setPinned (const juce::String& name, bool);
    void setMember (const juce::String& name, const juce::String& key, bool);

    /** Follows a preset that was renamed; an empty new key forgets it. */
    void replaceKey (const juce::String& oldKey, const juce::String& newKey);

private:
    void sort();
};

/** How collections refer to a preset, so they still find it after the presets
    folder moves or on another computer: "user/Rock Room" or
    "factory/Rock/Arena Thunder". */
juce::String keyFor (const juce::File& preset);

/** Reads the saved collections: empty if there are none. */
Collections loadCollections();

/** Reads the collections, changes them and writes them back, so that two
    plugin windows open at once don't undo each other's changes. A damaged
    file is kept as Collections.json.damaged rather than overwritten.
    Message thread. */
juce::Result editCollections (const std::function<void (Collections&)>& change);

} // namespace lithium::presets
