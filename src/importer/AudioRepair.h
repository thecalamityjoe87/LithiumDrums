#pragma once

#include "KitWriter.h"

#include <memory>
#include <vector>

// Repairs for faults in a library's own recordings: a buzz in a drum's ring,
// or a noise late in its tail. Which recordings, and what's wrong with them,
// is in the library's mapping ("repairs", see docs/kit-format.md).
//
// The library's files are never touched. Each repaired recording is written
// to a temporary file that stands in for the original while the pack is made.

namespace lithium::importer
{

/** Repairs the recordings a mapping lists, for those the pack's kits use, and
    puts them in pack.addedAudio. The files last as long as the TemporaryFiles
    do, so keep them until the pack is written. repaired gets the recordings'
    names. A listed one the library doesn't have is a warning. */
juce::Result repairAudio (const juce::var& repairs, PackModel& pack, std::vector<std::unique_ptr<juce::TemporaryFile>>& files,
                          juce::StringArray& repaired);

} // namespace lithium::importer
