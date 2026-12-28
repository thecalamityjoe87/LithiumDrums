#include "AllocationCounter.h"
#include "FxPresets.h"
#include "PluginProcessor.h"
#include "Presets.h"
#include "engine/IrLoader.h"
#include "engine/KitLoader.h"
#include "engine/Mixer.h"

#include <algorithm>
#include <chrono>
#include <numeric>
#include <thread>

namespace lithium
{

namespace
{
    constexpr double rate = 48000.0;
    const juce::File testKit { LITHIUM_TEST_KIT_DIR };

    void setParam (LithiumDrumsProcessor& p, const juce::String& id, float value)
    {
        auto* param = p.getParameters().getParameter (id);
        jassert (param != nullptr);
        param->setValueNotifyingHost (param->convertTo0to1 (value));
    }

    float value (LithiumDrumsProcessor& p, const juce::String& id)
    {
        auto* param = p.getParameters().getParameter (id);
        return param->convertFrom0to1 (param->getValue());
    }

    bool waitFor (const std::function<bool()>& done, int ms = 5000)
    {
        for (int waited = 0; waited < ms; waited += 10)
        {
            if (done())
                return true;

            std::this_thread::sleep_for (std::chrono::milliseconds (10));
        }

        return done();
    }

    bool waitForKit (LithiumDrumsProcessor& p)
    {
        const auto loaded = waitFor ([&p] { p.applyPendingKitLoad(); return ! p.isKitLoading() && p.getKitInfo() != nullptr; });
        p.applyPendingKitLoad();
        return loaded;
    }

    /** A room-like stereo IR: decaying noise after a direct sound, scaled by
        energy as IrLoader does it. */
    juce::AudioBuffer<float> makeTestIr (double irRate, double seconds, int seed)
    {
        juce::Random random (seed);
        const auto length = (int) (seconds * irRate);
        juce::AudioBuffer<float> ir (2, length);
        double energy = 0.0;

        for (int ch = 0; ch < 2; ++ch)
        {
            for (int i = 0; i < length; ++i)
            {
                const auto x = i == ch * 7 ? 1.0f : (random.nextFloat() * 2.0f - 1.0f) * 0.3f * std::exp (-6.9f * (float) i / (float) length);
                ir.setSample (ch, i, x);
                energy += (double) x * x;
            }
        }

        ir.applyGain ((float) (0.125 / std::sqrt (energy / 2.0)));
        return ir;
    }

    /** Times each of a run of blocks, several times over, and keeps each
        block's fastest time: what's left is the cost of the work that block
        does, rather than the scheduler's interruptions. */
    struct BlockTimes
    {
        std::vector<double> sorted;   // microseconds

        double median() const       { return sorted[sorted.size() / 2]; }
        double max() const          { return sorted.back(); }
        double mean() const         { return std::accumulate (sorted.begin(), sorted.end(), 0.0) / (double) sorted.size(); }

        juce::String describe() const
        {
            return "mean " + juce::String (mean(), 1) + " us, median " + juce::String (median(), 1) + " us, 99th percentile " + juce::String (sorted[sorted.size() * 99 / 100], 1)
                 + " us, max " + juce::String (max(), 1) + " us (" + juce::String (max() / median(), 1) + "x the median)";
        }
    };

    template <typename Reset, typename Process>
    BlockTimes timeBlocks (int numBlocks, Reset&& reset, Process&& process)
    {
        BlockTimes times;
        times.sorted.assign ((size_t) numBlocks, 1.0e9);

        for (int pass = 0; pass < 5; ++pass)
        {
            reset();

            for (int b = 0; b < numBlocks; ++b)
            {
                const auto start = std::chrono::steady_clock::now();
                process (b);
                const auto us = std::chrono::duration<double, std::micro> (std::chrono::steady_clock::now() - start).count();
                times.sorted[(size_t) b] = std::min (times.sorted[(size_t) b], us);
            }
        }

        std::sort (times.sorted.begin(), times.sorted.end());
        return times;
    }

    /** A mixer with the test kit, and an impulse on the first drum's channel. */
    struct MixerRig
    {
        MixerRig()
        {
            KitInfo info;
            juce::String error;
            kit = KitLoader::loadKit (testKit, MidiMap::kitDefault(), info, error);
            mixer.prepare (rate, block);
            params.resetForKit (*kit);
        }

        /** Runs the mixer for a while with an impulse at impulseAt (after the
            gains' 20 ms smoothing has settled); returns the main out. */
        juce::AudioBuffer<float> run (double seconds)
        {
            const auto length = (int) (seconds * rate) + impulseAt;
            juce::AudioBuffer<float> out (2, length);
            out.clear();
            Mixer::AuxOutputs aux {};

            for (int start = 0; start < length; start += block)
            {
                const auto n = std::min (block, length - start);
                mixer.clearBuses (n);

                if (impulseAt >= start && impulseAt < start + n)
                {
                    mixer.getPieceBus().setSample (0, impulseAt - start, 1.0f);
                    mixer.getPieceBus().setSample (1, impulseAt - start, 1.0f);
                }

                mixer.process (*kit, n, params, { out.getWritePointer (0, start), out.getWritePointer (1, start) }, aux);
            }

            return out;
        }

        static constexpr int block = 256;
        static constexpr int impulseAt = (int) (0.05 * rate);
        std::unique_ptr<Kit> kit;
        Mixer mixer;
        EngineParams params;
    };
}

class FxTests final : public juce::UnitTest
{
public:
    FxTests() : juce::UnitTest ("FX", "Lithium") {}

