#pragma once

#include <juce_core/juce_core.h>

#include <functional>
#include <vector>

// Models strokes a library never recorded (rimshots, sidesticks, edge hits) on
// its snares and toms from the ones it did record, on every one of the kit's
// mics.
//
// Nothing is borrowed from another drum. What the model learns from the
// kit's own hits:
//   - how a sound at the drum's close mic reaches each of the other mics
//     (level, delay, bleed and room), from all of the hits together;
//   - the frequencies the drum rings at.
//
// A rimshot is a recorded hit, a little brighter, with the ring and the crack
// of the rim added. An edge hit is a recorded hit with less of the drum's
// lowest note and more of the ones above it. A sidestick is the click of the
// stick and the drum's overtones, damped by the hand lying on the head,
// played through the learned paths to the mics, with the wires rattling as
// they do in the kit's quiet hits.
//
// This is the Extended Articulations expansion: the user adds it to the kits they
// want, on the Library page. Nothing is downloaded; the strokes are made here,
// from the kit that's installed, into a folder beside it (modeledStrokesFile()
// in KitManifest.h). The kit itself is never touched. Which strokes for which
// kits: assets/import-maps/ModeledStrokes.json. See docs/packs.md.

namespace lithium::importer
{

struct StrokeRecipe
{
    struct Stroke { juce::String pieceId, pieceName, id, name; bool isTom = false; };

    juce::String kitId, kitName, packId;
    int version = 0;                      // strokes made with a lower one are out of date
    std::int64_t diskBytes = 0;           // about what they take
    std::vector<Stroke> strokes;
    juce::var pieces;                     // how to make them

    juce::String summary() const;         // "snare rimshot, sidestick; tom rimshot, edge"

    static StrokeRecipe fromJson (const juce::var&);
};

/** Every kit the expansion has strokes for. */
const std::vector<StrokeRecipe>& strokeRecipes();
const StrokeRecipe* findStrokeRecipe (const juce::String& kitId);

enum class StrokeState { none, outdated, made };
StrokeState strokeState (const juce::File& kitFolder, const StrokeRecipe&);

/** Makes a kit's strokes, replacing any it has. Takes some seconds, on
    whatever thread calls it (never the audio thread). progress gets 0..1, from
    several threads; returning false stops it, and leaves what was there. */
juce::Result makeStrokes (const juce::File& kitFolder, const StrokeRecipe&, const std::function<bool (double)>& progress = {});

/** Deletes a kit's strokes. False if some files couldn't be deleted. */
bool removeStrokes (const juce::File& kitFolder);

} // namespace lithium::importer
