#include "AllocationCounter.h"
#include "PluginProcessor.h"
#include "engine/GroovePlayer.h"
#include "engine/GrooveRecorder.h"
#include "engine/KitLoader.h"
#include "engine/MidiMapping.h"
#include "grooves/GrooveImporter.h"
#include "grooves/GrooveMidi.h"
#include "grooves/GrooveTakes.h"

#include <map>

namespace lithium
{

namespace
{
    const juce::File testKitFolder { LITHIUM_TEST_KIT_DIR };
    constexpr double sampleRate = 48000.0;

    /** A pattern of hits on articulation 0 at the given beats. */
    std::unique_ptr<GroovePattern> makePattern (std::initializer_list<double> beats, double length, std::uint64_t kitSerial)
    {
        auto p = std::make_unique<GroovePattern>();
        p->lengthBeats = length;
        p->bpm = 120.0;
        p->kitSerial = kitSerial;
        p->clipId = 7;

        for (const auto b : beats)
            p->events.push_back ({ b, 0, 100 });

        return p;
    }

    /** Runs the player for a number of blocks and returns where its hits land, in samples from the start. */
    std::vector<int> run (GroovePlayer& player, int numBlocks, int blockSize = 512, GroovePlayer::Transport transport = {},
                          std::uint64_t kitSerial = 1)
    {
        std::vector<int> positions;
        std::array<GroovePlayer::Hit, 64> hits {};

        for (int b = 0; b < numBlocks; ++b)
        {
            const auto n = player.process (kitSerial, transport, blockSize, sampleRate, hits);

            for (int i = 0; i < n; ++i)
                positions.push_back (b * blockSize + hits[(size_t) i].sampleOffset);

            if (transport.hostPpq.has_value())
                *transport.hostPpq += blockSize * transport.hostBpm.value_or (120.0) / (60.0 * sampleRate);
        }

        return positions;
    }

