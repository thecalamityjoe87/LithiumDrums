#include "ModeledStrokes.h"

#include "KitWriter.h"
#include "engine/KitManifest.h"

#include <juce_audio_formats/juce_audio_formats.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <complex>
#include <map>
#include <memory>
#include <mutex>
#include <numbers>
#include <numeric>
#include <thread>
#include <vector>

namespace lithium::importer
{

namespace
{
    struct ModelError { juce::String message; };

    [[noreturn]] void fail (const juce::String& message)   { throw ModelError { message }; }

    constexpr auto canceled = "Canceled";

    using Signal = std::vector<double>;
    using Spectrum = std::vector<std::complex<double>>;

    constexpr double pi = std::numbers::pi;

    /** Without the checks for NaNs in std::complex's own multiply, which cost
        more than the multiply. */
    std::complex<double> times (std::complex<double> a, std::complex<double> b)
    {
        return { a.real() * b.real() - a.imag() * b.imag(), a.real() * b.imag() + a.imag() * b.real() };
    }

    /** A radix-2 FFT of one size. The importer only links JUCE's core and audio
        format modules, so it brings its own. Safe to share between threads. */
    class Fft
    {
    public:
        explicit Fft (size_t n) : size (n), twiddles (n / 2)
        {
            for (size_t k = 0; k < n / 2; ++k)
                twiddles[k] = std::polar (1.0, -2.0 * pi * (double) k / (double) n);
        }

        void forward (Spectrum& x) const
        {
            jassert (x.size() == size);

            for (size_t i = 1, j = 0; i < size; ++i)
            {
                auto bit = size >> 1;

                for (; (j & bit) != 0; bit >>= 1)
                    j ^= bit;

                j ^= bit;

                if (i < j)
                    std::swap (x[i], x[j]);
            }

            for (size_t half = 1; half < size; half <<= 1)
            {
                const auto step = size / (2 * half);

                for (size_t i = 0; i < size; i += 2 * half)
                    for (size_t k = 0; k < half; ++k)
                    {
                        const auto w = twiddles[k * step], a = x[i + k], c = x[i + k + half];
                        const auto b = times (c, w);
                        x[i + k] = a + b;
                        x[i + k + half] = a - b;
                    }
            }
        }

        void inverse (Spectrum& x) const
        {
            forward (x);
            std::reverse (x.begin() + 1, x.end());

            for (auto& v : x)
                v /= (double) size;
        }

        Spectrum spectrumOf (const Signal& s) const
        {
            Spectrum x (size);
            std::copy_n (s.begin(), std::min (size, s.size()), x.begin());
            forward (x);
            return x;
        }

        /** Two signals in one transform, as the real and imaginary parts:
            filters for real signals treat both alike, so a pair goes through
            the whole model for the price of one. */
        Spectrum spectrumOfPair (const Signal& a, const Signal* b) const
        {
            Spectrum x (size);

            for (size_t i = 0; i < std::min (size, a.size()); ++i)
                x[i] = { a[i], b != nullptr ? (*b)[i] : 0.0 };

            forward (x);
            return x;
        }

        const size_t size;

    private:
        Spectrum twiddles;
    };

    /** Runs job (0 ... count - 1) on a few threads. Jobs mustn't depend on
        each other; the first one to fail is reported once all have stopped. */
    void inParallel (size_t count, const std::function<void (size_t)>& job)
    {
        std::atomic<size_t> next { 0 };
        std::atomic<bool> failed { false };
        juce::CriticalSection lock;
        juce::String message;

        auto work = [&]
        {
            for (size_t i; ! failed && (i = next++) < count;)
            {
                try
                {
                    job (i);
                }
                catch (const ModelError& e)
                {
                    const juce::ScopedLock sl (lock);
                    message = e.message;
                    failed = true;
                }
            }
        };

        {
            std::vector<std::thread> threads;

            for (int t = 1; t < juce::jlimit (1, 4, juce::SystemStats::getNumCpus() - 1); ++t)
                threads.emplace_back (work);

            work();

            for (auto& t : threads)
                t.join();
        }

        if (failed)
            fail (message);
    }

    double peakOf (const Signal& s)
    {
        auto peak = 0.0;

        for (const auto v : s)
            peak = std::max (peak, std::abs (v));

        return peak;
    }

    /** Where the sound starts: the first sample at a fraction of the peak. */
    size_t onsetOf (const Signal& s, double fraction = 0.1)
    {
        const auto threshold = fraction * peakOf (s);

        for (size_t i = 0; i < s.size(); ++i)
            if (std::abs (s[i]) > threshold)
                return i;

        return 0;
    }

    /** A gain curve in dB over frequency, straight lines between its points on
        a log frequency axis. */
    using Curve = std::vector<std::pair<double, double>>;

    double curveDb (const Curve& c, double hz)
    {
        if (hz <= c.front().first)
            return c.front().second;

        for (size_t i = 1; i < c.size(); ++i)
            if (hz <= c[i].first)
                return c[i - 1].second + (c[i].second - c[i - 1].second) * std::log (hz / c[i - 1].first)
                                             / std::log (c[i].first / c[i - 1].first);

        return c.back().second;
    }

    /** A curve's minimum-phase filter (through the cepstrum), so that shaping
        a hit never smears sound to before the stick lands. */
    Spectrum minimumPhase (const Curve& c, const Fft& fft, double rate)
    {
        const auto size = fft.size;
        Spectrum x (size);

        for (size_t k = 0; k < size; ++k)
            x[k] = curveDb (c, (double) std::min (k, size - k) * rate / (double) size) * std::log (10.0) / 20.0;

        fft.inverse (x);

        for (size_t k = 1; k < size / 2; ++k)
            x[k] *= 2.0;

        std::fill (x.begin() + (std::ptrdiff_t) (size / 2 + 1), x.end(), 0.0);
        fft.forward (x);

        for (auto& v : x)
            v = std::exp (v);

        return x;
    }

    //==============================================================================
    struct Hit
    {
        std::vector<Signal> channels;   // one per kept file channel
    };

    struct Mode { double hz = 0.0, level = 1.0; };   // level: relative to the strongest

    constexpr double pathSeconds = 0.7;

    enum class DrumKind { snare, tom };

