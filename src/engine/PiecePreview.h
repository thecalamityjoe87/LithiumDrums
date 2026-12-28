#pragma once

#include "KitManifest.h"
#include "SpscQueue.h"

#include <juce_audio_formats/juce_audio_formats.h>

#include <atomic>
#include <memory>
#include <mutex>
#include <optional>

namespace lithium
{

/** Plays one hit of any installed kit's piece without loading the kit or
    swapping the piece in, for choosing pieces by ear in the model picker
    and the piece browser.

    The hit is mixed to stereo the way its own kit sets it up (every mic at
    the kit's level and pan), so it's the piece as recorded: none of the
    loaded kit's settings or effects are on it.

    Threads: play() is called on the message thread. This object's own thread
    reads the kit.json and the audio files, and deletes sounds that are done.
    process() is the audio thread's; it takes finished sounds and gives them
    back through lock-free queues, and never allocates. */
class PiecePreview final : private juce::Thread
{
public:
    PiecePreview();
    ~PiecePreview() override;

    /** The rate to make sounds at. Any thread but the audio thread's processing. */
    void prepare (double newSampleRate) noexcept            { sampleRate = newSampleRate; }

    /** Plays a hit as soon as it's read. A newer call replaces one that's
        still being read, and fades out one that's playing. Without an
        articulation, it's the piece's first, as a click on a drum plays. */
    void play (const juce::File& kitFolder, const juce::String& pieceId, const juce::String& articulationId = {},
               int hitVelocity = velocity);

    /** Adds what's playing to the output. Audio thread. */
    void process (float* left, float* right, int numSamples, float gain) noexcept;

    /** Reads and mixes one hit. roundRobin picks among the recordings of the
        velocity (any number: it wraps around). */
    static juce::Result render (const KitManifest&, const juce::String& pieceId, int velocity, int roundRobin,
                                double sampleRate, juce::AudioBuffer<float>& result, const juce::String& articulationId = {});

    static constexpr int velocity = 90;             // an ordinary hit, as from the play buttons
    static constexpr double maxSeconds = 6.0;       // a cymbal is faded out by then

private:
    struct Request
    {
        juce::File folder;
        juce::String pieceId, articulationId;
        int hitVelocity = velocity;
    };

    struct Sound
    {
        juce::AudioBuffer<float> audio;
        int position = 0;
        int fadeLeft = -1;                          // samples until it's gone, once it's being replaced
    };

    void run() override;
    void deleteRetired();
    bool mix (Sound&, float* left, float* right, int numSamples, float gain) const noexcept;

    std::mutex mutex;                               // guards request; never taken by the audio thread
    std::optional<Request> request;
    std::atomic<double> sampleRate { 44100.0 };

    // This thread's: the last kit read, as the next piece is often from the same one.
    juce::File kitFolder;
    juce::Time kitTime;
    std::unique_ptr<KitManifest> kit;
    int numPlayed = 0;

    // Raw pointers, as they pass through the queues: each sound has one owner
    // at a time (a queue, or the audio thread's two below), and is deleted by
    // this thread, or by the destructor.
    SpscQueue<Sound*, 4> incoming;
    SpscQueue<Sound*, 16> retired;                  // room for more than can ever be in flight
    Sound* current = nullptr;
    Sound* fading = nullptr;
};

} // namespace lithium
