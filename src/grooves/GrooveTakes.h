#pragma once

#include "GrooveLibrary.h"

// The user's own recordings, kept as a groove pack like any other ("My
// Takes", in the "Recorded Takes" folder of the grooves folder), so the
// Grooves page lists, plays and exports them the way it does the rest.
// Notes are written in the Lithium Standard map, which has a note for every
// hit any kit can play. Message thread only.

namespace lithium::grooves
{

inline constexpr auto takesPackId = "lithium-takes";

/** Where takes are kept. Imports can't write here. */
juce::File takesFolder (const juce::File& groovesFolder);

struct RecordedTake
{
    std::vector<Hit> hits;             // in Lithium Standard's notes
    double bpm = 120.0;
    int numerator = 4, denominator = 4;
};

/** Saves a take as the next "Take <n>". On success, id is the new groove's. */
juce::Result addTake (const juce::File& groovesFolder, const RecordedTake&, juce::String& id);

juce::Result renameTake (const juce::File& groovesFolder, const juce::String& id, const juce::String& newName);

/** Takes a take off the list and moves its MIDI file to the trash. */
juce::Result deleteTake (const juce::File& groovesFolder, const juce::String& id);

} // namespace lithium::grooves