    /** What the kit's own hits say about one of its drums. */
    struct DrumModel
    {
        const Fft& fft;
        double rate = 0.0;
        std::vector<Spectrum> paths;    // close mic -> each pair of channels (see Fft::spectrumOfPair)
        std::vector<Mode> modes;        // by frequency
        double lowest = 0.0;            // Hz: the drum's lowest note
        Spectrum rimshotShape, edgeShape, wiresOnly;
    };

    const Signal* secondOfPair (const Hit& hit, size_t pair)
    {
        return 2 * pair + 1 < hit.channels.size() ? &hit.channels[2 * pair + 1] : nullptr;
    }

    DrumModel learn (const std::vector<Hit>& hits, size_t close, const Fft& fft, double rate, DrumKind kind)
    {
        DrumModel m { fft, rate, {}, {}, 0.0, {}, {}, {} };
        const auto size = fft.size;
        const auto numChannels = hits.front().channels.size();

        std::vector<Spectrum> tops (hits.size());
        std::vector<double> weights (hits.size());

        inParallel (hits.size(), [&] (size_t i)
        {
            const auto& top = hits[i].channels[close];
            auto energy = 1.0e-20;

            for (const auto v : top)
                energy += v * v;

            weights[i] = 1.0 / energy;   // every hit counts the same, loud or quiet
            tops[i] = fft.spectrumOf (top);
        });

        std::vector<double> power (size, 0.0);

        for (size_t i = 0; i < hits.size(); ++i)
            for (size_t k = 0; k < size; ++k)
                power[k] += weights[i] * std::norm (tops[i][k]);

        // Least squares over all the hits: what each channel has in common
        // with the close mic, regularized where that mic hears next to nothing.
        const auto floor = 1.0e-8 * *std::max_element (power.begin(), power.end());
        const auto pathLength = (std::ptrdiff_t) (pathSeconds * rate), fadeLength = (std::ptrdiff_t) (0.25 * rate);
        const auto margin = (std::ptrdiff_t) (0.0004 * rate);

        // When the drum's sound gets to a channel, after the close mic: an
        // early one of all the hits' delays, as bleed can hide the arrival
        // but nothing makes it sooner.
        auto arrivalAt = [&] (size_t c)
        {
            std::vector<std::ptrdiff_t> delays;

            for (const auto& hit : hits)
                delays.push_back ((std::ptrdiff_t) onsetOf (hit.channels[c], 0.05) - (std::ptrdiff_t) onsetOf (hit.channels[close], 0.05));

            std::sort (delays.begin(), delays.end());
            return juce::jlimit ((std::ptrdiff_t) (-0.001 * rate), (std::ptrdiff_t) (0.03 * rate), delays[delays.size() / 4]) - margin;
        };

        m.paths.resize ((numChannels + 1) / 2);

        inParallel (m.paths.size(), [&] (size_t p)
        {
            Spectrum path (size);

            for (size_t i = 0; i < hits.size(); ++i)
            {
                const auto x = fft.spectrumOfPair (hits[i].channels[2 * p], secondOfPair (hits[i], p));

                for (size_t k = 0; k < size; ++k)
                    path[k] += weights[i] * times (std::conj (tops[i][k]), x[k]);
            }

            for (size_t k = 0; k < size; ++k)
                path[k] /= power[k] + floor;

            fft.inverse (path);

            // Only the part of the response that can be real: from when the
            // sound gets to this mic, dying out like the room does. Anything
            // before that is estimation error, and would smear the attack.
            const std::ptrdiff_t arrivals[] { arrivalAt (2 * p), 2 * p + 1 < numChannels ? arrivalAt (2 * p + 1) : 0 };

            auto gainAt = [&] (size_t side, std::ptrdiff_t t)
            {
                if (t < arrivals[side] || t >= pathLength)
                    return 0.0;

                // The room's own decay, so the estimate's noise can't outlast it.
                const auto decay = std::exp (-(double) std::max<std::ptrdiff_t> (0, t - arrivals[side]) / (0.13 * rate));
                return decay * std::min ({ 1.0, (double) (t - arrivals[side]) / (double) margin, (double) (pathLength - t) / (double) fadeLength });
            };

            for (size_t i = 0; i < size; ++i)
            {
                const auto t = i < size / 2 ? (std::ptrdiff_t) i : (std::ptrdiff_t) i - (std::ptrdiff_t) size;
                const auto itself = i == 0 ? 1.0 : 0.0;   // the close mic's path to itself, exactly
                path[i] = { close == 2 * p     ? itself : path[i].real() * gainAt (0, t),
                            close == 2 * p + 1 ? itself : path[i].imag() * gainAt (1, t) };
            }

            fft.forward (path);
            m.paths[p] = std::move (path);
        });

        // The ring after the attack, for the modes.
        const Fft ringFft (1u << 15);
        std::vector<double> ring (ringFft.size / 2, 0.0);

        for (size_t h = 0; h < hits.size(); ++h)
        {
            const auto& top = hits[h].channels[close];
            const auto start = onsetOf (top) + (size_t) (0.004 * rate);
            const auto length = (size_t) (0.25 * rate);
            Signal tail (length, 0.0);

            for (size_t i = 0; i < length && start + i < top.size(); ++i)
                tail[i] = top[start + i] * (0.5 + 0.5 * std::cos (pi * (double) i / (double) length));

            const auto r = ringFft.spectrumOf (tail);

            for (size_t k = 0; k < ring.size(); ++k)
                ring[k] += weights[h] * std::norm (r[k]);
        }

        // The modes: the strongest peaks, no two within 6%.
        const auto hzPerBin = rate / (double) ringFft.size;
        std::vector<std::pair<double, double>> peaks;   // power, Hz

        for (size_t k = 3; k + 3 < ring.size(); ++k)
            if (const auto hz = (double) k * hzPerBin; hz > (kind == DrumKind::snare ? 140.0 : 45.0) && hz < 3000.0
                && ring[k] >= *std::max_element (ring.begin() + (std::ptrdiff_t) k - 3, ring.begin() + (std::ptrdiff_t) k + 4))
                peaks.push_back ({ ring[k], hz });

        std::sort (peaks.rbegin(), peaks.rend());

        for (const auto& [p, hz] : peaks)
        {
            if (m.modes.size() < 16 && std::none_of (m.modes.begin(), m.modes.end(), [hz = hz] (const auto& o) { return std::abs (o.hz / hz - 1.0) < 0.06; }))
                m.modes.push_back ({ hz, std::sqrt (p / peaks.front().first) });
        }

        // A tom's skin rings at these multiples of its lowest note, for a
        // drum whose recorded hits show too few of them.
        if (kind == DrumKind::tom && ! m.modes.empty() && m.modes.size() < 5)
            for (const auto ratio : { 1.59, 2.14, 2.30, 2.92, 3.50, 4.06 })
                if (const auto hz = m.modes.front().hz * ratio; std::none_of (m.modes.begin(), m.modes.end(), [hz] (const auto& o) { return std::abs (o.hz / hz - 1.0) < 0.06; }))
                    m.modes.push_back ({ hz, 0.05 });

        if (m.modes.size() < 3)
            fail ("the hits have no clear ring to model from");

        std::sort (m.modes.begin(), m.modes.end(), [] (const auto& a, const auto& b) { return a.hz < b.hz; });

        // The lowest strong mode. Fainter ones under it are rumble, or another drum ringing along.
        m.lowest = std::find_if (m.modes.begin(), m.modes.end(), [] (const auto& mode) { return mode.level > 0.3; })->hz;
        const auto f = m.lowest;

        // A rimshot keeps the hit's body, a little louder: with less of the
        // lowest note, or more of the mids, it sounds thin next to a center
        // hit. What sets it apart is the crack (see makeRimshot).
        //
        // Near the edge the stick hardly moves the lowest note, which has
        // most of its motion in the middle of the skin, and drives the ones
        // above it harder. Measured on the drums of other kits that were
        // recorded both ways: about 10 dB less of the lowest note on a tom,
        // 4 dB on a snare, whose wires fill in.
        if (kind == DrumKind::snare)
        {
            m.rimshotShape = minimumPhase ({ { 80.0, 1.5 }, { 220.0, 2.0 }, { 320.0, 1.5 }, { 500.0, 1.5 }, { 1100.0, 1.5 },
                                             { 2200.0, 2.0 }, { 4000.0, 2.0 }, { 9000.0, 1.0 }, { 16000.0, 0.5 } }, fft, rate);
            m.edgeShape = minimumPhase ({ { 0.6 * f, -5.0 }, { 1.12 * f, -4.0 }, { 1.5 * f, 3.0 }, { 2.4 * f, 3.0 }, { 1100.0, 1.0 },
                                          { 2500.0, -1.0 }, { 6000.0, -1.0 }, { 16000.0, -1.5 } }, fft, rate);
        }
        else
        {
            m.rimshotShape = minimumPhase ({ { 0.6 * f, -2.5 }, { 1.12 * f, -2.0 }, { 1.5 * f, 1.5 }, { 3.0 * f, 3.0 }, { std::max (3.5 * f, 1000.0), 2.5 },
                                             { 4000.0, 2.5 }, { 9000.0, 2.0 }, { 16000.0, 1.0 } }, fft, rate);
            m.edgeShape = minimumPhase ({ { 0.6 * f, -10.0 }, { 1.12 * f, -9.0 }, { 1.5 * f, 1.0 }, { 2.4 * f, 1.5 }, { std::max (4.0 * f, 700.0), -1.0 },
                                          { 2500.0, -1.0 }, { 6000.0, -2.0 }, { 16000.0, -3.0 } }, fft, rate);
        }

        // What a quiet hit has above the drum's own notes.
        m.wiresOnly = minimumPhase ({ { 700.0, -48.0 }, { 1500.0, -14.0 }, { 2500.0, 0.0 }, { 16000.0, 0.0 } }, fft, rate);
        return m;
    }

