#include "AllocationCounter.h"
#include "PluginProcessor.h"
#include "engine/DrumEngine.h"
#include "engine/KitLoader.h"
#include "engine/KitManifest.h"
#include "engine/PieceSwap.h"
#include "engine/StreamCache.h"
#include "KitLibrary.h"
#include "importer/DrumGizmoImporter.h"
#include "importer/ModeledStrokes.h"
#include "importer/SfzImporter.h"
#include "packs/StrokeMaker.h"
#include "ui/KitArt.h"
#include "ui/KitStage.h"

#include <juce_audio_formats/juce_audio_formats.h>

#include <complex>

namespace lithium
{

namespace
{
    const juce::File testKitFolder { LITHIUM_TEST_KIT_DIR };
    constexpr double sampleRate = 44100.0;

    /** The generated test kit, loaded once and shared by the engine tests. */
    struct SharedKit
    {
        std::unique_ptr<Kit> kit;
        KitInfo info;

        int mic (const juce::String& id) const
        {
            for (size_t i = 0; i < info.mics.size(); ++i)
                if (info.mics[i].id == id)
                    return (int) i;

            jassertfalse;
            return 0;
        }

        int piece (const juce::String& id) const
        {
            for (size_t i = 0; i < info.pieces.size(); ++i)
                if (info.pieces[i].id == id)
                    return (int) i;

            jassertfalse;
            return 0;
        }
    };

    SharedKit& shared()
    {
        static SharedKit s = []
        {
            SharedKit k;
            juce::String error;
            k.kit = KitLoader::loadKit (testKitFolder, MidiMap::kitDefault(), k.info, error);
            jassert (k.kit != nullptr);
            return k;
        }();

        return s;
    }

    float peak (const juce::AudioBuffer<float>& b, int channel)
    {
        return b.getMagnitude (channel, 0, b.getNumSamples());
    }

    float micPeak (const juce::AudioBuffer<float>& b, const Kit& kit, int mic)
    {
        float p = 0.0f;
        const auto& m = kit.mics[(size_t) mic];

        for (int ch = 0; ch < m.numChannels; ++ch)
            p = std::max (p, peak (b, m.busChannel + ch));

        return p;
    }

    /** Drives a DrumEngine directly, without the processor around it. */
    struct EngineRig
    {
        explicit EngineRig (double rate = sampleRate, bool perMic = true) : kit (*shared().kit)
        {
            // Most engine tests look at each mic on its own, so by default the
            // rig sends every mic to its own bus channel, rather than the close
            // mics into the drums' channels (see "Close mics feed their drum's channel").
            for (int m = 0; m < kit.numMics; ++m)
                direct[(size_t) m] = perMic ? std::exchange (kit.mics[(size_t) m].direct, false) : kit.mics[(size_t) m].direct;

            engine.prepare (rate);
            params.resetForKit (kit);
            params.velocityCrossfade = false;
        }

        ~EngineRig()
        {
            engine.stopAll (kit);

            for (int m = 0; m < kit.numMics; ++m)
                kit.mics[(size_t) m].direct = direct[(size_t) m];
        }

        void render (int numSamples)
        {
            bus.setSize (maxMicBusChannels, numSamples, false, false, true);
            pieceBus.setSize (maxPieces * 2, numSamples, false, false, true);
            bus.clear();
            pieceBus.clear();
            engine.render (kit, { bus, pieceBus }, 0, numSamples, params);
        }

        void note (int n, int velocity = 100)     { engine.noteOn (kit, n, velocity, params); }
        int voices() const                         { return engine.getNumActiveVoices(); }
        float peakOf (const juce::String& mic)     { return micPeak (bus, kit, shared().mic (mic)); }
        PieceParams& piece (const juce::String& id) { return params.pieces[(size_t) shared().piece (id)]; }

        /** Renders until all voices stop; returns how many samples that took. */
        int renderUntilSilent (int maxSamples = 44100 * 10)
        {
            int total = 0;

            while (voices() > 0 && total < maxSamples)
            {
                render (512);
                total += 512;
            }

            return total;
        }

        Kit& kit;
        EngineFeedback feedback;
        DrumEngine engine { feedback };
        EngineParams params;
        juce::AudioBuffer<float> bus, pieceBus;
        std::array<bool, maxMics> direct {};
    };

    bool writeWav (const juce::File& file, const juce::AudioBuffer<float>& audio, int bits)
    {
        file.getParentDirectory().createDirectory();
        file.deleteFile();
        std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::FileOutputStream> (file);
        juce::WavAudioFormat wav;
        auto writer = wav.createWriterFor (stream, juce::AudioFormatWriterOptions()
                                                       .withSampleRate (sampleRate)
                                                       .withNumChannels (audio.getNumChannels())
                                                       .withBitsPerSample (bits));
        return writer != nullptr && writer->writeFromAudioSampleBuffer (audio, 0, audio.getNumSamples());
    }
}

//==============================================================================
class ManifestTests final : public juce::UnitTest
{
public:
    ManifestTests() : juce::UnitTest ("Kit manifest", "Lithium") {}

    void runTest() override
    {
        beginTest ("The generated test kit parses cleanly");
        {
            KitManifest m;
            const auto r = KitManifest::parse (testKitFolder, m);
            expect (r.wasOk(), r.getErrorMessage());
            expectEquals (m.warnings.size(), 0, m.warnings.joinIntoString ("; "));
            expectEquals ((int) m.pieces.size(), 9);
            expectEquals ((int) m.mics.size(), 10);
            expectEquals (m.credits.licenseName, juce::String ("CC0 1.0"));

            for (const auto& p : m.pieces)
                for (const auto& a : p.articulations)
                {
                    expect (a.zones.size() >= 3);

                    for (const auto& z : a.zones)
                        expect (z.roundRobins.size() >= 2);
                }

            expectEquals ((int) m.pieces[(size_t) m.findPiece ("snare")].articulations.size(), 4);
            expectEquals ((int) m.pieces[(size_t) m.findPiece ("hihat")].articulations.size(), 4);
        }

        beginTest ("Invalid manifests are rejected with a reason");
        {
            auto check = [this] (const juce::String& json, const juce::String& expectedFragment)
            {
                KitManifest m;
                const auto r = KitManifest::parse (json, {}, m);
                expect (r.failed(), "should fail: " + expectedFragment);
                expect (r.getErrorMessage().containsIgnoreCase (expectedFragment),
                        "\"" + r.getErrorMessage() + "\" should mention \"" + expectedFragment + "\"");
            };

            const juce::String head = R"({ "formatVersion": 2, "name": "T", "sampleRate": 48000,
                "mics": [ { "id": "top", "channels": 1 } ], "pieces": )";

            check (R"({ "formatVersion": 1, "name": "T", "sampleRate": 48000, "mics": [], "pieces": [] })", "formatVersion");
            check (R"({ "formatVersion": 2, "type": "preset", "name": "T" })", "preset");
            check (head + R"([ { "id": "s", "role": "snare", "articulations": [ { "id": "c", "zones": [
                       { "velocity": [1, 64], "roundRobins": [ { "files": { "top": "a.wav" } } ] },
                       { "velocity": [60, 127], "roundRobins": [ { "files": { "top": "b.wav" } } ] } ] } ] } ] })", "overlap");
            check (head + R"([ { "id": "s", "role": "snare", "articulations": [ { "id": "c", "zones": [
                       { "velocity": [1, 127], "roundRobins": [ { "files": { "top": "../../etc/passwd" } } ] } ] } ] } ] })", "relative path");
            check (head + R"([ { "id": "s", "role": "snare", "articulations": [ { "id": "c", "zones": [
                       { "velocity": [1, 127], "roundRobins": [ "a.wav" ] } ] } ] } ] })", "channelMap");
            check (head + R"([ { "id": "s", "role": "drum", "articulations": [] } ] })", "role");
            check (head + R"([ { "id": "s", "role": "snare", "articulations": [] } ] })", "at least one articulation");
            check (head + R"([ { "id": "s", "role": "snare", "articulations": [ { "id": "c", "channelMap": { "oh": 1 },
                       "zones": [ { "velocity": [1, 127], "roundRobins": [ "a.wav" ] } ] } ] } ] })", "not one of the kit's mics");
        }

        beginTest ("Hits can be multichannel files, file lists or one file per mic");
        {
            KitManifest m;
            const auto r = KitManifest::parse (R"({ "formatVersion": 2, "name": "T", "sampleRate": 48000,
                "mics": [ { "id": "top", "channels": 1 }, { "id": "oh", "channels": 2, "role": "overheads" } ],
                "pieces": [ { "id": "s", "role": "snare", "articulations": [ { "id": "c",
                    "channelMap": { "top": 3, "oh": [1, 2] },
                    "zones": [ { "velocity": [1, 127], "roundRobins": [
                        "hit1.wav",
                        { "file": "hit2.wav", "channelMap": { "top": 1 } },
                        [ { "file": "a.wav", "channelMap": { "top": 1 } }, { "file": "b.wav", "channelMap": { "oh": [2, 1] } } ],
                        { "files": { "top": "t.wav", "oh": "o.wav" } } ] } ] } ] } ],
                "midiMap": [ { "note": 38, "piece": "s", "articulation": "c" }, { "note": 40, "piece": "nope" } ] })", {}, m);
            expect (r.wasOk(), r.getErrorMessage());

            const auto& hits = m.pieces[0].articulations[0].zones[0].roundRobins;
            expectEquals ((int) hits.size(), 4);
            expectEquals ((int) hits[0].sources.size(), 2);
            expect (hits[0].sources[1].fileChannels == std::array<int, 2> { 1, 2 });
            expectEquals ((int) hits[1].sources.size(), 1);
            expectEquals (hits[2].sources[1].file, juce::String ("b.wav"));
            expect (hits[2].sources[1].fileChannels == std::array<int, 2> { 2, 1 });
            expect (hits[3].sources[1].fileChannels == std::array<int, 2> { 1, 2 });
            expectEquals ((int) m.midiMap.size(), 1);
            expectEquals (m.warnings.size(), 1);   // the unknown piece in the MIDI map
        }
    }
};

//==============================================================================
class LoaderTests final : public juce::UnitTest
{
public:
    LoaderTests() : juce::UnitTest ("Kit loader", "Lithium") {}

    void runTest() override
    {
        beginTest ("Loads the test kit and resolves the General MIDI map by role");
        {
            const auto& s = shared();
            expect (s.kit != nullptr);

            if (s.kit == nullptr)
                return;

            const auto& kit = *s.kit;
            expect (s.info.memoryBytes > 0);
            expectEquals (s.info.bitsPerSample, 24);
            expectEquals (s.info.pieces[(size_t) s.piece ("snare")].name, juce::String ("Lithium Brass Snare 14x6.5"));

            auto pieceOf = [&] (int note) { return kit.articulations[(size_t) kit.notes.targets[(size_t) note].articulation].piece; };
            expectEquals (pieceOf (36), s.piece ("kick"));
            expectEquals (pieceOf (38), s.piece ("snare"));
            expectEquals (pieceOf (42), s.piece ("hihat"));
            expectEquals (pieceOf (48), s.piece ("tom2"));     // GM 48: the second rack tom
            expectEquals (pieceOf (50), s.piece ("tom1"));
            expectEquals (pieceOf (45), s.piece ("tom2"));     // GM 45 asks for a third rack tom: the last one
            expectEquals (pieceOf (43), s.piece ("floor"));
            expectEquals (pieceOf (52), s.piece ("china"));
            expect (kit.notes.targets[60].articulation < 0);

            // The open hat is in a choke group that the closed hat chokes.
            const auto& open = kit.articulations[(size_t) kit.notes.targets[46].articulation];
            const auto& closed = kit.articulations[(size_t) kit.notes.targets[42].articulation];
            expect (open.chokeGroupMask != 0 && (closed.chokesMask & open.chokeGroupMask) != 0);

            // Cymbals get fixed choke notes by role: crash 1 on 85, ride 1 on 88, china 1 on 90.
            expectEquals (s.info.pieces[(size_t) s.piece ("crash")].defaultChokeNote, 85);
            expectEquals (s.info.pieces[(size_t) s.piece ("ride")].defaultChokeNote, 88);
            expectEquals (s.info.pieces[(size_t) s.piece ("china")].defaultChokeNote, 90);
            expectEquals (s.info.pieces[(size_t) s.piece ("snare")].defaultChokeNote, -1);

            std::cout << "    test kit: " << s.info.numSampleFiles << " files, "
                      << (s.info.memoryBytes / (1024 * 1024)) << " MB as " << s.info.bitsPerSample << "-bit, loaded in "
                      << juce::String (s.info.loadSeconds, 2) << " s" << std::endl;
        }

        beginTest ("Pieces go to stage slots by role");
        {
            using R = PieceRole;

            // DRSKit: one rack tom, two floor toms, two crashes, no china.
            const auto drs = assignStageSlots ({ R::kick, R::snare, R::hihat, R::tom, R::floorTom, R::floorTom, R::crash, R::crash, R::ride });
            expectEquals (drs[(size_t) index (StageSlot::tom1)], 3);
            expectEquals (drs[(size_t) index (StageSlot::tom2)], -1);
            expectEquals (drs[(size_t) index (StageSlot::floorTom)], 4);
            expectEquals (drs[(size_t) index (StageSlot::crash)], 6);
            expectEquals (drs[(size_t) index (StageSlot::crash2)], 7);

            // A splash listed before the second crash doesn't take its slot.
            const auto basalt = assignStageSlots ({ R::crash, R::crash, R::crash, R::ride }, { false, true, false, false });
            expectEquals (basalt[(size_t) index (StageSlot::crash2)], 2);
            expectEquals (drs[(size_t) index (StageSlot::china)], -1);

            // A splash has its own slot; without one that slot stays empty,
            // and a crash never fills it.
            expectEquals (basalt[(size_t) index (StageSlot::splash)], 1);
            expectEquals (basalt[(size_t) index (StageSlot::crash)], 0);
            expectEquals (drs[(size_t) index (StageSlot::splash)], -1);

            // A second splash has no slot: it still plays and has its card.
            const auto twoSplashes = assignStageSlots ({ R::crash, R::crash, R::crash }, { true, true, false });
            expectEquals (twoSplashes[(size_t) index (StageSlot::splash)], 0);
            expectEquals (twoSplashes[(size_t) index (StageSlot::crash)], 2);
            expectEquals (twoSplashes[(size_t) index (StageSlot::crash2)], -1);

            // MuldjordKit: two kicks, three rack toms, a china.
            const auto mj = assignStageSlots ({ R::kick, R::kick, R::snare, R::hihat, R::tom, R::tom, R::tom, R::floorTom,
                                                R::crash, R::crash, R::ride, R::ride, R::china });
            expectEquals (mj[(size_t) index (StageSlot::kick)], 0);
            expectEquals (mj[(size_t) index (StageSlot::tom2)], 5);
            expectEquals (mj[(size_t) index (StageSlot::china)], 12);
        }

        beginTest ("A missing folder fails cleanly");
        {
            KitInfo info;
            juce::String error;
            auto kit = KitLoader::loadKit (juce::File ("/nonexistent/kit"), MidiMap::kitDefault(), info, error);
            expect (kit == nullptr);
            expect (error.contains ("kit.json"));
        }

        beginTest ("Cancelling stops a load");
        {
            KitInfo info;
            juce::String error;
            KitLoader::Options options;
            options.shouldAbort = [] { return true; };
            auto kit = KitLoader::loadKit (testKitFolder, MidiMap::kitDefault(), info, error, options);
            expect (kit == nullptr);
        }

        beginTest ("Muted mics can be left out, and unloaded and reloaded later");
        {
            // A loader with a simulated audio thread: this thread plays the
            // audio thread's part of the handoff.
            const auto snareTop = shared().mic ("snareTop");
            const auto everything = shared().info.memoryBytes;
            const auto withoutSnareTop = allMics & ~(1u << snareTop);

            KitHandoff handoff;
            KitLoader loader (handoff);
            loader.setWantedMics (withoutSnareTop);   // muted, so it stays out until it's wanted

            KitLoader::Request request;
            request.folder = testKitFolder;
            request.mics = withoutSnareTop;   // as if the mic were muted in a restored project
            loader.requestLoad (request);

            auto runAudioThreadUntil = [&] (std::function<bool()> done)
            {
                for (int i = 0; i < 400 && ! done(); ++i)
                {
                    if (handoff.pollIncoming())
                        handoff.commitIncoming();

                    handoff.applyMicUpdates();
                    juce::Thread::sleep (10);
                }

                return done();
            };

            expect (runAudioThreadUntil ([&] { return handoff.getCurrent() != nullptr; }), "kit never arrived");

            if (handoff.getCurrent() == nullptr)
                return;

            auto& source = *handoff.getCurrent()->samples;
            expect (! source.isMicLoaded (snareTop));
            expect (loader.getMemoryUsage() < everything);

            // Unmuting: the loader catches up with the wanted mics and reloads the snare top.
            loader.setWantedMics (allMics);
            expect (runAudioThreadUntil ([&] { return source.isMicLoaded (snareTop); }), "mic not reloaded");
            expect (runAudioThreadUntil ([&] { return loader.getMemoryUsage() == everything; }));

            // Unloading frees the store (on the loader thread) and the mic plays silence.
            loader.setWantedMics (withoutSnareTop);
            expect (runAudioThreadUntil ([&] { return ! source.isMicLoaded (snareTop); }), "mic not unloaded");
            expect (loader.getMemoryUsage() < everything);
        }
    }
};

//==============================================================================
class StorageTests final : public juce::UnitTest
{
public:
    StorageTests() : juce::UnitTest ("Sample storage", "Lithium") {}

    void runTest() override
    {
        beginTest ("16- and 24-bit samples round-trip exactly");

        for (const auto bits : { 16, 24 })
        {
            SampleLayout layout (bits);
            const auto id = layout.add (0, 2, 4);
            auto store = layout.createStore (0);

            const auto full = bits == 16 ? 32767 : 8388607;
            const int values[] { 0, 1, -1, full, -full - 1, 12345, -12345, full / 3 };
            auto* p = layout.getWritePointer (*store, id);

            for (const auto v : values)
            {
                SampleLayout::pack (p, layout.bytesPerSample, v);
                p += layout.bytesPerSample;
            }

            InMemorySampleSource source (std::make_shared<SampleLayout> (layout));
            source.attachStore (0, std::move (store));

            juce::AudioBuffer<float> out (2, 6);
            SampleCursor cursor;
            source.open (id, cursor);
            source.read (cursor, out.getArrayOfWritePointers(), 6);

            const auto scale = bits == 16 ? 32768.0f : 8388608.0f;

            for (int i = 0; i < 8; ++i)
                expectEquals (juce::roundToInt (out.getSample (i % 2, i / 2) * scale), values[i]);

            // Reading past the end gives silence.
            expectEquals (out.getSample (0, 5), 0.0f);
        }

        beginTest ("Mono 24-bit unpacking (the disk streamer's) is exact at every length");
        {
            // unpack has a mono 24-bit fast path that loads 4 bytes per sample
            // and decodes the buffer's last sample byte by byte. Every length
            // from 1 up exercises that hand-over; the guard values around the
            // destination catch writes outside [destOffset, destOffset + n).
            constexpr int full = 8388607;
            const int values[] { 0, 1, -1, full, -full - 1, 12345, -12345, full / 3 };
            constexpr int destOffset = 3;
            constexpr float guard = 99.0f;

            for (int n = 1; n <= 8; ++n)
            {
                std::vector<std::byte> bytes ((size_t) n * 3);

                for (int i = 0; i < n; ++i)
                    SampleLayout::pack (bytes.data() + (size_t) i * 3, 3, values[i]);

                std::vector<float> decoded ((size_t) (destOffset + n + 2), guard);
                float* dest[] { decoded.data() };
                SampleLayout::unpack (bytes.data(), 3, 1, dest, destOffset, n);

                for (int i = 0; i < n; ++i)
                    expectEquals (decoded[(size_t) (destOffset + i)], (float) values[i] / 8388608.0f);

                expectEquals (decoded[(size_t) destOffset - 1], guard);
                expectEquals (decoded[(size_t) (destOffset + n)], guard);
            }
        }
    }
};

