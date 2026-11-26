#include "PartitionedConvolution.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <vector>

namespace lithium
{

namespace
{
    constexpr int numChannels = 2;

    /** sum += x * h, bin by bin, for spectra stored as Spectra stores them. */
    void multiplyAdd (const float* __restrict xr, const float* __restrict xi,
                      const float* __restrict hr, const float* __restrict hi,
                      float* __restrict sumRe, float* __restrict sumIm, int bins) noexcept
    {
        for (int b = 0; b < bins; ++b)
        {
            sumRe[b] += xr[b] * hr[b] - xi[b] * hi[b];
            sumIm[b] += xr[b] * hi[b] + xi[b] * hr[b];
        }
    }

    /** Spectra of real signals 2 * partition samples long: bins 0..partition,
        each spectrum its real parts, then its imaginary parts. Split like
        this, multiplying two of them is a plain loop the compiler vectorizes. */
    class Spectra
    {
    public:
        Spectra() = default;

        Spectra (int count, int partition)
            : bins (partition + 1), stride ((bins + 3) & ~3), data ((size_t) count * 2 * (size_t) stride, 0.0f)
        {
        }

        float* re (int i) noexcept                  { return data.data() + (size_t) i * 2 * (size_t) stride; }
        float* im (int i) noexcept                  { return re (i) + stride; }
        void clear() noexcept                       { std::fill (data.begin(), data.end(), 0.0f); }

        int bins = 0;

    private:
        int stride = 0;
        std::vector<float> data;
    };

    /** A real FFT of 2 * partition points, to and from Spectra's layout. Its
        inverse includes the 1 / size, so forward then inverse gives the
        signal back.

        juce::dsp::FFT's real transform, in JUCE's own FFT engine (the one
        used on Linux, and on Windows without Intel's libraries), is a complex
        FFT of the full size with the imaginary parts zero. This is
        the usual trick that does it in half the time: the even samples go in
        as the real parts and the odd ones as the imaginary parts of a complex
        FFT of half the size, and the two spectra are untangled after (and,
        for the inverse, tangled before). The complex arithmetic is written
        out, as std::complex's multiply is slow without -ffast-math. */
    class Fft
    {
    public:
        explicit Fft (int partition)
            : half (partition), fft (juce::roundToInt (std::log2 (half))),
              packed ((size_t) half), transformed ((size_t) half), time ((size_t) (2 * half)),
              twiddleRe ((size_t) half), twiddleIm ((size_t) half)
        {
            for (int k = 0; k < half; ++k)
            {
                const auto angle = -std::numbers::pi * k / half;
                twiddleRe[(size_t) k] = (float) std::cos (angle);
                twiddleIm[(size_t) k] = (float) std::sin (angle);
            }
        }

        void forward (const float* signal, float* re, float* im) noexcept
        {
            for (int n = 0; n < half; ++n)
                packed[(size_t) n] = { signal[2 * n], signal[2 * n + 1] };

            fft.perform (packed.data(), transformed.data(), false);

            // The even samples' spectrum is the conjugate-symmetric part of
            // the result, the odd samples' the rest (over i); the odd ones are
            // a sample later, so theirs is turned by the twiddle.
            const auto* z = transformed.data();
            re[0] = z[0].real() + z[0].imag();
            im[0] = 0.0f;
            re[half] = z[0].real() - z[0].imag();
            im[half] = 0.0f;

            for (int k = 1; k < half; ++k)
            {
                const auto ar = z[k].real(), ai = z[k].imag();
                const auto br = z[half - k].real(), bi = -z[half - k].imag();
                const auto evenRe = 0.5f * (ar + br), evenIm = 0.5f * (ai + bi);
                const auto oddRe = 0.5f * (ai - bi), oddIm = -0.5f * (ar - br);
                const auto wr = twiddleRe[(size_t) k], wi = twiddleIm[(size_t) k];
                re[k] = evenRe + wr * oddRe - wi * oddIm;
                im[k] = evenIm + wr * oddIm + wi * oddRe;
            }
        }