    //==============================================================================
    /** Small differences between hits, the same on every import. */
    struct Humanizer
    {
        juce::Random random;

        double db (double range)        { return std::pow (10.0, range * bipolar() / 20.0); }
        double bipolar()                { return 2.0 * random.nextDouble() - 1.0; }
    };

    /** A decaying sine from the onset on, with a soft start of a few samples. */
    void addRing (Signal& s, size_t onset, double rate, double hz, double level, double decaySeconds, double phase)
    {
        for (size_t i = onset; i < s.size(); ++i)
        {
            const auto t = (double) (i - onset) / rate;
            const auto envelope = std::exp (-t / decaySeconds);

            if (envelope < 1.0e-5)
                break;

            s[i] += level * envelope * std::min (1.0, t / 0.0003) * std::sin (2.0 * pi * hz * t + phase);
        }
    }

    /** A burst of noise between two frequencies: wood or metal meeting. */
    void addClick (Signal& s, size_t onset, double rate, double level, double decaySeconds, double lowHz, double highHz, Humanizer& h)
    {
        const auto a = std::exp (-2.0 * pi * highHz / rate), b = std::exp (-2.0 * pi * lowHz / rate);
        auto low1 = 0.0, low2 = 0.0, under = 0.0;

        for (size_t i = onset; i < s.size() && i < onset + (size_t) (decaySeconds * 12.0 * rate); ++i)
        {
            const auto t = (double) (i - onset) / rate;
            low1 = (1.0 - a) * h.bipolar() + a * low1;
            low2 = (1.0 - a) * low1 + a * low2;
            under = (1.0 - b) * low2 + b * under;
            s[i] += level * std::exp (-t / decaySeconds) * std::min (1.0, t / 0.0001) * (low2 - under);
        }
    }

    void scaleToPeak (Signal& s, double peak)
    {
        const auto now = peakOf (s);

        for (auto& v : s)
            v *= now > 0.0 ? peak / now : 0.0;
    }

    void fadeOut (Signal& s, double rate, double seconds)
    {
        const auto n = std::min (s.size(), (size_t) (seconds * rate));

        for (size_t i = 0; i < n; ++i)
        {
            const auto g = (double) i / (double) n;
            s[s.size() - 1 - i] *= g * g * (3.0 - 2.0 * g);
        }
    }