    void runTest() override
    {
        beginTest ("Projects from before the FX page load with their reverb sends and settings");
        {
            LithiumDrumsProcessor before;
            setParam (before, params::pieceParamId (0, params::reverbSend), -6.0f);
            setParam (before, params::micParamId (0, params::reverbSend), -12.0f);
            setParam (before, params::reverbDecay, 3.0f);
            setParam (before, params::reverbReturn, -3.0f);

            juce::MemoryBlock state;
            before.getStateInformation (state);

            // Take out everything an M7 project didn't have.
            auto xml = juce::AudioProcessor::getXmlFromBinary (state.getData(), (int) state.getSize());
            auto tree = juce::ValueTree::fromXml (*xml);
            int removed = 0;

            for (int i = tree.getNumChildren(); --i >= 0;)
            {
                const auto id = tree.getChild (i)["id"].toString();

                if (id.startsWith ("room_") || id.startsWith ("delay_") || (id.startsWith ("master_") && id != params::masterVolume)
                    || id == params::fxBypass || id.endsWith ("_room_send") || id.endsWith ("_delay_send") || id.endsWith ("_send_pre")
                    || id == params::reverbPan || id == params::reverbMix)
                {
                    tree.removeChild (i, nullptr);
                    ++removed;
                }
            }

            expect (removed > 100);
            juce::MemoryBlock old;
            juce::AudioProcessor::copyXmlToBinary (*tree.createXml(), old);

            LithiumDrumsProcessor after;
            setParam (after, params::delayFeedback, 80.0f);   // something to be put back to its default
            after.setStateInformation (old.getData(), (int) old.getSize());

            expectWithinAbsoluteError (value (after, params::pieceParamId (0, params::reverbSend)), -6.0f, 0.05f, "the old reverb send is the Plate send");
            expectWithinAbsoluteError (value (after, params::micParamId (0, params::reverbSend)), -12.0f, 0.05f);
            expectWithinAbsoluteError (value (after, params::reverbDecay), 3.0f, 0.01f);
            expectWithinAbsoluteError (value (after, params::reverbReturn), -3.0f, 0.05f);
            expectWithinAbsoluteError (value (after, params::reverbMix), 100.0f, 0.01f, "new settings start at their defaults");
            expectWithinAbsoluteError (value (after, params::delayFeedback), 35.0f, 0.01f);
            expectEquals (value (after, params::pieceParamId (0, params::roomSend)), params::minVolumeDb);
            expect (value (after, params::limitOn) < 0.5f);
            expect (value (after, params::ChannelId::master().param (params::compOn)) < 0.5f, "the master chain starts off");
        }

        beginTest ("The room IR choices load by IR id, so built-in IRs can be added later");
        {
            const auto numBuiltIn = (float) irs::builtIn().size();

            // Saves a project, moves the saved room choices to the wrong
            // place (as a longer built-in list would) and loads it again.
            auto roundTrip = [this] (LithiumDrumsProcessor& from, bool keepIds)
            {
                juce::MemoryBlock state;
                from.getStateInformation (state);
                auto tree = juce::ValueTree::fromXml (*juce::AudioProcessor::getXmlFromBinary (state.getData(), (int) state.getSize()));

                for (const auto* id : { params::roomIr, params::emulatedRoomIr })
                    tree.getChildWithProperty ("id", id).setProperty ("value", 1, nullptr);

                if (! keepIds)
                    for (const auto* property : { "roomIrId", "emulatedRoomId" })
                        tree.removeProperty (property, nullptr);

                juce::MemoryBlock moved;
                juce::AudioProcessor::copyXmlToBinary (*tree.createXml(), moved);

                LithiumDrumsProcessor to;
                to.setStateInformation (moved.getData(), (int) moved.getSize());
                expect (! to.getParameters().state.hasProperty ("roomIrId"), "the ids don't stay in the live state");
                return std::pair { value (to, params::roomIr), value (to, params::emulatedRoomIr) };
            };

            LithiumDrumsProcessor builtIn;
            setParam (builtIn, params::roomIr, 3.0f);
            setParam (builtIn, params::emulatedRoomIr, 2.0f);
            const auto [room, emulated] = roundTrip (builtIn, true);
            expectWithinAbsoluteError (room, 3.0f, 0.01f, "a built-in room IR is found by its id");
            expectWithinAbsoluteError (emulated, 2.0f, 0.01f, "so is the emulated room");

            LithiumDrumsProcessor custom;
            const auto irFile = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("Lithium test IR.wav");
            custom.setRoomIrFile (irFile);
            expectWithinAbsoluteError (value (custom, params::roomIr), numBuiltIn, 0.01f);
            expectWithinAbsoluteError (roundTrip (custom, true).first, numBuiltIn, 0.01f, "\"Custom file\" stays the custom file");

            expectWithinAbsoluteError (roundTrip (builtIn, false).first, 1.0f, 0.01f, "a save without ids (before 1.0) goes by the place");

            // Presets carry the ids too.
            const auto file = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("Lithium room id test.lithiumpreset");
            presets::Contents contents;
            contents.kitId = "test-kit";
            contents.parameters = builtIn.getParameters().copyState();
            expect (presets::write (file, contents).wasOk());

            auto xml = juce::XmlDocument::parse (file);
            auto tree = juce::ValueTree::fromXml (*xml);

            for (auto child : tree)
                if (auto param = child.getChildWithProperty ("id", params::roomIr); param.isValid())
                    param.setProperty ("value", 1, nullptr);

            expect (tree.createXml()->writeTo (file));
            presets::Contents read;
            expect (presets::read (file, read).wasOk());
            expectWithinAbsoluteError ((float) read.parameters.getChildWithProperty ("id", params::roomIr)["value"], 3.0f, 0.01f,
                                       "a preset's room IR is found by its id");
            file.deleteFile();
        }

        beginTest ("Sends reach their return before or after the fader");
        {
            MixerRig rig;
            auto& channel = rig.params.pieces[0];
            channel.faderGain = 0.0f;
            channel.channel.reverbSend = 1.0f;

            auto energy = [] (const juce::AudioBuffer<float>& b) { return b.getRMSLevel (0, 0, b.getNumSamples()); };

            expect (energy (rig.run (0.5)) < 1.0e-7f, "post-fader, a closed fader sends nothing");

            channel.channel.sendsPreFader = true;
            expect (energy (rig.run (0.5)) > 1.0e-5f, "pre-fader, it still sends");

            rig.params.fxBypass = true;
            rig.run (0.1);   // the return fades out
            expect (energy (rig.run (0.5)) < 1.0e-7f, "the FX bypass silences the returns");
        }

        beginTest ("Ducking dips a return while it's fed, by as much at any send level");
        {
            // A third of a second of noise into the Plate, then silence:
            // how loud the return is during it and after it, in dB.
            const MixerRig rig;
            const auto levels = [&kit = *rig.kit] (float duck, float send)
            {
                Mixer mixer;
                constexpr int size = 256;
                mixer.prepare (rate, size);
                EngineParams params;
                params.resetForKit (kit);
                params.pieces[0].faderGain = 0.0f;
                params.pieces[0].channel.sendsPreFader = true;
                params.pieces[0].channel.reverbSend = send;
                params.reverb.duck = duck;

                juce::Random random (3);
                juce::AudioBuffer<float> out (2, size);
                std::array<double, 2> energy {};

                for (int start = 0; start < (int) rate; start += size)
                {
                    mixer.clearBuses (size);
                    out.clear();
                    const auto time = start / rate;

                    if (time < 0.33)
                        for (int ch = 0; ch < 2; ++ch)
                            for (int i = 0; i < size; ++i)
                                mixer.getPieceBus().setSample (ch, i, random.nextFloat() - 0.5f);

                    mixer.process (kit, size, params, { out.getWritePointer (0), out.getWritePointer (1) }, {});

                    if ((time > 0.1 && time < 0.32) || (time > 0.75 && time < 0.95))
                        energy[time < 0.5 ? 0 : 1] += juce::square (out.getRMSLevel (0, 0, size));
                }

                return std::array { 10.0 * std::log10 (energy[0]), 10.0 * std::log10 (energy[1]) };
            };

            const auto plain = levels (0.0f, 1.0f), ducked = levels (1.0f, 1.0f);
            const auto quietPlain = levels (0.0f, 0.05f), quietDucked = levels (1.0f, 0.05f);
            expect (plain[0] - ducked[0] > 6.0, "it dips while the sound feeding it plays: " + juce::String (plain[0] - ducked[0], 1) + " dB");
            expectWithinAbsoluteError (ducked[1], plain[1], 1.0, "and comes back in the gap");
            expectWithinAbsoluteError (quietPlain[0] - quietDucked[0], plain[0] - ducked[0], 0.2, "whatever the send level");
        }

        beginTest ("The delay echoes at the synced time, and in free time");
        {
            MixerRig rig;
            auto& channel = rig.params.pieces[0];
            channel.faderGain = 0.0f;
            channel.channel.sendsPreFader = true;
            channel.channel.delaySend = 1.0f;
            rig.params.hostBpm = 120.0;
            rig.params.delay.sync = true;
            rig.params.delay.note = 4;   // 1/4
            rig.params.delay.delay.feedback = 0.0f;
            rig.params.delay.delay.lowCutHz = 20.0f;
            rig.params.delay.delay.highCutHz = 20000.0f;

            auto firstEcho = [] (const juce::AudioBuffer<float>& b)
            {
                for (int i = 0; i < b.getNumSamples(); ++i)
                    if (std::abs (b.getSample (0, i)) > 0.05f)
                        return i;

                return -1;
            };

            expectWithinAbsoluteError (firstEcho (rig.run (1.0)) - MixerRig::impulseAt, (int) (0.5 * rate), 4, "a quarter note at 120 bpm is 500 ms");

            rig.params.delay.sync = false;
            rig.params.delay.freeTimeMs = 120.0f;
            rig.mixer.prepare (rate, MixerRig::block);
            expectWithinAbsoluteError (firstEcho (rig.run (0.5)) - MixerRig::impulseAt, (int) (0.12 * rate), 4);

            expectWithinAbsoluteError (TempoDelay::syncedMs (5, 120.0), 750.0f, 0.01f, "a dotted quarter");
            expectWithinAbsoluteError (TempoDelay::syncedMs (9, 120.0), 166.667f, 0.01f, "an eighth-note triplet");
        }

        beginTest ("The limiter holds its ceiling, with and without lookahead");
        {
            for (const auto lookahead : { false, true })
            {
                Limiter limiter;
                limiter.prepare (rate);
                LimiterSettings s { true, -3.0f, 50.0f, lookahead };
                const auto ceiling = juce::Decibels::decibelsToGain (-3.0f);
                juce::Random random (3);
                juce::AudioBuffer<float> audio (2, 4096);
                auto peak = 0.0f;

                for (int pass = 0; pass < 20; ++pass)
                {
                    for (int ch = 0; ch < 2; ++ch)
                        for (int i = 0; i < audio.getNumSamples(); ++i)
                            audio.setSample (ch, i, (random.nextFloat() * 2.0f - 1.0f) * (i % 700 < 20 ? 4.0f : 0.3f));

                    limiter.process (audio.getArrayOfWritePointers(), audio.getNumSamples(), s);

                    if (pass > 0)   // after the switch-on fade
                        peak = std::max (peak, audio.getMagnitude (0, audio.getNumSamples()));
                }

                expect (peak <= ceiling + 1.0e-5f, "peak " + juce::String (peak) + (lookahead ? " with" : " without") + " lookahead");
                expect (limiter.takeMaxGainReductionDb() > 6.0f);
            }

            Limiter limiter;
            limiter.prepare (rate);
            LimiterSettings s { true, 0.0f, 50.0f, true };
            juce::AudioBuffer<float> audio (2, 512);
            audio.clear();
            audio.setSample (0, 10, 0.5f);
            audio.setSample (1, 10, 0.5f);
            limiter.process (audio.getArrayOfWritePointers(), 512, s);
            const auto delay = limiter.getLookaheadSamples();
            expectEquals (delay, juce::roundToInt (Limiter::lookaheadMs * 0.001 * rate));
            expect (std::abs (audio.getSample (0, 10 + delay)) > 0.0f, "lookahead delays the audio by its latency");
        }

        beginTest ("Latency is reported only while lookahead is on");
        {
            LithiumDrumsProcessor processor;
            processor.prepareToPlay (rate, 256);
            expectEquals (processor.getLatencySamples(), 0);

            setParam (processor, params::limitLookahead, 1.0f);
            processor.prepareToPlay (rate, 256);
            expectEquals (processor.getLatencySamples(), juce::roundToInt (Limiter::lookaheadMs * 0.001 * rate));

            setParam (processor, params::limitOn, 0.0f);
            processor.prepareToPlay (rate, 256);
            expect (processor.getLatencySamples() > 0, "bypassing the limiter keeps its latency, so the host doesn't re-align");

            setParam (processor, params::limitLookahead, 0.0f);
            processor.prepareToPlay (rate, 256);
            expectEquals (processor.getLatencySamples(), 0);
        }

        beginTest ("The room reverb has no latency, and every built-in IR loads");
        {
            ConvolutionReverb reverb;
            reverb.prepare (rate, 256);
            expectEquals (reverb.getLatency(), 0);

            IrLoader loader (reverb);
            expect (irs::builtIn().size() >= 4);

            for (size_t i = 0; i < irs::builtIn().size(); ++i)
            {
                const auto serial = loader.getStatus().serial;
                loader.request ({ (int) i, {}, 1.0f });
                expect (waitFor ([&] { return loader.getStatus().serial > serial && ! loader.getStatus().loading; }));
                const auto status = loader.getStatus();
                expect (status.error.isEmpty(), status.error);
                expectEquals (status.name, irs::builtIn()[i].name);
                expect (status.seconds > 0.2f && status.rt60 > 0.02f, irs::builtIn()[i].name);   // the reverse one stops dead
                expect (irs::builtIn()[i].licenseName.isNotEmpty(), "every IR has its license");
            }

            // Decay shortens it.
            const auto full = loader.getStatus().seconds;
            loader.request ({ (int) irs::builtIn().size() - 1, {}, 0.3f });
            expect (waitFor ([&] { return ! loader.getStatus().loading && loader.getStatus().seconds < full; }));

            // A file that isn't there keeps the IR that was playing, and says why.
            loader.request ({ -1, juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("no-such-ir.wav"), 1.0f });
            expect (waitFor ([&] { return ! loader.getStatus().loading; }));
            expect (loader.getStatus().error.isNotEmpty());
        }

        beginTest ("The spring reverb's tail doesn't flutter");
        {
            // A spring made of evenly repeated echoes rings at their rate on
            // every drum. So the tail's level, against its smooth decay, must
            // not come back to the same shape a trip (32 to 48 ms) later.
            juce::AudioFormatManager formats;
            formats.registerBasicFormats();
            const std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (juce::File (LITHIUM_IRS_SOURCE).getChildFile ("spring.flac")));
            expect (reader != nullptr);
            const auto length = (int) (0.6 * reader->sampleRate), step = (int) (0.004 * reader->sampleRate);
            juce::AudioBuffer<float> ir ((int) reader->numChannels, length);
            reader->read (&ir, 0, length, 0, true, true);

            for (int ch = 0; ch < ir.getNumChannels(); ++ch)
            {
                juce::IIRFilter low, high;
                low.setCoefficients (juce::IIRCoefficients::makeLowPass (reader->sampleRate, 2000.0));
                high.setCoefficients (juce::IIRCoefficients::makeHighPass (reader->sampleRate, 700.0));
                low.processSamples (ir.getWritePointer (ch), length);
                high.processSamples (ir.getWritePointer (ch), length);

                // The level in 4 ms steps, less a straight line through it (the decay).
                std::vector<double> level;

                for (int i = 5 * step; i + step <= length; i += step)
                    level.push_back (juce::Decibels::gainToDecibels ((double) ir.getRMSLevel (ch, i, step), -120.0));

                const auto n = (double) level.size();
                const auto mean = std::accumulate (level.begin(), level.end(), 0.0) / n;
                double slope = 0.0, spread = 0.0;

                for (size_t i = 0; i < level.size(); ++i)
                {
                    const auto x = (double) i - (n - 1.0) / 2.0;
                    slope += x * (level[i] - mean);
                    spread += x * x;
                }

                double energy = 0.0;

                for (size_t i = 0; i < level.size(); ++i)
                {
                    level[i] -= mean + slope / spread * ((double) i - (n - 1.0) / 2.0);
                    energy += level[i] * level[i];
                }

                expectLessThan (std::sqrt (energy / n), 4.0, "the level wobbles");

                for (size_t lag = 8; lag <= 12; ++lag)
                {
                    double match = 0.0;

                    for (size_t i = lag; i < level.size(); ++i)
                        match += level[i] * level[i - lag];

                    expectLessThan (match / energy, 0.3, "the level repeats every " + juce::String (lag * 4) + " ms");
                }
            }
        }