//==============================================================================
class EngineTests final : public juce::UnitTest
{
public:
    EngineTests() : juce::UnitTest ("Engine", "Lithium") {}

    void runTest() override
    {
        beginTest ("Round-robins never repeat back to back");
        {
            Kit kit;
            kit.numMics = 1;
            kit.hitSamples.resize (5);
            kit.zones.push_back ({ 1, 127, 1.0f, 0.0f, 0, 5 });
            kit.initialiseRoundRobins();
            juce::Random random (1);

            std::array<int, 5> counts {};
            int last = -1;

            for (int i = 0; i < 1000; ++i)
            {
                const auto hit = kit.nextRoundRobin (0, random);
                expect (hit != last, "immediate repeat at pick " + juce::String (i));
                ++counts[(size_t) hit];
                last = hit;
            }

            for (auto c : counts)
                expectEquals (c, 200);   // shuffle bags play every round-robin once per cycle
        }

        beginTest ("Harder hits pick louder zones");
        {
            EngineRig rig;
            float previous = 0.0f;

            for (const auto velocity : { 25, 75, 120 })
            {
                rig.note (36, velocity);
                rig.render (4096);
                const auto p = rig.peakOf ("kickOut");
                expect (p > previous * 1.3f, "velocity " + juce::String (velocity) + " not louder");
                previous = p;
                rig.engine.stopAll (rig.kit);
            }
        }

        beginTest ("Velocity crossfade plays both neighbouring zones near a boundary");
        {
            EngineRig rig;
            rig.params.velocityCrossfade = true;
            rig.note (38, 20);
            expectEquals (rig.voices(), 1);
            rig.engine.stopAll (rig.kit);

            rig.note (38, 51);   // zones meet between 50 and 51
            expectEquals (rig.voices(), 2);
            rig.engine.stopAll (rig.kit);

            rig.params.velocityCrossfade = false;
            rig.note (38, 51);
            expectEquals (rig.voices(), 1);
        }

        beginTest ("All mics of a hit play sample-aligned");
        {
            EngineRig rig;
            rig.note (38, 127);
            rig.render (2048);

            // At unity pitch, every mic's output must be its recording times one
            // common gain (and its default pan), sample for sample.
            const auto& kit = rig.kit;
            const auto& art = kit.articulations[(size_t) kit.notes.targets[38].articulation];
            const auto& zone = kit.zones[(size_t) (art.firstZone + art.numZones - 1)];
            float commonGain = -1.0f;
            bool aligned = true;

            auto readMic = [&] (int hit, int mic)
            {
                juce::AudioBuffer<float> recording (2, 2048);
                SampleCursor cursor;
                kit.samples->open (kit.getSample (hit, mic), cursor);
                kit.samples->read (cursor, recording.getArrayOfWritePointers(), 2048);
                return recording;
            };

            const auto snareTop = shared().mic ("snareTop");

            for (int rr = 0; rr < zone.numHits && commonGain < 0.0f; ++rr)
            {
                const auto hit = zone.firstHit + rr;
                const auto recording = readMic (hit, snareTop);
                const auto* out = rig.bus.getReadPointer (kit.mics[(size_t) snareTop].busChannel);
                const auto* rec = recording.getReadPointer (0);
                const auto i = (int) (std::max_element (rec, rec + 2048, [] (float a, float b) { return std::abs (a) < std::abs (b); }) - rec);
                const auto g = out[i] / rec[i];
                bool matches = true;

                for (int n = 0; n < 2048; ++n)
                    matches = matches && std::abs (out[n] - rec[n] * g) < 1.0e-5f;

                if (! matches)
                    continue;

                commonGain = g;

                for (const auto* id : { "snareBottom", "overheads", "room", "hihat" })
                {
                    const auto mic = shared().mic (id);
                    const auto other = readMic (hit, mic);
                    const auto* o = rig.bus.getReadPointer (kit.mics[(size_t) mic].busChannel);

                    for (int n = 0; n < 2048; ++n)
                        aligned = aligned && std::abs (o[n] - other.getSample (0, n) * commonGain) < 1.0e-5f;
                }
            }

            expect (commonGain > 0.0f, "close mic output didn't match either round-robin");
            expect (aligned, "mics are not sample-aligned");
        }

        beginTest ("Unity pitch plays the recording exactly, at any block size");
        {
            // Voice skips the interpolator at unity pitch and carries a 4-frame
            // window from one block to the next. Blocks shorter than the window
            // (1, 2, 3) are the cases where that hand-over can go wrong.
            constexpr int length = 2048;
            const auto snareTop = shared().mic ("snareTop");

            for (const auto blockSize : { 1, 2, 3, 5, 37, 512 })
            {
                EngineRig rig;
                rig.note (38, 127);
                juce::AudioBuffer<float> played (1, length);

                for (int done = 0; done < length; done += blockSize)
                {
                    const auto n = std::min (blockSize, length - done);
                    rig.render (n);
                    played.copyFrom (0, done, rig.bus, rig.kit.mics[(size_t) snareTop].busChannel, 0, n);
                }

                // Whichever round-robin played, the output is it times one gain.
                const auto& kit = rig.kit;
                const auto& art = kit.articulations[(size_t) kit.notes.targets[38].articulation];
                const auto& zone = kit.zones[(size_t) (art.firstZone + art.numZones - 1)];
                bool matched = false;

                for (int rr = 0; rr < zone.numHits && ! matched; ++rr)
                {
                    juce::AudioBuffer<float> recording (2, length);
                    SampleCursor cursor;
                    kit.samples->open (kit.getSample (zone.firstHit + rr, snareTop), cursor);
                    kit.samples->read (cursor, recording.getArrayOfWritePointers(), length);
                    kit.samples->close (cursor);

                    const auto* rec = recording.getReadPointer (0);
                    const auto* out = played.getReadPointer (0);
                    const auto peak = (int) (std::max_element (rec, rec + length, [] (float a, float b) { return std::abs (a) < std::abs (b); }) - rec);
                    const auto g = out[peak] / rec[peak];
                    matched = g > 0.0f;

                    for (int i = 0; i < length && matched; ++i)
                        matched = std::abs (out[i] - rec[i] * g) < 1.0e-6f;
                }

                expect (matched, "block size " + juce::String (blockSize) + " doesn't play the recording sample for sample");
            }
        }

        beginTest ("Resampled playback matches a reference resampler, at any block size");
        {
            // A plain, slow restatement of Voice's resampler: 32.32 fixed-point
            // positions over the recording with one silent frame in front, and
            // 4-point Hermite interpolation. Voice must produce the same samples
            // however the output is split into blocks.
            constexpr int length = 2048;
            constexpr double hostRate = 48000.0;
            const auto snareTop = shared().mic ("snareTop");

            auto hermite = [] (float xm1, float x0, float x1, float x2, float t)
            {
                const auto c1 = 0.5f * (x1 - xm1);
                const auto c2 = xm1 - 2.5f * x0 + 2.0f * x1 - 0.5f * x2;
                const auto c3 = 0.5f * (x2 - xm1) + 1.5f * (x0 - x1);
                return ((c3 * t + c2) * t + c1) * t + x0;
            };

            for (const auto tune : { 0.0f, 3.0f, -5.0f })     // at 48 kHz from a 44.1 kHz kit, even 0 resamples
            {
                for (const auto blockSize : { 1, 2, 3, 5, 37, 512 })
                {
                    EngineRig rig (hostRate);
                    rig.piece ("snare").tuneSemitones = tune;
                    rig.note (38, 127);
                    juce::AudioBuffer<float> played (1, length);

                    for (int done = 0; done < length; done += blockSize)
                    {
                        const auto n = std::min (blockSize, length - done);
                        rig.render (n);
                        played.copyFrom (0, done, rig.bus, rig.kit.mics[(size_t) snareTop].busChannel, 0, n);
                    }

                    const auto& kit = rig.kit;
                    const auto& target = kit.notes.targets[38];
                    const auto& art = kit.articulations[(size_t) target.articulation];
                    const auto& piece = kit.pieces[(size_t) art.piece];
                    const auto& zone = kit.zones[(size_t) (art.firstZone + art.numZones - 1)];
                    const auto ratio = std::exp2 ((tune + piece.defaultTune) / 12.0) * piece.sampleRate / hostRate;
                    const auto increment = (std::uint64_t) std::llround (ratio * 4294967296.0);
                    bool matched = false;

                    for (int rr = 0; rr < zone.numHits && ! matched; ++rr)
                    {
                        // The recording with the silent frame in front: frame f is at index f + 1.
                        constexpr int sourceFrames = length * 2 + 8;
                        juce::AudioBuffer<float> recording (2, sourceFrames);
                        recording.clear();
                        SampleCursor cursor;
                        kit.samples->open (kit.getSample (zone.firstHit + rr, snareTop), cursor);
                        std::array<float*, 2> dest { recording.getWritePointer (0, 1), recording.getWritePointer (1, 1) };
                        kit.samples->read (cursor, dest.data(), sourceFrames - 1);
                        kit.samples->close (cursor);

                        std::vector<float> reference ((size_t) length);
                        const auto* c = recording.getReadPointer (0);

                        for (int i = 0; i < length; ++i)
                        {
                            const auto pos = (std::uint64_t) i * increment;
                            const auto m = (size_t) (pos >> 32);
                            const auto t = (float) (std::uint32_t) pos * (1.0f / 4294967296.0f);
                            reference[(size_t) i] = hermite (c[m], c[m + 1], c[m + 2], c[m + 3], t);
                        }

                        const auto* out = played.getReadPointer (0);
                        const auto peak = (int) (std::max_element (reference.begin(), reference.end(), [] (float a, float b) { return std::abs (a) < std::abs (b); }) - reference.begin());
                        const auto g = out[peak] / reference[(size_t) peak];
                        matched = g > 0.0f;

                        for (int i = 0; i < length && matched; ++i)
                            matched = std::abs (out[i] - reference[(size_t) i] * g) < 1.0e-6f;
                    }

                    expect (matched, "tune " + juce::String (tune) + ", block size " + juce::String (blockSize)
                                         + " doesn't match the reference resampler");
                }
            }
        }

        beginTest ("Every mic channel is audible for the hits that use it");
        {
            EngineRig rig;

            for (const auto note : { 36, 38, 42, 48, 50, 41, 49, 51 })
                rig.note (note, 110);

            rig.render (8192);

            for (const auto& m : shared().info.mics)
                expect (rig.peakOf (m.id) > 0.001f, m.id + " is silent");
        }

        beginTest ("Closing the hi-hat chokes the open hi-hat");
        {
            EngineRig rig;
            rig.note (46);
            rig.render (4410);
            expectEquals (rig.voices(), 1);

            rig.note (42);           // closed
            expectEquals (rig.voices(), 2);
            rig.render (2205);       // 50 ms: the 30 ms choke fade is done
            expectEquals (rig.voices(), 1);

            rig.engine.stopAll (rig.kit);
            rig.note (46);
            rig.render (4410);
            rig.note (44);           // pedal
            rig.render (2205);
            expectEquals (rig.voices(), 1);

            rig.engine.stopAll (rig.kit);
            rig.note (46);
            rig.note (46);           // open doesn't choke open
            rig.render (2205);
            expectEquals (rig.voices(), 2);
        }

        beginTest ("Cymbals are choked by their choke note and by poly aftertouch");
        {
            EngineRig rig;          // choke notes come from the kit: crash 85, ride 88, china 90
            rig.note (49);
            rig.render (4410);
            expectEquals (rig.voices(), 1);
            rig.note (85);
            rig.render (4410);
            expectEquals (rig.voices(), 0);

            rig.note (51);
            rig.render (4410);
            rig.engine.polyAftertouch (rig.kit, 51, 127);
            rig.render (4410);
            expectEquals (rig.voices(), 0);
        }

        beginTest ("Chokes fade rather than cut");
        {
            EngineRig rig;
            rig.note (46, 127);
            rig.render (4410);
            rig.note (42, 1);      // a quiet closed hat chokes the loud open one...
            rig.render (256);      // ...but 6 ms later the open hat is still fading out
            expectEquals (rig.voices(), 2);
            rig.render (2048);
            expectEquals (rig.voices(), 1);
        }

        beginTest ("Tune changes pitch by resampling");
        {
            EngineRig rig;
            rig.note (50);
            const auto natural = rig.renderUntilSilent();

            rig.piece ("tom1").tuneSemitones = 12.0f;
            rig.note (50);
            const auto octaveUp = rig.renderUntilSilent();

            rig.piece ("tom1").tuneSemitones = -12.0f;
            rig.note (50);
            const auto octaveDown = rig.renderUntilSilent();

            expectWithinAbsoluteError ((double) octaveUp / natural, 0.5, 0.05);
            expectWithinAbsoluteError ((double) octaveDown / natural, 2.0, 0.1);
        }

        beginTest ("Decay shortens the envelope");
        {
            EngineRig rig;
            rig.note (49);
            const auto natural = rig.renderUntilSilent();

            rig.piece ("crash").decay = 0.0f;
            rig.note (49);
            const auto shortest = rig.renderUntilSilent();
            expect (shortest < natural / 4, "decay 0 should be far shorter than natural");
        }

        beginTest ("Open hi-hat hits can be left out of the envelope");
        {
            EngineRig rig;
            const auto lengthOf = [&] (int note) { rig.note (note); return rig.renderUntilSilent(); };
            const auto closed = lengthOf (42), open = lengthOf (46), crash = lengthOf (49);

            rig.piece ("hihat").decay = 0.0f;
            expect (lengthOf (46) < open / 4, "the envelope shortens open hits too, unless they're excluded");

            rig.piece ("hihat").excludeOpen = true;
            expectEquals (lengthOf (46), open);
            expect (lengthOf (42) < closed, "closed hits are still shortened");

            // Only hi-hats have open hits.
            rig.piece ("crash").decay = 0.0f;
            rig.piece ("crash").excludeOpen = true;
            expect (lengthOf (49) < crash / 4);
        }

        beginTest ("Piece mute, solo and mic sends");
        {
            EngineRig rig;
            rig.piece ("snare").mute = true;
            rig.note (38);
            rig.render (4096);
            expectEquals (rig.peakOf ("snareTop"), 0.0f);
            rig.engine.stopAll (rig.kit);

            rig.piece ("snare").mute = false;
            rig.piece ("kick").solo = true;
            rig.note (38);
            rig.render (4096);
            expectEquals (rig.peakOf ("snareTop"), 0.0f);
            rig.engine.stopAll (rig.kit);

            rig.piece ("kick").solo = false;
            rig.piece ("snare").sends[(size_t) MicRole::overheads] = 0.0f;
            rig.note (38);
            rig.render (4096);
            expect (rig.peakOf ("snareTop") > 0.01f);
            expectEquals (rig.peakOf ("overheads"), 0.0f);
        }

        beginTest ("Voice stealing keeps the pool bounded");
        {
            EngineRig rig;

            for (int i = 0; i < 400; ++i)
            {
                rig.note (i % 2 == 0 ? 49 : 51, 100);
                rig.note (38, 100);
                rig.note (36, 100);
                rig.render (32);
                expect (rig.voices() <= DrumEngine::numVoices);
            }

            rig.renderUntilSilent();
            expectEquals (rig.voices(), 0);
        }

        beginTest ("Host sample rates other than the kit's");
        {
            EngineRig rig (96000.0);
            rig.note (50);
            const auto at96 = rig.renderUntilSilent();
            EngineRig rig44;
            rig44.note (50);
            const auto at44 = rig44.renderUntilSilent();
            expectWithinAbsoluteError ((double) at96 / at44, 96000.0 / 44100.0, 0.1);
        }

        beginTest ("Close mics feed their drum's channel; overheads and room keep their own");
        {
            EngineRig rig (sampleRate, false);   // the real routing
            const auto snare = shared().piece ("snare");
            const auto snareTop = shared().mic ("snareTop");
            const auto overheads = shared().mic ("overheads");
            auto channelPeak = [&] (int piece)
            {
                return std::max (rig.pieceBus.getMagnitude (piece * 2, 0, rig.pieceBus.getNumSamples()),
                                 rig.pieceBus.getMagnitude (piece * 2 + 1, 0, rig.pieceBus.getNumSamples()));
            };

            rig.note (38, 110);
            rig.render (2048);
            expect (channelPeak (snare) > 0.01f, "nothing in the snare's channel");
            expectEquals (rig.peakOf ("snareTop"), 0.0f);
            expect (rig.peakOf ("overheads") > 0.001f, "nothing on the overheads");
            expectEquals (channelPeak (shared().piece ("kick")), 0.0f);
            rig.engine.stopAll (rig.kit);

            // Muting every close mic empties the drum's channel, but not the overheads.
            for (int m = 0; m < rig.kit.numMics; ++m)
                rig.params.mics[(size_t) m].mute = rig.kit.mics[(size_t) m].direct;

            rig.note (38, 110);
            rig.render (2048);
            expectEquals (channelPeak (snare), 0.0f);
            expect (rig.peakOf ("overheads") > 0.001f);
            rig.engine.stopAll (rig.kit);

            // A close mic's pan places it in the drum's channel.
            for (auto& m : rig.params.mics)
                m.mute = false;

            for (int m = 0; m < rig.kit.numMics; ++m)
                rig.params.mics[(size_t) m].solo = m == snareTop;

            rig.params.mics[(size_t) snareTop].pan = -1.0f - rig.kit.mics[(size_t) snareTop].defaultPan;   // hard left
            rig.note (38, 110);
            rig.render (2048);
            expect (rig.pieceBus.getMagnitude (snare * 2, 0, 2048) > 0.01f);
            expectLessThan (rig.pieceBus.getMagnitude (snare * 2 + 1, 0, 2048), 1.0e-4f);
            juce::ignoreUnused (overheads);
        }

        beginTest ("Shaping: attack, pitch bend, tone and dynamics");
        {
            EngineRig rig;
            auto& snare = rig.piece ("snare");

            auto firstMs = [&] (float attackMs)
            {
                snare.attackMs = attackMs;
                rig.note (38, 110);
                rig.render (441);   // 10 ms
                const auto p = rig.peakOf ("snareTop");
                rig.engine.stopAll (rig.kit);
                return p;
            };

            expectLessThan (firstMs (40.0f), firstMs (0.0f) * 0.5f);
            snare.attackMs = 0.0f;

            // An upward bend plays the sample faster at first, so it ends sooner.
            auto length = [&] (float bend)
            {
                snare.pitchEnvSemitones = bend;
                snare.pitchEnvMs = 1000.0f;
                rig.note (38, 110);
                return rig.renderUntilSilent();
            };

            const auto straight = length (0.0f), bent = length (12.0f);
            expect (bent < straight, juce::String (bent) + " vs " + juce::String (straight));
            snare.pitchEnvSemitones = 0.0f;

            // A low tone cut takes the highs out: less sample-to-sample movement.
            auto roughness = [&] (float lowPassHz)
            {
                snare.toneLowPassHz = lowPassHz;
                rig.note (38, 110);
                rig.render (4096);
                const auto* x = rig.bus.getReadPointer (rig.kit.mics[(size_t) shared().mic ("snareTop")].busChannel);
                double sum = 0.0;

                for (int i = 1; i < 4096; ++i)
                    sum += std::abs (x[i] - x[i - 1]);

                rig.engine.stopAll (rig.kit);
                return sum;
            };

            expectLessThan (roughness (600.0f), roughness (PieceParams::toneOpenHz) * 0.6);
            snare.toneLowPassHz = PieceParams::toneOpenHz;

            // More dynamics: soft hits get softer; loud ones stay put.
            auto level = [&] (float dynamics, int velocity)
            {
                snare.dynamics = dynamics;
                rig.note (38, velocity);
                rig.render (2048);
                const auto p = rig.peakOf ("snareTop");
                rig.engine.stopAll (rig.kit);
                return p;
            };

            expectLessThan (level (1.0f, 20), level (0.0f, 20) * 0.5f);
            // (Within a few percent: the two hits are different round-robins.)
            const auto loud = level (0.0f, 127);
            expectWithinAbsoluteError (level (1.0f, 127), loud, loud * 0.03f);
            snare.dynamics = 0.0f;
        }

        beginTest ("The engine reports which zone and round-robin each hit played");
        {
            EngineRig rig;
            const auto snare = shared().piece ("snare");
            const auto& art = shared().info.pieces[(size_t) snare].articulations[0];
            const auto before = rig.feedback.pieceHits[(size_t) snare].load();

            for (const auto velocity : { 5, 64, 127 })
            {
                rig.engine.trigger (rig.kit, shared().info.pieces[(size_t) snare].firstArticulation, velocity, rig.params);
                const auto hit = LastHit::unpack (rig.feedback.lastHit[(size_t) snare].load());
                expect (hit.has_value());
                expectEquals (hit->velocity, velocity);
                expectEquals (hit->articulation, shared().info.pieces[(size_t) snare].firstArticulation);

                const auto& zone = art.zones[(size_t) hit->zone];
                expect (velocity >= zone.velocityLow && velocity <= zone.velocityHigh);
                expect (juce::isPositiveAndBelow (hit->roundRobin, zone.numRoundRobins));
            }

            expectEquals ((int) (rig.feedback.pieceHits[(size_t) snare].load() - before), 3);
            expectEquals ((int) rig.kit.notes.targets[38].articulation, shared().info.pieces[(size_t) snare].firstArticulation,
                          "the snare's first articulation should be on note 38");
        }

        beginTest ("The mixer applies the kit's default level, pan and polarity");
        {
            EngineRig rig;
            Mixer mixer;
            mixer.prepare (sampleRate, 4096);

            Kit kit;   // a one-mic kit, to look at the mixer on its own
            kit.numMics = 1;
            kit.mics[0] = { 1, MicRole::room, 0, -0.5f, 1.0f, false };   // a room mic at half level, inverted, hard right

            juce::AudioBuffer<float> out (2, 4096);
            EngineParams params;

            // Let the mixer's 20 ms gain smoothing reach its target, then send an impulse.
            mixer.getMicBus().clear();
            mixer.process (kit, 4096, params, { out.getWritePointer (0), out.getWritePointer (1) }, {});

            out.clear();
            mixer.getMicBus().setSample (0, 0, 1.0f);
            mixer.process (kit, 64, params, { out.getWritePointer (0), out.getWritePointer (1) }, {});

            expectWithinAbsoluteError (out.getSample (0, 0), 0.0f, 1.0e-6f);
            expect (out.getSample (1, 0) < -0.5f, "right channel should carry the inverted signal");
        }
    }
};

