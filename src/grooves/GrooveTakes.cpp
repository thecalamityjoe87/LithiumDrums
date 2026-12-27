#include "GrooveTakes.h"

#include <cmath>

namespace lithium::grooves
{

namespace
{
    constexpr int ppq = 960;                 // half a millisecond at 120 BPM
    constexpr int noteLengthTicks = ppq / 8;
    constexpr int pedalController = 4;

    juce::File manifestIn (const juce::File& folder)    { return folder.getChildFile ("grooves.json"); }

    juce::var newManifest()
    {
        juce::DynamicObject::Ptr styles = new juce::DynamicObject();
        styles->setProperty ("my-takes", "My Takes");

        juce::DynamicObject::Ptr pack = new juce::DynamicObject();
        pack->setProperty ("format", "lithium-grooves");
        pack->setProperty ("version", 1);
        pack->setProperty ("id", takesPackId);
        pack->setProperty ("name", "My Takes");
        pack->setProperty ("description", "Recorded on the Grooves page.");
        pack->setProperty ("noteMap", "lithium-standard");
        pack->setProperty ("phraseBars", 4);
        pack->setProperty ("styles", styles.get());
        pack->setProperty ("grooves", juce::Array<juce::var>());
        return pack.get();
    }

    /** The manifest as it is on disk now: another instance may have added to it. */
    juce::Result load (const juce::File& folder, juce::var& root)
    {
        const auto file = manifestIn (folder);

        if (! file.existsAsFile())
        {
            root = newManifest();
            return juce::Result::ok();
        }

        if (juce::JSON::parse (file.loadFileAsString(), root).wasOk() && root["grooves"].isArray())
            return juce::Result::ok();

        // Damaged: set aside rather than written over.
        if (! file.moveFileTo (file.getSiblingFile ("grooves.json.damaged").getNonexistentSibling()))
            return juce::Result::fail ("Can't read " + file.getFullPathName());

        root = newManifest();
        return juce::Result::ok();
    }

    juce::Result save (const juce::File& folder, const juce::var& root)
    {
        // Through a temporary file, so a failed write leaves the old list as it was.
        return manifestIn (folder).replaceWithText (juce::JSON::toString (root))
                 ? juce::Result::ok() : juce::Result::fail ("Can't write to " + folder.getFullPathName());
    }

    int indexOf (const juce::var& root, const juce::String& id)
    {
        for (int i = 0; i < root["grooves"].size(); ++i)
            if (root["grooves"][i]["id"].toString() == id)
                return i;

        return -1;
    }