        beginTest ("The room convolution matches juce::dsp::Convolution, at any block size");
        {
            // A 44.1 kHz IR, so it's resampled on the way in too.
            const auto ir = makeTestIr (44100.0, 1.0, 3);
            const auto length = (int) (1.5 * rate);
            juce::Random random (11);
            juce::AudioBuffer<float> noise (2, length), impulse (2, length);
            impulse.clear();
            impulse.setSample (0, 100, 1.0f);
            impulse.setSample (1, 700, 1.0f);

            for (int ch = 0; ch < 2; ++ch)
                for (int i = 0; i < length; ++i)
                    noise.setSample (ch, i, random.nextFloat() - 0.5f);

            for (const auto blockSize : { 32, 96, 256, 1024, 0 })   // 0: anything from 1 to 1024
            {
                for (const auto* signal : { &impulse, &noise })
                {
                    const auto maxBlock = blockSize > 0 ? blockSize : 1024;
                    juce::dsp::Convolution reference (juce::dsp::Convolution::NonUniform { 512 });
                    reference.loadImpulseResponse (juce::AudioBuffer<float> (ir), 44100.0, juce::dsp::Convolution::Stereo::yes,
                                                   juce::dsp::Convolution::Trim::no, juce::dsp::Convolution::Normalise::no);
                    reference.prepare ({ rate, (juce::uint32) maxBlock, 2 });   // builds it now, so there's no crossfade

                    PartitionedConvolution convolution;
                    convolution.loadImpulseResponse (juce::AudioBuffer<float> (ir), 44100.0);
                    convolution.prepare (rate, maxBlock);

                    auto expected = *signal, actual = *signal;
                    juce::Random sizes (blockSize + 1);

                    for (int start = 0; start < length;)
                    {
                        const auto n = std::min (blockSize > 0 ? blockSize : 1 + sizes.nextInt (1024), length - start);
                        juce::dsp::AudioBlock<float> block (expected.getArrayOfWritePointers(), 2, (size_t) start, (size_t) n);
                        reference.process (juce::dsp::ProcessContextReplacing<float> (block));
                        convolution.process (actual.getWritePointer (0, start), actual.getWritePointer (1, start), n);
                        start += n;
                    }

                    float error = 0.0f, peak = 0.0f;

                    for (int ch = 0; ch < 2; ++ch)
                    {
                        for (int i = 0; i < length; ++i)
                        {
                            error = std::max (error, std::abs (actual.getSample (ch, i) - expected.getSample (ch, i)));
                            peak = std::max (peak, std::abs (expected.getSample (ch, i)));
                        }
                    }

                    const auto what = juce::String (signal == &impulse ? "impulse" : "noise") + ", blocks of "
                                    + (blockSize > 0 ? juce::String (blockSize) : juce::String ("1 to 1024"));
                    expect (peak > 1.0e-3f, what);
                    expect (error < 1.0e-5f, what + ": off by " + juce::String (error));
                }
            }
        }