//==============================================================================
class ImporterTests final : public juce::UnitTest
{
public:
    ImporterTests() : juce::UnitTest ("DrumGizmo importer", "Lithium") {}

    void runTest() override
    {
        beginTest ("Power values become contiguous velocity zones");
        {
            std::vector<double> powers;

            for (int i = 0; i < 30; ++i)
                powers.push_back (0.02 + 0.98 * std::pow ((double) ((i * 7) % 30) / 29.0, 2.0));   // unsorted, uneven

            const auto zones = importer::makeZones (powers, 8, 3);
            expectEquals ((int) zones.size(), 8);
            expectEquals (zones.front().velocityLow, 1);
            expectEquals (zones.back().velocityHigh, 127);

            int total = 0;
            double lastPower = -1.0;

            for (size_t z = 0; z < zones.size(); ++z)
            {
                expect (zones[z].samples.size() >= 3);
                expect (zones[z].velocityHigh >= zones[z].velocityLow);

                if (z > 0)
                    expectEquals (zones[z].velocityLow, zones[z - 1].velocityHigh + 1);

                for (const auto s : zones[z].samples)
                {
                    expect (powers[(size_t) s] >= lastPower, "zones must hold samples in power order");
                    lastPower = powers[(size_t) s];
                }

                total += (int) zones[z].samples.size();
            }

            expectEquals (total, 30);

            // Too few samples for the minimum: one zone with all of them.
            const auto few = importer::makeZones ({ 0.3, 0.1 }, 8, 3);
            expectEquals ((int) few.size(), 1);
            expectEquals ((int) few[0].samples.size(), 2);
            expectEquals (few[0].samples[0], 1);   // quietest first
        }

        beginTest ("Imports a DrumGizmo kit with its license, chokes, MIDI map and audio");
        {
            const auto temp = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                  .getChildFile ("lithium-importer-test-" + juce::String (juce::Random::getSystemRandom().nextInt64()));
            const auto source = temp.getChildFile ("TinyKit");
            const auto kits = temp.getChildFile ("Kits");
            makeTinyDrumGizmoKit (source);

            importer::Options options;
            options.source = source;
            options.kitsFolder = kits;
            options.maxZones = 2;
            options.minRoundRobins = 2;

            std::vector<importer::ImportedKit> results;
            const auto r = importer::importKits (options, results);
            expect (r.wasOk(), r.getErrorMessage());

            if (r.failed() || results.empty())
            {
                temp.deleteRecursively();
                return;
            }

            const auto folder = results[0].folder;
            expect (folder.getChildFile ("LICENSE.txt").loadFileAsString().contains ("CC BY 4.0"));
            expect (folder.getChildFile ("Original README.md").existsAsFile());

            KitManifest m;
            const auto parsed = KitManifest::parse (folder, m);
            expect (parsed.wasOk(), parsed.getErrorMessage());
            expectEquals (m.credits.name, juce::String ("TinyKit"));
            expectEquals (m.credits.licenseName, juce::String ("CC BY 4.0"));

            // Mics: the overheads pair up (audience side: the drummer's right on the left).
            const auto oh = m.findMic ("oh");
            expect (oh >= 0 && m.mics[(size_t) oh].channels == 2 && m.mics[(size_t) oh].role == MicRole::overheads);
            expect (m.findMic ("sntop") >= 0);

            // Pieces: the hi-hat group became one piece; open is choked by closed.
            const auto hihat = m.findPiece ("hihat");
            expect (hihat >= 0);

            if (hihat >= 0)
            {
                const auto& arts = m.pieces[(size_t) hihat].articulations;
                expectEquals ((int) arts.size(), 2);
                expect (arts[0].chokes.contains (arts[1].chokeGroup) || arts[1].chokes.contains (arts[0].chokeGroup));
            }

            const auto snare = m.findPiece ("snare");
            expect (snare >= 0 && m.pieces[(size_t) snare].role == PieceRole::snare);

            if (snare >= 0)
                expectEquals ((int) m.pieces[(size_t) snare].articulations[0].zones.size(), 2);

            expectEquals ((int) m.midiMap.size(), 3);

            // It loads and plays, and 16-bit audio is stored exactly as it came.
            KitInfo info;
            juce::String error;
            auto kit = KitLoader::loadKit (folder, MidiMap::kitDefault(), info, error);
            expect (kit != nullptr, error);

            if (kit != nullptr)
            {
                expectEquals (info.bitsPerSample, 16);

                const auto& art = kit->articulations[(size_t) kit->notes.targets[38].articulation];
                const auto& zone = kit->zones[(size_t) art.firstZone];
                const auto hit = zone.firstHit;
                const auto mic = m.findMic ("sntop");

                juce::AudioBuffer<float> got (1, 64);
                SampleCursor cursor;
                kit->samples->open (kit->getSample (hit, mic), cursor);
                kit->samples->read (cursor, got.getArrayOfWritePointers(), 64);

                // The quietest snare sample has its snare-top channel on file channel 3, at 0.1 * 2^-k.
                bool exact = true;

                for (int i = 0; i < 64; ++i)
                    exact = exact && std::abs (got.getSample (0, i) - tinySample (0, 3, i)) < 1.0e-6f;

                expect (exact, "16-bit audio should load bit-exact");
            }

            temp.deleteRecursively();
        }

        beginTest ("The older instrument format's velocity groups are the zones, and joined instruments their round-robins");
        {
            // A gap (0.4-0.6) is shared by its neighbors; two samples of one group share a zone.
            const auto zones = importer::zonesFromGroups ({ { 0.6, 1.0 }, { 0.0, 0.2 }, { 0.2, 0.4 }, { 0.0, 0.2 } });
            expectEquals ((int) zones.size(), 3);

            if (zones.size() == 3)
            {
                expectEquals (zones[0].velocityLow, 1);
                expectEquals (zones[0].velocityHigh, 25);
                expectEquals (zones[1].velocityLow, 26);
                expectEquals (zones[1].velocityHigh, 63);
                expectEquals (zones[2].velocityHigh, 127);
                expect (zones[0].samples == std::vector<int> { 1, 3 });
                expect (zones[2].samples == std::vector<int> { 0 });
            }

            expect (importer::zonesFromGroups ({ { 0.0, 0.5 }, { 0.3, 1.0 } }).empty(), "overlapping groups can't be zones");

            const auto temp = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                  .getChildFile ("lithium-groups-test-" + juce::String (juce::Random::getSystemRandom().nextInt64()));
            const auto source = temp.getChildFile ("TinyKit");
            makeTinyDrumGizmoKit (source);

            // The snare and the closed hat, in the older format: no powers, one group per sample.
            for (const auto* instrument : { "Snare", "HihatClosed" })
            {
                const auto file = source.getChildFile (instrument).getChildFile (juce::String (instrument) + ".xml");
                auto xml = file.loadFileAsString();
                juce::String groups;

                for (const auto* power : { "0.1", "0.15", "0.8", "0.9" })
                    xml = xml.replace (" power=\"" + juce::String (power) + "\"", "");

                for (int s = 0; s < 4; ++s)
                    groups << "<velocity lower=\"" << 0.25 * s << "\" upper=\"" << 0.25 * (s + 1) << "\"><sampleref probability=\"1\" name=\""
                           << instrument << s << "\"/></velocity>";

                file.replaceWithText (xml.replace ("</samples>", "</samples><velocities>" + groups + "</velocities>"));
            }

            const auto mapping = temp.getChildFile ("mapping.json");
            mapping.replaceWithText (R"({ "pieces": [ { "id": "snare", "name": "Snare", "role": "snare", "articulations": [
                { "instrument": "Snare", "with": ["HihatClosed"], "id": "center", "name": "Center" } ] } ],
                "late": { "channels": ["OHL", "OHR"], "frames": { "Snare": 50 } } })");

            importer::Options options;
            options.source = source;
            options.kitsFolder = temp.getChildFile ("Kits");
            options.mappingFile = mapping;

            std::vector<importer::ImportedKit> results;
            const auto r = importer::importKits (options, results);
            expect (r.wasOk() && ! results.empty(), r.getErrorMessage());

            if (r.wasOk() && ! results.empty())
            {
                KitManifest m;
                expect (KitManifest::parse (results[0].folder, m).wasOk());
                expectEquals ((int) m.pieces.size(), 2, "the joined instrument isn't a piece of its own");
                const auto& snare = m.pieces[(size_t) m.findPiece ("snare")].articulations[0];
                expectEquals ((int) snare.zones.size(), 4);

                for (const auto& z : snare.zones)
                    expectEquals ((int) z.roundRobins.size(), 2);

                // Late channels skip ahead; the close mic, in the same file, doesn't.
                for (const auto& src : snare.zones[0].roundRobins[0].sources)
                {
                    const auto isLate = m.mics[(size_t) src.mic].id.startsWith ("oh");
                    expectEquals ((int) src.start, isLate ? 50 : 0, m.mics[(size_t) src.mic].id);
                }

                int notes = 0;

                for (const auto& e : m.midiMap)
                    notes += e.note == 38 || e.note == 42 ? 1 : 0;

                expectEquals (notes, 2, "both instruments' notes still play");
            }

            temp.deleteRecursively();
        }

        beginTest ("Repairs the recordings a mapping lists, and nothing else");
        {
            const auto temp = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                  .getChildFile ("lithium-repair-test-" + juce::String (juce::Random::getSystemRandom().nextInt64()));
            const auto source = temp.getChildFile ("TinyKit");
            makeTinyDrumGizmoKit (source);

            // Hits of a low note and noise. The first two have a buzz at 3 kHz from 100 ms on.
            constexpr double rate = 44100.0, buzzHz = 3000.0;
            constexpr int length = 22050;
            auto recording = [&] (int s) { return source.getChildFile ("Snare/samples/" + juce::String (s + 1) + "-Snare.wav"); };

            for (int s = 0; s < 4; ++s)
            {
                juce::Random random (s + 1);
                juce::AudioBuffer<float> audio (4, length);

                for (int i = 0; i < length; ++i)
                {
                    const auto t = i / rate, fade = std::exp (-t / 0.15);
                    const auto buzz = s < 2 && t > 0.1 ? 0.05 * std::sin (juce::MathConstants<double>::twoPi * buzzHz * t) : 0.0;

                    for (int c = 0; c < 4; ++c)
                        audio.setSample (c, i, (float) ((0.2 * std::sin (juce::MathConstants<double>::twoPi * 100.0 * t) + 0.04 * (random.nextDouble() - 0.5)) * fade
                                                        + buzz / (c + 1)));
                }

                writeWav (recording (s), audio, 16);
            }

            const auto mapping = temp.getChildFile ("mapping.json");
            mapping.replaceWithText (R"({ "repairs": { "tones": ["1-Snare"], "ringFrom": { "2-Snare": "4-Snare" },
                                                       "fadeOut": { "3-Snare": [0.2, 0.3] } } })");

            importer::Options options;
            options.source = source;
            options.kitsFolder = temp.getChildFile ("Kits");
            options.mappingFile = mapping;
            std::vector<importer::ImportedKit> results;
            const auto r = importer::importKits (options, results);
            expect (r.wasOk() && ! results.empty(), r.getErrorMessage());

            if (r.wasOk() && ! results.empty())
            {
                juce::AudioFormatManager formats;
                formats.registerBasicFormats();

                auto load = [&] (const juce::File& f)
                {
                    juce::AudioBuffer<float> audio;

                    if (const std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (f)); reader != nullptr)
                    {
                        audio.setSize ((int) reader->numChannels, (int) reader->lengthInSamples);
                        reader->read (&audio, 0, audio.getNumSamples(), 0, true, true);
                    }

                    return audio;
                };

                // The first sample that differs, on any channel.
                auto sameUpTo = [] (const juce::AudioBuffer<float>& a, const juce::AudioBuffer<float>& b)
                {
                    for (int i = 0; i < std::min (a.getNumSamples(), b.getNumSamples()); ++i)
                        for (int c = 0; c < a.getNumChannels(); ++c)
                            if (! juce::exactlyEqual (a.getSample (c, i), b.getSample (c, i)))
                                return i;

                    return std::min (a.getNumSamples(), b.getNumSamples());
                };

                // How strong one frequency is, from 200 to 400 ms.
                auto levelAt = [&] (const juce::AudioBuffer<float>& a, int channel, double hz)
                {
                    std::complex<double> sum;

                    for (int i = 8820; i < 17640; ++i)
                        sum += (double) a.getSample (channel, i) * std::polar (1.0, -juce::MathConstants<double>::twoPi * hz * i / rate);

                    return std::abs (sum) / 4410.0;
                };

                const auto folder = results[0].folder.getChildFile ("audio");
                std::array<juce::AudioBuffer<float>, 4> before, after;

                for (int s = 0; s < 4; ++s)
                {
                    before[(size_t) s] = load (recording (s));
                    after[(size_t) s] = load (folder.getChildFile ("Snare/samples/" + juce::String (s + 1) + "-Snare.wav"));
                    expectEquals (after[(size_t) s].getNumChannels(), 4);
                }

                expectEquals (after[0].getNumSamples(), length);
                expectGreaterOrEqual (sameUpTo (before[0], after[0]), (int) (0.055 * rate), "the attack stays as it was");
                expectGreaterOrEqual (sameUpTo (before[1], after[1]), (int) (0.060 * rate), "the attack stays as it was");

                for (int c = 0; c < 4; ++c)
                {
                    expectLessThan (levelAt (after[0], c, buzzHz), 0.2 * levelAt (before[0], c, buzzHz), "the tone is turned down");
                    expectLessThan (levelAt (after[1], c, buzzHz), 0.1 * levelAt (before[1], c, buzzHz), "the buzz is gone");

                    for (const auto s : { 0u, 1u })
                        expectWithinAbsoluteError (levelAt (after[s], c, 100.0) / levelAt (before[s], c, 100.0), 1.0, 0.02, "the lows stay");
                }

                expectEquals (after[2].getNumSamples(), (int) (0.3 * rate), "a faded recording ends there");
                expectGreaterOrEqual (sameUpTo (before[2], after[2]), (int) (0.2 * rate));
                expectLessThan (after[2].getMagnitude (after[2].getNumSamples() - 20, 20), 0.001f);

                expectEquals (after[3].getNumSamples(), length);
                expectEquals (sameUpTo (before[3], after[3]), length, "a recording that isn't listed is left alone");
                expect (results[0].folder.getChildFile ("LICENSE.txt").loadFileAsString().contains ("1-Snare, 2-Snare, 3-Snare"));
            }

            temp.deleteRecursively();
        }

        beginTest ("Models a rimshot and a sidestick from a kit's center hits, on every mic");
        {
            const auto temp = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                  .getChildFile ("lithium-modeled-test-" + juce::String (juce::Random::getSystemRandom().nextInt64()));
            const auto source = temp.getChildFile ("TinyKit");
            makeTinyDrumGizmoKit (source);

            // A snare of three notes: loud at its close mic (file channel 3),
            // quieter and 100 samples later at the overheads (1 and 2).
            constexpr int delay = 100, onset = 20;

            for (int s = 0; s < 4; ++s)
            {
                juce::AudioBuffer<float> audio (4, 12000);
                audio.clear();

                for (int i = onset; i < 12000 - delay; ++i)
                {
                    const auto t = (i - onset) / 44100.0;
                    auto v = 0.0;

                    for (const auto hz : { 210.0, 460.0, 900.0 })
                        v += std::sin (juce::MathConstants<double>::twoPi * hz * t) * std::exp (-t / 0.05) * 0.2;

                    v *= 0.1 + 0.3 * s;
                    audio.setSample (2, i, (float) v);
                    audio.setSample (0, i + delay, (float) (0.3 * v));
                    audio.setSample (1, i + delay, (float) (0.2 * v));
                }

                writeWav (source.getChildFile ("Snare/samples/" + juce::String (s + 1) + "-Snare.wav"), audio, 16);
            }

            importer::Options options;
            options.source = source;
            options.kitsFolder = temp.getChildFile ("Kits");
            options.maxZones = 2;
            options.minRoundRobins = 2;
            std::vector<importer::ImportedKit> results;
            const auto imported = importer::importKits (options, results);
            expect (imported.wasOk() && ! results.empty(), imported.getErrorMessage());

            if (imported.wasOk() && ! results.empty())
            {
                const auto folder = results[0].folder;
                const auto kitJson = folder.getChildFile ("kit.json").loadFileAsString();
                KitManifest before, after;
                expect (KitManifest::parse (folder, before).wasOk());
                const auto from = before.pieces[(size_t) before.findPiece ("snare")].articulations[0].id;

                const auto recipe = importer::StrokeRecipe::fromJson (juce::JSON::parse (R"({ "kit": ")" + before.id + R"(", "name": "TinyKit", "version": 2, "pieces": [
                    { "piece": "snare", "name": "Snare", "from": ")" + from + R"(", "closeMic": "sntop", "roundRobins": 1,
                      "strokes": [ { "id": "rimshot", "name": "Rimshot" }, { "id": "sidestick", "name": "Sidestick" }, { "id": "edge", "name": "Edge" } ],
                      "notes": { "37": "sidestick", "40": "rimshot" } } ] })"));
                expectEquals (recipe.summary(), juce::String ("snare rimshot, sidestick, edge"));
                expect (importer::strokeState (folder, recipe) == importer::StrokeState::none);

                // Stopped on the way: nothing is left behind.
                const auto stopped = importer::makeStrokes (folder, recipe, [] (double done) { return done < 0.5; });
                expect (stopped.failed() && ! folder.getSiblingFile ("Extended Articulations").exists());

                const auto r = importer::makeStrokes (folder, recipe);
                expect (r.wasOk(), r.getErrorMessage());
                expect (importer::strokeState (folder, recipe) == importer::StrokeState::made);
                const auto parsed = KitManifest::parse (folder, after);
                expect (parsed.wasOk(), parsed.getErrorMessage());
                expect (after.warnings.isEmpty(), after.warnings.joinIntoString ("; "));

                const auto& arts = after.pieces[(size_t) after.findPiece ("snare")].articulations;
                expectEquals ((int) arts.size(), 4);
                expectEquals (arts[0].id, from, "the recorded hits stay first");
                expectEquals (arts[1].name, juce::String ("Rimshot (modeled)"));
                expectEquals ((int) after.midiMap.size(), (int) before.midiMap.size() + 2);
                expectEquals (folder.getChildFile ("kit.json").loadFileAsString(), kitJson, "the kit itself isn't touched");
                const auto strokesFile = modeledStrokesFile (folder);
                expect (strokesFile.getSiblingFile ("LICENSE.txt").loadFileAsString().contains ("CC BY 4.0"));

                KitSummary summary;
                expect (readKitSummary (folder, summary));
                expect (std::any_of (summary.pieces.begin(), summary.pieces.end(), [] (const auto& p) { return p.articulations.size() == 4; }));

                juce::AudioFormatManager formats;
                formats.registerBasicFormats();
                const auto oh = after.findMic ("oh"), top = after.findMic ("sntop");

                for (size_t a = 1; a < arts.size(); ++a)
                {
                    expectEquals ((int) arts[a].zones.size(), 2);
                    auto quieterPeak = 0.0f;

                    for (const auto& zone : arts[a].zones)
                    {
                        expectEquals ((int) zone.roundRobins.size(), 1);
                        const auto& sources = zone.roundRobins[0].sources;
                        std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (after.folderOf (sources[0].source).getChildFile (sources[0].file)));
                        expect (reader != nullptr);

                        if (reader == nullptr)
                            continue;

                        juce::AudioBuffer<float> audio ((int) reader->numChannels, (int) reader->lengthInSamples);
                        reader->read (&audio, 0, audio.getNumSamples(), 0, true, true);
                        auto finite = true;

                        for (int ch = 0; ch < audio.getNumChannels(); ++ch)
                            for (int i = 0; i < audio.getNumSamples(); ++i)
                                finite = finite && std::isfinite (audio.getSample (ch, i));

                        expect (finite);
                        expect (audio.getMagnitude (0, audio.getNumSamples()) < 1.0f, "the kit loader clips at full scale");
                        expectWithinAbsoluteError (zone.gainDb, 8.0f, 0.01f);

                        for (const auto& src : sources)
                        {
                            const auto channel = src.fileChannels[0] - 1;   // kit.json counts from 1
                            const auto peak = audio.getMagnitude (channel, 0, audio.getNumSamples());

                            if (src.mic == top)
                            {
                                expect (peak > quieterPeak, "a harder hit is louder");
                                quieterPeak = peak;
                            }
                            else if (src.mic == oh)
                            {
                                expect (peak > 0.001f, "the overheads hear it too");
                                expect (audio.getMagnitude (channel, 0, onset + delay - 40) < 0.02f * peak,
                                        "but not before the sound gets there");
                            }
                        }
                    }
                }

                // Near the edge there's less of the lowest note, next to the one above it.
                auto lowToHigh = [&] (const ArticulationManifest& a)
                {
                    const auto& hit = a.zones.back().roundRobins.front();
                    const auto src = std::find_if (hit.sources.begin(), hit.sources.end(), [&] (const auto& x) { return x.mic == after.findMic ("sntop"); });
                    std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (after.folderOf (src->source).getChildFile (src->file)));
                    juce::AudioBuffer<float> audio ((int) reader->numChannels, 6000);
                    audio.clear();
                    reader->read (&audio, 0, 6000, 0, true, true);
                    std::array<double, 2> level {};

                    for (size_t n = 0; n < 2; ++n)
                    {
                        std::complex<double> sum;

                        for (int i = 0; i < 6000; ++i)
                            sum += (double) audio.getSample (src->fileChannels[0] - 1, i)
                                   * std::polar (1.0, -juce::MathConstants<double>::twoPi * (n == 0 ? 210.0 : 460.0) * i / 44100.0);

                        level[n] = std::abs (sum);
                    }

                    return level[0] / level[1];
                };

                expect (lowToHigh (arts[3]) < 0.65 * lowToHigh (arts[0]), "the edge hit is as deep as the center one");

                // A kit preset that lists its strokes and has a map of its own gets them
                // too, on the notes it had in common with the kit.
                {
                    const auto listed = folder.getSiblingFile ("Listed Preset");
                    listed.createDirectory();
                    listed.getChildFile ("kit.json").replaceWithText (R"({ "formatVersion": 2, "type": "preset", "id": "listed", "name": "Listed", "base": ")" + before.id
                        + R"(", "pieces": [ { "piece": "snare", "id": "main_snare", "articulations": [ ")" + from + R"(" ] } ], "midiMap": [ { "note": 38, "piece": "main_snare" } ] })");
                    KitManifest p;
                    const auto ok = KitManifest::parse (listed, p);
                    expect (ok.wasOk(), ok.getErrorMessage());
                    expectEquals ((int) p.pieces.front().articulations.size(), 4);
                    expect (std::any_of (p.midiMap.begin(), p.midiMap.end(), [] (const auto& e) { return e.note == 40 && e.piece == "main_snare" && e.articulation == "rimshot"; }));
                    listed.deleteRecursively();
                }

                // Two at once: the second gives up, and the first's are complete.
                {
                    std::atomic<bool> tried { false };
                    auto second = juce::Result::ok();
                    const auto first = importer::makeStrokes (folder, recipe, [&] (double done)
                    {
                        if (done > 0.3 && ! tried.exchange (true))
                            second = importer::makeStrokes (folder, recipe);

                        return true;
                    });
                    expect (first.wasOk(), first.getErrorMessage());
                    expect (tried && second.failed());
                    KitManifest both;
                    expect (KitManifest::parse (folder, both).wasOk() && both.warnings.isEmpty());
                }

                // Again: exactly the same sound.
                const auto file = strokesFile.getSiblingFile ("snare_sidestick/1-sidestick.flac");
                const auto firstRun = temp.getChildFile ("first run.flac");
                expect (file.copyFileTo (firstRun));
                expect (importer::makeStrokes (folder, recipe).wasOk());
                expect (file.hasIdenticalContentTo (firstRun));

                // They load and play, alone in the kit and through a kit preset that leaves a mic out.
                const auto preset = folder.getSiblingFile ("Tiny Preset");
                preset.createDirectory();
                preset.getChildFile ("kit.json").replaceWithText (R"({ "formatVersion": 2, "type": "preset", "id": "tiny-preset", "name": "Tiny Preset",
                    "base": ")" + before.id + R"(", "mics": { "oh": { "enabled": false } } })");

                for (const auto& kitFolder : { folder, preset })
                {
                    KitInfo info;
                    juce::String error;
                    const auto kit = KitLoader::loadKit (kitFolder, MidiMap::kitDefault(), info, error);
                    expect (kit != nullptr, error);

                    if (kit == nullptr)
                        continue;

                    const auto played = kit->notes.targets[40].articulation;
                    expect (played >= 0 && played != kit->notes.targets[38].articulation);
                    const auto& zone = kit->zones[(size_t) (kit->articulations[(size_t) played].firstZone + 1)];
                    KitManifest m;
                    expect (KitManifest::parse (kitFolder, m).wasOk());
                    juce::AudioBuffer<float> got (1, 2000);
                    got.clear();
                    SampleCursor cursor;
                    kit->samples->open (kit->getSample (zone.firstHit, m.findMic ("sntop")), cursor);
                    kit->samples->read (cursor, got.getArrayOfWritePointers(), 2000);
                    expect (got.getMagnitude (0, 2000) > 0.01f);
                }

                // Swapped into another kit, the piece brings them along, from their own folder.
                KitManifest host;
                expect (KitManifest::parse (testKitFolder, host).wasOk());
                const auto hostKits = temp.getChildFile ("Kits"), hostFolder = hostKits.getChildFile ("Host");
                expect (testKitFolder.copyDirectoryTo (hostFolder));
                expect (KitManifest::parse (hostFolder, host).wasOk());
                swaps::apply (host, { { "snare", before.id, "snare", true, false } });
                const auto& swapped = host.pieces[(size_t) host.findPiece ("snare")];
                expect (swapped.swap.has_value(), swapped.swapProblem);
                expectEquals ((int) swapped.articulations.size(), 4);

                for (const auto& a : swapped.articulations)
                    for (const auto& z : a.zones)
                        for (const auto& hit : z.roundRobins)
                            for (const auto& src : hit.sources)
                                expect (host.folderOf (src.source).getChildFile (src.file).existsAsFile(), src.file);

                // With a file gone, the kit still loads, without its strokes.
                file.deleteFile();
                expect (KitManifest::parse (folder, after).wasOk());
                expectEquals ((int) after.pieces[(size_t) after.findPiece ("snare")].articulations.size(), 1);
                expectEquals ((int) after.midiMap.size(), (int) before.midiMap.size());
                expect (! after.warnings.isEmpty());

                expect (importer::removeStrokes (folder));
                expect (! folder.getSiblingFile ("Extended Articulations").exists());

                // The Library's Add and Remove: made in the background, and a plugin playing the kit loads
                // it again when its strokes have come or gone.
                folder.getChildFile ("kit.json").replaceWithText (kitJson.replace (before.id.quoted(), "\"muldjordkit\"")
                                                                         .replace (from.quoted(), "\"center\"").replace ("\"sntop\"", "\"snare_top\""));
                {
                    LithiumDrumsProcessor processor;
                    juce::SharedResourcePointer<packs::StrokeMaker> maker;
                    const juce::String kitId { "muldjordkit" };

                    auto until = [] (const auto& done)
                    {
                        for (int i = 0; i < 1000 && ! done(); ++i)
                            juce::Thread::sleep (10);

                        return done();
                    };

                    auto strokes = [&]
                    {
                        processor.applyPendingKitLoad();
                        const auto info = processor.getKitInfo();
                        auto n = 0;

                        if (info != nullptr && ! processor.isKitLoading())
                            for (const auto& p : info->pieces)
                                if (p.id == "snare")
                                    n = (int) p.articulations.size();

                        return n;
                    };

                    processor.loadKit (folder, true);
                    expect (until ([&] { return strokes() == 1; }), "the kit never loaded");

                    maker->make (kitId, folder);
                    expect (maker->isBusy());
                    expect (until ([&] { return ! maker->isBusy(); }), "still making them");
                    const auto status = maker->getStatus (kitId);
                    expect (! status.has_value(), status.has_value() ? status->error : juce::String());
                    maker->dispatchPendingMessages();      // the tests have no message loop
                    expect (until ([&] { return strokes() == 4; }), "the kit wasn't loaded again with its strokes");

                    expect (maker->remove (kitId, folder));
                    maker->dispatchPendingMessages();
                    expect (until ([&] { return strokes() == 1; }), "the kit wasn't loaded again without them");

                    // Canceled: nothing made, and no error to show.
                    maker->make (kitId, folder);
                    maker->cancel (kitId);
                    expect (until ([&] { return ! maker->isBusy(); }));
                    expect (! maker->getStatus (kitId).has_value());
                    expect (! modeledStrokesFile (folder).existsAsFile());
                }

                // A recorded stroke is never doubled by a modeled one.
                folder.getChildFile ("kit.json").replaceWithText (kitJson.replace ("\"id\": \"" + from + "\"", "\"id\": \"rimshot\""));
                auto clash = recipe;
                clash.pieces = juce::JSON::parse (juce::JSON::toString (recipe.pieces).replace ("\"" + from + "\"", "\"rimshot\""));
                expect (importer::makeStrokes (folder, clash).failed());
            }

            temp.deleteRecursively();
        }
    }