        /** Returns the 2 * partition samples, in a buffer of the Fft's own. */
        const float* inverse (const float* re, const float* im) noexcept
        {
            for (int k = 0; k < half; ++k)
            {
                // DC and Nyquist are real: their imaginary parts are left out.
                const auto ar = re[k], ai = k == 0 ? 0.0f : im[k];
                const auto br = re[half - k], bi = k == 0 ? 0.0f : -im[half - k];
                const auto evenRe = 0.5f * (ar + br), evenIm = 0.5f * (ai + bi);
                const auto diffRe = 0.5f * (ar - br), diffIm = 0.5f * (ai - bi);
                const auto wr = twiddleRe[(size_t) k], wi = twiddleIm[(size_t) k];
                const auto oddRe = diffRe * wr + diffIm * wi, oddIm = diffIm * wr - diffRe * wi;
                packed[(size_t) k] = { evenRe - oddIm, evenIm + oddRe };
            }

            fft.perform (packed.data(), transformed.data(), true);   // this includes 1 / half

            for (int n = 0; n < half; ++n)
            {
                time[(size_t) (2 * n)] = transformed[(size_t) n].real();
                time[(size_t) (2 * n + 1)] = transformed[(size_t) n].imag();
            }

            return time.data();
        }

    private:
        int half;
        juce::dsp::FFT fft;
        std::vector<juce::dsp::Complex<float>> packed, transformed;
        std::vector<float> time, twiddleRe, twiddleIm;
    };
}

/** The convolution with one IR, at one rate: the IR's spectra, and the state
    of the input so far. Built off the audio thread; process() and reset()
    don't allocate.

    Both parts are uniformly partitioned overlap-save convolutions: each FFT
    is of a frame of two segments of input, and the second half of the
    inverse FFT is the output for the second segment. A history of the
    segments' spectra (a ring, newest first) is multiplied by the IR's
    partitions' spectra, older segments by later partitions. The history
    doesn't have to be cleared by reset(): count says how many segments in it
    have come in since. */
class PartitionedConvolution::Engine
{
public:
    Engine (const juce::AudioBuffer<float>& ir, int maxBlockSize)
        : headBlock (juce::jlimit (32, 512, juce::nextPowerOfTwo (maxBlockSize))),
          irChannels (juce::jlimit (1, numChannels, ir.getNumChannels())),
          headPartitions ((std::min (ir.getNumSamples(), headSize) + headBlock - 1) / headBlock),
          tailPartitions ((std::max (0, ir.getNumSamples() - headSize) + tailPartitionSize - 1) / tailPartitionSize),
          headFft (headBlock), tailFft (tailPartitionSize),
          headIr (irChannels * headPartitions, headBlock), tailIr (irChannels * tailPartitions, tailPartitionSize),
          headSum (1, headBlock)
    {
        const auto length = ir.getNumSamples();
        std::vector<float> frame ((size_t) (2 * std::max (headBlock, tailPartitionSize)));

        // Each partition, zero-padded to a frame, in the frequency domain.
        auto transform = [&] (Fft& fft, Spectra& into, int index, int channel, int start, int end)
        {
            std::fill (frame.begin(), frame.end(), 0.0f);
            std::copy (ir.getReadPointer (channel, start), ir.getReadPointer (channel, start) + (end - start), frame.begin());
            fft.forward (frame.data(), into.re (index), into.im (index));
        };

        for (int ch = 0; ch < irChannels; ++ch)
        {
            for (int p = 0; p < headPartitions; ++p)
                transform (headFft, headIr, ch * headPartitions + p, ch, p * headBlock,
                           std::min ((p + 1) * headBlock, std::min (length, headSize)));

            for (int p = 0; p < tailPartitions; ++p)
                transform (tailFft, tailIr, ch * tailPartitions + p, ch, headSize + p * tailPartitionSize,
                           std::min (headSize + (p + 1) * tailPartitionSize, length));
        }

        for (auto& h : heads)
        {
            h.frame.resize ((size_t) (2 * headBlock));
            h.history = Spectra (headPartitions, headBlock);
            h.older = Spectra (1, headBlock);
        }

        if (tailPartitions > 0)
        {
            for (auto& t : tails)
            {
                t.input.resize ((size_t) tailPartitionSize);
                t.frame.resize ((size_t) (2 * tailPartitionSize));
                t.history = Spectra (tailPartitions, tailPartitionSize);
                t.sum = Spectra (1, tailPartitionSize);
                t.output.resize ((size_t) tailPartitionSize);
                t.next.resize ((size_t) tailPartitionSize);
            }
        }

        reset();
    }

    void reset() noexcept
    {
        for (auto& h : heads)
        {
            std::fill (h.frame.begin(), h.frame.end(), 0.0f);
            h.filled = h.count = 0;
        }

        for (auto& t : tails)
        {
            for (auto* v : { &t.input, &t.frame, &t.output, &t.next })
                std::fill (v->begin(), v->end(), 0.0f);

            t.sum.clear();
            t.count = t.multiplied = 0;
        }

        tailFilled = tailStage = 0;
    }

