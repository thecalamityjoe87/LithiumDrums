#pragma once

#include <juce_dsp/juce_dsp.h>

#include <array>
#include <atomic>
#include <memory>
#include <mutex>
#include <vector>

namespace lithium
{

/** Stereo convolution with a long impulse response: no latency, and a cost
    per call that follows the number of samples, whatever the block size.

    The IR is convolved in two parts, much as juce::dsp::Convolution's
    non-uniform mode does it:

    - the head, its first 1024 samples, in partitions of the host's block
      size (up to 512), with an FFT on every call, so it has no latency;
    - the tail, everything after, in 512-sample partitions (1024-point FFTs).

    juce::dsp::Convolution's head is 512 samples, so the tail's output for a
    512-sample segment of input is needed as soon as the segment is complete,
    and it does all of the tail's work for a segment in the call that
    completes it: with 32-sample buffers, one call in 16 did nearly
    everything, and that call's spike, not the average load, is what caused
    dropouts.

    Here the head covers twice that, so the tail's output for a segment isn't
    needed until the segment after next. The tail's work for a segment (its
    FFT, its products with all the partitions, and the inverse FFT) is done
    over the following segment, a share in each call in proportion to the
    samples it covers, and all of it is done by the end, even when one call
    covers a boundary or more than a whole segment. The two sides' four
    FFTs are spread over the segment too: at blocks of up to 128 samples, no
    call does more than one of them.

    Threads: an IR is handed over with loadImpulseResponse(), from any thread
    but the audio thread. A thread of the convolution's own resamples it and
    builds the engine that convolves with it; process() picks that up at the
    start of a later call, without waiting, and crossfades to it over 50 ms.
    The engine it replaced goes back to that thread to be freed. prepare()
    builds the engine at once, for the new rate and block size, and is called
    while the audio thread isn't running. process() and reset() are the audio
    thread's: they don't allocate, lock or make system calls. */
class PartitionedConvolution final : private juce::Thread
{
public:
    static constexpr int headSize = 1024;          // the IR samples convolved with no latency
    static constexpr int tailPartitionSize = 512;  // the tail's partitions (its FFTs are twice as long)

    PartitionedConvolution();
    ~PartitionedConvolution() override;

    /** Allocates everything, and builds the engine for the last IR given at
        this rate (until one is, the IR is a unit impulse, as
        juce::dsp::Convolution's is). Not real-time safe. */
    void prepare (double sampleRate, int maxBlockSize);

    /** Forgets the input so far (and finishes a crossfade). Cheap, and safe
        on the audio thread. */
    void reset() noexcept;

    /** Hands over a new IR, at its own sample rate: one channel (used for
        both sides) or two (any more are ignored). It's resampled to the
        processing rate the way juce::dsp::Convolution does it, with the same
        change of gain (by its rate over the processing rate), and is
        otherwise used as it is: not trimmed or normalized. Returns at once;
        not for the audio thread. */
    void loadImpulseResponse (juce::AudioBuffer<float>&& ir, double irSampleRate);

    /** Convolves two channels in place. numSamples may be anything up to
        prepare()'s maxBlockSize. */
    void process (float* left, float* right, int numSamples) noexcept;

    /** Samples of latency: always 0. */
    int getLatency() const noexcept         { return 0; }

    /** True while an engine built for a new IR is waiting for process() to
        pick it up. For the tests. */
    bool isSwapWaiting() const noexcept     { return incoming.load() != nullptr; }

private:
    class Engine;

    struct Source
    {
        juce::AudioBuffer<float> ir;
        double sampleRate = 0.0;                 // 0: the processing rate, whatever it is (the first impulse)
    };

    static std::unique_ptr<Engine> makeEngine (const Source&, double sampleRate, int maxBlockSize);
    void run() override;
    void finishSwap() noexcept;

    // The audio thread's (and prepare()'s, which runs while it doesn't).
    std::unique_ptr<Engine> current, previous;   // previous: the one being faded out
    std::array<std::vector<float>, 2> dry, faded;   // the input, and previous's output
    juce::LinearSmoothedValue<float> fade;       // previous's share, from 1 to 0
    bool fading = false;

    // Passed between the audio thread and this one without waiting: whoever
    // takes a pointer out of a slot (with exchange) owns it.
    std::atomic<Engine*> incoming { nullptr };   // built, for process() to pick up
    std::atomic<Engine*> outgoing { nullptr };   // replaced, for this thread to free
    std::atomic<bool> swapping { false };        // a crossfade is under way

    // Never taken on the audio thread. Guards what the next engine is built from.
    std::mutex lock;
    std::shared_ptr<const Source> source;        // never null
    double sampleRate = 0.0;
    int maxBlockSize = 0;
    juce::uint64 requested = 0, built = 0;       // count IRs and prepares; built == requested when up to date

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PartitionedConvolution)
};

} // namespace lithium