private:
    // A recognisable value per (sample, file channel, frame), exactly
    // representable in 16 bits.
    static float tinySample (int sampleIndex, int fileChannel, int frame)
    {
        return (float) (((sampleIndex + 1) * 1000 + fileChannel * 100 + frame) % 16000) / 32768.0f;
    }

    static void makeTinyDrumGizmoKit (const juce::File& root)
    {
        root.createDirectory();

        // The older drumkit format, as DRSKit and MuldjordKit use. The file's
        // channel order differs from the kit's, as in the real kits.
        root.getChildFile ("TinyKit.xml").replaceWithText (R"(<?xml version="1.0" encoding="UTF-8"?>
<drumkit name="TinyKit" description="A test kit">
  <channels>
    <channel name="OHL"/><channel name="OHR"/><channel name="SnTop"/><channel name="Trigger"/>
  </channels>
  <instruments>
    <instrument name="Snare" file="Snare/Snare.xml">
      <channelmap in="OHL" out="OHL"/><channelmap in="OHR" out="OHR"/><channelmap in="SnTop" out="SnTop" main="true"/>
    </instrument>
    <instrument name="HihatClosed" group="hihat" file="HihatClosed/HihatClosed.xml"/>
    <instrument name="HihatOpen" group="hihat" file="HihatOpen/HihatOpen.xml"/>
  </instruments>
</drumkit>
)");

        root.getChildFile ("Midimap.xml").replaceWithText (R"(<?xml version="1.0" encoding="UTF-8"?>
<midimap><map note="38" instr="Snare"/><map note="42" instr="HihatClosed"/><map note="46" instr="HihatOpen"/></midimap>
)");

        root.getChildFile ("README.md").replaceWithText ("TinyKit is released under the Creative Commons Attribution 4.0 license.\n");

        int sampleIndex = 0;

        for (const auto* instrument : { "Snare", "HihatClosed", "HihatOpen" })
        {
            const auto folder = root.getChildFile (instrument);
            juce::String samples;
            const double powers[] { 0.1, 0.15, 0.8, 0.9 };

            for (int s = 0; s < 4; ++s)
            {
                const auto name = juce::String (s + 1) + "-" + instrument + ".wav";
                juce::AudioBuffer<float> audio (4, 2000);

                for (int ch = 0; ch < 4; ++ch)
                    for (int i = 0; i < 2000; ++i)
                        audio.setSample (ch, i, tinySample (sampleIndex, ch + 1, i));

                writeWav (folder.getChildFile ("samples/" + name), audio, 16);

                // File channel 1: OHR, 2: OHL, 3: SnTop, 4: Trigger.
                samples << "  <sample name=\"" << instrument << s << "\" power=\"" << powers[s] << "\">\n"
                        << "   <audiofile channel=\"OHR\" file=\"samples/" << name << "\" filechannel=\"1\"/>\n"
                        << "   <audiofile channel=\"OHL\" file=\"samples/" << name << "\" filechannel=\"2\"/>\n"
                        << "   <audiofile channel=\"SnTop\" file=\"samples/" << name << "\" filechannel=\"3\"/>\n"
                        << "   <audiofile channel=\"Trigger\" file=\"samples/" << name << "\" filechannel=\"4\"/>\n"
                        << "  </sample>\n";
                ++sampleIndex;
            }

            folder.getChildFile (juce::String (instrument) + ".xml")
                .replaceWithText ("<?xml version='1.0' encoding='UTF-8'?>\n<instrument version=\"2.0\" name=\""
                                  + juce::String (instrument) + "\">\n <samples>\n" + samples + " </samples>\n</instrument>\n");
        }
    }
};

//==============================================================================
class PresetTests final : public juce::UnitTest
{
public:
    PresetTests() : juce::UnitTest ("Kit presets and packs", "Lithium") {}

    void runTest() override
    {
        // A preset next to the generated test kit (presets find their base
        // kit by id, first in their own folder). Removed again at the end.
        const auto presetFolder = testKitFolder.getSiblingFile ("Preset Test");
        presetFolder.createDirectory();
        presetFolder.getChildFile ("kit.json").replaceWithText (R"({
            "formatVersion": 2, "type": "preset", "id": "preset-test", "name": "Preset Test",
            "base": "lithiumtestkit", "description": "Three pieces, tuned.",
            "pieces": [ { "piece": "snare", "articulations": ["rimshot", "center"], "tune": 3, "volumeDb": -6, "decay": 50 },
                        { "piece": "kick" },
                        { "piece": "tom1" },
                        { "piece": "tom1", "id": "tom_up", "name": "Tom Up", "tune": 5 } ],
            "mics": { "room": { "enabled": false }, "overheads": { "volumeDb": -3 } } })");

        beginTest ("A preset is its base kit with its own pieces, tuning and mics");
        {
            KitManifest base, m;
            expect (KitManifest::parse (testKitFolder, base).wasOk());
            const auto r = KitManifest::parse (presetFolder, m);
            expect (r.wasOk(), r.getErrorMessage());

            expect (m.isPreset);
            expectEquals (m.id, juce::String ("preset-test"));
            expectEquals (m.credits.name, juce::String ("Preset Test"));
            expectEquals (m.credits.basedOn, base.credits.name);
            expectEquals (m.credits.licenseName, base.credits.licenseName);
            expect (m.audioFolder == testKitFolder);

            expectEquals ((int) m.pieces.size(), 4);
            expectEquals (m.pieces[0].articulations[0].id, juce::String ("rimshot"));    // the preset's order
            expectEquals ((int) m.pieces[0].articulations.size(), 2);
            // The preset's changes are where the controls start; the piece
            // itself keeps the base kit's settings.
            const auto& baseSnare = base.pieces[(size_t) base.findPiece ("snare")];
            expectWithinAbsoluteError (m.pieces[0].tuneSemitones, baseSnare.tuneSemitones, 1.0e-6f);
            expectWithinAbsoluteError (m.pieces[0].volumeDb, baseSnare.volumeDb, 1.0e-6f);
            expectWithinAbsoluteError (m.pieces[0].decay, baseSnare.decay, 1.0e-6f);
            expectWithinAbsoluteError (m.pieces[0].start.tuneSemitones, 3.0f - baseSnare.tuneSemitones, 1.0e-6f);
            expectWithinAbsoluteError (m.pieces[0].start.volumeDb, -6.0f - baseSnare.volumeDb, 1.0e-6f);
            expectWithinAbsoluteError (m.pieces[0].start.decay, 0.5f / baseSnare.decay, 1.0e-6f);
            expectEquals (m.pieces[3].id, juce::String ("tom_up"));
            expectWithinAbsoluteError (m.pieces[1].start.volumeDb, 0.0f, 1.0e-6f);   // the kick is as the base kit has it

            // The room mic is gone, from the mic list and from every hit.
            expectEquals ((int) m.mics.size(), (int) base.mics.size() - 1);
            expect (m.findMic ("room") < 0);
            const auto oh = m.findMic ("overheads");
            const auto& baseOh = base.mics[(size_t) base.findMic ("overheads")];
            expectWithinAbsoluteError (m.mics[(size_t) oh].volumeDb, baseOh.volumeDb, 1.0e-6f);
            expectWithinAbsoluteError (m.mics[(size_t) oh].startVolumeDb, -3.0f - baseOh.volumeDb, 1.0e-6f);

            for (const auto& p : m.pieces)
                for (const auto& a : p.articulations)
                    for (const auto& z : a.zones)
                        for (const auto& h : z.roundRobins)
                            for (const auto& src : h.sources)
                                expect (src.mic < (int) m.mics.size() && ! src.file.containsIgnoreCase ("room"));
        }

