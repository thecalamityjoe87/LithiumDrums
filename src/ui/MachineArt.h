#pragma once

#include "engine/Kit.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <vector>

// The drum machine stage: what a kit of synthesized sounds is drawn as, instead
// of a drum kit in a room. One picture shows the machine on its desk
// (assets/renders/machine/machine.webp), and every key has a cutout of itself
// (for clicks and the selection's glow) and a picture of it lit (drawn over it
// when it's played). machine.json places them. assets/blender-machine.py
// renders them and scripts/make-machine.py cuts them out.
//
// A key belongs to a slot of the Kit tab's Pieces view (see KitSlots.h), not
// to a piece, so a piece swapped into the slot plays from its key. The hi-hat
// has two keys, for its closed and open hits. kitart::isMachine() says which
// kits are drawn this way.

namespace lithium::machineart
{

struct Key
{
    int slot = -1;                        // of kitslots::all()
    juce::String articulation;            // a standard name (see Articulations.h); empty for the piece's first
    juce::Image image, lit;
    juce::Rectangle<int> rect, litRect;   // in the picture's pixels; the lit one is larger, for the lamp and the light around it
};

struct Machine
{
    juce::Image picture;
    float renderScale = 1.5f;             // the picture's pixels per 1x stage pixel
    juce::Rectangle<int> body;            // the machine itself, without the room
    std::vector<Key> keys;
};

/** The machine's pictures (from the image cache). Message thread. */
Machine load();

/** The kit's own id, which says how its stage looks: that of its pieces that
    weren't swapped in. */
juce::String ownKitOf (const KitInfo&);

/** The piece a key plays (its index), or -1 if its slot is empty. */
int pieceFor (const Key&, const KitInfo&) noexcept;

/** The articulation of that piece a key plays, as an index into the piece's. */
int articulationFor (const Key&, const KitPieceInfo&) noexcept;

/** Whether a hit of a piece lights this key, given what its latest hit was
    (EngineFeedback::lastHit): always, except that an open hi-hat lights the
    open key and any other the closed one. */
bool lights (const Key&, const KitPieceInfo&, std::uint64_t lastHit) noexcept;

} // namespace lithium::machineart