    /** Replaces out with in convolved. They mustn't be the same buffers. */
    void process (const float* const* in, float* const* out, int numSamples) noexcept
    {
        for (int ch = 0; ch < numChannels; ++ch)
            processHead (heads[(size_t) ch], std::min (ch, irChannels - 1), in[ch], out[ch], numSamples);

        if (tailPartitions > 0)
            processTail (in, out, numSamples);
    }

private:
    struct Head
    {
        std::vector<float> frame;    // the last segment, then the current one (zeros past filled)
        Spectra history;             // the current segment's spectrum is at slot, the one before at slot + 1, ...
        Spectra older;               // the older segments' products, for the current segment
        int filled = 0, slot = 0, count = 0;
    };

    struct Tail
    {
        std::vector<float> input;    // the segment coming in
        std::vector<float> frame;    // the two before it: the job's
        Spectra history;             // the job's segment's spectrum at slot, the one before at slot + 1, ...
        Spectra sum;                 // the job's products so far
        std::vector<float> output;   // the tail's output over the segment coming in
        std::vector<float> next;     // and over the next one: the job's result
        int slot = 0, count = 0, multiplied = 0;
    };

    /** The head: an FFT of the frame so far on every call, so the output
        for each sample is there as soon as it comes in. */
    void processHead (Head& s, int irChannel, const float* in, float* out, int numSamples) noexcept
    {
        const auto partitions = headPartitions;
        const auto ir = irChannel * partitions;
        const auto bins = headSum.bins;

        for (int done = 0; done < numSamples;)
        {
            const auto n = std::min (numSamples - done, headBlock - s.filled);
            std::copy (in + done, in + done + n, s.frame.begin() + headBlock + s.filled);

            // The current segment's spectrum so far. It replaces the oldest
            // one in the history, which the products never get to.
            auto* xr = s.history.re (s.slot);
            auto* xi = s.history.im (s.slot);
            headFft.forward (s.frame.data(), xr, xi);

            // On a new segment, the products of the older ones with the later partitions.
            if (s.filled == 0)
            {
                s.older.clear();

                for (int k = 1; k < partitions && k <= s.count; ++k)
                {
                    const auto slot = (s.slot + k) % partitions;
                    multiplyAdd (s.history.re (slot), s.history.im (slot), headIr.re (ir + k), headIr.im (ir + k),
                                 s.older.re (0), s.older.im (0), bins);
                }
            }

            std::copy (s.older.re (0), s.older.re (0) + bins, headSum.re (0));
            std::copy (s.older.im (0), s.older.im (0) + bins, headSum.im (0));
            multiplyAdd (xr, xi, headIr.re (ir), headIr.im (ir), headSum.re (0), headSum.im (0), bins);

            const auto* y = headFft.inverse (headSum.re (0), headSum.im (0));
            std::copy (y + headBlock + s.filled, y + headBlock + s.filled + n, out + done);

            s.filled += n;
            done += n;

            if (s.filled == headBlock)
            {
                std::copy (s.frame.begin() + headBlock, s.frame.end(), s.frame.begin());
                std::fill (s.frame.begin() + headBlock, s.frame.end(), 0.0f);
                s.filled = 0;
                s.count = std::min (s.count + 1, partitions);
                s.slot = (s.slot + partitions - 1) % partitions;
            }
        }
    }

    /** The tail: while a segment comes in, the job for the one before it,
        whose output is played over the segment after. The left side's job
        is done over the first half of the segment: its FFT at the start,
        its products in proportion to the samples, its inverse FFT at the
        half. The right side's over the second half, with its FFT a quarter
        of the way in, so the four FFTs fall in different calls. */
    void processTail (const float* const* in, float* const* out, int numSamples) noexcept
    {
        constexpr auto size = tailPartitionSize, half = size / 2, quarter = size / 4;

        for (int done = 0; done < numSamples;)
        {
            const auto n = std::min (numSamples - done, size - tailFilled);
            const auto end = tailFilled + n;

            if (tailStage == 0)                          { transformIn (0);  tailStage = 1; }
            multiplyUpTo (0, std::min (end, half));
            if (tailStage == 1 && end > quarter)        { transformIn (1);  tailStage = 2; }
            if (tailStage == 2 && end >= half)          { transformOut (0); tailStage = 3; }
            multiplyUpTo (1, std::max (0, end - half));
            if (tailStage == 3 && end == size)          { transformOut (1); tailStage = 4; }

            for (int ch = 0; ch < numChannels; ++ch)
            {
                auto& t = tails[(size_t) ch];
                std::copy (in[ch] + done, in[ch] + done + n, t.input.begin() + tailFilled);
                juce::FloatVectorOperations::add (out[ch] + done, t.output.data() + tailFilled, n);
            }

            tailFilled = end;
            done += n;

            // The segment's complete: it's the next job's, and the job just
            // done is what's played next.
            if (tailFilled == size)
            {
                for (auto& t : tails)
                {
                    std::copy (t.frame.begin() + size, t.frame.end(), t.frame.begin());
                    std::copy (t.input.begin(), t.input.end(), t.frame.begin() + size);
                    std::swap (t.output, t.next);
                    t.multiplied = 0;
                }

                tailFilled = tailStage = 0;
            }
        }
    }

