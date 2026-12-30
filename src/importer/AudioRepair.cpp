#include "AudioRepair.h"

#include "Spectral.h"

#include <juce_audio_formats/juce_audio_formats.h>

#include <bit>
#include <cmath>
#include <cstdint>
#include <map>
#include <numeric>
#include <set>

namespace lithium::importer
{

namespace
{
    using namespace spectral;

    struct RepairError { juce::String message; };

    [[noreturn]] void fail (const juce::String& message)   { throw RepairError { message }; }

    struct Recording
    {
        std::vector<Signal> channels;
        double rate = 0.0;
        int bits = 0;

        size_t length() const   { return channels.front().size(); }
    };

    /** Reads whole numbers rather than floats, so that whatever a repair
        leaves alone is written back bit for bit. */
    Recording read (const juce::File& file)
    {
        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        const std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));

        if (reader == nullptr || reader->usesFloatingPointData || ! file.hasFileExtension ("wav")
            || reader->numChannels == 0 || reader->lengthInSamples <= 0)
            fail ("Can't repair " + file.getFullPathName() + " (only 16 and 24-bit WAV files are supported)");

        const auto length = (int) reader->lengthInSamples;
        std::vector<std::vector<int>> raw (reader->numChannels, std::vector<int> ((size_t) length));
        std::vector<int*> pointers;

        for (auto& c : raw)
            pointers.push_back (c.data());

        if (! reader->read (pointers.data(), (int) pointers.size(), 0, length, false))
            fail ("Can't read " + file.getFullPathName());

        Recording r { {}, reader->sampleRate, (int) reader->bitsPerSample };

        for (const auto& c : raw)
        {
            r.channels.emplace_back (c.size());
            std::transform (c.begin(), c.end(), r.channels.back().begin(), [] (int v) { return v / 2147483648.0; });
        }