    /** A MIDI file like the Groove MIDI Dataset's: 480 PPQ, one track, Roland notes and the pedal on CC4. */
    juce::MidiFile makeTake (const std::vector<std::tuple<double, int, int>>& notes, const std::vector<std::pair<double, int>>& pedal = {})
    {
        juce::MidiMessageSequence track;
        track.addEvent (juce::MidiMessage::tempoMetaEvent (500'000), 0.0);

        for (const auto& [beat, value] : pedal)
            track.addEvent (juce::MidiMessage::controllerEvent (10, 4, value), beat * 480.0);

        for (const auto& [beat, note, velocity] : notes)
        {
            track.addEvent (juce::MidiMessage::noteOn (10, note, (juce::uint8) velocity), beat * 480.0);
            track.addEvent (juce::MidiMessage::noteOff (10, note), beat * 480.0 + 60.0);
        }

        track.sort();
        juce::MidiFile file;
        file.setTicksPerQuarterNote (480);
        file.addTrack (track);
        return file;
    }

    void write (const juce::MidiFile& midi, const juce::File& file)
    {
        file.getParentDirectory().createDirectory();
        file.deleteFile();
        juce::FileOutputStream out (file);
        midi.writeTo (out);
    }
}

class GroovePlayerTests final : public juce::UnitTest
{
public:
    GroovePlayerTests() : juce::UnitTest ("Groove player", "Lithium") {}

    void runTest() override
    {
        constexpr int samplesPerBeat = 24000;   // 120 BPM at 48 kHz

        beginTest ("Hits land on their sample, and the loop comes round again");
        {
            GroovePlayer player;
            player.tempoMode = GrooveTempo::original;
            auto pattern = makePattern ({ 0.0, 1.0, 2.5 }, 4.0, 1);
            expect (player.send (pattern));
            player.playing = true;

            // 4 beats = 96,000 samples; run a little over two loops.
            const auto hits = run (player, 400);
            const std::vector<int> expected { 0, 24000, 60000, 96000, 120000, 156000, 192000 };

            expect (hits.size() >= expected.size());

            for (size_t i = 0; i < expected.size() && i < hits.size(); ++i)
                expect (std::abs (hits[i] - expected[i]) <= 1, "hit " + juce::String ((int) i) + " at " + juce::String (hits[i]));

            expectEquals (player.getFeedback().clipId.load(), 7);
        }

        beginTest ("Without loop, it plays once and stops");
        {
            GroovePlayer player;
            player.tempoMode = GrooveTempo::original;
            player.loop = false;
            auto pattern = makePattern ({ 0.0, 3.0 }, 4.0, 1);
            player.send (pattern);
            player.playing = true;

            expectEquals ((int) run (player, 400).size(), 2);
            expect (! player.playing.load());
            expectEquals (player.getFeedback().clipId.load(), -1);
        }

        beginTest ("Tempo modes: the host's tempo, a custom one, and half time");
        {
            for (const auto [mode, speed, expectedSecond] : { std::tuple { GrooveTempo::host, 1.0f, samplesPerBeat / 2 },        // host at 240
                                                              std::tuple { GrooveTempo::custom, 1.0f, samplesPerBeat * 2 },      // custom 60
                                                              std::tuple { GrooveTempo::original, 0.5f, samplesPerBeat * 2 } })  // half time
            {
                GroovePlayer player;
                player.tempoMode = mode;
                player.customBpm = 60.0f;
                player.speed = speed;
                auto pattern = makePattern ({ 0.0, 1.0 }, 4.0, 1);
                player.send (pattern);
                player.playing = true;

                GroovePlayer::Transport transport;
                transport.hostBpm = 240.0;   // known, but the host isn't playing, so the preview runs free

                const auto hits = run (player, 200, 512, transport);
                expect (hits.size() >= 2 && std::abs (hits[1] - expectedSecond) <= 1,
                        "second hit at " + juce::String (hits.size() >= 2 ? hits[1] : -1));
            }
        }

        beginTest ("With the host playing, it follows the host's beat position");
        {
            GroovePlayer player;
            auto pattern = makePattern ({ 0.0, 2.5 }, 4.0, 1);
            player.send (pattern);
            player.playing = true;

            // The host is at beat 6 (2 beats into the second 4-beat loop), at 120 BPM.
            GroovePlayer::Transport transport;
            transport.hostBpm = 120.0;
            transport.hostPpq = 6.0;
            transport.hostPlaying = true;

            const auto hits = run (player, 200, 512, transport);
            expect (! hits.empty() && std::abs (hits[0] - samplesPerBeat / 2) <= 1, "beat 2.5 is half a beat away");
            expect (hits.size() >= 2 && std::abs (hits[1] - (samplesPerBeat / 2 + samplesPerBeat * 3 / 2)) <= 1, "then the downbeat");
            expect (player.getFeedback().hostSynced.load());
        }

        beginTest ("A pattern for another kit stays silent; a new one restarts, a re-resolved one carries on");
        {
            GroovePlayer player;
            player.tempoMode = GrooveTempo::original;
            auto pattern = makePattern ({ 0.0, 1.0, 2.0, 3.0 }, 4.0, 5);
            player.send (pattern);
            player.playing = true;

            expect (run (player, 100, 512, {}, 6).empty(), "kit 6 is playing, the pattern is for kit 5");

            // The same clip, resolved for kit 6, picks up where the old one was.
            const auto before = player.getFeedback().position.load();
            auto resolved = makePattern ({ 0.0, 1.0, 2.0, 3.0 }, 4.0, 6);
            resolved->restart = false;
            player.send (resolved);
            run (player, 1, 512, {}, 6);
            expect (player.getFeedback().position.load() > before);

            auto fresh = makePattern ({ 0.0 }, 4.0, 6);
            player.send (fresh);
            const auto hits = run (player, 1, 512, {}, 6);
            expect (hits.size() == 1 && hits[0] == 0, "a new clip starts from the top");
        }

        beginTest ("Playing never allocates, and old patterns go back for deletion");
        {
            GroovePlayer player;
            player.playing = true;
            std::array<GroovePlayer::Hit, 64> hits {};

            for (int i = 0; i < 20; ++i)
            {
                auto pattern = makePattern ({ 0.0, 0.5, 1.0, 1.5 }, 2.0, 1);
                player.send (pattern);

                test::ScopedAllocationCounter counter;
                GroovePlayer::Transport transport;
                transport.hostBpm = 133.0;
                transport.hostPpq = i * 0.37;
                transport.hostPlaying = (i % 2) == 0;

                for (int b = 0; b < 8; ++b)
                    player.process (1, transport, 256, sampleRate, hits);

                expectEquals (counter.count(), 0);
            }

            player.collectGarbage();   // the leak detector would complain at exit about anything left behind
        }
    }
};

//==============================================================================
class GrooveLibraryTests final : public juce::UnitTest
{
public:
    GrooveLibraryTests() : juce::UnitTest ("Grooves", "Lithium") {}

    void runTest() override
    {
        const juce::TemporaryFile temp;
        const auto root = temp.getFile();

        beginTest ("Reading a take: hits, pedal position and bars");
        {
            const auto file = root.getChildFile ("take.mid");
            write (makeTake ({ { 0.0, 36, 100 }, { 1.0, 46, 80 }, { 2.0, 42, 70 }, { 7.9, 38, 90 } }, { { 0.5, 0 }, { 1.5, 90 } }), file);

            std::vector<grooves::Hit> hits;
            expect (grooves::readHits (file, 4, 90, hits).wasOk());
            expectEquals ((int) hits.size(), 4);
            expectEquals (hits[0].openness, -1.0f);                        // no pedal data yet
            expectWithinAbsoluteError (hits[1].openness, 1.0f, 0.001f);    // 0 = open
            expectWithinAbsoluteError (hits[2].openness, 0.0f, 0.001f);    // 90 = closed, on the TD-11
            expectWithinAbsoluteError (hits[3].beat, 7.9, 0.01);

            // The hit at 7.9 is a pushed downbeat of bar 3, so the take has 3 bars.
            expectEquals (grooves::countBars (hits, 4.0), 3);
        }

        beginTest ("Clips: hits belong to the bar they were aimed at");
        {
            grooves::Groove groove;
            groove.bpm = 100.0;
            groove.bars = 3;
            const std::vector<grooves::Hit> hits { { 0.0, 36, 100 }, { 3.95, 38, 100 }, { 4.0, 42, 100 }, { 7.0, 38, 100 }, { 7.95, 36, 100 } };

            const auto bar2 = grooves::makeClip (groove, hits, 1, 1, "bar 2");
            expectEquals (bar2.lengthBeats, 4.0);
            expectEquals ((int) bar2.hits.size(), 3);   // the early snare, the hat, and the snare on 4; not the pushed kick
            expectWithinAbsoluteError (bar2.hits[0].beat, -0.05, 0.001);
            expectWithinAbsoluteError (bar2.hits[2].beat, 3.0, 0.001);

            const auto bar1 = grooves::makeClip (groove, hits, 0, 1, "bar 1");
            expectEquals ((int) bar1.hits.size(), 1);

            grooves::Pack pack;
            pack.phraseBars = 2;
            expectEquals (grooves::numPhrases (pack, groove), 2);
            expect (grooves::phraseBars (pack, groove, 1) == juce::Range<int> (2, 3));
        }

        beginTest ("Resolving through the Roland map: hats follow the pedal to the nearest step");
        {
            KitInfo info;
            juce::String error;
            const auto kit = KitLoader::loadKit (testKitFolder, MidiMap::kitDefault(), info, error);
            expect (kit != nullptr, error);

            if (kit == nullptr)
                return;

            auto articulation = [&info] (const juce::String& piece, const juce::String& id)
            {
                for (const auto& p : info.pieces)
                    if (p.id == piece)
                        for (size_t a = 0; a < p.articulations.size(); ++a)
                            if (p.articulations[a].id == id)
                                return p.firstArticulation + (int) a;

                return -1;
            };

            grooves::Clip clip;
            clip.lengthBeats = 4.0;
            clip.hits = { { 0.0, 36, 100, -1.0f }, { 1.0, 46, 90, 1.0f }, { 1.5, 46, 90, 0.45f }, { 2.0, 42, 90, 0.0f },
                          { 2.5, 48, 90, -1.0f }, { 3.0, 99, 90, -1.0f } };

            const auto resolved = grooves::resolve (clip, MidiMap::rolandVDrums(), info);
            expectEquals ((int) resolved.size(), 5);   // note 99 plays nothing in the Roland map

            if (resolved.size() == 5)
            {
                expectEquals (resolved[0].articulation, articulation ("kick", "hit"));
                expectEquals (resolved[1].articulation, articulation ("hihat", "open"));
                expectEquals (resolved[2].articulation, articulation ("hihat", "half_open"));
                expectEquals (resolved[3].articulation, articulation ("hihat", "closed"));
                expectEquals (resolved[4].articulation, articulation ("tom1", "center"));   // Roland's tom 1: the first tom
            }

            beginTest ("Exported MIDI plays the same hits through the user's map");

            for (const auto& map : { MidiMap::lithiumStandard(), MidiMap::generalMidi(), MidiMap::rolandVDrums(), MidiMap::alesis() })
            {
                const auto table = resolveMidiMap (map, info);
                const auto midi = grooves::toMidiFile (clip, MidiMap::rolandVDrums(), &info, table);
                expectEquals (midi.getTimeFormat(), (short) 480);

                std::vector<int> played;

                for (const auto* e : *midi.getTrack (0))
                    if (e->message.isNoteOn())
                        played.push_back (table.targets[(size_t) e->message.getNoteNumber()].articulation);

                expectEquals ((int) played.size(), (int) resolved.size(), map.name);

                for (size_t i = 0; i < played.size() && i < resolved.size(); ++i)
                    expectEquals (played[i], resolved[i].articulation, map.name + ", hit " + juce::String ((int) i));
            }

            const auto plain = grooves::toMidiFile (clip, MidiMap::rolandVDrums(), nullptr, {});
            int notes = 0;

            for (const auto* e : *plain.getTrack (0))
                notes += e->message.isNoteOn() ? 1 : 0;

            expectEquals (notes, (int) clip.hits.size(), "without a kit, every recorded note is written as it was");
        }

        beginTest ("The Groove MIDI Dataset importer: names, bars, fills and licence");
        {
            const auto source = root.getChildFile ("gmd").getChildFile ("groove");
            source.createDirectory();
            source.getChildFile ("LICENSE").replaceWithText ("This work is licensed under the Creative Commons Attribution 4.0 International License.");
            source.getChildFile ("info.csv").replaceWithText (
                "drummer,session,id,style,bpm,beat_type,time_signature,midi_filename,audio_filename,duration,split\n"
                "drummer1,drummer1/session1,drummer1/session1/1,rock,120,beat,4-4,drummer1/session1/1_rock_120_beat_4-4.mid,x.wav,30,train\n"
                "drummer1,drummer1/session1,drummer1/session1/2,rock,120,fill,4-4,drummer1/session1/2_rock_120_fill_4-4.mid,x.wav,2,train\n"
                "drummer1,drummer1/session1,drummer1/session1/3,rock/halftime,80,beat,4-4,drummer1/session1/3_rock-halftime_80_beat_4-4.mid,x.wav,30,train\n"
                "drummer2,drummer2/session1,drummer2/session1/1,funk/purdieshuffle,95,beat,4-4,drummer2/session1/1_funk-purdieshuffle_95_beat_4-4.mid,x.wav,30,train\n");

            write (makeTake ({ { 0.0, 36, 100 }, { 1.0, 38, 100 }, { 37.0, 38, 100 } }), source.getChildFile ("drummer1/session1/1_rock_120_beat_4-4.mid"));
            write (makeTake ({ { 0.0, 48, 100 }, { 3.5, 43, 100 } }), source.getChildFile ("drummer1/session1/2_rock_120_fill_4-4.mid"));
            write (makeTake ({ { 0.0, 36, 100 }, { 2.0, 38, 100 } }), source.getChildFile ("drummer1/session1/3_rock-halftime_80_beat_4-4.mid"));
            write (makeTake ({ { 0.0, 36, 100 } }), source.getChildFile ("drummer2/session1/1_funk-purdieshuffle_95_beat_4-4.mid"));

            expect (grooves::isGrooveMidiDataset (root.getChildFile ("gmd")));
            expect (! grooves::isGrooveMidiDataset (root));

            grooves::ImportOptions options;
            options.source = root.getChildFile ("gmd");
            options.groovesFolder = root.getChildFile ("Grooves");
            grooves::ImportedPack imported;
            const auto result = grooves::importGrooveMidiDataset (options, imported);
            expect (result.wasOk(), result.getErrorMessage());
            expectEquals (imported.numGrooves, 3);
            expectEquals (imported.numFills, 1);

            const auto library = grooves::scan (options.groovesFolder);
            expectEquals ((int) library.packs.size(), 1);

            if (library.packs.size() == 1)
            {
                const auto& pack = library.packs[0];
                expectEquals (pack.licenseName, juce::String ("CC BY 4.0"));
                expect (pack.licenseFile.existsAsFile());
                expect (pack.credits.contains ("Gillick"));
                expectEquals (pack.noteMap, juce::String ("roland-vdrums"));
                expectEquals (pack.pedalClosedAt, 90);

                juce::StringArray names;

                for (const auto& g : pack.grooves)
                    names.add (g.name);

                expectEquals (names.joinIntoString (","), juce::String ("Rock 1,Halftime Rock 1,Purdie Shuffle 1"));
                expectEquals (pack.grooves[0].bars, 10);   // the last hit is on beat 37, in bar 10
                expectEquals ((int) pack.grooves[0].fills.size(), 1);
                expectEquals (pack.grooves[0].fills[0].bars, 1);
                expect (pack.grooves[0].fills[0].file.existsAsFile());
                expectEquals (pack.grooves[0].styleName, juce::String ("Rock"));
            }

            expect (grooves::importGrooveMidiDataset (options, imported).failed(), "it doesn't overwrite unless asked");
            options.overwrite = true;
            expect (grooves::importGrooveMidiDataset (options, imported).wasOk());
        }

        beginTest ("A folder of MIDI files: styles from folders, fills, tempo and meter");
        {
            const auto source = root.getChildFile ("My MIDI");
            const auto beat = makeTake ({ { 0.0, 36, 100 }, { 2.0, 38, 100 }, { 15.0, 38, 100 } });   // 4 bars at 120 BPM

            write (beat, source.getChildFile ("Metal/Grooves/Blast_01.mid"));
            write (beat, source.getChildFile ("Metal/Grooves/Gallop 02.MID"));
            write (makeTake ({ { 0.0, 48, 100 } }), source.getChildFile ("Metal/Fills/Fill 01.mid"));
            write (beat, source.getChildFile ("Alt Rock/Verse.midi"));
            write (makeTake ({ { 0.0, 43, 100 } }), source.getChildFile ("Alt Rock/Slow/big fill.mid"));   // up to Alt Rock's groove
            write (beat, source.getChildFile ("loose.mid"));
            write (makeTake ({}), source.getChildFile ("Empty/nothing.mid"));
            write (beat, source.getChildFile (".hidden/skip.mid"));
            source.getChildFile ("Metal/readme.txt").replaceWithText ("not MIDI");

            // 7/8 at 140 BPM.
            {
                juce::MidiMessageSequence track;
                track.addEvent (juce::MidiMessage::tempoMetaEvent (60'000'000 / 140), 0.0);
                track.addEvent (juce::MidiMessage::timeSignatureMetaEvent (7, 8), 0.0);
                track.addEvent (juce::MidiMessage::noteOn (10, 36, (juce::uint8) 100), 0.0);
                track.addEvent (juce::MidiMessage::noteOn (10, 38, (juce::uint8) 100), 480.0 * 3.5 + 480.0 * 2.0);   // bar 2 at 3.5 beats a bar
                track.sort();
                juce::MidiFile file;
                file.setTicksPerQuarterNote (480);
                file.addTrack (track);
                write (file, source.getChildFile ("Djent/odd.mid"));
            }

            grooves::MidiFolderOptions options;
            options.source = source;
            options.groovesFolder = root.getChildFile ("Grooves");
            options.name = "Bought Pack";
            options.noteMap = "general-midi";

            grooves::ImportedPack imported;
            const auto result = grooves::importMidiFolder (options, imported);
            expect (result.wasOk(), result.getErrorMessage());
            expectEquals (imported.numGrooves, 5);   // Blast, Gallop, Verse, loose, odd
            expectEquals (imported.numFills, 2);
            expectEquals (imported.warnings.size(), 1);   // the empty file

            grooves::Pack pack;
            expect (grooves::readPack (grooves::packFolderFor (options.groovesFolder, "Bought Pack"), pack).wasOk());
            expectEquals (pack.noteMap, juce::String ("general-midi"));
            expectEquals (pack.pedalClosedAt, 127);
            expectEquals (pack.licenseName, juce::String());

            std::map<juce::String, const grooves::Groove*> byName;

            for (const auto& g : pack.grooves)
                byName[g.name] = &g;

            expectEquals ((int) byName.size(), 5);

            if (byName.size() == 5)
            {
                // Generic folders ("Grooves", "Fills") are skipped, so Metal's fill goes with both its grooves.
                expectEquals (byName["Blast 01"]->style, juce::String ("metal"));
                expectEquals (byName["Blast 01"]->styleName, juce::String ("Metal"));
                expectEquals ((int) byName["Blast 01"]->fills.size(), 1);
                expectEquals ((int) byName["Gallop 02"]->fills.size(), 1);
                expect (byName["Gallop 02"]->fills[0].file.existsAsFile());
                expectEquals (byName["Blast 01"]->bars, 4);
                expectEquals (byName["Blast 01"]->bpm, 120.0);

                expectEquals (byName["Verse"]->style, juce::String ("altrock"));
                expectEquals (byName["Verse"]->styleName, juce::String ("Alt Rock"));
                expectEquals (byName["Verse"]->fills.size() == 1 ? byName["Verse"]->fills[0].name : juce::String(), juce::String ("big fill"));

                // A file at the top takes the pack's name as its style.
                expectEquals (byName["loose"]->styleName, juce::String ("Bought Pack"));

                expectEquals (byName["odd"]->meter(), juce::String ("7/8"));
                expectEquals (byName["odd"]->bpm, 140.0);
                expectEquals (byName["odd"]->bars, 2);
            }

            expect (grooves::importMidiFolder (options, imported).failed(), "it doesn't overwrite unless asked");
            options.overwrite = true;
            expect (grooves::importMidiFolder (options, imported).wasOk());

            // A download's own folder ("Pack v1.2") isn't a style, and in a
            // flat folder a fill goes with the grooves at its tempo.
            {
                const auto wrapped = root.getChildFile ("Download");
                const auto atTempo = [] (int bpm, double lastBeat)
                {
                    juce::MidiMessageSequence track;
                    track.addEvent (juce::MidiMessage::tempoMetaEvent (60'000'000 / bpm), 0.0);
                    track.addEvent (juce::MidiMessage::noteOn (10, 36, (juce::uint8) 100), 0.0);
                    track.addEvent (juce::MidiMessage::noteOn (10, 38, (juce::uint8) 100), lastBeat * 480.0);
                    track.sort();
                    juce::MidiFile file;
                    file.setTicksPerQuarterNote (480);
                    file.addTrack (track);
                    return file;
                };

                write (atTempo (100, 15.0), wrapped.getChildFile ("Thrash Pack v1.2/Thrash/slow beat.mid"));
                write (atTempo (180, 15.0), wrapped.getChildFile ("Thrash Pack v1.2/Thrash/fast beat.mid"));
                write (atTempo (180, 3.0), wrapped.getChildFile ("Thrash Pack v1.2/Thrash/fast fill.mid"));

                grooves::MidiFolderOptions wrappedOptions;
                wrappedOptions.source = wrapped;
                wrappedOptions.groovesFolder = root.getChildFile ("Grooves");
                wrappedOptions.name = "Downloaded";

                grooves::ImportedPack thrash;
                expect (grooves::importMidiFolder (wrappedOptions, thrash).wasOk());

                grooves::Pack pack2;
                expect (grooves::readPack (thrash.folder, pack2).wasOk());

                for (const auto& g : pack2.grooves)
                {
                    expectEquals (g.styleName, juce::String ("Thrash"));
                    expectEquals ((int) g.fills.size(), g.name == "fast beat" ? 1 : 0, g.name);
                }
            }

            // With no genre in the folders, the file names give it.
            {
                const auto flat = root.getChildFile ("Flat");
                write (beat, flat.getChildFile ("drummer1/session1/1_funk_120_beat_4-4_3.midi"));
                write (beat, flat.getChildFile ("drummer1/session1/2_hiphop_120_beat_4-4_1.midi"));
                write (beat, flat.getChildFile ("drummer1/session1/death_metal_01.mid"));
                write (beat, flat.getChildFile ("drummer1/session1/whatever.mid"));

                grooves::MidiFolderOptions flatOptions;
                flatOptions.source = flat;
                flatOptions.groovesFolder = root.getChildFile ("Grooves");
                flatOptions.name = "Flat";

                grooves::ImportedPack flatPack;
                expect (grooves::importMidiFolder (flatOptions, flatPack).wasOk());

                grooves::Pack pack3;
                expect (grooves::readPack (flatPack.folder, pack3).wasOk());
                juce::StringArray styles;

                for (const auto& g : pack3.grooves)
                    styles.add (g.style + "=" + g.styleName + (g.substyle.isNotEmpty() ? "/" + g.substyle : juce::String()));

                // "whatever" names no genre, so its first folder is its style, as before.
                expectEquals (styles.joinIntoString (","), juce::String ("funk=Funk,hiphop=Hip-Hop,deathmetal=Death Metal,drummer1=drummer1/session1"));
            }

            // A folder can't be imported into itself, or into a folder inside it.
            options.source = options.groovesFolder;
            expect (grooves::importMidiFolder (options, imported).failed());
            options.source = root;
            expect (grooves::importMidiFolder (options, imported).failed());
        }
    }
};

//==============================================================================
class GrooveProcessorTests final : public juce::UnitTest
{
public:
    GrooveProcessorTests() : juce::UnitTest ("Grooves in the processor", "Lithium") {}

    void runTest() override
    {
        beginTest ("The preview plays through the kit without allocating, and its settings are saved");

        LithiumDrumsProcessor processor;
        juce::AudioBuffer<float> buffer (processor.getTotalNumOutputChannels(), 512);
        juce::MidiBuffer midi;

        for (int i = 0; i < 200 && processor.getKitInfo() == nullptr; ++i)
        {
            processor.applyPendingKitLoad();
            juce::Thread::sleep (20);
        }

        const auto info = processor.getKitInfo();
        expect (info != nullptr, "the test kit loads");

        if (info == nullptr)
            return;

        processor.prepareToPlay (sampleRate, 512);
        processor.processBlock (buffer, midi);   // swaps the kit in

        auto clip = std::make_shared<grooves::Clip>();
        clip->bpm = 120.0;
        clip->lengthBeats = 4.0;
        clip->hits = { { 0.0, 36, 110 }, { 1.0, 38, 110 }, { 2.0, 36, 110 }, { 3.0, 38, 110 } };

        auto& player = processor.getGroovePlayer();
        player.tempoMode = GrooveTempo::original;
        processor.previewGroove (clip, "roland-vdrums", 3);
        expect (processor.isGroovePlaying());

        float peak = 0.0f;
        int allocations = 0;

        for (int b = 0; b < 200; ++b)
        {
            test::ScopedAllocationCounter counter;
            processor.processBlock (buffer, midi);
            allocations += counter.count();
            peak = std::max (peak, buffer.getMagnitude (0, 512));
        }

        expect (peak > 0.01f, "the groove is heard");
        expectEquals (allocations, 0);
        expectEquals (player.getFeedback().clipId.load(), 3);

        processor.stopGroove();
        processor.processBlock (buffer, midi);
        expectEquals (player.getFeedback().clipId.load(), -1);

        // A dragged clip comes out in the current map's notes.
        processor.setMidiMap (MidiMap::generalMidi(), false);
        const auto file = processor.grooveToMidi (*clip, "roland-vdrums");
        juce::Array<int> notes;

        for (const auto* e : *file.getTrack (0))
            if (e->message.isNoteOn())
                notes.add (e->message.getNoteNumber());

        expect (notes == juce::Array<int> { 36, 38, 36, 38 }, "General MIDI kick and snare");

        player.tempoMode = GrooveTempo::custom;
        player.customBpm = 87.5f;
        player.speed = 2.0f;
        player.loop = false;
        processor.setGrooveSetting ("groove", "gmd-test");

        juce::MemoryBlock state;
        processor.getStateInformation (state);

        LithiumDrumsProcessor restored;
        restored.setStateInformation (state.getData(), (int) state.getSize());
        auto& restoredPlayer = restored.getGroovePlayer();
        expect (restoredPlayer.tempoMode.load() == GrooveTempo::custom);
        expectEquals (restoredPlayer.customBpm.load(), 87.5f);
        expectEquals (restoredPlayer.speed.load(), 2.0f);
        expect (! restoredPlayer.loop.load());
        expectEquals (restored.getGrooveSetting ("groove").toString(), juce::String ("gmd-test"));
        expect (restored.getParameters().state.getChildWithName ("grooves") == juce::ValueTree(), "not mixed in with the parameters");
    }
};

//==============================================================================
class GrooveRecorderTests final : public juce::UnitTest
{
public:
    GrooveRecorderTests() : juce::UnitTest ("Recording grooves", "Lithium") {}

    void runTest() override
    {
        testClock();
        testTakes();
        testProcessor();
    }

private:
    static constexpr int blockSize = 480;      // 0.02 beats at 120 BPM and 48 kHz
    static constexpr double rate = 48000.0;

    /** Runs a recorder and keeps what comes out of it. */
    struct Rig
    {
        Rig()    { recorder.prepare (rate); }

        void run (int blocks, const GrooveRecorder::Transport& host = {}, int hitAt = -1, std::uint64_t kit = 1)
        {
            for (int b = 0; b < blocks; ++b)
            {
                std::array<float, (size_t) blockSize> left {}, right {};
                recorder.beginBlock (kit, host, blockSize);

                if (hitAt >= 0 && b == 0)
                    recorder.hit (hitAt, 3, 100);

                recorder.endBlock (left.data(), right.data());
                out.insert (out.end(), left.begin(), left.end());
            }

            for (GrooveRecorder::Hit h; recorder.pop (h);)
                hits.push_back (h);
        }

        /** Where clicks start: sound after at least 50 ms without any. */
        std::vector<int> clicks() const
        {
            std::vector<int> starts;
            auto lastSound = -100000;

            for (int i = 0; i < (int) out.size(); ++i)
            {
                if (std::abs (out[(size_t) i]) > 0.001f)
                {
                    if (i - lastSound > 2400)
                        starts.push_back (i);

                    lastSound = i;
                }
            }

            return starts;
        }

        GrooveRecorder recorder;
        std::vector<GrooveRecorder::Hit> hits;
        std::vector<float> out;
    };

    void testClock()
    {
        beginTest ("The count-in clicks, and hits land where they're played");
        {
            Rig rig;
            expect (rig.recorder.start ({ 7, 120.0, 1, true, 1 }));
            rig.run (50, {}, 100);       // tapped with the count-in: not part of the take
            rig.run (145);               // to 0.1 beats before the downbeat (2 s = 200 blocks)
            rig.run (5, {}, 0);          // a pushed downbeat
            rig.run (50, {}, 240);       // half a block in
            expectEquals ((int) rig.hits.size(), 2);

            if (rig.hits.size() == 2)
            {
                expectEquals (rig.hits[0].takeId, 7);
                expectEquals (rig.hits[0].beat, 0.0);
                expectWithinAbsoluteError (rig.hits[1].beat, 0.01, 1.0e-6);
                expectEquals ((int) rig.hits[1].articulation, 3);
            }

            rig.run (150);
            const auto clicks = rig.clicks();
            expectEquals ((int) clicks.size(), 8);

            for (size_t i = 0; i < clicks.size(); ++i)
                expectWithinAbsoluteError (clicks[i], (int) i * 24000, 3);

            // Without the click, only the count-in is heard.
            Rig quiet;
            quiet.recorder.click = false;
            quiet.recorder.start ({ 1, 120.0, 1, true, 1 });
            quiet.run (400);
            expectEquals ((int) quiet.clicks().size(), 4);
        }

        beginTest ("From the first hit, that hit is beat 0");
        {
            Rig rig;
            rig.recorder.start ({ 1, 120.0, 0, true, 1 });
            rig.run (30);
            expect (rig.recorder.getFeedback().state.load() == GrooveRecorder::State::waiting);
            rig.run (50, {}, 300);
            rig.run (1, {}, 300);        // 50 blocks later: a beat
            expectEquals ((int) rig.hits.size(), 2);

            if (rig.hits.size() == 2)
            {
                expectEquals (rig.hits[0].beat, 0.0);
                expectWithinAbsoluteError (rig.hits[1].beat, 1.0, 1.0e-6);
            }
        }

        beginTest ("With the host playing, a take starts at its next bar line, in its meter and tempo");
        {
            GrooveRecorder::Transport host;
            host.bpm = 60.0;             // 0.01 beats a block
            host.ppq = 7.0;              // a beat into the 3/4 bar that began at 6
            host.barStart = 6.0;
            host.numerator = 3;
            host.denominator = 4;
            host.playing = true;

            Rig rig;
            rig.recorder.start ({ 1, 120.0, 1, true, 1 });
            rig.run (200, host);         // two beats
            expect (rig.recorder.getFeedback().state.load() == GrooveRecorder::State::recording);
            rig.run (1, host, 0);
            expectEquals ((int) rig.hits.size(), 1);
            expectWithinAbsoluteError (rig.hits.front().beat, 0.0, 1.0e-6);
            expectEquals (rig.recorder.getFeedback().numerator.load(), 3);
            expectEquals (rig.recorder.getFeedback().bpm.load(), 60.0);

            // The host stopping ends the take.
            host.playing = false;
            rig.run (1, host);
            expect (rig.hits.back().finished);
        }

        beginTest ("Stopping, or another kit, ends the take after its last hit");
        {
            for (const auto byKit : { false, true })
            {
                Rig rig;
                rig.recorder.start ({ 1, 120.0, 0, true, 1 });
                rig.run (1, {}, 0);

                if (! byKit)
                    rig.recorder.stop();

                rig.run (1, {}, 0, byKit ? 2 : 1);
                expectEquals ((int) rig.hits.size(), 2);
                expect (! rig.hits.front().finished && rig.hits.back().finished);
                expect (rig.recorder.getFeedback().state.load() == GrooveRecorder::State::idle);
            }
        }
    }

    void testTakes()
    {
        const auto root = juce::File::createTempFile ("lithium-takes");
        const juce::ScopeGuard cleanUp { [root] { root.deleteRecursively(); } };

        beginTest ("Takes are saved as a groove pack, and can be renamed and deleted");
        {
            grooves::RecordedTake take;
            take.bpm = 97.5;
            take.numerator = 3;
            take.hits = { { 0.0, 36, 100, -1.0f }, { 1.0 / 3.0, 42, 64, 0.0f }, { 2.5, 46, 90, 0.75f }, { 4.0, 38, 127, -1.0f } };

            juce::String first, second;
            expect (grooves::addTake (root, take, first).wasOk());
            expect (grooves::addTake (root, take, second).wasOk());

            auto library = grooves::scan (root);
            expectEquals ((int) library.packs.size(), 1);
            expectEquals (library.numGrooves(), 2);

            const auto& pack = library.packs.front();
            const auto& groove = pack.grooves.front();
            expectEquals (pack.id, juce::String (grooves::takesPackId));
            expectEquals (groove.name, juce::String ("Take 1"));
            expectEquals (groove.styleName, juce::String ("My Takes"));
            expectEquals (groove.bpm, 97.5);
            expectEquals (groove.meter(), juce::String ("3/4"));
            expectEquals (groove.bars, 2);

            std::vector<grooves::Hit> hits;
            expect (grooves::readHits (groove.file, pack.pedalController, pack.pedalClosedAt, hits).wasOk());
            expectEquals ((int) hits.size(), (int) take.hits.size());

            for (size_t i = 0; i < std::min (hits.size(), take.hits.size()); ++i)
            {
                expectWithinAbsoluteError (hits[i].beat, take.hits[i].beat, 0.001);
                expectEquals (hits[i].note, take.hits[i].note);
                expectEquals (hits[i].velocity, take.hits[i].velocity);

                if (take.hits[i].openness >= 0.0f)
                    expectWithinAbsoluteError (hits[i].openness, take.hits[i].openness, 0.01f);
            }

            expect (grooves::renameTake (root, first, "Verse idea").wasOk());
            expect (grooves::renameTake (root, "no-such-take", "x").failed());
            expect (grooves::deleteTake (root, second).wasOk());

            library = grooves::scan (root);
            expectEquals (library.numGrooves(), 1);
            expectEquals (library.packs.front().grooves.front().name, juce::String ("Verse idea"));

            // A list that can't be read is set aside, not written over.
            const auto manifest = grooves::takesFolder (root).getChildFile ("grooves.json");
            manifest.replaceWithText ("{ not json");
            expect (grooves::addTake (root, take, first).wasOk());
            expect (manifest.getSiblingFile ("grooves.json.damaged").existsAsFile());
            expect (first != "take-1", "its file isn't written over either");

            // An import can't replace them.
            const auto source = root.getSiblingFile (root.getFileName() + "-import");
            const juce::ScopeGuard removeSource { [source] { source.deleteRecursively(); } };
            source.createDirectory();
            grooves::MidiFolderOptions options;
            options.source = source;
            options.groovesFolder = root;
            options.name = "Recorded Takes";
            options.overwrite = true;
            grooves::ImportedPack imported;
            expect (grooves::importMidiFolder (options, imported).failed());
            expect (manifest.existsAsFile());
        }

        beginTest ("An exported take comes out at the velocities it was played at, through the user's curves");
        {
            NoteTable table;
            table.targets[38].articulation = 0;

            for (size_t v = 0; v < 128; ++v)
                table.velocityCurves[0][v] = (std::uint8_t) std::max<size_t> (1, v / 2);   // plays everything at half

            KitInfo kit;
            KitPieceInfo snare;
            snare.role = PieceRole::snare;
            snare.articulations.emplace_back();
            snare.articulations.back().id = "center";
            kit.pieces.push_back (snare);

            grooves::Clip clip;
            clip.lengthBeats = 4.0;
            clip.hits = { { 0.0, 38, 40 } };

            for (const auto undo : { false, true })
            {
                const auto file = grooves::toMidiFile (clip, MidiMap::lithiumStandard(), &kit, table, undo);

                for (const auto* e : *file.getTrack (0))
                    if (e->message.isNoteOn())
                        expectWithinAbsoluteError ((int) e->message.getVelocity(), undo ? 80 : 40, 1);
            }
        }
    }

    void testProcessor()
    {
        beginTest ("The processor records what's played, without allocating, and the take plays the same sounds back");

        const auto root = juce::File::createTempFile ("lithium-recording");
        const auto before = juce::SystemStats::getEnvironmentVariable ("LITHIUM_GROOVES_FOLDER", {});
        test::setEnvironment ("LITHIUM_GROOVES_FOLDER", root.getFullPathName());
        const juce::ScopeGuard cleanUp { [root, before]
        {
            test::setEnvironment ("LITHIUM_GROOVES_FOLDER", before);
            root.deleteRecursively();
        } };

        LithiumDrumsProcessor processor;

        for (int i = 0; i < 200 && processor.getKitInfo() == nullptr; ++i)
        {
            processor.applyPendingKitLoad();
            juce::Thread::sleep (20);
        }

        const auto info = processor.getKitInfo();
        expect (info != nullptr, "the test kit loads");

        if (info == nullptr)
            return;

        processor.setMidiMap (MidiMap::generalMidi(), false);
        processor.updateRecording();
        processor.prepareToPlay (rate, blockSize);
        juce::AudioBuffer<float> buffer (processor.getTotalNumOutputChannels(), blockSize);
        int allocations = 0;

        auto run = [&] (int blocks, int note = -1)
        {
            for (int b = 0; b < blocks; ++b)
            {
                juce::MidiBuffer midi;

                if (b == 0 && note >= 0)
                    midi.addEvent (juce::MidiMessage::noteOn (10, note, (juce::uint8) 100), 0);

                test::ScopedAllocationCounter counter;
                processor.processBlock (buffer, midi);
                allocations += counter.count();
            }
        };

        run (10);
        allocations = 0;
        expect (processor.startRecording (120.0, 0));
        expect (! processor.startRecording (120.0, 0), "one take at a time");
        run (10);
        run (50, 36);
        run (50, 38);
        run (50, 36);
        processor.stopRecording();
        run (2);
        processor.updateRecording();

        expectEquals (allocations, 0);
        expect (! processor.isRecording());
        const auto& last = processor.getLastTake();
        expectEquals (last.error, juce::String());

        const auto library = grooves::scan (root);
        expectEquals (library.numGrooves(), 1);

        if (library.numGrooves() == 1)
        {
            const auto& pack = library.packs.front();
            std::vector<grooves::Hit> hits;
            grooves::readHits (pack.grooves.front().file, pack.pedalController, pack.pedalClosedAt, hits);
            const auto clip = grooves::makeClip (pack.grooves.front(), hits, 0, 1, "Take");
            const auto played = grooves::resolve (clip, MidiMap::factoryMap (pack.noteMap), *info);
            const auto table = resolveMidiMap (MidiMap::generalMidi(), *info);
            expectEquals ((int) played.size(), 3);

            for (size_t i = 0; i < played.size(); ++i)
            {
                expectWithinAbsoluteError (played[i].beat, (double) i, 0.002);
                expectEquals (played[i].articulation, (int) table.targets[i == 1 ? 38 : 36].articulation);
                expectEquals (played[i].velocity, 100);
            }
        }

        // Every sound the kit has comes back as itself.
        const auto standard = resolveMidiMap (MidiMap::lithiumStandard(), *info);
        const auto numArticulations = info->pieces.back().firstArticulation + (int) info->pieces.back().articulations.size();
        const auto notes = grooves::notesForArticulations (standard, numArticulations);

        for (int a = 0; a < numArticulations; ++a)
        {
            const auto [p, local] = pieceAndArticulation (*info, a);
            grooves::Clip clip;
            clip.hits = { { 0.0, notes[(size_t) a], 100, info->pieces[(size_t) p].articulations[(size_t) local].traits.openness } };
            const auto back = grooves::resolve (clip, MidiMap::lithiumStandard(), *info);
            expect (back.size() == 1 && back.front().articulation == a, info->pieces[(size_t) p].name + " " + juce::String (local));
        }

        // Nothing played: nothing saved, and it says so.
        processor.startRecording (120.0, 1);
        run (20);
        processor.stopRecording();
        run (2);
        processor.updateRecording();
        expect (processor.getLastTake().error.isNotEmpty());
        expectEquals (grooves::scan (root).numGrooves(), 1);
    }
};

static GrooveRecorderTests grooveRecorderTests;
static GroovePlayerTests groovePlayerTests;
static GrooveLibraryTests grooveLibraryTests;
static GrooveProcessorTests grooveProcessorTests;

} // namespace lithium