        beginTest ("The room reverb's cost is even from block to block at small buffers");
        {
            // juce::dsp::Convolution's non-uniform mode, which the reverb used
            // to use, is timed too, for comparison.
            const auto ir = makeTestIr (rate, 3.0, 5);
            constexpr int blockSize = 32, numBlocks = 3000;
            juce::Random random (6);
            juce::AudioBuffer<float> input (2, blockSize * numBlocks), out (2, blockSize);

            for (int ch = 0; ch < 2; ++ch)
                for (int i = 0; i < input.getNumSamples(); ++i)
                    input.setSample (ch, i, random.nextFloat() - 0.5f);

            juce::dsp::Convolution reference (juce::dsp::Convolution::NonUniform { 512 });
            reference.loadImpulseResponse (juce::AudioBuffer<float> (ir), rate, juce::dsp::Convolution::Stereo::yes,
                                           juce::dsp::Convolution::Trim::no, juce::dsp::Convolution::Normalise::no);
            reference.prepare ({ rate, (juce::uint32) blockSize, 2 });

            const auto before = timeBlocks (numBlocks, [&] { reference.reset(); }, [&] (int b)
            {
                out.copyFrom (0, 0, input, 0, b * blockSize, blockSize);
                out.copyFrom (1, 0, input, 1, b * blockSize, blockSize);
                juce::dsp::AudioBlock<float> block (out);
                reference.process (juce::dsp::ProcessContextReplacing<float> (block));
            });

            ConvolutionReverb reverb;
            reverb.getEngine().loadImpulseResponse (juce::AudioBuffer<float> (ir), rate);
            reverb.prepare (rate, blockSize);

            const auto now = timeBlocks (numBlocks, [&] { reverb.reset(); }, [&] (int b)
            {
                reverb.process (input.getReadPointer (0, b * blockSize), input.getReadPointer (1, b * blockSize),
                                out.getWritePointer (0), out.getWritePointer (1), blockSize, ConvolutionSettings {});
            });

            logMessage ("juce::dsp::Convolution (non-uniform, 512): " + before.describe());
            logMessage ("ConvolutionReverb: " + now.describe());
            expect (now.max() <= 3.0 * now.median(), "the slowest block takes " + juce::String (now.max() / now.median(), 1) + "x the median");
        }