    /** A recorded hit through a filter, plus a dry close-mic sound played through
        the learned paths to every mic. */
    Hit render (const DrumModel& m, const Hit& recorded, const Spectrum& filter, double gain, const Signal& dry, size_t length)
    {
        const auto added = m.fft.spectrumOf (dry);
        Hit out;

        for (size_t p = 0; p < m.paths.size(); ++p)
        {
            const auto* second = secondOfPair (recorded, p);
            auto x = m.fft.spectrumOfPair (recorded.channels[2 * p], second);

            for (size_t k = 0; k < m.fft.size; ++k)
                x[k] = gain * times (x[k], filter[k]) + times (added[k], m.paths[p][k]);

            m.fft.inverse (x);
            Signal a (length), b (length);

            for (size_t i = 0; i < length; ++i)
            {
                a[i] = x[i].real();
                b[i] = x[i].imag();
            }

            out.channels.push_back (std::move (a));

            if (second != nullptr)
                out.channels.push_back (std::move (b));
        }

        for (auto& c : out.channels)
            fadeOut (c, m.rate, 0.3);

        return out;
    }

    /** strength: 0 for the kit's quietest hit, 1 for its loudest. */
    Hit makeRimshot (const DrumModel& m, DrumKind kind, const Hit& source, size_t close, double strength, size_t length, Humanizer& h)
    {
        const auto& top = source.channels[close];
        const auto onset = onsetOf (top);
        const auto snare = kind == DrumKind::snare;

        // The rim: the overtones ring out, longer on a tom, which has no wires to stop them.
        Signal rim (length, 0.0);
        const auto above = snare ? std::max (1.2 * m.modes.front().hz, 250.0) : 1.3 * m.lowest;

        for (const auto& mode : m.modes)
            if (mode.hz > above)
                addRing (rim, onset, m.rate, mode.hz * (1.0 + 0.002 * h.bipolar()), std::pow (mode.level, 0.45) * h.db (2.0),
                         (snare ? 0.060 : 0.095) * std::pow (400.0 / mode.hz, 0.45) * h.db (1.0), 0.5 * h.bipolar());

        scaleToPeak (rim, peakOf (top) * (0.22 + 0.06 * strength) * h.db (1.0));

        // The crack: the stick on the hoop, a hard snap and the few
        // milliseconds of wood and metal after it. It's a layer of its own,
        // as brightening the whole hit instead brings up the wires and the
        // ring, not the attack. A tom's is lower and a little softer, next to
        // a body that's much bigger.
        Signal snap (length, 0.0), bark (length, 0.0);
        addClick (snap, onset, m.rate, 1.0, 0.0011, 1800.0, 7000.0, h);
        addClick (bark, onset, m.rate, 1.0, snare ? 0.0050 : 0.0060, snare ? 1100.0 : 900.0, snare ? 3600.0 : 3200.0, h);
        scaleToPeak (snap, peakOf (top) * (snare ? 0.34 + 0.16 * strength : 0.24 + 0.12 * strength) * h.db (0.8));
        scaleToPeak (bark, peakOf (top) * (snare ? 0.85 + 0.35 * strength : 0.50 + 0.25 * strength) * h.db (0.8));

        for (size_t i = 0; i < length; ++i)
            rim[i] += snap[i] + bark[i];

        return render (m, source, m.rimshotShape, 1.0, rim, length);
    }

    /** A hit near the edge of the skin: less of the lowest note, and more ring above it. */
    Hit makeEdge (const DrumModel& m, DrumKind kind, const Hit& source, size_t close, size_t length, Humanizer& h)
    {
        const auto& top = source.channels[close];
        const auto onset = onsetOf (top);
        const auto snare = kind == DrumKind::snare;
        Signal ring (length, 0.0);

        for (const auto& mode : m.modes)
            if (mode.hz > 1.3 * m.lowest && mode.hz < 7.0 * m.lowest)
                addRing (ring, onset, m.rate, mode.hz * (1.0 + 0.002 * h.bipolar()), std::pow (mode.level, 0.5) * h.db (2.0),
                         (snare ? 0.090 : 0.130) * std::pow (400.0 / mode.hz, 0.5) * h.db (1.0), 0.5 * h.bipolar());

        scaleToPeak (ring, peakOf (top) * (snare ? 0.11 : 0.10) * h.db (1.0));
        return render (m, source, m.edgeShape, 0.84 * h.db (0.5), ring, length);
    }

    /** source sets the level; quiet is one of the kit's quietest hits, for the wires. */
    Hit makeSidestick (const DrumModel& m, const Hit& source, const Hit& quiet, size_t close, double strength, size_t length, Humanizer& h)
    {
        const auto level = peakOf (source.channels[close]) * std::pow (10.0, -7.0 / 20.0);
        const auto onset = onsetOf (source.channels[close]);

        // The drum, damped by the hand: hardly any of its lowest note, and
        // overtones that die within a few hundredths of a second.
        Signal stick (length, 0.0);

        for (const auto& mode : m.modes)
        {
            const auto lowest = mode.hz < 1.2 * m.modes.front().hz || mode.hz < 250.0;
            addRing (stick, onset, m.rate, mode.hz * (1.0 + 0.004 * h.bipolar()),
                     (lowest ? 0.18 : 0.75) * std::pow (mode.level, 0.35) * h.db (2.0),
                     0.026 * std::pow (400.0 / mode.hz, 0.6) * h.db (1.0), 0.4 * h.bipolar());
        }

        scaleToPeak (stick, 1.0);

        // The stick itself: a few short wooden notes, and the click.
        const auto wood = 0.45 + 0.25 * strength;

        for (const auto& [hz, amount, decay] : { std::tuple { 1180.0, 0.8, 0.0065 }, { 1930.0, 0.9, 0.0045 }, { 3150.0, 0.5, 0.0028 } })
            addRing (stick, onset, m.rate, hz * (1.0 + 0.012 * h.bipolar()), wood * amount * h.db (1.5), decay, 0.5 * h.bipolar());

        addClick (stick, onset, m.rate, (1.2 + 1.2 * strength) * h.db (1.5), 0.0012, 1200.0, 6500.0, h);
        scaleToPeak (stick, level);

        // The wires, rattling under it.
        const auto wires = 0.30 * h.db (1.5) * level / std::max (1.0e-9, peakOf (quiet.channels[close]));
        return render (m, quiet, m.wiresOnly, wires, stick, length);
    }