        beginTest ("A preset loads only what it uses, and plays its tuning");
        {
            KitInfo info;
            juce::String error;
            auto kit = KitLoader::loadKit (presetFolder, MidiMap::kitDefault(), info, error);
            expect (kit != nullptr, error);

            if (kit != nullptr)
            {
                auto indexOf = [&info] (const char* id)
                {
                    for (size_t i = 0; i < info.pieces.size(); ++i)
                        if (info.pieces[i].id == id)
                            return (int) i;

                    return -1;
                };

                const auto snare = (size_t) indexOf ("snare"), kick = (size_t) indexOf ("kick");
                expect (info.isPreset);
                expect (info.folder == presetFolder);
                expect (info.memoryBytes < shared().info.memoryBytes / 2);

                // In the Kit tab's order, whatever order the preset lists them in.
                expectEquals ((int) kick, 0);
                expectEquals ((int) snare, 1);
                expectEquals (indexOf ("tom1"), 2);
                expectEquals (indexOf ("tom_up"), 3);
                expectEquals (info.pieces[snare].legacyIndex, 0, "before 1.0 the snare was first, as the preset lists it");

                expectWithinAbsoluteError (kit->pieces[snare].startTune, 3.0f, 1.0e-6f);
                expectWithinAbsoluteError (kit->pieces[snare].startGain, juce::Decibels::decibelsToGain (-6.0f), 1.0e-4f);
                expectWithinAbsoluteError (kit->pieces[snare].startDecay, 0.5f, 1.0e-6f);
                expectWithinAbsoluteError (info.pieces[snare].startVolumeDb, -6.0f, 1.0e-6f);

                // The same tom, tuned up five semitones, plays about 2^(-5/12) as long.
                EngineFeedback feedback;
                DrumEngine engine (feedback);
                engine.prepare (sampleRate);
                EngineParams params;
                params.resetForKit (*kit);
                params.velocityCrossfade = false;
                juce::AudioBuffer<float> bus (maxMicBusChannels, 512), pieceBus (maxPieces * 2, 512);

                auto lengthOf = [&] (int piece)
                {
                    engine.trigger (*kit, kit->pieces[(size_t) piece].firstArticulation, 100, params);
                    int n = 0;

                    for (; engine.getNumActiveVoices() > 0 && n < 44100 * 10; n += 512)
                    {
                        bus.clear();
                        pieceBus.clear();
                        engine.render (*kit, { bus, pieceBus }, 0, 512, params);
                    }

                    return n;
                };

                const auto natural = lengthOf (indexOf ("tom1")), tuned = lengthOf (indexOf ("tom_up"));
                expectWithinAbsoluteError ((double) tuned / natural, std::exp2 (-5.0 / 12.0), 0.06);

                // A piece's kit level is applied under its Volume parameter.
                kit->pieces[kick].defaultGain = 0.0f;
                engine.trigger (*kit, kit->pieces[kick].firstArticulation, 100, params);
                bus.clear();
                pieceBus.clear();
                engine.render (*kit, { bus, pieceBus }, 0, 512, params);
                expectEquals (bus.getMagnitude (0, 512) + pieceBus.getMagnitude (0, 512), 0.0f);
                engine.stopAll (*kit);
            }
        }

        beginTest ("A kit preset's changes show on its controls, and old saves keep their sound");
        {
            // The message loop doesn't run in the tests: load results are applied by hand.
            auto waitFor = [] (LithiumDrumsProcessor& p, const juce::File& folder)
            {
                for (int i = 0; i < 300; ++i)
                {
                    p.applyPendingKitLoad();

                    if (const auto info = p.getKitInfo(); info != nullptr && info->folder == folder && ! p.isKitLoading()
                                                          && ! p.isPresetLoading())
                        return true;

                    juce::Thread::sleep (20);
                }

                return false;
            };

            auto value = [] (LithiumDrumsProcessor& p, const juce::String& id) { return p.getParameters().getRawParameterValue (id)->load(); };
            auto set = [] (LithiumDrumsProcessor& p, const juce::String& id, float v)
            {
                auto* param = p.getParameters().getParameter (id);
                param->setValueNotifyingHost (param->convertTo0to1 (v));
            };

            LithiumDrumsProcessor processor;
            processor.loadKit (presetFolder, true);
            expect (waitFor (processor, presetFolder), "the preset kit never arrived");

            const auto info = processor.getKitInfo();
            const auto oh = [&] { for (size_t i = 0; i < info->mics.size(); ++i) if (info->mics[i].id == "overheads") return (int) i; return -1; }();
            auto piece = [&] (const char* id) { for (size_t i = 0; i < info->pieces.size(); ++i) if (info->pieces[i].id == id) return (int) i; return -1; };
            const auto snare = piece ("snare");
            const auto snareVolume = params::pieceParamId (snare, "volume"), snareTune = params::pieceParamId (snare, "tune");
            const auto snareDecay = params::pieceParamId (snare, "decay"), ohVolume = params::micParamId (oh, "volume");

            // A save from before 1.0 had the pieces in the preset's own order
            // (snare, kick, tom1, tom_up), not the Kit tab's: this puts a
            // parameters' state back that way.
            auto toLegacyOrder = [&] (juce::ValueTree tree)
            {
                std::vector<std::pair<juce::ValueTree, juce::String>> renames;

                for (const auto& child : tree)
                {
                    const auto id = child["id"].toString();
                    const auto n = id.substring (5).upToFirstOccurrenceOf ("_", false, false).getIntValue() - 1;

                    if (id.startsWith ("piece") && juce::isPositiveAndBelow (n, (int) info->pieces.size()))
                        renames.emplace_back (child, params::pieceParamId (info->pieces[(size_t) n].legacyIndex,
                                                                           id.fromFirstOccurrenceOf ("_", false, false).toStdString()));
                }

                for (auto& [child, id] : renames)
                    child.setProperty ("id", id, nullptr);

                return tree;
            };

            auto legacyProject = [&] (const juce::MemoryBlock& current, int version)
            {
                auto tree = toLegacyOrder (juce::ValueTree::fromXml (*juce::AudioProcessor::getXmlFromBinary (current.getData(), (int) current.getSize())));

                if (version > 1)
                    tree.setProperty ("stateVersion", version, nullptr);
                else
                    tree.removeProperty ("stateVersion", nullptr);

                juce::MemoryBlock old;
                juce::AudioProcessor::copyXmlToBinary (*tree.createXml(), old);
                return old;
            };

            // Chosen from the menu, the kit starts its controls where the preset set them.
            expectWithinAbsoluteError (value (processor, snareVolume), -6.0f, 0.05f);
            expectWithinAbsoluteError (value (processor, snareTune), 3.0f, 0.01f);
            expectWithinAbsoluteError (value (processor, snareDecay), 50.0f, 0.1f);
            expectWithinAbsoluteError (value (processor, ohVolume), -3.0f, 0.05f);
            expectWithinAbsoluteError (value (processor, params::pieceParamId (piece ("tom_up"), "tune")), 5.0f, 0.01f);
            expectWithinAbsoluteError (value (processor, params::pieceParamId (piece ("kick"), "volume")), 0.0f, 0.05f);

            // A project saved now comes back as it was.
            set (processor, snareVolume, -8.0f);
            juce::MemoryBlock saved;
            processor.getStateInformation (saved);

            {
                LithiumDrumsProcessor restored;
                restored.setStateInformation (saved.getData(), (int) saved.getSize());
                expect (waitFor (restored, presetFolder));
                expectWithinAbsoluteError (value (restored, snareVolume), -8.0f, 0.05f);
                expectWithinAbsoluteError (value (restored, ohVolume), -3.0f, 0.05f);
            }

            // A project saved by 0.9 (state version 2) has the pieces in the
            // preset's order: each piece's settings come back on that piece.
            {
                set (processor, params::pieceParamId (piece ("kick"), "tune"), -4.0f);
                juce::MemoryBlock current;
                processor.getStateInformation (current);
                const auto old = legacyProject (current, 2);

                LithiumDrumsProcessor restored;
                restored.setStateInformation (old.getData(), (int) old.getSize());
                expect (waitFor (restored, presetFolder));
                expectWithinAbsoluteError (value (restored, snareVolume), -8.0f, 0.05f, "the snare's settings stay on the snare");
                expectWithinAbsoluteError (value (restored, snareTune), 3.0f, 0.01f);
                expectWithinAbsoluteError (value (restored, params::pieceParamId (piece ("kick"), "tune")), -4.0f, 0.01f);
                expectWithinAbsoluteError (value (restored, params::pieceParamId (piece ("tom_up"), "tune")), 5.0f, 0.01f);
                set (processor, params::pieceParamId (piece ("kick"), "tune"), 0.0f);
            }

            // A project from before state version 2 kept the preset's changes
            // in the kit: its controls read 0 dB, Natural and no tuning for
            // the preset as it came. They come back with the changes added.
            set (processor, snareVolume, -2.0f);
            set (processor, snareTune, 0.0f);
            set (processor, snareDecay, 100.0f);
            set (processor, ohVolume, params::minVolumeDb);   // silenced stays silenced
            juce::MemoryBlock current;
            processor.getStateInformation (current);
            const auto old = legacyProject (current, 1);

            {
                LithiumDrumsProcessor restored;
                restored.setStateInformation (old.getData(), (int) old.getSize());
                expect (waitFor (restored, presetFolder));
                expectWithinAbsoluteError (value (restored, snareVolume), -8.0f, 0.05f);
                expectWithinAbsoluteError (value (restored, snareTune), 3.0f, 0.01f);
                expectWithinAbsoluteError (value (restored, snareDecay), 50.0f, 0.1f);
                expectWithinAbsoluteError (value (restored, ohVolume), params::minVolumeDb, 0.05f);
            }

            // A preset file of format 1, the same way. It's unmodified once loaded.
            set (processor, ohVolume, 0.0f);
            const auto presetFile = presetFolder.getSiblingFile ("Old Format.lithiumpreset");
            presets::Contents contents;
            contents.kitId = "preset-test";
            contents.kitPath = presetFolder.getFullPathName();
            contents.parameters = toLegacyOrder (processor.getParameters().copyState());
            expect (presets::write (presetFile, contents).wasOk());
            presetFile.replaceWithText (presetFile.loadFileAsString().replace ("formatVersion=\"3\"", "formatVersion=\"1\""));

            {
                LithiumDrumsProcessor other;
                expect (waitFor (other, testKitFolder));
                const auto r = other.loadPreset (presetFile);
                expect (r.wasOk(), r.getErrorMessage());
                expect (waitFor (other, presetFolder));
                expectWithinAbsoluteError (value (other, snareVolume), -8.0f, 0.05f);
                expectWithinAbsoluteError (value (other, snareTune), 3.0f, 0.01f);
                expectWithinAbsoluteError (value (other, ohVolume), -3.0f, 0.05f);
                expect (! other.isPresetModified());

                // Loaded again over its own kit (the quick way), it's the same.
                set (other, snareVolume, 0.0f);
                expect (other.loadPreset (presetFile).wasOk());
                expectWithinAbsoluteError (value (other, snareVolume), -8.0f, 0.05f);
                expectWithinAbsoluteError (value (other, ohVolume), -3.0f, 0.05f);
                expect (! other.isPresetModified());
            }

            presetFile.deleteFile();
        }

        beginTest ("The host's program list is \"Custom\", then the factory presets");
        {
            const auto factory = presetFolder.getSiblingFile ("Factory Programs Test");
            factory.deleteRecursively();

            auto write = [&] (const juce::String& path, const juce::String& kitId)
            {
                presets::Contents contents;
                contents.kitId = kitId;
                contents.kitName = kitId;
                contents.parameters = LithiumDrumsProcessor().getParameters().copyState();
                const auto file = factory.getChildFile (path);
                file.getParentDirectory().createDirectory();
                expect (presets::write (file, contents).wasOk());
                return file;
            };

            const auto alpha = write ("Rock/Alpha.lithiumpreset", "preset-test");
            write ("Rock/Missing Kit.lithiumpreset", "no-such-kit");
            write ("Jazz/Beta.lithiumpreset", "preset-test");
            test::setEnvironment ("LITHIUM_FACTORY_PRESETS_FOLDER", factory.getFullPathName());

            {
                LithiumDrumsProcessor processor;
                expectEquals (processor.getNumPrograms(), 4);
                expectEquals (processor.getProgramName (0), juce::String ("Custom"));
                expectEquals (processor.getProgramName (1), juce::String ("Jazz: Beta"));
                expectEquals (processor.getProgramName (2), juce::String ("Rock: Alpha"));
                expectEquals (processor.getProgramName (3), juce::String ("Rock: Missing Kit"));
                expectEquals (processor.getCurrentProgram(), 0);

                processor.setCurrentProgram (2);
                expectEquals (processor.getCurrentProgram(), 2);
                expect (processor.getPresetFile() == alpha);

                // A preset whose kit isn't installed doesn't load: the
                // program stays, and with no editor open, nothing waits to
                // be shown.
                processor.setCurrentProgram (3);
                expectEquals (processor.getCurrentProgram(), 2);
                expect (! processor.takeHostPresetError().has_value());

                // "Custom" keeps the sound and lets go of the preset.
                processor.setCurrentProgram (0);
                expectEquals (processor.getCurrentProgram(), 0);
                expect (processor.getPresetFile() == juce::File());

                // A factory preset loaded from the plugin's own browser is
                // the host's current program too.
                expect (processor.loadPreset (alpha).wasOk());
                expectEquals (processor.getCurrentProgram(), 2);
            }

            test::setEnvironment ("LITHIUM_FACTORY_PRESETS_FOLDER", {});
            factory.deleteRecursively();
        }

        beginTest ("Undo and redo: control changes, kits and presets");
        {
            auto waitFor = [] (LithiumDrumsProcessor& p, const juce::File& folder)
            {
                for (int i = 0; i < 300; ++i)
                {
                    p.applyPendingKitLoad();

                    if (const auto info = p.getKitInfo(); info != nullptr && info->folder == folder && ! p.isKitLoading()
                                                          && ! p.isPresetLoading())
                        return true;

                    juce::Thread::sleep (20);
                }

                return false;
            };

            auto value = [] (LithiumDrumsProcessor& p, const juce::String& id) { return p.getParameters().getRawParameterValue (id)->load(); };
            // As a control sets it: inside a gesture.
            auto turn = [] (LithiumDrumsProcessor& p, const juce::String& id, float v)
            {
                auto* param = p.getParameters().getParameter (id);
                param->beginChangeGesture();
                param->setValueNotifyingHost (param->convertTo0to1 (v));
                param->endChangeGesture();
            };

            LithiumDrumsProcessor processor;
            auto& history = processor.getUndoHistory();
            processor.loadKit (testKitFolder, true);   // replacing the default kit: a change
            expect (waitFor (processor, testKitFolder));
            history.clear();

            // Opening the editor isn't a change.
            {
                std::unique_ptr<juce::AudioProcessorEditor> editor (processor.createEditor());
                history.flush();
                expect (! history.canUndo(), "a step at start: " + history.getUndoName());
            }

            const auto volume = params::pieceParamId (0, "volume");
            const auto pan = params::pieceParamId (0, "pan");
            const auto volumeName = processor.getParameters().getParameter (volume)->getName (64);

            turn (processor, volume, -6.0f);
            history.flush();
            expect (history.canUndo());
            expectEquals (history.getUndoName(), volumeName);

            // The same control again straight away is the same step.
            turn (processor, volume, -9.0f);
            history.flush();

            // Host automation (no gesture) isn't recorded, and isn't undone.
            auto* panParam = processor.getParameters().getParameter (pan);
            panParam->setValueNotifyingHost (panParam->convertTo0to1 (50.0f));
            history.flush();
            expectEquals (history.getUndoName(), volumeName);

            history.undo();
            expectWithinAbsoluteError (value (processor, volume), 0.0f, 0.01f);
            expectWithinAbsoluteError (value (processor, pan), 50.0f, 0.5f);
            expect (! history.canUndo());
            expect (history.canRedo());

            history.redo();
            expectWithinAbsoluteError (value (processor, volume), -9.0f, 0.01f);

            // Changes made together are one step, named after what they share.
            turn (processor, params::pieceParamId (0, "tune"), 2.0f);
            turn (processor, params::pieceParamId (0, "decay"), 50.0f);
            history.flush();
            const auto sharedName = history.getUndoName();
            expect (sharedName.isNotEmpty() && sharedName != volumeName, sharedName);
            history.undo();
            expectWithinAbsoluteError (value (processor, params::pieceParamId (0, "tune")), 0.0f, 0.01f);
            expectWithinAbsoluteError (value (processor, params::pieceParamId (0, "decay")), 100.0f, 0.1f);

            // A new change drops what could be redone.
            turn (processor, pan, -25.0f);
            history.flush();
            expect (! history.canRedo());

            // Another kit, then undo: the first kit is back, with its settings.
            processor.loadKit (presetFolder, true);
            history.flush();
            expectEquals (history.getUndoName(), juce::String ("Change kit"));
            expect (! history.canUndo(), "undo waits while the kit loads");
            expect (waitFor (processor, presetFolder));
            expect (history.canUndo());
            expectWithinAbsoluteError (value (processor, volume), 0.0f, 0.01f);   // a new kit starts neutral

            history.undo();
            expect (waitFor (processor, testKitFolder));
            expectWithinAbsoluteError (value (processor, volume), -9.0f, 0.01f);
            expectWithinAbsoluteError (value (processor, pan), -25.0f, 0.5f);

            // And redo goes to the second kit again, as it was.
            history.redo();
            expect (waitFor (processor, presetFolder));
            expectWithinAbsoluteError (value (processor, volume), 0.0f, 0.01f);
        }