        beginTest ("The room reverb doesn't allocate, even while it swaps IRs");
        {
            ConvolutionReverb reverb, fresh;
            reverb.getEngine().loadImpulseResponse (makeTestIr (rate, 2.0, 7), rate);
            reverb.setTailSeconds (2.0f);
            reverb.prepare (rate, 256);

            juce::Random random (8);
            juce::AudioBuffer<float> input (2, 256), out (2, 256);
            int allocations = 0;

            auto play = [&] (int blocks)
            {
                test::ScopedAllocationCounter counter;

                for (int b = 0; b < blocks; ++b)
                {
                    for (int ch = 0; ch < 2; ++ch)
                        for (int i = 0; i < 256; ++i)
                            input.setSample (ch, i, random.nextFloat() - 0.5f);

                    reverb.process (input.getReadPointer (0), input.getReadPointer (1),
                                    out.getWritePointer (0), out.getWritePointer (1), 256, ConvolutionSettings {});
                }

                allocations += counter.count();
            };

            play (50);

            // A new IR, at another rate: built on the convolution's thread,
            // then crossfaded to (over 50 ms) while playing.
            const auto second = makeTestIr (44100.0, 1.0, 9);
            reverb.getEngine().loadImpulseResponse (juce::AudioBuffer<float> (second), 44100.0);
            expect (waitFor ([&] { return reverb.getEngine().isSwapWaiting(); }));
            play (50);
            expect (! reverb.getEngine().isSwapWaiting(), "it was picked up");

            // And another, reset in the middle of its crossfade.
            reverb.getEngine().loadImpulseResponse (makeTestIr (rate, 0.5, 10), rate);
            expect (waitFor ([&] { return reverb.getEngine().isSwapWaiting(); }));
            play (2);

            {
                test::ScopedAllocationCounter counter;
                reverb.reset();
                allocations += counter.count();
            }

            play (50);
            expectEquals (allocations, 0);

            // Back to the second: the reverb now sounds just like one that was
            // prepared with it.
            reverb.getEngine().loadImpulseResponse (juce::AudioBuffer<float> (second), 44100.0);
            expect (waitFor ([&] { return reverb.getEngine().isSwapWaiting(); }));
            play (20);
            reverb.reset();
            fresh.getEngine().loadImpulseResponse (juce::AudioBuffer<float> (second), 44100.0);
            fresh.prepare (rate, 256);

            // Silence first, so its width settles from where prepare() leaves it.
            juce::AudioBuffer<float> expected (2, 256);
            input.clear();

            for (int b = 0; b < 20; ++b)
                fresh.process (input.getReadPointer (0), input.getReadPointer (1), expected.getWritePointer (0), expected.getWritePointer (1), 256, ConvolutionSettings {});

            input.setSample (0, 10, 1.0f);
            input.setSample (1, 20, 1.0f);
            float error = 0.0f;

            for (int b = 0; b < 200; ++b)
            {
                reverb.process (input.getReadPointer (0), input.getReadPointer (1), out.getWritePointer (0), out.getWritePointer (1), 256, ConvolutionSettings {});
                fresh.process (input.getReadPointer (0), input.getReadPointer (1), expected.getWritePointer (0), expected.getWritePointer (1), 256, ConvolutionSettings {});
                input.clear();

                for (int ch = 0; ch < 2; ++ch)
                    for (int i = 0; i < 256; ++i)
                        error = std::max (error, std::abs (out.getSample (ch, i) - expected.getSample (ch, i)));
            }

            expectEquals (error, 0.0f);
        }