    //==============================================================================
    /** One recorded hit, every mic's channels in turn, in the mics' order in its sources. */
    Hit readHit (const KitManifest& kit, const HitManifest& recorded, double rate, size_t maxLength)
    {
        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        Hit hit;
        juce::AudioBuffer<float> audio;
        juce::String open;                  // a file often holds several mics, one after the other
        std::int64_t openStart = 0;
        size_t longest = 0;

        for (const auto& s : recorded.sources)
        {
            if (s.file != open || s.start != openStart)
            {
                const auto file = kit.folderOf (s.source).getChildFile (s.file);
                std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));

                if (reader == nullptr)
                    fail ("can't read " + file.getFullPathName());

                if (std::abs (reader->sampleRate - rate) > 0.5)
                    fail (file.getFileName() + " has another sample rate than the kit");

                const auto length = (int) juce::jlimit ((juce::int64) 0, (juce::int64) maxLength, reader->lengthInSamples - s.start);
                audio.setSize ((int) reader->numChannels, length);
                reader->read (&audio, 0, length, s.start, true, true);
                open = s.file;
                openStart = s.start;
            }

            for (int c = 0; c < kit.mics[(size_t) s.mic].channels; ++c)
            {
                const auto channel = s.fileChannels[(size_t) c];

                if (channel < 1 || channel > audio.getNumChannels())
                    fail (s.file + " has no channel " + juce::String (channel));

                const auto* data = audio.getReadPointer (channel - 1);
                hit.channels.emplace_back (data, data + audio.getNumSamples());
                longest = std::max (longest, hit.channels.back().size());
            }
        }

        // Files of one hit can differ in length: the shorter ones end in silence.
        for (auto& c : hit.channels)
            c.resize (longest, 0.0);