        return r;
    }

    void write (const juce::File& file, const Recording& r)
    {
        // JUCE takes whole numbers at the top of 32 bits.
        const auto steps = std::exp2 (r.bits - 1);
        std::vector<std::vector<int>> raw;
        std::vector<const int*> pointers;

        for (const auto& c : r.channels)
        {
            raw.emplace_back (c.size());
            std::transform (c.begin(), c.end(), raw.back().begin(), [&] (double v)
            {
                const auto whole = (std::int64_t) std::clamp (std::round (v * steps), -steps, steps - 1.0);
                return (int) (whole * ((std::int64_t) 1 << (32 - r.bits)));
            });
        }

        for (const auto& c : raw)
            pointers.push_back (c.data());

        std::unique_ptr<juce::OutputStream> stream (file.createOutputStream());

        if (stream == nullptr)
            fail ("Can't write " + file.getFullPathName());

        juce::WavAudioFormat wav;
        const auto writer = wav.createWriterFor (stream, juce::AudioFormatWriterOptions{}
                                                             .withSampleRate (r.rate)
                                                             .withNumChannels ((int) r.channels.size())
                                                             .withBitsPerSample (r.bits));

        if (writer == nullptr || ! writer->write (pointers.data(), (int) r.length()))
            fail ("Can't write " + file.getFullPathName());
    }

    /** 0 up to one time, 1 from another, and a smooth curve between. */
    double fadeIn (double seconds, double from, double to)
    {
        return 0.5 - 0.5 * std::cos (pi * std::clamp ((seconds - from) / (to - from), 0.0, 1.0));
    }

    //==============================================================================
    /** Turns down steady tones that stand out of a drum's ring. Every channel
        gets the same gains, so the mics stay in phase with each other. */
    void turnDownTones (Recording& r)
    {
        constexpr size_t size = 4096, hop = 512, bins = size / 2 + 1;
        constexpr double lowest = 750.0, highest = 9000.0;    // Hz
        constexpr double allowed = 1.35 * 1.25;               // power, against the median of the bins around
        constexpr int around = 45;                            // bins to each side
        constexpr double startsAt = 0.055, fullAt = 0.12;     // seconds: the attack stays as it is

        const Fft fft (size);
        const auto length = r.length();
        const auto frames = (length + size + hop) / hop + 1;  // the first starts a whole window early

        Signal window (size);

        for (size_t i = 0; i < size; ++i)
            window[i] = std::sqrt (0.5 - 0.5 * std::cos (2.0 * pi * (double) i / (double) size));

        // Leveled, so that a loud mic doesn't decide for all of them.
        std::vector<double> levels;

        for (const auto& c : r.channels)
            levels.push_back (std::sqrt (std::inner_product (c.begin(), c.end(), c.begin(), 0.0) / (double) length + 1.0e-15));

        // A pair of channels per transform, as its real and imaginary parts:
        // the gains are real, so they treat both alike.
        const auto pairs = (r.channels.size() + 1) / 2;

        auto transform = [&] (size_t pair, size_t frame)
        {
            Spectrum x (size);

            for (size_t i = 0; i < size; ++i)
            {
                const auto at = frame * hop + i;

                if (at < size || at - size >= length)
                    continue;

                const auto a = 2 * pair, b = a + 1;
                x[i] = window[i] * std::complex<double> (r.channels[a][at - size] / levels[a],
                                                         b < r.channels.size() ? r.channels[b][at - size] / levels[b] : 0.0);
            }

            fft.forward (x);
            return x;
        };

        std::vector<Signal> power (frames, Signal (bins));

        for (size_t f = 0; f < frames; ++f)
            for (size_t p = 0; p < pairs; ++p)
            {
                const auto x = transform (p, f);

                for (size_t k = 0; k < bins; ++k)
                    power[f][k] += 0.5 * (std::norm (x[k]) + std::norm (x[(size - k) % size]));
            }

        std::vector<Signal> out (r.channels.size(), Signal (length));
        Signal weight (length);
        std::vector<double> near;

        for (size_t f = 0; f < frames; ++f)
        {
            // Averaged over five frames, so that only what lasts counts as a tone.
            Signal steady (bins), gain (bins, 1.0);

            for (int d = -2; d <= 2; ++d)
                for (size_t k = 0; k < bins; ++k)
                    steady[k] += 0.2 * power[(size_t) std::clamp ((int) f + d, 0, (int) frames - 1)][k];

            for (size_t k = 0; k < bins; ++k)
            {
                const auto hz = (double) k * r.rate / (double) size;

                if (hz < lowest || hz > highest)
                    continue;

                near.clear();

                for (int d = -around; d <= around; ++d)
                    near.push_back (steady[(size_t) std::clamp ((int) k + d, 0, (int) bins - 1)]);

                std::nth_element (near.begin(), near.begin() + around, near.end());
                gain[k] = std::sqrt (std::min (1.0, allowed * near[(size_t) around] / std::max (steady[k], 1.0e-30)));
            }

            // Not a notch one bin wide: its neighbors come down with it.
            auto smooth = gain;

            for (size_t k = 0; k < bins; ++k)
                smooth[k] = std::min (gain[k], (gain[k > 0 ? k - 1 : 0] + gain[k] + gain[std::min (k + 1, bins - 1)]) / 3.0);

            for (size_t p = 0; p < pairs; ++p)
            {
                auto x = transform (p, f);

                for (size_t k = 0; k < size; ++k)
                    x[k] *= smooth[std::min (k, size - k)];

                fft.inverse (x);

                for (size_t i = 0; i < size; ++i)
                {
                    const auto at = f * hop + i;

                    if (at < size || at - size >= length)
                        continue;

                    out[2 * p][at - size] += window[i] * x[i].real();

                    if (2 * p + 1 < out.size())
                        out[2 * p + 1][at - size] += window[i] * x[i].imag();

                    if (p == 0)
                        weight[at - size] += window[i] * window[i];
                }
            }
        }

        for (size_t c = 0; c < out.size(); ++c)
            for (size_t i = 0; i < length; ++i)
            {
                const auto mix = fadeIn ((double) i / r.rate, startsAt, fullAt);
                auto& v = r.channels[c][i];

                if (mix > 0.0)
                    v += mix * (levels[c] * out[c][i] / weight[i] - v);
            }
    }

    /** Keeps a recording's attack and lows, and takes the rest of its ring
        from another one of the same drum. */
    void takeRingFrom (Recording& r, const Recording& other)
    {
        constexpr double split = 350.0;                         // Hz
        constexpr double startsAt = 0.060, fullAt = 0.076;      // seconds
        constexpr double matchFrom = 0.045, matchTo = 0.075;    // where the two are leveled

        const auto length = r.length();
        const auto from = (size_t) (matchFrom * r.rate), to = (size_t) (matchTo * r.rate);

        if (other.channels.size() != r.channels.size() || std::abs (other.rate - r.rate) > 0.5 || std::min (length, other.length()) <= to)
            fail ("the recording to take the ring from doesn't match");

        const Fft fft (std::bit_ceil (length + other.length()));

        for (size_t c = 0; c < r.channels.size(); ++c)
        {
            // Both in one transform, as its real and imaginary parts. The
            // filter has no delay, so what's above the split is the difference.
            auto high = fft.spectrumOfPair (r.channels[c], &other.channels[c]);

            for (size_t k = 0; k < fft.size; ++k)
            {
                const auto hz = (double) std::min (k, fft.size - k) * r.rate / (double) fft.size;
                high[k] *= 1.0 - 1.0 / (1.0 + std::pow (hz / split, 8.0));
            }

            fft.inverse (high);
            auto own = 0.0, others = 0.0;

            for (size_t i = from; i < to; ++i)
            {
                own += high[i].real() * high[i].real();
                others += high[i].imag() * high[i].imag();
            }

            const auto level = others > 0.0 ? std::sqrt (own / others) : 0.0;

            for (size_t i = (size_t) (startsAt * r.rate); i < length; ++i)
            {
                // Two different hits, so their power adds up: a crossfade with
                // squares that sum to one.
                const auto angle = 0.5 * pi * std::clamp (((double) i / r.rate - startsAt) / (fullAt - startsAt), 0.0, 1.0);
                r.channels[c][i] += high[i].real() * (std::cos (angle) - 1.0) + level * high[i].imag() * std::sin (angle);
            }
        }
    }

    void fadeOut (Recording& r, double from, double to)
    {
        if (from < 0.0 || to <= from)
            fail ("a fade-out has to end after it starts");

        for (auto& c : r.channels)
        {
            c.resize (std::min (c.size(), (size_t) (to * r.rate)));

            for (size_t i = (size_t) (from * r.rate); i < c.size(); ++i)
                c[i] *= 1.0 - fadeIn ((double) i / r.rate, from, to);
        }
    }
}