        beginTest ("The master chain leaves the mix alone with every stage off");
        {
            MasterChain chain;
            chain.prepare (rate, 512);
            juce::Random random (9);
            juce::AudioBuffer<float> audio (2, 512);

            for (int ch = 0; ch < 2; ++ch)
                for (int i = 0; i < 512; ++i)
                    audio.setSample (ch, i, random.nextFloat() - 0.5f);

            juce::AudioBuffer<float> original (audio);
            chain.process (audio.getArrayOfWritePointers(), 512, MasterSettings {});

            for (int ch = 0; ch < 2; ++ch)
                for (int i = 0; i < 512; ++i)
                    expectEquals (audio.getSample (ch, i), original.getSample (ch, i));
        }

        beginTest ("Heat lifts the lows, Air the highs, and neither the middle");
        {
            // The change in level of a sine at this frequency and peak, in dB, and the DC it leaves.
            const auto change = [] (float heat, float air, double hz, float level)
            {
                HeatAir stage;
                stage.prepare (rate);
                juce::AudioBuffer<float> audio (2, 512);
                double in = 0.0, out = 0.0, sum = 0.0;

                for (int pass = 0; pass < 100; ++pass)
                {
                    for (int ch = 0; ch < 2; ++ch)
                        for (int i = 0; i < 512; ++i)
                            audio.setSample (ch, i, level * (float) std::sin (2.0 * juce::MathConstants<double>::pi * hz * (pass * 512 + i) / rate));

                    const auto measured = pass >= 50;
                    in += measured ? juce::square (audio.getRMSLevel (0, 0, 512)) : 0.0f;
                    stage.process (audio.getArrayOfWritePointers(), 512, { true, heat, air });
                    out += measured ? juce::square (audio.getRMSLevel (0, 0, 512)) : 0.0f;

                    for (int i = 0; measured && i < 512; ++i)
                        sum += audio.getSample (0, i);
                }

                return std::pair { 10.0 * std::log10 (out / in), sum / (50 * 512) };
            };

            expectWithinAbsoluteError (change (1.0f, 0.0f, 60.0, 0.01f).first, 4.6, 0.5);
            expect (change (1.0f, 0.0f, 60.0, 0.8f).first < 3.0, "loud lows are rounded off rather than lifted as much");
            expectWithinAbsoluteError (change (1.0f, 0.0f, 60.0, 0.8f).second, 0.0, 0.002);
            expectWithinAbsoluteError (change (0.0f, 1.0f, 16000.0, 0.005f).first, 5.0, 1.0);
            expect (change (0.0f, 1.0f, 16000.0, 0.5f).first < 2.5, "loud highs are lifted less");
            expectWithinAbsoluteError (change (1.0f, 1.0f, 1000.0, 0.05f).first, 0.0, 0.5);
            expectEquals (change (0.0f, 0.0f, 60.0, 0.5f).first, 0.0);
        }

        beginTest ("The tape stage keeps quiet signals at their level");
        {
            TapeSaturator tape;
            tape.prepare (rate, 512);
            TapeSettings s { true, 12.0f, 0.0f, 0.0f };
            juce::AudioBuffer<float> audio (2, 512);
            double in = 0.0, out = 0.0;

            for (int pass = 0; pass < 40; ++pass)
            {
                for (int ch = 0; ch < 2; ++ch)
                    for (int i = 0; i < 512; ++i)
                        audio.setSample (ch, i, 0.02f * (float) std::sin (2.0 * juce::MathConstants<double>::pi * 220.0 * (pass * 512 + i) / rate));

                if (pass >= 20)
                    in += audio.getRMSLevel (0, 0, 512);

                tape.process (audio.getArrayOfWritePointers(), 512, s);

                if (pass >= 20)
                    out += audio.getRMSLevel (0, 0, 512);
            }

            expectWithinAbsoluteError (juce::Decibels::gainToDecibels (out / in), 0.0, 1.0);
        }

