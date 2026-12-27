#pragma once

#include "SpscQueue.h"

#include <juce_core/juce_core.h>

#include <atomic>
#include <cstdint>
#include <optional>

namespace lithium
{

/** Records what's played on the kit, in beats, with a count-in and a click.

    The message thread start()s and stop()s it through a lock-free queue. The
    audio thread tells it about each hit as it plays, and the hits come back
    through a second queue, ending with one marked `finished`. Neither thread
    ever waits for the other, and the audio thread never allocates.

    A hit is the articulation the kit played and the velocity it played at,
    after the MIDI map, the hi-hat pedal and the velocity curves, so a take
    doesn't depend on which e-kit or map it was played with.

    With the host playing, a take starts at the host's next bar line and runs
    at its tempo. Otherwise it runs on its own clock, after a count-in or
    from the first hit. */
class GrooveRecorder
{
public:
    enum class State : int
    {
        idle,
        countIn,     // the bars before the take, or up to the host's next bar line
        waiting,     // for the first hit
        recording
    };

    struct Settings
    {
        int takeId = 0;                 // given back with every hit
        double bpm = 120.0;             // the take's own clock; unused while locked to the host
        int countInBars = 1;            // 0 = start at the first hit
        bool followHost = true;         // lock to the host if it's playing
        std::uint64_t kitSerial = 0;    // the kit being played; another one ends the take
    };

    struct Hit
    {
        int takeId = 0;
        double beat = 0.0;              // from the start of the take, never below 0
        std::int16_t articulation = -1;
        std::uint8_t velocity = 0;
        bool finished = false;          // the take is over (and this isn't a hit)
    };

    /** How far ahead of the first bar line a hit still counts as its downbeat, in beats. */
    static constexpr double earlyStartBeats = 0.25;

    //==============================================================================
    // Message thread. Both return false if the queue was full (nothing has run lately).

    bool start (const Settings&) noexcept;
    bool stop() noexcept;
    bool pop (Hit& hit) noexcept                          { return hits.pop (hit); }

    std::atomic<bool> click { true };                     // through the take; the count-in always clicks

    struct Feedback
    {
        std::atomic<State> state { State::idle };
        std::atomic<double> position { 0.0 };             // beats into the take; below 0 in the count-in
        std::atomic<double> bpm { 120.0 };
        std::atomic<int> numerator { 4 }, denominator { 4 };
        std::atomic<bool> hostSynced { false };
    };

    const Feedback& getFeedback() const noexcept          { return feedback; }

    //==============================================================================
    // Audio thread.

    /** Where the host is, as far as it says. */
    struct Transport
    {
        std::optional<double> bpm, ppq, barStart;
        int numerator = 0, denominator = 0;               // 0 = it doesn't say
        bool playing = false;
    };

    void prepare (double sampleRate) noexcept;

    /** Call around each block: beginBlock(), then hit() for every hit, in
        order, then endBlock(), which mixes the click into the output. */
    void beginBlock (std::uint64_t kitSerial, const Transport&, int numSamples) noexcept;
    void hit (int sampleOffset, int articulation, int velocity) noexcept;
    void endBlock (float* left, float* right) noexcept;

private:
    struct Command
    {
        bool isStart = false;
        Settings settings;
    };

    void begin (const Settings&, const Transport&) noexcept;
    void finish() noexcept;

    // Audio thread.
    Settings current;
    State state = State::idle;
    double sampleRate = 44100.0;
    double position = 0.0, beatsPerSample = 0.0, bpm = 120.0;
    int numerator = 4, denominator = 4, blockSize = 0;
    bool synced = false, unsentFinish = false;

    // The click: a short decaying sine.
    double clickPhase = 0.0, clickStep = 0.0;
    float clickLevel = 0.0f, clickDecay = 0.99f;

    SpscQueue<Command, 8> commands;
    SpscQueue<Hit, 4096> hits;            // read a few times a second at least
    Feedback feedback;

    static_assert (std::atomic<double>::is_always_lock_free, "the audio thread can't wait on a lock");

    JUCE_DECLARE_NON_COPYABLE (GrooveRecorder)

public:
    GrooveRecorder() = default;
};

} // namespace lithium