        beginTest ("Presets fail clearly without their base kit");
        {
            KitManifest m;
            const auto r = KitManifest::parse (R"({ "formatVersion": 2, "type": "preset", "name": "P", "base": "no-such-kit" })",
                                               presetFolder, m);
            expect (r.failed() && r.getErrorMessage().contains ("no-such-kit"), r.getErrorMessage());

            const auto bad = KitManifest::parse (R"({ "formatVersion": 2, "type": "preset", "name": "P", "base": "lithiumtestkit",
                                                      "pieces": [ { "piece": "cowbell" } ] })", presetFolder, m);
            expect (bad.failed() && bad.getErrorMessage().contains ("cowbell"), bad.getErrorMessage());
        }

        presetFolder.deleteRecursively();

        beginTest ("The library finds kits in content packs, and finds moved kits by id");
        {
            const auto temp = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                  .getChildFile ("lithium-library-test-" + juce::String (juce::Random::getSystemRandom().nextInt64()));
            const auto pack = temp.getChildFile ("Pack");
            pack.createDirectory();
            pack.getChildFile ("pack.json").replaceWithText (R"({ "formatVersion": 1, "id": "pack", "name": "A Pack",
                "license": { "name": "CC BY-SA 3.0", "file": "LICENSE.txt" } })");

            const juce::String kitJson = R"({ "formatVersion": 2, "id": "base-kit", "name": "Base", "sampleRate": 48000,
                "license": { "name": "CC BY-SA 3.0" }, "stats": { "ramBytes": 1234 },
                "mics": [ { "id": "m" } ],
                "pieces": [ { "id": "s", "role": "snare", "articulations": [ { "id": "c", "zones": [
                    { "velocity": [1, 127], "roundRobins": [ { "files": { "m": "a.wav" } } ] } ] } ] } ] })";
            pack.getChildFile ("Base").createDirectory();
            pack.getChildFile ("Base/kit.json").replaceWithText (kitJson);
            pack.getChildFile ("Pre").createDirectory();
            pack.getChildFile ("Pre/kit.json").replaceWithText (R"({ "formatVersion": 2, "type": "preset", "name": "Pre", "base": "base-kit" })");
            temp.getChildFile ("Loose").createDirectory();
            temp.getChildFile ("Loose/kit.json").replaceWithText (kitJson.replace ("base-kit", "loose").replace ("\"Base\"", "\"Loose\""));

            const auto library = kitlibrary::scan (temp);
            expectEquals ((int) library.packs.size(), 1);
            expect (library.packs[0].shareAlike);
            expectEquals ((int) library.kits.size(), 3);
            expectEquals (library.kits[0].credits().name, juce::String ("Base"));   // the pack's kits, kit first
            expect (library.kits[1].summary.isPreset);
            expectEquals (library.kits[1].credits().basedOn, juce::String ("Base"));
            expect (library.kits[1].credits().shareAlike);
            expectEquals (library.kits[2].pack, -1);                               // loose kits last
            expectEquals ((int) library.kits[0].summary.ramBytes, 1234);

            expect (findKitById ("base-kit", pack.getChildFile ("Pre")) == pack.getChildFile ("Base"));
            expect (findKitById ("loose", pack.getChildFile ("Pre")) == temp.getChildFile ("Loose"));

            // A project saved when the kit was a loose folder finds it in its pack by id.
            const auto oldPath = temp.getChildFile ("Base").getFullPathName();
            expect (kitlibrary::resolveSavedKit (oldPath, "base-kit", temp) == pack.getChildFile ("Base"));

            // Found without a full scan, but always the same kit as with one.
            for (const auto* id : { "base-kit", "loose", "not-installed", "" })
                expect (kitlibrary::resolveSavedKit (oldPath, id, temp) == kitlibrary::resolveSavedKit (oldPath, id, library), id);

            // Two kits with one id: the scan's order decides.
            expect (pack.getChildFile ("Base").copyDirectoryTo (temp.getChildFile ("A copy")));
            expect (kitlibrary::resolveSavedKit ({}, "base-kit", temp) == kitlibrary::resolveSavedKit ({}, "base-kit", kitlibrary::scan (temp)));

            temp.deleteRecursively();
        }
    }
};

//==============================================================================
class SfzTests final : public juce::UnitTest
{
public:
    SfzTests() : juce::UnitTest ("SFZ importer", "Lithium") {}

    void runTest() override
    {
        beginTest ("The parser resolves headers, #define, #include, note names and paths");
        {
            const auto temp = makeTemp();
            temp.getChildFile ("inc/defs.sfz").create();
            temp.getChildFile ("inc/defs.sfz").replaceWithText ("#define $KEY 38\n#define $KEYS 40 // comment\n");

            sfz::Instrument inst;
            const auto r = sfz::parse (R"(
                #include "inc/defs.sfz"
                <control> default_path=samples\ set_cc7=100
                <global> volume=-3
                <group> key=$KEY
                <region> sample=my snare.wav lovel=1 hivel=63
                <region> sample=b.wav lovel=64 volume=1 /* block
                comment */
                <group> lokey=c#4 hikey=$KEYS <region> sample=*silence
            )", temp.getChildFile ("kit.sfz"), inst);

            expect (r.wasOk(), r.getErrorMessage());
            expectEquals ((int) inst.regions.size(), 3);
            expectEquals (inst.regions[0].sample, juce::String ("samples/my snare.wav"));
            expectEquals (inst.regions[0].getNote ("lokey", -1), 38);
            expectEquals (inst.regions[0].getNumber ("volume", 0.0), -3.0);
            expectEquals (inst.regions[1].getNumber ("volume", 0.0), 1.0);   // the region's own value wins
            expect (inst.regions[2].isBuiltInSample());
            expectEquals (inst.regions[2].getNote ("lokey", -1), 61);
            expectEquals (inst.regions[2].getNote ("hikey", -1), 40);
            expectEquals (inst.controllerDefaults[7], 100.0);
            expectEquals (sfz::noteNumber ("c4"), 60);
            expectEquals (sfz::noteNumber ("a-1"), 9);
            expectEquals (sfz::noteNumber ("bb3"), 58);

            temp.deleteRecursively();
        }

        beginTest ("The parser reads ARIA-style libraries: one-line #defines, spaced labels, set_hdcc");
        {
            // Naked Drums' SFZ writes several #defines on a line, labels with
            // spaces before the sample, and high-resolution controller defaults.
            const auto temp = makeTemp();
            sfz::Instrument inst;
            const auto r = sfz::parse (R"(
                #define $LO 1            #define $HI 64
                #define $RR one
                <control> set_hdcc20=0.5 set_cc21=127
                <group> key=36
                <region> lovel=$LO hivel=$HI region_label=10 $RR sample=kick_$RR.flac
            )", temp.getChildFile ("kit.sfz"), inst);

            expect (r.wasOk(), r.getErrorMessage());
            expectEquals ((int) inst.regions.size(), 1);
            expectEquals (inst.regions[0].getNumber ("lovel", -1.0), 1.0);
            expectEquals (inst.regions[0].getNumber ("hivel", -1.0), 64.0);
            expectEquals (inst.regions[0].get ("region_label"), juce::String ("10 one"));
            expectEquals (inst.regions[0].sample, juce::String ("kick_one.flac"));
            expectWithinAbsoluteError (inst.controllerDefaults[20], 63.5, 1.0e-9);
            expectEquals (inst.controllerDefaults[21], 127.0);
            temp.deleteRecursively();
        }

        beginTest ("Velocity curves follow amp_veltrack and amp_velcurve_N");
        {
            sfz::Region r;
            expectWithinAbsoluteError (importer::velocityGain (r, 127), 1.0, 1.0e-9);
            expectWithinAbsoluteError (importer::velocityGain (r, 64), (64.0 / 127.0) * (64.0 / 127.0), 1.0e-9);

            r.opcodes["amp_veltrack"] = "0";
            expectWithinAbsoluteError (importer::velocityGain (r, 1), 1.0, 1.0e-9);

            r.opcodes["amp_veltrack"] = "100";
            r.opcodes["amp_velcurve_63"] = "0.8";
            expectWithinAbsoluteError (importer::velocityGain (r, 63), 0.8, 1.0e-9);
            expectWithinAbsoluteError (importer::velocityGain (r, 95), 0.9, 1.0e-9);   // halfway from (63, 0.8) to (127, 1)
        }

        beginTest ("Imports a multi-mic SFZ kit: zones, round-robins, offsets, chokes and presets");
        {
            const auto temp = makeTemp();
            const auto source = temp.getChildFile ("TinySfz");
            makeTinySfzKit (source);

            importer::Options options;
            options.source = source;
            options.kitsFolder = temp.getChildFile ("Kits");
            options.mappingFile = source.getChildFile ("mapping.json");

            std::vector<importer::ImportedKit> results;
            const auto r = importer::importKits (options, results);
            expect (r.wasOk(), r.getErrorMessage());

            if (r.failed() || results.size() != 2)
            {
                temp.deleteRecursively();
                return;
            }

            const auto packFolder = options.kitsFolder.getChildFile ("Tiny SFZ Pack");
            expect (packFolder.getChildFile ("pack.json").existsAsFile());
            expect (packFolder.getChildFile ("LICENSE.txt").loadFileAsString().contains ("CC0"));
            expect (results[1].isPreset);

            KitManifest m;
            const auto parsed = KitManifest::parse (results[0].folder, m);
            expect (parsed.wasOk(), parsed.getErrorMessage());
            expectEquals ((int) m.mics.size(), 2);

            const auto& snare = m.pieces[(size_t) m.findPiece ("snare")];
            const auto& zones = snare.articulations[0].zones;
            expectEquals ((int) zones.size(), 2);                  // 1-63 and 64-127, from the close mic's layers
            expectEquals (zones[0].velocityHigh, 63);
            expectEquals ((int) zones[0].roundRobins.size(), 2);   // seq_position 1 and 2
            expectWithinAbsoluteError (zones[0].gainDb, -3.0f, 0.01f);
            expectWithinAbsoluteError (zones[0].velocityRangeDb, 0.0f, 0.01f);   // amp_veltrack=0

            // Each hit plays both mics: the close mic's layer and the overhead's
            // round-robin, which starts 100 frames into its file. The CC-gated
            // "epic" region is left out.
            const auto& hit = zones[0].roundRobins[0];
            expectEquals ((int) hit.sources.size(), 2);
            const auto oh = m.findMic ("oh");

            for (const auto& src : hit.sources)
            {
                expect (! src.file.contains ("epic"));
                expectEquals ((int) src.start, src.mic == oh ? 100 : 0);
            }

            // Chokes from SFZ groups: closed and the pedal (through its silence
            // region) choke the open hi-hat.
            const auto& hh = m.pieces[(size_t) m.findPiece ("hihat")].articulations;
            expectEquals ((int) hh.size(), 3);
            expect (hh[1].chokeGroup.isNotEmpty() && hh[0].chokes.contains (hh[1].chokeGroup) && hh[2].chokes.contains (hh[1].chokeGroup));
            expectEquals ((int) m.midiMap.size(), 4);

            // It loads, the overhead sample really starts at frame 100, and the preset drops the close mic.
            KitInfo info;
            juce::String error;
            auto kit = KitLoader::loadKit (results[0].folder, MidiMap::kitDefault(), info, error);
            expect (kit != nullptr, error);

            if (kit != nullptr)
            {
                const auto& art = kit->articulations[(size_t) kit->notes.targets[38].articulation];
                const auto& zone = kit->zones[(size_t) art.firstZone];
                juce::AudioBuffer<float> got (2, 8);
                SampleCursor cursor;
                kit->samples->open (kit->getSample (zone.firstHit, oh), cursor);
                kit->samples->read (cursor, got.getArrayOfWritePointers(), 8);
                expectWithinAbsoluteError (got.getSample (0, 0), rampValue (100), 1.0e-4f);
                expectWithinAbsoluteError (got.getSample (0, 5), rampValue (105), 1.0e-4f);
            }

            KitInfo presetInfo;
            auto preset = KitLoader::loadKit (results[1].folder, MidiMap::kitDefault(), presetInfo, error);
            expect (preset != nullptr, error);
            // Its one recorded mic (the list also has the emulated pairs it can switch on).
            expectEquals ((int) std::count_if (presetInfo.mics.begin(), presetInfo.mics.end(), [] (const KitMicInfo& mic) { return ! mic.emulated; }), 1);
            expect (presetInfo.memoryBytes < info.memoryBytes);

            temp.deleteRecursively();
        }

        beginTest ("A mapping can add one of our own sounds to a library's");
        {
            const auto temp = makeTemp();
            const auto source = temp.getChildFile ("source");
            source.createDirectory();
            juce::AudioBuffer<float> tick (1, 480);
            tick.clear();
            tick.setSample (0, 0, 0.5f);

            if (std::unique_ptr<juce::OutputStream> stream = source.getChildFile ("tick.wav").createOutputStream())
            {
                // At the added sound's rate: a kit's samples all have one.
                const auto wav = juce::AudioFormatWriterOptions().withSampleRate (48000.0).withNumChannels (1).withBitsPerSample (24);

                if (auto writer = juce::WavAudioFormat().createWriterFor (stream, wav))
                    writer->writeFromAudioSampleBuffer (tick, 0, tick.getNumSamples());
            }

            source.getChildFile ("kit.sfz").replaceWithText ("<region> sample=tick.wav key=38\n");

            const auto map = [&] (const juce::String& sample)
            {
                source.getChildFile ("mapping.json").replaceWithText (R"({ "format": "sfz", "pack": { "name": "Added" }, "mics": "perPiece",
                    "addedSamples": [ { "sample": ")" + sample + R"(", "key": 34 } ],
                    "pieces": [ { "id": "snare", "role": "snare", "articulations": [ { "id": "center", "key": 38 } ] },
                                { "id": "long", "role": "kick", "articulations": [ { "id": "hit", "key": 34 } ] } ],
                    "kits": [ { "file": "kit.sfz", "name": "Added" } ] })");
            };

            importer::Options options;
            options.source = source;
            options.kitsFolder = temp.getChildFile ("Kits");
            options.mappingFile = source.getChildFile ("mapping.json");
            std::vector<importer::ImportedKit> results;

            map ("no-such-sound.wav");
            expect (importer::importKits (options, results).failed());

            results.clear();
            map ("long-kick.wav");
            const auto r = importer::importKits (options, results);
            expect (r.wasOk() && results.size() == 1, r.getErrorMessage());

            if (r.wasOk() && results.size() == 1)
            {
                KitInfo info;
                juce::String error;
                expect (KitLoader::loadKit (results[0].folder, MidiMap::kitDefault(), info, error) != nullptr, error);
                expectEquals ((int) info.pieces.size(), 2);
                expect (results[0].folder.getChildFile ("audio/added/long-kick.wav").getSize() > 100000);
            }

            // The library's folder is left as it was.
            expectEquals (source.getNumberOfChildFiles (juce::File::findFilesAndDirectories), 3);
            temp.deleteRecursively();
        }
    }

private:
    static juce::File makeTemp()
    {
        return juce::File::getSpecialLocation (juce::File::tempDirectory)
                   .getChildFile ("lithium-sfz-test-" + juce::String (juce::Random::getSystemRandom().nextInt64()));
    }

    // A ramp exactly representable in 16 bits, so the offset is easy to check.
    static float rampValue (int frame)   { return (float) (frame % 2000) / 32768.0f; }

    static void writeRamp (const juce::File& file, int channels)
    {
        juce::AudioBuffer<float> audio (channels, 2000);

        for (int ch = 0; ch < channels; ++ch)
            for (int i = 0; i < 2000; ++i)
                audio.setSample (ch, i, rampValue (i) * (ch == 0 ? 1.0f : 0.5f));

        writeWav (file, audio, 16);
    }

    static void makeTinySfzKit (const juce::File& root)
    {
        root.createDirectory();

        for (const auto* name : { "close/sn_lo_1.wav", "close/sn_lo_2.wav", "close/sn_hi_1.wav", "close/sn_hi_2.wav",
                                  "close/sn_epic.wav", "close/hh_closed.wav", "close/hh_open.wav", "close/hh_pedal.wav" })
            writeRamp (root.getChildFile ("samples/" + juce::String (name)), 1);

        for (const auto* name : { "oh/sn_1.wav", "oh/sn_2.wav" })
            writeRamp (root.getChildFile ("samples/" + juce::String (name)), 2);

        root.getChildFile ("inc/hats.sfz").create();
        root.getChildFile ("inc/hats.sfz").replaceWithText (R"(
            #define $HH_CLOSED 42
            <group> group=1 key=$HH_CLOSED <region> sample=close/hh_closed.wav
            <group> off_by=1 key=46 <region> sample=close/hh_open.wav
            <group> key=44 <region> sample=close/hh_pedal.wav <region> sample=*silence group=1
        )");

        root.getChildFile ("kit.sfz").replaceWithText (R"(
            <control> default_path=samples/ set_cc20=127
            #define $SNARE 38
            #include "inc/hats.sfz"
            <global> amp_veltrack=0 volume=-3
            <group> key=$SNARE seq_length=2
            <region> sample=close/sn_lo_1.wav lovel=1 hivel=63 seq_position=1 locc20=1
            <region> sample=close/sn_lo_2.wav lovel=1 hivel=63 seq_position=2 locc20=1
            <region> sample=close/sn_hi_1.wav lovel=64 hivel=127 seq_position=1 locc20=1
            <region> sample=close/sn_hi_2.wav lovel=64 hivel=127 seq_position=2 locc20=1
            <region> sample=oh/sn_1.wav seq_position=1 offset=100
            <region> sample=oh/sn_2.wav seq_position=2 offset=100
            <region> sample=close/sn_epic.wav locc21=1
        )");

        root.getChildFile ("mapping.json").replaceWithText (R"({
            "format": "sfz",
            "pack": { "id": "tiny-sfz", "name": "Tiny SFZ Pack" },
            "author": "The tests", "license": { "name": "CC0 1.0", "url": "https://creativecommons.org/publicdomain/zero/1.0/" },
            "mics": [ { "id": "close", "name": "Close", "samples": ["*/close/*"] },
                      { "id": "oh", "name": "Overheads", "role": "overheads", "samples": ["*/oh/*"] } ],
            "pieces": [
                { "id": "snare", "name": "Snare", "role": "snare", "articulations": [ { "id": "center", "name": "Center", "key": 38 } ] },
                { "id": "hihat", "name": "Hi-Hat", "role": "hihat", "articulations": [
                    { "id": "closed", "key": 42 }, { "id": "open", "key": 46 }, { "id": "pedal", "key": 44 } ] } ],
            "kits": [ { "file": "kit.sfz", "id": "tiny-sfz", "name": "Tiny SFZ" } ],
            "presets": [ { "id": "tiny-oh", "name": "Tiny OH", "base": "tiny-sfz", "mics": { "close": { "enabled": false } } } ]
        })");
    }
};

//==============================================================================
class StreamingTests final : public juce::UnitTest
{
public:
    StreamingTests() : juce::UnitTest ("Streaming", "Lithium") {}

    static juce::File testCache()   { return juce::File (LITHIUM_TEST_KITS_FOLDER).getSiblingFile ("test-cache").getChildFile ("unit"); }

    struct StreamingKit
    {
        std::unique_ptr<Kit> kit;
        KitInfo info;
        std::shared_ptr<const LoadPlan> plan;
        std::shared_ptr<StreamStats> stats = std::make_shared<StreamStats>();
        juce::String error;

        StreamingSampleSource& source()   { return static_cast<StreamingSampleSource&> (*kit->samples); }
    };

    static StreamingKit loadStreaming (const juce::File& folder, const juce::File& cache, MicMask mics = allMics)
    {
        StreamingKit k;
        KitLoader::Options options;
        options.mics = mics;
        options.streaming.mode = StreamingMode::always;
        options.streaming.cacheFolder = cache;
        options.streaming.preloadFrames = 4096;    // small, so most of each test sample streams
        options.streamStats = k.stats;
        k.kit = KitLoader::loadKit (folder, MidiMap::kitDefault(), k.info, k.error, options, &k.plan);
        return k;
    }