        beginTest ("Every tape style keeps quiet signals at their level, and only the focus band is saturated");
        {
            for (const auto style : { TapeStyle::tape, TapeStyle::console, TapeStyle::tube, TapeStyle::fourTrack, TapeStyle::digital })
            {
                expectWithinAbsoluteError (TapeSaturator::curve (style, 0.0f), 0.0f, 1.0e-4f);
                expectWithinAbsoluteError (juce::Decibels::gainToDecibels (TapeSaturator::curve (style, 0.01f) / 0.01f), 0.0f, 1.0f);
            }

            // The level of one frequency after the stage, against before it.
            const auto changeDb = [&] (double hz, TapeSettings s)
            {
                TapeSaturator tape;
                tape.prepare (rate, 512);
                juce::AudioBuffer<float> audio (2, 512);
                double in = 0.0, out = 0.0;

                for (int pass = 0; pass < 60; ++pass)
                {
                    for (int ch = 0; ch < 2; ++ch)
                        for (int i = 0; i < 512; ++i)
                            audio.setSample (ch, i, 0.5f * (float) std::sin (2.0 * juce::MathConstants<double>::pi * hz * (pass * 512 + i) / rate));

                    if (pass >= 30)
                        in += audio.getRMSLevel (0, 0, 512);

                    tape.process (audio.getArrayOfWritePointers(), 512, s);

                    if (pass >= 30)
                        out += audio.getRMSLevel (0, 0, 512);
                }

                return juce::Decibels::gainToDecibels (out / in);
            };

            // Driven hard, all of them flatten a loud tone. With the focus on
            // the mids, a low and a high tone pass, and a mid one doesn't.
            for (const auto style : { TapeStyle::tape, TapeStyle::console, TapeStyle::tube, TapeStyle::fourTrack, TapeStyle::digital })
                expect (changeDb (1000.0, { true, 18.0f, 0.0f, 0.0f, style }) < -6.0);

            const TapeSettings focused { true, 18.0f, 0.0f, 0.0f, TapeStyle::tape, 800.0f, 1500.0f };
            expect (changeDb (1000.0, focused) < -3.0, juce::String (changeDb (1000.0, focused)));
            expectWithinAbsoluteError (changeDb (40.0, focused), 0.0, 0.5);
            expectWithinAbsoluteError (changeDb (15000.0, focused), 0.0, 0.5);
        }

        beginTest ("The glue styles: Punch ignores the lows, Gentle lets go slowly, Smack turns down more");
        {
            // How far the compressor turns a tone down, and how much of that
            // is left a while after the tone stops.
            const auto reduction = [&] (double hz, CompStyle style, double* later)
            {
                Compressor comp;
                comp.prepare (rate);
                CompSettings s;
                s.enabled = true;
                s.thresholdDb = -24.0f;
                s.ratio = 4.0f;
                s.attackMs = 10.0f;
                s.releaseMs = 100.0f;
                s.makeupDb = 0.0f;
                s.mix = 1.0f;
                s.style = style;
                juce::AudioBuffer<float> audio (2, 480);
                double before = 0.0, after = 0.0;

                for (int pass = 0; pass < 250; ++pass)
                {
                    const auto level = pass < 200 ? 0.5 : 0.001;

                    for (int ch = 0; ch < 2; ++ch)
                        for (int i = 0; i < 480; ++i)
                            audio.setSample (ch, i, (float) (level * std::sin (2.0 * juce::MathConstants<double>::pi * hz * (pass * 480 + i) / rate)));

                    const auto in = audio.getRMSLevel (0, 0, 480);
                    comp.process (audio.getArrayOfWritePointers(), 2, 480, s);
                    const auto change = juce::Decibels::gainToDecibels ((double) audio.getRMSLevel (0, 0, 480) / in);

                    if (pass == 199)
                        before = change;

                    if (pass == 230)
                        after = change;
                }

                if (later != nullptr)
                    *later = after;

                return -before;
            };

            double cleanLater = 0.0, gentleLater = 0.0;
            const auto clean = reduction (1000.0, CompStyle::clean, &cleanLater);
            reduction (1000.0, CompStyle::gentle, &gentleLater);
            expect (clean > 6.0);
            expect (reduction (1000.0, CompStyle::smack, nullptr) > clean + 1.0);
            expect (reduction (50.0, CompStyle::punch, nullptr) < reduction (50.0, CompStyle::clean, nullptr) - 3.0);
            expect (gentleLater < cleanLater - 1.0, "gentle is still holding on");
        }

        LithiumDrumsProcessor processor;
        expect (waitForKit (processor), "no test kit");

        beginTest ("FX settings are saved in presets; the e-kit setup isn't");
        {
            const auto file = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("Lithium FX test.lithiumpreset");
            setParam (processor, params::delayFeedback, 60.0f);
            setParam (processor, params::roomIr, 3.0f);
            setParam (processor, params::ChannelId::master().param (params::compOn), 1.0f);
            auto controllers = processor.getMidiMap().controllers;
            controllers.pedalMin = 7;
            processor.setControllers (controllers);
            expect (processor.savePreset (file).wasOk());

            setParam (processor, params::delayFeedback, 10.0f);
            setParam (processor, params::roomIr, 0.0f);
            setParam (processor, params::ChannelId::master().param (params::compOn), 0.0f);
            controllers.pedalMin = 21;
            processor.setControllers (controllers);

            expect (processor.loadPreset (file).wasOk());
            expectWithinAbsoluteError (value (processor, params::delayFeedback), 60.0f, 0.01f);
            expectWithinAbsoluteError (value (processor, params::roomIr), 3.0f, 0.01f);
            expect (value (processor, params::ChannelId::master().param (params::compOn)) > 0.5f);
            expectEquals (processor.getMidiMap().controllers.pedalMin, 21, "loading a preset doesn't change the hardware setup");
            file.deleteFile();
        }