    /** The job's segment's spectrum, into the history. */
    void transformIn (int ch) noexcept
    {
        auto& t = tails[(size_t) ch];
        tailFft.forward (t.frame.data(), t.history.re (t.slot), t.history.im (t.slot));
        t.count = std::min (t.count + 1, tailPartitions);
    }

    /** The job's products, as many as are due position samples into the
        side's half of the segment: all of them by the end of it. */
    void multiplyUpTo (int ch, int position) noexcept
    {
        auto& t = tails[(size_t) ch];
        const auto partitions = tailPartitions;
        const auto ir = std::min (ch, irChannels - 1) * partitions;
        const auto due = (position * partitions + tailPartitionSize / 2 - 1) / (tailPartitionSize / 2);

        for (; t.multiplied < due; ++t.multiplied)
        {
            if (const auto k = t.multiplied; k < t.count)
            {
                const auto slot = (t.slot + k) % partitions;
                multiplyAdd (t.history.re (slot), t.history.im (slot), tailIr.re (ir + k), tailIr.im (ir + k),
                             t.sum.re (0), t.sum.im (0), t.sum.bins);
            }
        }
    }

    /** The job's output, by the inverse FFT of its products. */
    void transformOut (int ch) noexcept
    {
        auto& t = tails[(size_t) ch];
        const auto* y = tailFft.inverse (t.sum.re (0), t.sum.im (0));
        std::copy (y + tailPartitionSize, y + 2 * tailPartitionSize, t.next.begin());
        t.sum.clear();
        t.slot = (t.slot + tailPartitions - 1) % tailPartitions;
    }

    const int headBlock, irChannels, headPartitions, tailPartitions;
    Fft headFft, tailFft;
    Spectra headIr, tailIr, headSum;
    std::array<Head, numChannels> heads;
    std::array<Tail, numChannels> tails;
    int tailFilled = 0, tailStage = 0;   // samples of the segment coming in, and the transforms done for the job

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Engine)
};

//==============================================================================
PartitionedConvolution::PartitionedConvolution() : juce::Thread ("Lithium convolution builder")
{
    // Until an IR is given, a unit impulse, as juce::dsp::Convolution has.
    auto impulse = std::make_shared<Source>();
    impulse->ir.setSize (1, 1);
    impulse->ir.setSample (0, 0, 1.0f);
    source = std::move (impulse);
}

PartitionedConvolution::~PartitionedConvolution()
{
    stopThread (4000);
    delete incoming.exchange (nullptr);
    delete outgoing.exchange (nullptr);
}

std::unique_ptr<PartitionedConvolution::Engine> PartitionedConvolution::makeEngine (const Source& s, double rate, int block)
{
    // Resampled as juce::dsp::Convolution does it, with the same gain.
    auto ir = s.ir;

    if (s.sampleRate <= 0.0)
        return std::make_unique<Engine> (ir, block);

    if (! juce::approximatelyEqual (s.sampleRate, rate))
    {
        const auto ratio = s.sampleRate / rate;
        const auto length = juce::roundToInt (std::max (1.0, ir.getNumSamples() / ratio));
        juce::AudioBuffer<float> resampled (ir.getNumChannels(), length);

        {
            juce::MemoryAudioSource memory (ir, false);
            juce::ResamplingAudioSource resampler (&memory, false, ir.getNumChannels());
            resampler.setResamplingRatio (ratio);
            resampler.prepareToPlay (length, s.sampleRate);
            resampler.getNextAudioBlock ({ &resampled, 0, length });
        }

        ir = std::move (resampled);
    }

    ir.applyGain ((float) (s.sampleRate / rate));
    return std::make_unique<Engine> (ir, block);
}