        return hit;
    }

    double mean (const std::vector<double>& v)
    {
        return v.empty() ? 0.0 : std::accumulate (v.begin(), v.end(), 0.0) / (double) v.size();
    }

    /** How long a hit is worth keeping: until its close mic has died out. */
    size_t soundingLength (const Signal& close, double rate)
    {
        const auto block = (size_t) (0.02 * rate);
        const auto quiet = peakOf (close) * std::pow (10.0, -58.0 / 20.0);
        auto end = close.size();

        while (end > block)
        {
            auto energy = 0.0;

            for (auto i = end - block; i < end; ++i)
                energy += close[i] * close[i];

            if (std::sqrt (energy / (double) block) > quiet)
                break;

            end -= block;
        }

        return std::min (close.size(), end + (size_t) (0.3 * rate));
    }

    // A hard rimshot passes full scale at the close mic, where the kit loader
    // clips. So the files are written this much lower, and their zones' gain
    // makes up for it.
    constexpr double headroomDb = 8.0;

    // FLAC holds 8 channels at most, so a hit with more goes in several files.
    constexpr int maxFileChannels = 8;

    /** Channels first to first + count - 1 of a hit, as 24-bit FLAC (what the kit loader keeps of any file). */
    void writeChannels (const juce::File& file, const Hit& hit, int first, int count, double rate)
    {
        const auto scale = std::pow (10.0, -headroomDb / 20.0);
        const auto length = (int) hit.channels.front().size();
        juce::AudioBuffer<float> audio (count, length);

        for (int c = 0; c < count; ++c)
            for (int i = 0; i < length; ++i)
                audio.setSample (c, i, (float) (scale * hit.channels[(size_t) (first + c)][(size_t) i]));

        file.deleteFile();
        std::unique_ptr<juce::OutputStream> stream (file.createOutputStream());

        if (stream == nullptr)
            fail ("can't write " + file.getFullPathName());

        juce::FlacAudioFormat flac;
        const auto writer = flac.createWriterFor (stream, juce::AudioFormatWriterOptions{}
                                                              .withSampleRate (rate)
                                                              .withNumChannels (count)
                                                              .withBitsPerSample (24)
                                                              .withQualityOptionIndex (5));

        if (writer == nullptr || ! writer->writeFromAudioSampleBuffer (audio, 0, length))
            fail ("can't write " + file.getFullPathName());
    }

    /** One zone of new strokes, and the recorded hits they're made from. */
    struct SourceZone
    {
        int velocityLow = 1, velocityHigh = 127;
        double gainDb = 0.0, velocityRangeDb = 6.0;
        std::vector<std::pair<const HitManifest*, double>> hits;   // and a gain each, to the zone's level
    };

    double rounded (double v, double steps)     { return std::round (v * steps) / steps; }

    /** The zones to model: the kit's own, or where it has more than maxZones,
        neighbors joined. A joined zone takes its hits from its loudest zones, up to perZone. */
    std::vector<SourceZone> chooseZones (const std::vector<ZoneManifest>& recorded, size_t maxZones, size_t perZone,
                                         const std::function<double (const HitManifest&)>& peak)
    {
        std::vector<SourceZone> result;

        if (recorded.size() <= maxZones)
        {
            for (const auto& z : recorded)
            {
                result.push_back ({ z.velocityLow, z.velocityHigh, z.gainDb, z.velocityRangeDb, {} });

                for (const auto& hit : z.roundRobins)
                    result.back().hits.push_back ({ &hit, 1.0 });
            }

            return result;
        }

        // How loud a zone is, from a few of its hits, with its own gain.
        std::vector<double> level (recorded.size());

        inParallel (recorded.size(), [&] (size_t z)
        {
            std::vector<double> peaks;

            for (size_t i = 0; i < std::min<size_t> (3, recorded[z].roundRobins.size()); ++i)
                peaks.push_back (peak (recorded[z].roundRobins[i]));

            level[z] = std::max (1.0e-6, mean (peaks)) * std::pow (10.0, recorded[z].gainDb / 20.0);
        });

        for (size_t n = 0; n < maxZones; ++n)
        {
            const auto first = n * recorded.size() / maxZones, last = (n + 1) * recorded.size() / maxZones - 1;
            const auto& top = recorded[last];
            const auto under = level[first > 0 ? first - 1 : 0];
            SourceZone zone { recorded[first].velocityLow, top.velocityHigh, top.gainDb,
                              juce::jlimit (0.0, 12.0, 20.0 * std::log10 (level[last] / under)), {} };

            for (auto z = last + 1; z-- > first && zone.hits.size() < perZone;)
                for (const auto& hit : recorded[z].roundRobins)
                    if (zone.hits.size() < perZone)
                        zone.hits.push_back ({ &hit, level[last] / level[z] * std::pow (10.0, (recorded[z].gainDb - top.gainDb) / 20.0) });

            result.push_back (std::move (zone));
        }

        return result;
    }

    /** The strokes of one piece, for strokes.json, with their audio written to dest. */
    juce::var modelPiece (const KitManifest& kit, const juce::File& dest, const juce::var& modeled,
                          const std::function<bool (double)>& progress)
    {
        const auto pieceId = modeled["piece"].toString(), fromId = modeled["from"].toString();
        const auto pieceIndex = kit.findPiece (pieceId);

        if (pieceIndex < 0)
            fail ("the kit has no piece \"" + pieceId + "\"");

        const auto& piece = kit.pieces[(size_t) pieceIndex];
        const auto recordedAs = [&] (const juce::String& id)
        {
            return std::find_if (piece.articulations.begin(), piece.articulations.end(), [&] (const auto& a) { return a.id == id && a.modeledFrom.isEmpty(); });
        };

        const auto from = recordedAs (fromId);

        if (from == piece.articulations.end())
            fail ("the kit has no \"" + fromId + "\" hits to model from");

        const auto kind = piece.role == PieceRole::tom || piece.role == PieceRole::floorTom ? DrumKind::tom : DrumKind::snare;
        const auto* strokes = modeled["strokes"].getArray();

        if (strokes == nullptr || strokes->isEmpty())
            fail ("the recipe lists nothing to model");

        for (const auto& s : *strokes)
        {
            const auto id = s["id"].toString();

            if (id != "rimshot" && id != "edge" && (id != "sidestick" || kind != DrumKind::snare))
                fail ("can't model \"" + id + "\" on the " + piece.name);

            if (recordedAs (id) != piece.articulations.end())
                fail ("the kit has a recorded \"" + id + "\" already");
        }

        // --- The channels: every mic of the hits, a stereo one as a pair -------------
        const auto& mics = from->zones.front().roundRobins.front().sources;

        for (const auto& z : from->zones)
            for (const auto& hit : z.roundRobins)
                if (! std::equal (hit.sources.begin(), hit.sources.end(), mics.begin(), mics.end(), [] (const auto& a, const auto& b) { return a.mic == b.mic; }))
                    fail ("the hits to model from don't all have the same mics");

        size_t close = 0, numChannels = 0;
        auto closeChannels = 0;

        for (const auto& s : mics)
        {
            const auto& mic = kit.mics[(size_t) s.mic];

            if (mic.id == modeled["closeMic"].toString())
            {
                close = numChannels;
                closeChannels = mic.channels;
            }

            numChannels += (size_t) mic.channels;
        }

        if (closeChannels == 0)
            fail ("the hits have no mic \"" + modeled["closeMic"].toString() + "\"");

        // --- Learn from the recorded hits --------------------------------------------
        const auto rate = kit.sampleRate;

        // Room for the start of a hit and a path end to end, so that nothing
        // wraps around: 2.2 s of a snare hit at 44.1 kHz and 5.2 s of a tom's,
        // which rings on, with twice the size above 64 kHz.
        const Fft fft ((size_t) (kind == DrumKind::snare ? 1 : 2) << (rate > 64000.0 ? 18 : 17));
        const auto maxLength = std::min (fft.size - (size_t) (pathSeconds * rate), (size_t) (4.5 * rate));
        const auto perZone = (size_t) juce::jlimit (1, 16, (int) modeled.getProperty ("roundRobins", 4));
        const auto zones = chooseZones (from->zones, 8, perZone, [&] (const HitManifest& hit)
        {
            const auto h = readHit (kit, hit, rate, (size_t) (0.2 * rate));
            return peakOf (h.channels[close]);
        });

        const auto keepGoing = [&] (double done)
        {
            if (! progress (done))
                fail (canceled);
        };

        // Of a kit with very many hits, enough to learn from, spread over each zone.
        constexpr size_t maxHits = 64;
        std::vector<Hit> hits;
        std::vector<std::vector<size_t>> zoneHits;   // each zone's, quietest zone first
        std::vector<std::pair<const HitManifest*, double>> toRead;
        size_t total = 0;

        for (const auto& z : zones)
            total += z.hits.size();

        const auto limit = total <= maxHits ? total : std::max (perZone, maxHits / zones.size());

        for (const auto& z : zones)
        {
            zoneHits.emplace_back();
            const auto count = std::min (limit, z.hits.size());

            for (size_t i = 0; i < count; ++i)
            {
                zoneHits.back().push_back (toRead.size());
                toRead.push_back (z.hits[i * z.hits.size() / count]);
            }
        }

        hits.resize (toRead.size());

        inParallel (hits.size(), [&] (size_t i)
        {
            hits[i] = readHit (kit, *toRead[i].first, rate, maxLength);

            if (const auto gain = toRead[i].second; std::abs (gain - 1.0) > 1.0e-9)
                for (auto& c : hits[i].channels)
                    for (auto& v : c)
                        v *= gain;

            keepGoing (0.0);
        });

        // Of a stereo pair, the side that hears the drum loudest.
        if (closeChannels == 2)
        {
            auto left = 0.0, right = 0.0;

            for (const auto& hit : hits)
            {
                left += peakOf (hit.channels[close]);
                right += peakOf (hit.channels[close + 1]);
            }

            if (right > left)
                ++close;
        }

        const auto drum = learn (hits, close, fft, rate, kind);
        keepGoing (0.25);
        const auto numQuiet = zoneHits.front().size();

        // --- The files each stroke goes in ----------------------------------------------
        struct Part { int first = 0, count = 0; juce::var channelMap; };
        std::vector<Part> parts;

        for (const auto& s : mics)
        {
            const auto& mic = kit.mics[(size_t) s.mic];

            if (parts.empty() || parts.back().count + mic.channels > maxFileChannels)
                parts.push_back ({ parts.empty() ? 0 : parts.back().first + parts.back().count, 0, object() });

            auto& part = parts.back();
            const auto channel = part.count + 1;
            put (part.channelMap, juce::Identifier (mic.id), mic.channels == 2 ? juce::var (juce::Array<juce::var> { channel, channel + 1 }) : juce::var (channel));
            part.count += mic.channels;
        }

        // --- Make the strokes --------------------------------------------------------
        struct Job { juce::String path; size_t source = 0, quiet = 0; double strength = 0.0; juce::int64 seed = 0; juce::String stroke; };
        std::vector<Job> jobs;
        juce::Array<juce::var> made;
        const auto pieceSeed = kind == DrumKind::snare ? 0 : (juce::int64) std::abs (pieceId.hashCode() % 1000) * 100000;

        for (const auto& s : *strokes)
        {
            const auto id = s["id"].toString();
            const auto relative = pieceId + "_" + id;

            if (! dest.getChildFile (relative).createDirectory())
                fail ("can't create " + dest.getChildFile (relative).getFullPathName());

            juce::Array<juce::var> newZones;
            auto number = 0;

            for (size_t z = 0; z < zones.size(); ++z)
            {
                const auto strength = zones.size() > 1 ? (double) z / (double) (zones.size() - 1) : 1.0;
                const auto available = zoneHits[z].size();

                // A zone with a single recorded hit still gets three
                // rimshots: their cracks differ, if not the hit under them.
                const auto count = available == 1 && id != "edge" ? std::min<size_t> (3, perZone) : std::min (available, perZone);
                juce::Array<juce::var> files;

                for (size_t i = 0; i < count; ++i)
                {
                    const auto source = zoneHits[z][i * available / count];   // spread over the zone
                    const auto name = relative + "/" + juce::String (++number) + "-" + id;
                    jobs.push_back ({ name, source, (size_t) (number * 5) % numQuiet, strength,
                                      pieceSeed + (id == "rimshot" ? 10000 : id == "sidestick" ? 20000 : 30000) + number, id });

                    juce::Array<juce::var> hitParts;

                    for (size_t p = 0; p < parts.size(); ++p)
                    {
                        auto part = object();
                        put (part, "file", name + (p == 0 ? juce::String() : "-" + juce::String (p + 1)) + ".flac");
                        put (part, "channelMap", parts[p].channelMap);
                        hitParts.add (part);
                    }

                    files.add (hitParts);
                }

                auto zone = object();
                put (zone, "velocity", juce::Array<juce::var> { zones[z].velocityLow, zones[z].velocityHigh });
                put (zone, "gainDb", rounded (headroomDb + zones[z].gainDb, 100.0));
                put (zone, "velocityRangeDb", rounded (zones[z].velocityRangeDb, 10.0));
                put (zone, "roundRobins", files);
                newZones.add (zone);
            }

            auto art = object();
            put (art, "id", id);
            put (art, "name", s["name"].toString() + " (modeled)");
            put (art, "modeledFrom", fromId);
            put (art, "zones", newZones);
            made.add (art);
        }

        std::atomic<size_t> done { 0 };

        inParallel (jobs.size(), [&] (size_t i)
        {
            const auto& job = jobs[i];
            const auto& source = hits[job.source];
            const auto recorded = source.channels[close].size();
            Humanizer humanizer { juce::Random (job.seed) };   // its own, so the order jobs run in changes nothing
            const auto length = job.stroke == "sidestick" ? (size_t) (0.9 * rate)
                                : kind == DrumKind::snare ? std::min (recorded, (size_t) (1.8 * rate))
                                                          : soundingLength (source.channels[close], rate);

            const auto hit = job.stroke == "rimshot" ? makeRimshot (drum, kind, source, close, job.strength, length, humanizer)
                             : job.stroke == "edge"  ? makeEdge (drum, kind, source, close, length, humanizer)
                                                     : makeSidestick (drum, source, hits[job.quiet], close, job.strength, length, humanizer);

            for (size_t p = 0; p < parts.size(); ++p)
                writeChannels (dest.getChildFile (job.path + (p == 0 ? juce::String() : "-" + juce::String (p + 1)) + ".flac"),
                               hit, parts[p].first, parts[p].count, rate);

            keepGoing (0.25 + 0.75 * (double) ++done / (double) jobs.size());
        });

        auto result = object();
        put (result, "piece", pieceId);
        put (result, "articulations", made);
        return result;
    }

    juce::String licenseText (const juce::var& root)
    {
        const auto license = root["license"]["name"].toString(), url = root["license"]["url"].toString();
        juce::String text;
        text << "Extended articulations for " << root["name"].toString() << "\n\n"
             << "These sounds were not recorded. Lithium Drums made them from the recordings of\n"
             << root["name"].toString() << ", by " << root["author"].toString() << ", whose author didn't record or\n"
             << "endorse them.\n\n"
             << "Source: " << root["sourceUrl"].toString() << "\n";

        if (license.isNotEmpty())
            text << "They are an adaptation of that library, and under its license: " << license
                 << (url.isNotEmpty() ? " (" + url + ")" : juce::String()) << "\n";

        if (const auto credits = root["credits"].toString(); credits.isNotEmpty())
            text << "\n" << credits << "\n";

        return text;
    }

    /** Keeps everyone else from making the same kit's strokes; fails if someone is.
        An InterProcessLock only keeps other processes out (on Linux and macOS,
        this one could take it twice), so there's a list for this one. */
    class KitLock
    {
    public:
        explicit KitLock (const juce::File& kitFolder)
            : name ("LithiumDrumsStrokes_" + juce::String::toHexString (kitFolder.getFullPathName().hashCode64())), others (name)
        {
            const std::scoped_lock l (mutex);

            if (names.contains (name) || ! others.enter (0))
                fail ("another Lithium Drums is making them now");

            names.add (name);
        }

        ~KitLock()
        {
            const std::scoped_lock l (mutex);
            others.exit();
            names.removeString (name);
        }

    private:
        static inline std::mutex mutex;
        static inline juce::StringArray names;   // being made in this process

        const juce::String name;
        juce::InterProcessLock others;

        JUCE_DECLARE_NON_COPYABLE (KitLock)
    };

    void make (const juce::File& kitFolder, const StrokeRecipe& recipe, const std::function<bool (double)>& progress)
    {
        const auto root = juce::JSON::parse (kitFolder.getChildFile ("kit.json"));

        if (! root.isObject() || root["type"].toString() == "preset")
            fail ("there's no kit in " + kitFolder.getFullPathName());

        if (root["id"].toString() != recipe.kitId)
            fail ("these articulations are for " + recipe.kitName);

        KitManifest kit;

        if (const auto r = KitManifest::parse (kitFolder, kit); r.failed())
            fail (r.getErrorMessage());

        // One at a time for each kit: the app and a plugin in a DAW can both be
        // asked for them, and would delete each other's half-made files.
        const KitLock busy (kitFolder);

        // Made beside where they go and moved there when they're all done, so
        // a kit never has half of them.
        const auto dest = modeledStrokesFile (kitFolder).getParentDirectory();
        const auto work = dest.getSiblingFile (dest.getFileName() + ".new");
        const auto discard = [&]
        {
            work.deleteRecursively();
            dest.getParentDirectory().deleteFile();   // only goes if it's empty
        };

        discard();

        if (! work.createDirectory())
            fail ("can't create " + work.getFullPathName());

        try
        {
            juce::Array<juce::var> pieces, notes;
            juce::Array<juce::var> list;

            // A kit that has been cut down by hand gets the strokes of the drums it still has.
            if (const auto* all = recipe.pieces.getArray())
                for (const auto& p : *all)
                    if (kit.findPiece (p["piece"].toString()) >= 0)
                        list.add (p);

            if (list.isEmpty())
                fail ("the kit has none of the drums these articulations are for");

            for (int i = 0; i < list.size(); ++i)
            {
                pieces.add (modelPiece (kit, work, list[i], [&] (double p) { return progress ((i + p) / list.size()); }));

                if (const auto* own = list[i]["notes"].getDynamicObject())
                    for (const auto& n : own->getProperties())
                    {
                        auto entry = object();
                        put (entry, "note", n.name.toString().getIntValue());
                        put (entry, "piece", list[i]["piece"]);
                        put (entry, "articulation", n.value);
                        notes.add (entry);
                    }
            }

            auto strokes = object();
            put (strokes, "formatVersion", 1);
            put (strokes, "kit", recipe.kitId);
            put (strokes, "version", recipe.version);
            put (strokes, "pieces", pieces);

            if (! notes.isEmpty())
                put (strokes, "midiMap", notes);

            if (! work.getChildFile ("LICENSE.txt").replaceWithText (licenseText (root))
                || ! work.getChildFile ("strokes.json").replaceWithText (juce::JSON::toString (strokes) + "\n"))
                fail ("can't write to " + work.getFullPathName());

            // Nothing may have gone missing on the way.
            for (const auto& p : pieces)
                for (const auto& a : *p["articulations"].getArray())
                    for (const auto& z : *a["zones"].getArray())
                        for (const auto& hit : *z["roundRobins"].getArray())
                            for (const auto& part : *hit.getArray())
                                if (work.getChildFile (part["file"].toString()).getSize() <= 0)
                                    fail ("a file went missing: " + part["file"].toString());

            if ((dest.exists() && ! dest.deleteRecursively()) || ! work.moveFileTo (dest))
                fail ("can't replace " + dest.getFullPathName());
        }
        catch (const ModelError&)
        {
            discard();
            throw;
        }
    }
} // namespace