    /** The samples that stream furthest past their preload, longest first. */
    static std::vector<SampleId> longSamples (const SampleLayout& layout, size_t count)
    {
        std::vector<SampleId> ids;

        for (SampleId id = 0; id < (SampleId) layout.samples.size(); ++id)
            if (layout.samples[id].numFrames > layout.samples[id].storedFrames + 2 * StreamingSampleSource::ringFrames)
                ids.push_back (id);

        std::sort (ids.begin(), ids.end(), [&] (auto a, auto b) { return layout.samples[a].numFrames > layout.samples[b].numFrames; });
        ids.resize (std::min (ids.size(), count));
        return ids;
    }

    /** Reads a whole sample (or its first maxFrames) from a source in 512-frame blocks. */
    static juce::AudioBuffer<float> readAll (SampleSource& source, SampleId id, std::int64_t maxFrames = 1 << 30)
    {
        const auto n = (int) std::min (source.getNumFrames (id), maxFrames);
        juce::AudioBuffer<float> out (source.getNumChannels (id), n);
        SampleCursor cursor;
        source.open (id, cursor);

        for (int pos = 0; pos < n; pos += 512)
        {
            std::array<float*, 2> dest { out.getWritePointer (0, pos), out.getWritePointer (out.getNumChannels() - 1, pos) };
            source.read (cursor, dest.data(), std::min (512, n - pos));
        }

        source.close (cursor);
        return out;
    }

    void runTest() override
    {
        auto& ram = *shared().kit;

        beginTest ("A streaming kit keeps only its preloads in RAM and caches its audio once");
        {
            testCache().deleteRecursively();
            auto k = loadStreaming (testKitFolder, testCache());
            expect (k.kit != nullptr, k.error);

            if (k.kit == nullptr)
                return;

            expect (k.info.streaming);
            expect (k.kit->samples->isStreaming());
            expectEquals (k.info.fullMemoryBytes, shared().info.memoryBytes);
            expect (k.info.memoryBytes - k.info.streamBufferBytes < k.info.fullMemoryBytes / 2,
                    "preloads should be a fraction of the kit");

            const auto pack = streamcache::Pack::open (testCache(), k.plan->folders.front());
            const auto dataSize = pack.getDataFile().getSize();
            expect (dataSize > 0);

            for (const auto& f : k.plan->files)
                expect (pack.find (f.path) != nullptr, f.path);

            // Loading again reads the cache rather than adding to it.
            auto again = loadStreaming (testKitFolder, testCache());
            expect (again.kit != nullptr, again.error);
            expectEquals (pack.getDataFile().getSize(), dataSize);
        }

        auto k = loadStreaming (testKitFolder, testCache());

        if (k.kit == nullptr)
            return;

        auto& source = k.source();
        const auto ids = longSamples (source.getLayout(), 12);
        expect (ids.size() >= 4, "the test kit needs samples longer than preload + ring");

        beginTest ("Streamed audio is bit-identical to the same audio held in RAM");
        {
            // Twelve voices at once, read a little faster than real time
            // (512 frames per 4 ms), which the disk thread easily keeps up with.
            constexpr std::int64_t maxFrames = 3 * 44100;
            std::vector<juce::AudioBuffer<float>> streamed;
            std::vector<SampleCursor> cursors (ids.size());

            for (size_t v = 0; v < ids.size(); ++v)
            {
                streamed.emplace_back (source.getNumChannels (ids[v]), (int) std::min (source.getNumFrames (ids[v]), maxFrames));
                source.open (ids[v], cursors[v]);
                expect (cursors[v].streamSlot >= 0);
            }

            for (int pos = 0; pos < (int) maxFrames; pos += 512)
            {
                for (size_t v = 0; v < ids.size(); ++v)
                {
                    auto& out = streamed[v];

                    if (pos >= out.getNumSamples())
                        continue;

                    std::array<float*, 2> dest { out.getWritePointer (0, pos), out.getWritePointer (out.getNumChannels() - 1, pos) };
                    source.read (cursors[v], dest.data(), std::min (512, out.getNumSamples() - pos));
                }

                juce::Thread::sleep (4);
            }

            for (auto& c : cursors)
                source.close (c);

            expectEquals ((int) k.stats->dropouts.load(), 0);
            expectEquals ((int) k.stats->activeStreams.load(), 0);
            expect (k.stats->bytesRead.load() > 0);

            for (size_t v = 0; v < ids.size(); ++v)
            {
                const auto reference = readAll (*ram.samples, ids[v], maxFrames);
                float maxDiff = 0.0f;

                for (int ch = 0; ch < reference.getNumChannels(); ++ch)
                    for (int i = 0; i < reference.getNumSamples(); ++i)
                        maxDiff = std::max (maxDiff, std::abs (reference.getSample (ch, i) - streamed[v].getSample (ch, i)));

                expectEquals (maxDiff, 0.0f);
            }
        }

        beginTest ("A voice that outruns the disk plays silence for the gap and stays in step");
        {
            // Reading a whole sample in one go (thousands of times faster than
            // real time) must run past what the disk thread has read ahead.
            const auto id = ids[0];
            const auto before = k.stats->dropouts.load();
            const auto burst = readAll (source, id);
            const auto reference = readAll (*ram.samples, id);
            expect (k.stats->dropouts.load() > before, "expected dropouts");

            // Every frame is either the right audio or silence: never audio from elsewhere.
            int wrong = 0, silent = 0;

            for (int i = 0; i < reference.getNumSamples(); ++i)
            {
                const auto got = burst.getSample (0, i);

                const auto expected = reference.getSample (0, i);

                if (juce::exactlyEqual (got, 0.0f) && ! juce::exactlyEqual (expected, 0.0f))
                    ++silent;
                else if (! juce::exactlyEqual (got, expected))
                    ++wrong;
            }

            expectEquals (wrong, 0);
            expect (silent > 0);

            // The preload itself always plays.
            for (int i = 0; i < 4096; ++i)
                if (! juce::exactlyEqual (burst.getSample (0, i), reference.getSample (0, i)))
                    ++wrong;

            expectEquals (wrong, 0);
        }

        beginTest ("Stream slots are reused safely");
        {
            // Many more opens than there are slots, closed straight away while
            // the disk thread may still be reading for them.
            for (int i = 0; i < 1000; ++i)
            {
                SampleCursor c;
                source.open (ids[(size_t) i % ids.size()], c);
                std::array<float, 512> a {}, b {};
                std::array<float*, 2> dest { a.data(), b.data() };
                source.read (c, dest.data(), 512);
                source.close (c);
            }

            expectEquals ((int) k.stats->activeStreams.load(), 0);

            // ... and a slot that was reused plays the right audio afterwards.
            const auto id = ids[1];
            juce::AudioBuffer<float> out (source.getNumChannels (id), 3 * 44100);
            SampleCursor c;
            const auto before = k.stats->dropouts.load();
            source.open (id, c);

            for (int pos = 0; pos < out.getNumSamples(); pos += 512)
            {
                std::array<float*, 2> dest { out.getWritePointer (0, pos), out.getWritePointer (out.getNumChannels() - 1, pos) };
                source.read (c, dest.data(), std::min (512, out.getNumSamples() - pos));
                juce::Thread::sleep (2);
            }

            source.close (c);
            const auto reference = readAll (*ram.samples, id, out.getNumSamples());
            expectEquals ((int) (k.stats->dropouts.load() - before), 0);

            float maxDiff = 0.0f;

            for (int i = 0; i < reference.getNumSamples(); ++i)
                maxDiff = std::max (maxDiff, std::abs (reference.getSample (0, i) - out.getSample (0, i)));

            expectEquals (maxDiff, 0.0f);
        }

        beginTest ("A muted mic's preload comes back from the cache when it's unmuted");
        {
            const auto snareTop = shared().mic ("snareTop");
            const auto bit = 1u << snareTop;
            auto muted = loadStreaming (testKitFolder, testCache(), allMics & ~bit);
            expect (muted.kit != nullptr, muted.error);

            if (muted.kit == nullptr)
                return;

            expect (! muted.source().isMicLoaded (snareTop));

            std::array<std::unique_ptr<MicStore>, maxMics> stores;
            juce::String error;
            expect (KitLoader::decode (*muted.plan, bit, stores, error), error);
            muted.source().swapStore (snareTop, std::move (stores[(size_t) snareTop]));   // this thread plays the audio thread

            int checked = 0;

            for (SampleId id = 0; id < (SampleId) muted.source().getLayout().samples.size() && checked < 4; ++id)
            {
                if (muted.source().getLayout().samples[id].mic != snareTop)
                    continue;

                const auto reference = readAll (*ram.samples, id, 4096);
                const auto reloaded = readAll (muted.source(), id, 4096);

                for (int i = 0; i < reference.getNumSamples(); ++i)
                    expectEquals (reloaded.getSample (0, i), reference.getSample (0, i));

                ++checked;
            }

            expect (checked > 0);
        }

        beginTest ("Changed source files are cached again, and the cache can be cleared");
        {
            const auto temp = juce::File::createTempFile ("lithium-stream-test");
            const auto kitCopy = temp.getChildFile ("kit");
            const auto cache = temp.getChildFile ("cache");
            expect (testKitFolder.copyDirectoryTo (kitCopy));

            auto first = loadStreaming (kitCopy, cache);
            expect (first.kit != nullptr, first.error);

            if (first.kit != nullptr)
            {
                const auto path = first.plan->files.front().path;   // a copy: the plan goes away below
                const auto pack = streamcache::Pack::open (cache, first.plan->folders.front());
                const auto size = pack.getDataFile().getSize();
                const auto entryBytes = pack.find (path)->offsetOf (pack.find (path)->numChannels, 0) - pack.find (path)->offset;

                // Touch one file: it no longer matches its entry.
                const auto touched = first.plan->folders.front().getChildFile (path);
                expect (touched.setLastModificationTime (touched.getLastModificationTime() + juce::RelativeTime::seconds (10)));
                expect (streamcache::Pack::open (cache, first.plan->folders.front()).find (path) == nullptr);

                first = {};   // close the old kit's cache file before appending to it
                auto second = loadStreaming (kitCopy, cache);
                expect (second.kit != nullptr, second.error);

                const auto updated = streamcache::Pack::open (cache, second.plan->folders.front());
                expect (updated.find (path) != nullptr);
                expectEquals (updated.getDataFile().getSize(), size + entryBytes);

                // Clearing leaves packs that are in use alone.
                expectEquals (streamcache::clear (cache, { updated.getFolder() }), 0);
                second = {};
                expectEquals (streamcache::clear (cache, {}), 1);
                expectEquals (streamcache::getCacheSize (cache), (std::int64_t) 0);
            }

            temp.deleteRecursively();
        }
    }
};

//==============================================================================
class ProcessorTests final : public juce::UnitTest
{
public:
    ProcessorTests() : juce::UnitTest ("Processor", "Lithium") {}

    static void setParam (LithiumDrumsProcessor& p, const juce::String& id, float value)
    {
        auto* param = p.getParameters().getParameter (id);
        param->setValueNotifyingHost (param->convertTo0to1 (value));
    }

    /** Kits load in the background; wait for the test kit to be playable.
        The message loop isn't running in the tests, so the load result is
        applied by hand. */
    bool waitForKit (LithiumDrumsProcessor& p)
    {
        juce::AudioBuffer<float> buffer (p.getTotalNumOutputChannels(), 512);

        for (int i = 0; i < 200; ++i)
        {
            p.applyPendingKitLoad();
            p.prepareToPlay (sampleRate, 512);
            juce::MidiBuffer midi;
            midi.addEvent (juce::MidiMessage::noteOn (10, 38, (juce::uint8) 100), 0);
            p.processBlock (buffer, midi);

            if (buffer.getMagnitude (0, 0, 512) > 0.0f && p.getKitInfo() != nullptr)
                return true;

            juce::Thread::sleep (20);
        }

        return false;
    }

