#pragma once

#include "engine/Kit.h"

// The real drums and cymbals behind the kits' pieces ("Ludwig 22x14,
// 1968"), from assets/kit-gear.json. It's built into the plugin rather than
// kept in the kits, so kits that are already installed have it too. Where each
// one was found is in docs/kit-gear.md.

namespace lithium::gear
{

/** The make, model and size of a piece, to go under its name; empty if not known.
    The kit is the one the piece was recorded in, never a preset. */
juce::String modelOf (const juce::String& kitId, const juce::String& pieceId);

/** The same for a piece of the loaded kit, which may have been swapped in from
    another one. */
juce::String modelOf (const KitPieceInfo&);

} // namespace lithium::gear