//==============================================================================
StrokeRecipe StrokeRecipe::fromJson (const juce::var& v)
{
    StrokeRecipe r;
    r.kitId = v["kit"].toString();
    r.kitName = v["name"].toString();
    r.packId = v["pack"].toString();
    r.version = (int) v["version"];
    r.diskBytes = (std::int64_t) (int) v["diskMB"] * 1024 * 1024;
    r.pieces = v["pieces"];

    if (const auto* list = r.pieces.getArray())
        for (const auto& p : *list)
            if (const auto* strokes = p["strokes"].getArray())
                for (const auto& s : *strokes)
                    r.strokes.push_back ({ p["piece"].toString(), p["name"].toString(), s["id"].toString(), s["name"].toString(), (bool) p["tom"] });

    return r;
}

juce::String StrokeRecipe::summary() const
{
    // Snares and toms each all together: the Library lists every drum's own.
    juce::StringArray snares, toms, text;

    for (const auto& s : strokes)
        (s.isTom ? toms : snares).addIfNotAlreadyThere (s.name.toLowerCase());

    if (! snares.isEmpty())
        text.add ("snare " + snares.joinIntoString (", "));

    if (! toms.isEmpty())
        text.add ("tom " + toms.joinIntoString (", "));

    return text.joinIntoString ("; ");
}