    void runTest() override
    {
        beginTest ("A new instance loads the default kit and plays MIDI");

        // The tests' kits folder holds only the synthetic kit (see TestMain).
        LithiumDrumsProcessor processor;
        expect (waitForKit (processor), "no sound from the test kit");
        expect (processor.getKitFolder() == testKitFolder);

        const auto& s = shared();

        beginTest ("Slot parameters are named after the kit's pieces and mics");
        {
            auto* p = processor.getParameters().getParameter (params::pieceParamId (s.piece ("snare"), "volume"));
            expect (p->getName (100).startsWith ("Lithium Brass Snare"), p->getName (100));
            auto* m = processor.getParameters().getParameter (params::micParamId (s.mic ("overheads"), "pan"));
            expectEquals (m->getName (100), juce::String ("Overheads Pan"));
        }

        beginTest ("processBlock doesn't allocate");
        {
            constexpr int blockSize = 256;
            juce::AudioBuffer<float> buffer (2, blockSize);

            // MIDI buffers allocate as events are added, so build them first.
            std::vector<juce::MidiBuffer> blocks (400);

            for (size_t i = 0; i < blocks.size(); ++i)
            {
                for (const auto note : { 36, 38, 42, 44, 46, 49, 51, 53, 52, 48, 45, 41, 85 })
                    if ((i + (size_t) note) % 5 == 0)
                        blocks[i].addEvent (juce::MidiMessage::noteOn (10, note, (juce::uint8) (20 + (i * 7) % 100)),
                                            (int) ((i * 31 + (size_t) note) % blockSize));

                if (i % 50 == 0)
                    blocks[i].addEvent (juce::MidiMessage::aftertouchChange (10, 49, 127), 10);
            }

            processor.prepareToPlay (sampleRate, blockSize);
            processor.audition (s.piece ("snare"), 90);
            processor.audition (s.piece ("ride"), 90);

            int allocations = 0;
            {
                test::ScopedAllocationCounter counter;

                for (auto& midi : blocks)
                    processor.processBlock (buffer, midi);

                allocations = counter.count();
            }

            expectEquals (allocations, 0);
        }

        beginTest ("processBlock doesn't allocate while a kit streams from disk");
        {
            test::setEnvironment ("LITHIUM_STREAMING", "always");
            LithiumDrumsProcessor streaming;
            expect (waitForKit (streaming), "no sound from the streaming test kit");
            expect (streaming.getKitInfo() != nullptr && streaming.getKitInfo()->streaming, "the kit should stream");

            constexpr int blockSize = 256;
            juce::AudioBuffer<float> buffer (2, blockSize);
            std::vector<juce::MidiBuffer> blocks (600);

            for (size_t i = 0; i < blocks.size(); ++i)
                for (const auto note : { 36, 38, 42, 46, 49, 51, 57 })
                    if ((i + (size_t) note) % 7 == 0)
                        blocks[i].addEvent (juce::MidiMessage::noteOn (10, note, (juce::uint8) 110), 17);

            streaming.prepareToPlay (sampleRate, blockSize);
            int allocations = 0;

            {
                test::ScopedAllocationCounter counter;

                // Roughly real time, so the disk thread has to keep up.
                for (auto& midi : blocks)
                {
                    streaming.processBlock (buffer, midi);
                    juce::Thread::sleep (3);
                }

                allocations = counter.count();
            }

            expectEquals (allocations, 0);
            expect (streaming.getStreamStats().bytesRead.load() > 0, "nothing was read from disk");
            expectEquals ((int) streaming.getStreamStats().dropouts.load(), 0);

            // Turning streaming off reloads the kit into RAM.
            test::setEnvironment ("LITHIUM_STREAMING", "never");
            streaming.reloadKit();

            for (int i = 0; i < 200 && (streaming.isKitLoading() || streaming.getKitInfo()->streaming); ++i)
            {
                juce::Thread::sleep (20);
                streaming.applyPendingKitLoad();
            }

            expect (! streaming.getKitInfo()->streaming, "the kit should be back in RAM");
        }

        beginTest ("Mics and the reverb return can be routed to aux outs");
        {
            auto layout = processor.getBusesLayout();

            for (int i = 1; i < layout.outputBuses.size(); ++i)
                layout.outputBuses.getReference (i) = juce::AudioChannelSet::stereo();

            expect (processor.setBusesLayout (layout));
            processor.prepareToPlay (sampleRate, 512);

            // The snare's channel on Aux 3, its reverb send on, and the reverb on
            // Aux 5. Only the snare top mic is soloed, so nothing reaches the
            // overhead and room channels on the main out.
            const auto snareTop = s.mic ("snareTop");
            const auto snare = s.piece ("snare");
            setParam (processor, params::micParamId (snareTop, "solo"), 1.0f);
            setParam (processor, params::pieceParamId (snare, "output"), 3.0f);
            setParam (processor, params::pieceParamId (snare, params::reverbSend), 0.0f);
            setParam (processor, params::reverbOutput, 5.0f);

            juce::AudioBuffer<float> buffer (processor.getTotalNumOutputChannels(), 512);
            juce::MidiBuffer midi;

            // Silence what's still ringing from earlier tests (a cymbal's bleed
            // into the snare top mic would play through the cymbal's channel),
            // and let the 20 ms gain smoothing settle on the new solo.
            midi.addEvent (juce::MidiMessage::allSoundOff (10), 0);

            for (int i = 0; i < 4; ++i)
            {
                processor.processBlock (buffer, midi);
                midi.clear();
            }

            midi.addEvent (juce::MidiMessage::noteOn (10, 38, (juce::uint8) 120), 0);
            processor.processBlock (buffer, midi);

            auto busPeak = [&] (int bus)
            {
                const auto ch = processor.getChannelIndexInProcessBlockBuffer (false, bus, 0);
                return std::max (buffer.getMagnitude (ch, 0, 512), buffer.getMagnitude (ch + 1, 0, 512));
            };

            expectEquals (busPeak (0), 0.0f);
            expect (busPeak (3) > 0.0f, "nothing on Aux 3");
            expect (busPeak (5) > 0.0f, "no reverb on Aux 5");
            expectEquals (busPeak (1), 0.0f);

            // A disabled aux out falls back to the main mix.
            layout = processor.getBusesLayout();
            layout.outputBuses.getReference (3) = juce::AudioChannelSet::disabled();
            expect (processor.setBusesLayout (layout));
            processor.prepareToPlay (sampleRate, 512);
            processor.processBlock (buffer, midi);
            expect (busPeak (0) > 0.0f, "a mic routed to a disabled aux out should play in the main mix");

            setParam (processor, params::micParamId (snareTop, "solo"), 0.0f);
            setParam (processor, params::pieceParamId (snare, "output"), 0.0f);
            setParam (processor, params::pieceParamId (snare, params::reverbSend), params::minVolumeDb);
            setParam (processor, params::reverbOutput, 0.0f);
            layout = processor.getBusesLayout();

            for (int i = 1; i < layout.outputBuses.size(); ++i)
                layout.outputBuses.getReference (i) = juce::AudioChannelSet::disabled();

            expect (processor.setBusesLayout (layout));
        }

        beginTest ("processBlock doesn't allocate with every channel's effects, the shaping and the reverb running");
        {
            auto busyChannel = [&] (params::ChannelId c)
            {
                setParam (processor, c.param (params::eqHighPass), 80.0f);
                setParam (processor, c.param (params::eqMid1Gain), 4.0f);
                setParam (processor, c.param (params::eqHighGain), -3.0f);
                setParam (processor, c.param (params::compOn), 1.0f);
                setParam (processor, c.param (params::compMix), 60.0f);
                setParam (processor, c.param (params::satOn), 1.0f);
                setParam (processor, c.param (params::transientOn), 1.0f);
                setParam (processor, c.param (params::transientAttack), 50.0f);
                setParam (processor, c.param (params::reverbSend), -12.0f);
            };

            for (int p = 0; p < (int) s.info.pieces.size(); ++p)
            {
                busyChannel ({ true, p });
                setParam (processor, params::pieceParamId (p, params::pitchEnv), 5.0f);
                setParam (processor, params::pieceParamId (p, params::toneLowPass), 4000.0f);
                setParam (processor, params::pieceParamId (p, params::attack), 2.0f);
            }

            for (int m = 0; m < (int) s.info.mics.size(); ++m)
                busyChannel ({ false, m });

            constexpr int blockSize = 256;
            juce::AudioBuffer<float> buffer (2, blockSize);
            std::vector<juce::MidiBuffer> blocks (400);

            for (size_t i = 0; i < blocks.size(); ++i)
                for (const auto note : { 36, 38, 42, 46, 49 })
                    if ((i + (size_t) note) % 6 == 0)
                        blocks[i].addEvent (juce::MidiMessage::noteOn (10, note, (juce::uint8) 100), (int) (i % blockSize));

            processor.prepareToPlay (sampleRate, blockSize);
            int allocations = 0;
            float loudest = 0.0f;

            {
                test::ScopedAllocationCounter counter;

                for (auto& midi : blocks)
                {
                    processor.processBlock (buffer, midi);
                    loudest = std::max (loudest, buffer.getMagnitude (0, 0, blockSize));
                }

                allocations = counter.count();
            }

            expectEquals (allocations, 0);
            expect (std::isfinite (loudest) && loudest > 0.0f && loudest < 4.0f, "output level " + juce::String (loudest));
            expect (processor.getMixerFeedback().pieceReductionDb[(size_t) s.piece ("snare")].load() > 0.0f,
                    "the snare channel's compressor should be working");

            params::resetForKit (processor.getParameters(), s.info);
        }

        beginTest ("Parameter defaults are the engine's neutral settings");
        {
            params::resetForKit (processor.getParameters(), s.info);
            EngineParams fromParameters, neutral;
            params::Snapshot (processor.getParameters()).read (fromParameters);
            neutral.resetForKit (*s.kit);

            auto compareChannels = [this] (const ChannelParams& a, const ChannelParams& b)
            {
                expect (a.output == b.output);
                expectWithinAbsoluteError (a.reverbSend, b.reverbSend, 1.0e-6f);
                const auto &x = a.chain, &y = b.chain;
                expect (x.eq.enabled == y.eq.enabled && x.comp.enabled == y.comp.enabled
                        && x.saturation.enabled == y.saturation.enabled && x.transient.enabled == y.transient.enabled);

                for (auto [u, v] : { std::pair { x.eq.hpfHz, y.eq.hpfHz }, { x.eq.lowHz, y.eq.lowHz }, { x.eq.lowDb, y.eq.lowDb },
                                     { x.eq.mid1Hz, y.eq.mid1Hz }, { x.eq.mid1Db, y.eq.mid1Db }, { x.eq.mid1Q, y.eq.mid1Q },
                                     { x.eq.mid2Hz, y.eq.mid2Hz }, { x.eq.mid2Db, y.eq.mid2Db }, { x.eq.mid2Q, y.eq.mid2Q },
                                     { x.eq.highHz, y.eq.highHz }, { x.eq.highDb, y.eq.highDb },
                                     { x.comp.thresholdDb, y.comp.thresholdDb }, { x.comp.ratio, y.comp.ratio },
                                     { x.comp.attackMs, y.comp.attackMs }, { x.comp.releaseMs, y.comp.releaseMs },
                                     { x.comp.makeupDb, y.comp.makeupDb }, { x.comp.mix, y.comp.mix },
                                     { x.saturation.driveDb, y.saturation.driveDb }, { x.saturation.mix, y.saturation.mix },
                                     { x.transient.attack, y.transient.attack }, { x.transient.sustain, y.transient.sustain } })
                    expectWithinAbsoluteError (u, v, 0.01f * std::max (1.0f, std::abs (v)));
            };

            for (size_t m = 0; m < (size_t) maxMics; ++m)
            {
                const auto& a = fromParameters.mics[m];
                const auto& b = neutral.mics[m];
                expect (a.mute == b.mute && a.solo == b.solo);
                expectWithinAbsoluteError (a.volume, b.volume, 1.0e-6f);
                compareChannels (a.channel, b.channel);
            }

            for (size_t p = 0; p < (size_t) maxPieces; ++p)
            {
                const auto& a = fromParameters.pieces[p];
                const auto& b = neutral.pieces[p];
                compareChannels (a.channel, b.channel);

                for (auto [u, v] : { std::pair { a.volume, b.volume }, { a.faderGain, b.faderGain }, { a.pan, b.pan },
                                     { a.dynamics, b.dynamics }, { a.tuneSemitones, b.tuneSemitones },
                                     { a.pitchEnvSemitones, b.pitchEnvSemitones }, { a.pitchEnvMs, b.pitchEnvMs },
                                     { a.toneHighPassHz, b.toneHighPassHz }, { a.toneLowPassHz, b.toneLowPassHz },
                                     { a.attackMs, b.attackMs }, { a.holdMs, b.holdMs }, { a.decay, b.decay } })
                    expectWithinAbsoluteError (u, v, 0.01f * std::max (1.0f, std::abs (v)));
            }

            const ReverbSettings room;
            expectWithinAbsoluteError (fromParameters.reverb.room.decaySeconds, room.decaySeconds, 0.01f);
            expectWithinAbsoluteError (fromParameters.reverb.room.size, room.size, 0.001f);
            expectWithinAbsoluteError (fromParameters.reverb.returnGain, 1.0f, 1.0e-4f);
        }

        beginTest ("Resetting for a kit puts everything back to neutral");
        {
            setParam (processor, params::micParamId (s.mic ("room"), "volume"), -20.0f);
            setParam (processor, params::pieceParamId (s.piece ("crash"), "choke_note"), -1.0f);
            params::resetForKit (processor.getParameters(), s.info);

            auto value = [&] (const juce::String& id) { return processor.getParameters().getRawParameterValue (id)->load(); };
            expectWithinAbsoluteError (value (params::micParamId (s.mic ("room"), "volume")), 0.0f, 0.01f);
            expectEquals (juce::roundToInt (value (params::pieceParamId (s.piece ("crash"), "choke_note"))), 85);
        }

        beginTest ("Switching kits while a cymbal rings doesn't click");
        {
            // A second kit: the test kit again, under another folder name.
            const auto temp = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                  .getChildFile ("lithium-switch-test-" + juce::String (juce::Random::getSystemRandom().nextInt64()));
            temp.createDirectory();
            const auto other = temp.getChildFile ("Other Kit");
            expect (testKitFolder.createSymbolicLink (other, true));

            constexpr int blockSize = 256;
            processor.prepareToPlay (sampleRate, blockSize);
            juce::AudioBuffer<float> buffer (2, blockSize);
            float previous = 0.0f, largestStep = 0.0f;

            auto play = [&] (juce::MidiBuffer midi)
            {
                processor.processBlock (buffer, midi);
                float step = 0.0f;
                const auto* x = buffer.getReadPointer (0);

                for (int i = 0; i < blockSize; ++i)
                {
                    step = std::max (step, std::abs (x[i] - previous));
                    previous = x[i];
                }

                return step;
            };

            juce::MidiBuffer crash;
            crash.addEvent (juce::MidiMessage::noteOn (10, 49, (juce::uint8) 127), 0);
            play (crash);

            // How jumpy the crash itself is. A cymbal's largest sample-to-sample
            // steps can come a while after the hit, and the crash keeps ringing
            // while the new kit loads, so the baseline covers its first 350 ms.
            for (int i = 0; i < 60; ++i)
                largestStep = std::max (largestStep, play ({}));

            processor.loadKit (other, true);
            float switchStep = 0.0f;

            for (int i = 0; i < 300 && (processor.getKitInfo() == nullptr || processor.getKitInfo()->folder != other); ++i)
            {
                switchStep = std::max (switchStep, play ({}));
                processor.applyPendingKitLoad();
                juce::Thread::sleep (5);
            }

            for (int i = 0; i < 20; ++i)
                switchStep = std::max (switchStep, play ({}));

            expect (processor.getKitInfo() != nullptr && processor.getKitInfo()->folder == other, "the new kit never arrived");
            expect (switchStep <= largestStep * 1.05f, "a jump of " + juce::String (switchStep) + " during the switch, against "
                                                           + juce::String (largestStep) + " while playing");

            processor.loadKit (testKitFolder, true);
            expect (waitForKit (processor));
            temp.deleteRecursively();
        }

        beginTest ("State round-trips through save and restore");
        {
            setParam (processor, params::pieceParamId (s.piece ("snare"), "volume"), -6.0f);
            setParam (processor, params::micParamId (s.mic ("room"), "pan"), 30.0f);
            setParam (processor, params::pieceParamId (s.piece ("ride"), "tune"), 2.5f);
            setParam (processor, params::micParamId (s.mic ("room"), params::eqMid1Gain), -4.5f);
            setParam (processor, params::micParamId (s.mic ("room"), params::compOn), 1.0f);
            setParam (processor, params::micParamId (s.mic ("room"), "output"), 7.0f);
            setParam (processor, params::reverbDecay, 3.0f);
            processor.getSelection().select (s.piece ("ride"));

            juce::MemoryBlock state;
            processor.getStateInformation (state);

            LithiumDrumsProcessor restored;
            restored.setStateInformation (state.getData(), (int) state.getSize());
            expect (waitForKit (restored));

            auto value = [] (LithiumDrumsProcessor& p, const juce::String& id)
            {
                return p.getParameters().getRawParameterValue (id)->load();
            };

            expectWithinAbsoluteError (value (restored, params::pieceParamId (s.piece ("snare"), "volume")), -6.0f, 0.05f);
            expectWithinAbsoluteError (value (restored, params::micParamId (s.mic ("room"), "pan")), 30.0f, 0.5f);
            expectWithinAbsoluteError (value (restored, params::pieceParamId (s.piece ("ride"), "tune")), 2.5f, 0.01f);
            expectWithinAbsoluteError (value (restored, params::micParamId (s.mic ("room"), params::eqMid1Gain)), -4.5f, 0.05f);
            expectEquals (value (restored, params::micParamId (s.mic ("room"), params::compOn)), 1.0f);
            expectEquals (value (restored, params::micParamId (s.mic ("room"), "output")), 7.0f);
            expectWithinAbsoluteError (value (restored, params::reverbDecay), 3.0f, 0.01f);
            expect (restored.getKitFolder() == testKitFolder);
            expectEquals (restored.getSelection().getSelected(), s.piece ("ride"));
        }
    }
};

//==============================================================================
class StageTests final : public juce::UnitTest
{
public:
    StageTests() : juce::UnitTest ("Kit stage", "Lithium") {}

    void runTest() override
    {
        beginTest ("Clicks hit slots by their visible pixels");

        LithiumDrumsProcessor processor;
        KitStage stage (processor);
        stage.setBounds (0, 0, 1280, 744);

        // Points in 1x stage coordinates, found from the renders' alpha
        // channels. The stage was once rendered 520 high; the same camera in
        // the 744-high frame puts everything 112 lower. The stage is then
        // zoomed in on the kit.
        auto at = [] (float x, float y)
        {
            return KitStage::kitCentre + (juce::Point<float> (x, y + 112.0f) - KitStage::kitCentre) * KitStage::kitZoom;
        };

        expect (stage.getSlotAt (at (676.7f, 407.3f)) == StageSlot::kick);
        expect (stage.getSlotAt (at (771.3f, 286.0f)) == StageSlot::snare);
        expect (stage.getSlotAt (at (862.0f, 176.0f)) == StageSlot::hihat);
        expect (stage.getSlotAt (at (786.7f, 122.0f)) == StageSlot::crash);
        expect (stage.getSlotAt (at (563.3f, 119.3f)) == StageSlot::crash2);
        expect (stage.getSlotAt (at (474.0f, 183.3f)) == StageSlot::ride);
        expect (stage.getSlotAt (at (412.7f, 109.3f)) == StageSlot::china);
        expect (stage.getSlotAt (at (790.7f, 198.0f)) == StageSlot::splash);
        expect (stage.getSlotAt (at (724.7f, 247.3f)) == StageSlot::tom1);
        expect (stage.getSlotAt (at (620.7f, 242.0f)) == StageSlot::tom2);
        expect (stage.getSlotAt (at (511.3f, 332.0f)) == StageSlot::floorTom);

        // Inside the snare's rectangle, but on a transparent pixel of the
        // snare: the click falls through to tom 1 behind it.
        expect (stage.getSlotAt (at (717.5f, 248.2f)) == StageSlot::tom1);

        // Empty background, and the stands (base layer) aren't clickable.
        expect (! stage.getSlotAt ({ 100.0f, 100.0f }).has_value());

        // Hit testing follows the stage when the window is scaled.
        stage.setBounds (0, 0, 1920, 1116);
        expect (stage.getSlotAt (at (676.7f, 407.3f) * 1.5f) == StageSlot::kick);
        stage.setBounds (0, 0, 1280, 744);

        beginTest ("A click near a piece's top hits harder than one near its bottom");
        {
            // A 40-wide drum in rows 40 to 79, with a thin rod above and a clamp below.
            juce::Image drum (juce::Image::ARGB, 40, 100, true);
            drum.clear ({ 0, 40, 40, 40 }, juce::Colours::white);
            drum.clear ({ 19, 0, 2, 40 }, juce::Colours::white);
            drum.clear ({ 18, 80, 4, 20 }, juce::Colours::white);
            const juce::Rectangle<float> drawnAt (10.0f, 200.0f, 80.0f, 200.0f);   // at twice its size
            auto velocityAt = [&] (float row) { return kitart::strikeVelocity (drum, drawnAt, 200.0f + row * 2.0f); };

            expectEquals (velocityAt (10.0f), kitart::hardestStrike);    // the rod
            expectEquals (velocityAt (41.0f), kitart::hardestStrike);
            expectEquals (velocityAt (79.5f), kitart::softestStrike);
            expectEquals (velocityAt (90.0f), kitart::softestStrike);    // the clamp
            expectWithinAbsoluteError (velocityAt (62.0f), (kitart::hardestStrike + kitart::softestStrike) / 2, 1);

            for (int row = 41; row < 80; ++row)
                expect (velocityAt ((float) row) <= velocityAt ((float) row - 1.0f));
        }

        beginTest ("Slots map to the kit's pieces; empty slots can't be clicked");

        // A DRSKit-shaped kit: no second rack tom and no china.
        auto info = std::make_shared<KitInfo>();
        using R = PieceRole;
        const std::vector<PieceRole> roles { R::kick, R::snare, R::hihat, R::tom, R::floorTom, R::floorTom, R::crash, R::crash, R::ride };

        for (size_t i = 0; i < roles.size(); ++i)
        {
            KitPieceInfo piece;
            piece.id = "p" + juce::String ((int) i);
            piece.name = "Piece";
            piece.role = roles[i];
            piece.articulations = { KitArticulationInfo { "hit", "Hit", {}, {} } };
            info->pieces.push_back (piece);
        }

        info->slotPiece = assignStageSlots (roles);
        stage.setKitInfo (info);

        expect (stage.getPieceAt (at (676.7f, 407.3f)) == 0);
        expect (stage.getPieceAt (at (511.3f, 332.0f)) == 4);
        expect (! stage.getPieceAt (at (620.7f, 242.0f)).has_value());   // tom2 slot: dimmed
        expect (! stage.getPieceAt (at (376.0f, 91.3f)).has_value());    // china slot: dimmed

        // Down the floor tom, from its head to the bottom of its shell.
        const auto high = stage.getVelocityAt (at (511.3f, 275.0f)), middle = stage.getVelocityAt (at (511.3f, 332.0f)),
                   low = stage.getVelocityAt (at (511.3f, 395.0f));
        expect (high.has_value() && middle.has_value() && low.has_value());
        expect (high > middle && middle > low);
        expect (! stage.getVelocityAt (at (620.7f, 242.0f)).has_value());

        beginTest ("A kit of synthesized sounds is drawn as the drum machine, a key per slot");
        {
            const auto machine = machineart::load();
            expect (machine.picture.isValid() && machine.keys.size() == 16);

            for (const auto& key : machine.keys)
            {
                expect (key.slot >= 0 && key.image.isValid() && key.lit.isValid());
                expect (key.image.getBounds() == key.rect.withZeroOrigin() && key.lit.getBounds() == key.litRect.withZeroOrigin());
                expect (machine.picture.getBounds().contains (key.litRect) && machine.body.contains (key.rect));
            }

            // The same kit with a slot for each piece, and a hi-hat that opens.
            auto synth = std::make_shared<KitInfo> (*info);
            const char* slotIds[] { "kick", "snare", "hihat", "tom1", "floor1", "floor2", "crash1", "crash2", "ride" };

            for (size_t i = 0; i < synth->pieces.size(); ++i)
            {
                synth->pieces[i].slot = kitslots::find (slotIds[i]);
                synth->pieces[i].recordedIn = "freepats-synth-drums";
                synth->pieces[i].firstArticulation = (int) i + (i > 2 ? 2 : 0);
            }

            synth->pieces[2].articulations = { KitArticulationInfo { "closed", "Closed", {}, {} }, KitArticulationInfo { "pedal", "Pedal", {}, {} },
                                               KitArticulationInfo { "open", "Open", {}, {} } };
            stage.setKitInfo (synth);

            // The machine isn't zoomed in on, so a point on it is just the picture's, scaled.
            const auto centerOf = [&] (size_t key) { return machine.keys[key].rect.toFloat().getCentre() / machine.renderScale; };

            for (size_t k = 0; k < machine.keys.size(); ++k)
            {
                const auto piece = machineart::pieceFor (machine.keys[k], *synth);
                expect (stage.getPieceAt (centerOf (k)) == (piece >= 0 ? std::optional (piece) : std::nullopt), "key " + juce::String ((int) k + 1));
            }

            expect (stage.getPieceAt (centerOf (0)) == 0);
            expect (! stage.getPieceAt (centerOf (1)).has_value(), "no second kick in this kit");
            expect (stage.getPieceAt (centerOf (10)) == 2 && stage.getPieceAt (centerOf (11)) == 2, "both hi-hat keys");
            expect (! stage.getPieceAt ({ 640.0f, 100.0f }).has_value(), "the room isn't clickable");

            const auto& hat = synth->pieces[2];
            const auto& closedKey = machine.keys[10];
            const auto& openKey = machine.keys[11];
            expectEquals (machineart::articulationFor (closedKey, hat), 0);
            expectEquals (machineart::articulationFor (openKey, hat), 2);

            const auto hit = [&] (int articulation) { return LastHit { hat.firstArticulation + articulation, 0, 0, 100 }.pack(); };
            expect (machineart::lights (openKey, hat, hit (2)) && ! machineart::lights (closedKey, hat, hit (2)));
            expect (machineart::lights (closedKey, hat, hit (0)) && ! machineart::lights (openKey, hat, hit (1)));

            // And back to the drums.
            stage.setKitInfo (info);
            expect (stage.getPieceAt (at (676.7f, 407.3f)) == 0);
        }
    }
};

static ManifestTests manifestTests;
static LoaderTests loaderTests;
static StorageTests storageTests;
static StreamingTests streamingTests;
static EngineTests engineTests;
static ImporterTests importerTests;
static PresetTests presetTests;
static SfzTests sfzTests;
static ProcessorTests processorTests;
static StageTests stageTests;

} // namespace lithium