//==============================================================================
juce::Result repairAudio (const juce::var& repairs, PackModel& pack, std::vector<std::unique_ptr<juce::TemporaryFile>>& files,
                          juce::StringArray& repaired)
{
    std::map<juce::String, juce::String> paths;   // a recording's name -> its path in the library

    for (const auto& kit : pack.kits)
        for (const auto& p : kit.pieces)
            for (const auto& a : p.articulations)
                for (const auto& z : a.zones)
                    for (const auto& h : z.hits)
                        for (const auto& part : h.parts)
                            paths[part.file.fromLastOccurrenceOf ("/", false, false).upToLastOccurrenceOf (".", false, false)] = part.file;

    const auto tones = toStringArray (repairs["tones"]);
    const auto rings = repairs["ringFrom"], fades = repairs["fadeOut"];
    std::set<juce::String> names (tones.begin(), tones.end());

    for (const auto& list : { rings, fades })
        if (const auto* o = list.getDynamicObject())
            for (const auto& entry : o->getProperties())
                names.insert (entry.name.toString());

    for (const auto& name : names)
    {
        const auto path = paths.find (name);

        if (path == paths.end())
        {
            pack.warnings.add ("No recording called \"" + name + "\" to repair");
            continue;
        }

        try
        {
            auto recording = read (pack.sourceRoot.getChildFile (path->second));

            // Twice: the first pass brings out the tones next to the loudest ones.
            if (tones.contains (name))
                for (int pass = 0; pass < 2; ++pass)
                    turnDownTones (recording);

            if (const auto other = rings[juce::Identifier (name)].toString(); other.isNotEmpty())
            {
                const auto otherPath = paths.find (other);

                if (otherPath == paths.end())
                    fail ("there's no recording called \"" + other + "\"");

                takeRingFrom (recording, read (pack.sourceRoot.getChildFile (otherPath->second)));
            }

            if (const auto& fade = fades[juce::Identifier (name)]; fade.isArray() && fade.size() == 2)
                fadeOut (recording, (double) fade[0], (double) fade[1]);

            files.push_back (std::make_unique<juce::TemporaryFile> (".wav"));
            write (files.back()->getFile(), recording);
            pack.addedAudio[path->second] = files.back()->getFile();
            repaired.add (name);
        }
        catch (const RepairError& e)
        {
            return juce::Result::fail ("Can't repair \"" + name + "\": " + e.message);
        }
    }

    return juce::Result::ok();
}

} // namespace lithium::importer