const std::vector<StrokeRecipe>& strokeRecipes()
{
    static const auto recipes = []
    {
        std::vector<StrokeRecipe> result;

        for (const auto& file : builtInMappings ("modeled-strokes"))
            if (const auto* kits = file["kits"].getArray())
                for (const auto& k : *kits)
                    result.push_back (StrokeRecipe::fromJson (k));

        return result;
    }();

    return recipes;
}

const StrokeRecipe* findStrokeRecipe (const juce::String& kitId)
{
    for (const auto& r : strokeRecipes())
        if (r.kitId == kitId)
            return &r;

    return nullptr;
}

StrokeState strokeState (const juce::File& kitFolder, const StrokeRecipe& recipe)
{
    const auto file = modeledStrokesFile (kitFolder);

    if (kitFolder == juce::File() || ! file.existsAsFile())
        return StrokeState::none;

    return (int) juce::JSON::parse (file)["version"] < recipe.version ? StrokeState::outdated : StrokeState::made;
}

juce::Result makeStrokes (const juce::File& kitFolder, const StrokeRecipe& recipe, const std::function<bool (double)>& progress)
{
    try
    {
        make (kitFolder, recipe, progress ? progress : [] (double) { return true; });
        return juce::Result::ok();
    }
    catch (const ModelError& e)
    {
        return juce::Result::fail (e.message);
    }
}

bool removeStrokes (const juce::File& kitFolder)
{
    const auto folder = modeledStrokesFile (kitFolder).getParentDirectory();
    const auto removed = ! folder.exists() || folder.deleteRecursively();
    folder.getParentDirectory().deleteFile();   // only goes if it's empty
    return removed;
}

} // namespace lithium::importer