    juce::MidiFile toFile (const RecordedTake& take, const juce::String& name, int bars)
    {
        juce::MidiMessageSequence track;
        track.addEvent (juce::MidiMessage::textMetaEvent (3, name), 0.0);
        track.addEvent (juce::MidiMessage::tempoMetaEvent (juce::roundToInt (60'000'000.0 / take.bpm)), 0.0);
        track.addEvent (juce::MidiMessage::timeSignatureMetaEvent (take.numerator, take.denominator), 0.0);

        auto pedal = -1;

        for (const auto& h : take.hits)
        {
            const auto tick = std::round (h.beat * ppq);

            // The pedal goes in just before the hi-hat hit it applies to.
            if (h.openness >= 0.0f)
            {
                if (const auto value = juce::roundToInt ((1.0f - juce::jmin (1.0f, h.openness)) * 127.0f); value != pedal)
                    track.addEvent (juce::MidiMessage::controllerEvent (10, pedalController, pedal = value), tick);
            }

            track.addEvent (juce::MidiMessage::noteOn (10, h.note, (juce::uint8) juce::jlimit (1, 127, h.velocity)), tick);
            track.addEvent (juce::MidiMessage::noteOff (10, h.note), tick + noteLengthTicks);
        }

        track.sort();
        track.addEvent (juce::MidiMessage::endOfTrack(),
                        std::max (std::round (bars * take.numerator * 4.0 / take.denominator * ppq), track.getEndTime()));
        track.updateMatchedPairs();

        juce::MidiFile file;
        file.setTicksPerQuarterNote (ppq);
        file.addTrack (track);
        return file;
    }
}

juce::File takesFolder (const juce::File& groovesFolder)
{
    return groovesFolder.getChildFile ("Recorded Takes");
}

juce::Result addTake (const juce::File& groovesFolder, const RecordedTake& take, juce::String& id)
{
    if (take.hits.empty())
        return juce::Result::fail ("Nothing was played");

    const auto folder = takesFolder (groovesFolder);

    if (const auto r = folder.createDirectory(); r.failed())
        return r;

    juce::var root;

    if (const auto r = load (folder, root); r.failed())
        return r;

    // One past the highest number in use, so a take never gets the name (or
    // the file) of one that's still there.
    auto number = 1;

    for (int i = 0; i < root["grooves"].size(); ++i)
        for (const auto* key : { "id", "name" })
            if (const auto text = root["grooves"][i][key].toString(); text.startsWithIgnoreCase ("take"))
                number = std::max (number, text.getTrailingIntValue() + 1);

    while (folder.getChildFile ("take-" + juce::String (number) + ".mid").exists())
        ++number;

    const auto name = "Take " + juce::String (number);
    const auto file = folder.getChildFile ("take-" + juce::String (number) + ".mid");
    const auto bars = countBars (take.hits, take.numerator * 4.0 / take.denominator);
    auto written = false;

    {
        juce::FileOutputStream out (file);
        written = ! out.failedToOpen() && toFile (take, name, bars).writeTo (out);
        out.flush();
        written = written && out.getStatus().wasOk();
    }

    if (! written)
    {
        file.deleteFile();
        return juce::Result::fail ("Can't write " + file.getFullPathName());
    }

    juce::DynamicObject::Ptr groove = new juce::DynamicObject();
    groove->setProperty ("id", "take-" + juce::String (number));
    groove->setProperty ("name", name);
    groove->setProperty ("style", "my-takes");
    groove->setProperty ("bpm", std::round (take.bpm * 100.0) / 100.0);
    groove->setProperty ("meter", juce::String (take.numerator) + "/" + juce::String (take.denominator));
    groove->setProperty ("bars", bars);
    groove->setProperty ("file", file.getFileName());
    root["grooves"].getArray()->add (groove.get());

    if (const auto r = save (folder, root); r.failed())
        return r;   // the MIDI file stays: it's the performance

    id = "take-" + juce::String (number);
    return juce::Result::ok();
}

juce::Result renameTake (const juce::File& groovesFolder, const juce::String& id, const juce::String& newName)
{
    const auto folder = takesFolder (groovesFolder);
    juce::var root;

    if (newName.trim().isEmpty())
        return juce::Result::fail ("A take needs a name");

    if (const auto r = load (folder, root); r.failed())
        return r;

    const auto index = indexOf (root, id);

    if (index < 0)
        return juce::Result::fail ("That take isn't there anymore");

    root["grooves"][index].getDynamicObject()->setProperty ("name", newName.trim());
    return save (folder, root);
}

juce::Result deleteTake (const juce::File& groovesFolder, const juce::String& id)
{
    const auto folder = takesFolder (groovesFolder);
    juce::var root;

    if (const auto r = load (folder, root); r.failed())
        return r;

    const auto index = indexOf (root, id);

    if (index < 0)
        return juce::Result::fail ("That take isn't there anymore");

    const auto name = root["grooves"][index]["file"].toString();
    root["grooves"].getArray()->remove (index);

    if (const auto r = save (folder, root); r.failed())
        return r;

    // Only a file of this folder's own: the manifest is just text.
    if (const auto file = folder.getChildFile (name); name.isNotEmpty() && file.getParentDirectory() == folder && file.existsAsFile())
        if (! file.moveToTrash() && ! file.deleteFile())
            return juce::Result::fail ("Can't delete " + file.getFullPathName());

    return juce::Result::ok();
}

} // namespace lithium::grooves