        beginTest ("A/B compares two settings of the whole FX page, and leaves the rest alone");
        {
            setParam (processor, params::delayFeedback, 20.0f);
            setParam (processor, params::masterVolume, -3.0f);
            processor.selectFxSlot (1);
            expectWithinAbsoluteError (value (processor, params::delayFeedback), 20.0f, 0.01f, "B starts as a copy of A");
            setParam (processor, params::delayFeedback, 70.0f);
            setParam (processor, params::masterVolume, -6.0f);

            processor.selectFxSlot (0);
            expectWithinAbsoluteError (value (processor, params::delayFeedback), 20.0f, 0.01f);
            expectWithinAbsoluteError (value (processor, params::masterVolume), -6.0f, 0.05f, "the master fader isn't part of the FX page");
            processor.selectFxSlot (1);
            expectWithinAbsoluteError (value (processor, params::delayFeedback), 70.0f, 0.01f);
            setParam (processor, params::roomIr, 4.0f);
            processor.selectFxSlot (0);
            expectWithinAbsoluteError (value (processor, params::delayFeedback), 20.0f, 0.01f);
            processor.selectFxSlot (1);
            expectWithinAbsoluteError (value (processor, params::roomIr), 4.0f, 0.01f, "B keeps its room IR");
            processor.selectFxSlot (0);
        }

        beginTest ("A project restores both A/B settings and which one is live, at once on the message thread");
        {
            // Hosts that restore on the message thread read the plugin
            // straight after, so nothing here may wait for a later message.
            setParam (processor, params::delayFeedback, 25.0f);
            processor.selectFxSlot (1);
            setParam (processor, params::delayFeedback, 65.0f);

            juce::MemoryBlock saved;
            processor.getStateInformation (saved);

            LithiumDrumsProcessor restored;
            restored.setStateInformation (saved.getData(), (int) saved.getSize());
            expectEquals (restored.getFxSlot(), 1, "B is live, as it was saved");
            expectWithinAbsoluteError (value (restored, params::delayFeedback), 65.0f, 0.01f);
            restored.selectFxSlot (0);
            expectWithinAbsoluteError (value (restored, params::delayFeedback), 25.0f, 0.01f, "A comes back too");

            processor.selectFxSlot (0);
        }

        beginTest ("Each effect's factory presets apply and are recognised");
        {
            for (int m = 0; m < fxpresets::numModules; ++m)
            {
                for (const auto& preset : fxpresets::factory ((fxpresets::Module) m))
                {
                    fxpresets::apply (processor.getParameters(), preset);
                    expectEquals (fxpresets::currentName (processor.getParameters(), (fxpresets::Module) m), preset.name);
                }
            }
        }

        beginTest ("processBlock doesn't allocate with every effect on");
        {
            using namespace params;
            const auto master = ChannelId::master();

            for (const auto& id : { master.param (eqOn), master.param (compOn), juce::String (crushOn), juce::String (tapeOn), juce::String (heatAirOn),
                                    master.param (transientOn), juce::String (limitOn), juce::String (limitLookahead) })
                setParam (processor, id, 1.0f);

            setParam (processor, fxBypass, 0.0f);
            setParam (processor, roomIr, 3.0f);
            setParam (processor, delaySync, 1.0f);

            for (int p = 0; p < 4; ++p)
                for (const auto send : { roomSend, reverbSend, delaySend })
                    setParam (processor, pieceParamId (p, send), 0.0f);

            processor.setMidiMap (MidiMap::rolandVDrums(), false);
            constexpr int blockSize = 256;
            processor.prepareToPlay (rate, blockSize);

            // The IR loads on its own thread; wait for it, then give the
            // Convolution's background thread a moment to get it ready.
            expect (waitFor ([&] { return processor.getIrLoader().getStatus().name == irs::builtIn()[3].name; }));
            std::this_thread::sleep_for (std::chrono::milliseconds (200));

            juce::AudioBuffer<float> buffer (2, blockSize);
            std::vector<juce::MidiBuffer> blocks (400);

            for (size_t i = 0; i < blocks.size(); ++i)
            {
                blocks[i].addEvent (juce::MidiMessage::controllerEvent (10, 4, (int) ((i * 13) % 128)), 0);
                blocks[i].addEvent (juce::MidiMessage::controllerEvent (10, 16, (int) ((i * 29) % 128)), 3);

                for (const auto note : { 36, 38, 42, 44, 46, 48, 51 })
                    if ((i + (size_t) note) % 4 == 0)
                        blocks[i].addEvent (juce::MidiMessage::noteOn (10, note, (juce::uint8) 110), (int) ((i * 31 + (size_t) note) % blockSize));
            }

            // One block first: switching the IR in happens on it.
            juce::MidiBuffer none;
            processor.processBlock (buffer, none);

            int allocations = 0;
            float peak = 0.0f;
            {
                test::ScopedAllocationCounter counter;

                for (auto& midi : blocks)
                {
                    processor.processBlock (buffer, midi);
                    peak = std::max (peak, buffer.getMagnitude (0, blockSize));
                }

                allocations = counter.count();
            }

            expectEquals (allocations, 0);
            expect (peak > 0.0f, "it played");
            expect (peak <= juce::Decibels::decibelsToGain (value (processor, limitCeiling)) + 1.0e-4f, "and the limiter held");

            MidiMonitorEvent e;
            int events = 0;

            while (processor.popMonitorEvent (e))
                ++events;

            expect (events > 100, "the monitor heard the MIDI");
        }
    }
};

static FxTests fxTests;

} // namespace lithium