void PartitionedConvolution::prepare (double newSampleRate, int newMaxBlockSize)
{
    std::scoped_lock l (lock);
    sampleRate = newSampleRate;
    maxBlockSize = std::max (1, newMaxBlockSize);
    built = ++requested;   // anything the thread is building now is for the old settings

    delete incoming.exchange (nullptr);
    delete outgoing.exchange (nullptr);
    previous.reset();
    fading = false;
    swapping = false;
    current = makeEngine (*source, sampleRate, maxBlockSize);

    for (auto* buffers : { &dry, &faded })
        for (auto& b : *buffers)
            b.assign ((size_t) maxBlockSize, 0.0f);

    fade.reset (sampleRate, 0.05);
}

void PartitionedConvolution::reset() noexcept
{
    if (fading)
    {
        fade.setCurrentAndTargetValue (0.0f);
        finishSwap();
    }

    if (current != nullptr)
        current->reset();
}

void PartitionedConvolution::loadImpulseResponse (juce::AudioBuffer<float>&& ir, double irSampleRate)
{
    // Like juce::dsp::Convolution's Stereo::yes: the first two channels. An empty IR is a unit impulse.
    if (ir.getNumChannels() > numChannels)
        ir.setSize (numChannels, ir.getNumSamples(), true);

    if (ir.getNumChannels() == 0 || ir.getNumSamples() == 0)
    {
        ir.setSize (1, 1);
        ir.setSample (0, 0, 1.0f);
    }

    auto s = std::make_shared<Source>();
    s->ir = std::move (ir);
    s->sampleRate = irSampleRate;

    {
        std::scoped_lock l (lock);
        source = std::move (s);
        ++requested;

        if (! isThreadRunning())
            startThread();
    }

    notify();
}

void PartitionedConvolution::process (float* left, float* right, int numSamples) noexcept
{
    jassert (numSamples <= (int) dry[0].size());

    // A new engine: crossfade to it, once the last one replaced has been
    // taken away (so there's room to hand this one's predecessor back).
    if (! fading && incoming.load() != nullptr && outgoing.load() == nullptr)
    {
        swapping = true;
        previous = std::move (current);
        current.reset (incoming.exchange (nullptr));
        fade.setCurrentAndTargetValue (1.0f);
        fade.setTargetValue (0.0f);
        fading = true;
    }

    std::copy (left, left + numSamples, dry[0].begin());
    std::copy (right, right + numSamples, dry[1].begin());
    const float* in[] { dry[0].data(), dry[1].data() };
    float* out[] { left, right };

    if (current != nullptr)
    {
        current->process (in, out, numSamples);
    }
    else
    {
        std::fill (left, left + numSamples, 0.0f);
        std::fill (right, right + numSamples, 0.0f);
    }

    if (fading)
    {
        float* old[] { faded[0].data(), faded[1].data() };

        if (previous != nullptr)
        {
            previous->process (in, old, numSamples);
        }
        else
        {
            std::fill (old[0], old[0] + numSamples, 0.0f);
            std::fill (old[1], old[1] + numSamples, 0.0f);
        }

        for (int i = 0; i < numSamples; ++i)
        {
            const auto share = fade.getNextValue();
            left[i] += share * (old[0][i] - left[i]);
            right[i] += share * (old[1][i] - right[i]);
        }

        if (! fade.isSmoothing())
            finishSwap();
    }
}

void PartitionedConvolution::finishSwap() noexcept
{
    outgoing = previous.release();   // null if there wasn't one, which is fine
    fading = false;
    swapping = false;
}

void PartitionedConvolution::run()
{
    while (! threadShouldExit())
    {
        delete outgoing.exchange (nullptr);

        std::shared_ptr<const Source> s;
        double rate = 0.0;
        int block = 0;
        juce::uint64 request = 0;

        {
            std::scoped_lock l (lock);

            if (built != requested && maxBlockSize > 0)
            {
                s = source;
                rate = sampleRate;
                block = maxBlockSize;
                request = requested;
            }
        }

        if (s != nullptr)
        {
            auto engine = makeEngine (*s, rate, block);
            std::scoped_lock l (lock);

            // Unless a newer IR, or a prepare(), came in meanwhile: then
            // round again. An engine built earlier but never picked up isn't
            // wanted now.
            if (request == requested)
            {
                built = request;
                delete incoming.exchange (engine.release());
            }

            continue;
        }

        // Look in now and then while an engine is on its way in or out.
        const auto busy = incoming.load() != nullptr || swapping.load() || outgoing.load() != nullptr;
        wait (busy ? 50.0 : -1.0);
    }
}

} // namespace lithium
