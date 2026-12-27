#pragma once

#include "ChannelChain.h"

#include <juce_dsp/juce_dsp.h>

#include <array>
#include <vector>

namespace lithium
{

/** The parallel "crush" compressor: the bus slammed hard, blended in under it. */
struct CrushSettings
{
    bool enabled = false;
    float driveDb = 12.0f;       // how far over the threshold the bus is pushed
    float blend = 0.3f;          // 0..1: how much of the crushed bus is mixed in
    float attackMs = 3.0f;
    float releaseMs = 80.0f;
};

/** What the tape stage's curve is modeled on. */
enum class TapeStyle
{
    tape,        // a soft curve a little off center: some even harmonics
    console,     // softer still and centered: odd harmonics only
    tube,        // well off center: one side rounds long before the other
    fourTrack,   // a small tape machine pushed hard, with its narrow range
    digital      // flat-topped clipping
};

/** Saturation, tape-style by default. */
struct TapeSettings
{
    bool enabled = false;
    float driveDb = 6.0f;
    float tone = 0.0f;           // -1 (dark) .. 1 (bright)
    float outputDb = 0.0f;
    TapeStyle style = TapeStyle::tape;

    // Focus: only what's between these is saturated, and the rest passes as
    // it is. At their ends they're off, and the whole mix is saturated.
    float focusLowHz = focusLowOff;
    float focusHighHz = focusHighOff;

    static constexpr float focusLowOff = 20.0f, focusHighOff = 20000.0f;
    bool isFocused() const noexcept    { return focusLowHz > focusLowOff + 0.5f || focusHighHz < focusHighOff - 50.0f; }
};

/** Heat (low-end weight and grit) and Air (top-end shine). */
struct HeatAirSettings
{
    bool enabled = false;
    float heat = 0.3f;           // 0..1
    float air = 0.3f;            // 0..1
};

/** The brickwall limiter at the end of the chain. */
struct LimiterSettings
{
    bool enabled = false;
    float ceilingDb = -0.3f;
    float releaseMs = 60.0f;
    bool lookahead = false;
};

/** Everything the master chain does, in its fixed order. The defaults are
    the parameters' defaults: every stage off. */
struct MasterSettings
{
    EqSettings eq { .enabled = false };
    CompSettings glue { .enabled = false, .thresholdDb = -12.0f, .ratio = 2.0f, .attackMs = 10.0f, .releaseMs = 200.0f };
    CrushSettings crush;
    TapeSettings tape;
    TransientSettings transient;
    HeatAirSettings heatAir;
    LimiterSettings limiter;
};

/** Tape-style saturation, run at four times the sample rate.

    Clipping makes harmonics above the original frequencies; at 48 kHz those
    above 24 kHz would fold back down as inharmonic aliasing. So the signal is
    upsampled four times (juce::dsp::Oversampling, with polyphase IIR
    half-band filters), clipped there, filtered back down and decimated, and
    the aliases are left above the audio band to be filtered out.

    The curve is the channel saturator's, shifted off centre so it rounds one
    side of the wave a little more than the other, which adds the even
    harmonics tape is known for. Tone tilts the result darker or brighter
    around 1 kHz. Switching it on or off crossfades. Audio thread, except prepare().

    The other styles swap the curve. With a focus, the band is saturated and
    only what the curve added or took away goes back into the mix; the
    difference is taken at the high rate, so the filters' phase shift never
    comes between the two.

    The IIR filters shift the phase slightly (well under a millisecond, more
    in the highs). That isn't a fixed delay a host could compensate, so it
    isn't reported as latency. */
class TapeSaturator
{
public:
    void prepare (double sampleRate, int maxBlockSize);
    void reset() noexcept;
    void process (float* const* channels, int numSamples, const TapeSettings&) noexcept;

    /** A style's curve: through zero, and leaving quiet signals at their level. */
    static float curve (TapeStyle, float x) noexcept;

private:
    juce::dsp::Oversampling<float> oversampling { 2, 2, juce::dsp::Oversampling<float>::filterHalfBandPolyphaseIIR, true, false };
    juce::AudioBuffer<float> dry;
    double sampleRate = 44100.0;
    juce::SmoothedValue<float> wet, drive, output;
    template <typename Curve> void saturate (juce::dsp::AudioBlock<float>&, float focusStart, float focusEnd, Curve&&) noexcept;

    TapeStyle style = TapeStyle::tape;                     // the one playing: a new one waits until the old has faded out
    juce::SmoothedValue<float> focus;                      // 1 while only the focus band is saturated
    std::array<std::array<dsp::SvfState, 2>, 4> bands {};  // [focus low, focus high, narrow low, narrow high][channel]
    std::array<dsp::SvfCoefficients, 4> bandCoefficients;
    float lastFocusLow = -1.0f, lastFocusHigh = -1.0f;
    std::array<std::array<dsp::SvfState, 2>, 3> tone {};   // [low shelf, high shelf, DC blocker][channel]
    std::array<dsp::SvfCoefficients, 3> toneCoefficients;
    float lastTone = 100.0f;
};

/** Two finishing controls, each adding something to the mix rather than
    filtering all of it, so at zero the mix passes untouched.

    Heat adds the lows again through the tape's off-center curve. Quiet lows
    come up by as much as 4.6 dB; loud ones are rounded off instead, which
    adds the harmonics that make a kick heard on small speakers. Only what's
    under 180 Hz goes through the curve, so its harmonics fade out far below
    the top of the audio band and it needs no oversampling.

    Air adds the highs again, by up to 6 dB above 10 kHz with a gentle slope.
    A follower on those highs holds the boost back while they're loud, so
    cymbal crashes don't turn harsh. Both sides share it, so the image
    doesn't shift. Audio thread, except prepare(). */
class HeatAir
{
public:
    void prepare (double sampleRate);
    void reset() noexcept;
    void process (float* const* channels, int numSamples, const HeatAirSettings&) noexcept;

private:
    juce::SmoothedValue<float> heat, air;
    std::array<dsp::SvfState, 2> lowBand, dcBlock;       // per channel
    dsp::SvfCoefficients lowBandCoefficients, dcBlockCoefficients;
    std::array<float, 2> airState {};                    // a one-pole low-pass each; the highs are what it leaves
    float airCoefficient = 0.0f, airAttack = 0.0f, airRelease = 0.0f, airLevel = 0.0f;
};

/** A brickwall limiter: nothing leaves above the ceiling.

    Without lookahead, the gain drops the instant a peak would cross the
    ceiling, which can be heard as a little distortion on the hardest hits.
    With lookahead, the audio is delayed by lookaheadMs while the gain looks
    at what's coming: it takes the lowest gain needed anywhere in that
    window, and slides down to it over the window (a moving average), so it
    arrives exactly as the peak does, without distortion. The delay is
    reported to the host as latency (see LithiumDrumsProcessor).

    Release smooths the gain back up afterwards. Audio thread, except prepare(). */
class Limiter
{
public:
    static constexpr double lookaheadMs = 2.0;

    void prepare (double sampleRate);
    void reset() noexcept;
    void process (float* const* channels, int numSamples, const LimiterSettings&) noexcept;

    /** The latency it adds with lookahead on, in samples. */
    int getLookaheadSamples() const noexcept    { return lookahead; }

    float takeMaxGainReductionDb() noexcept     { return std::exchange (maxReductionDb, 0.0f); }

private:
    double sampleRate = 44100.0;
    int lookahead = 0;

    // The delay line for the audio, and the windows for the gain: a sliding
    // minimum (as a monotonic queue of sample indices, kept in a ring) and a
    // moving average (a ring and its running sum).
    std::array<std::vector<float>, 2> delay;
    std::vector<float> minValues, averageRing;
    std::vector<std::int64_t> minIndices;
    int minHead = 0, minTail = 0, averagePosition = 0, delayPosition = 0;
    double averageSum = 0.0;
    std::int64_t sampleIndex = 0;
    bool usedLookahead = false;

    float envelope = 1.0f;
    juce::SmoothedValue<float> wet;
    float releaseCoefficient = 0.0f, lastReleaseMs = -1.0f;
    float maxReductionDb = 0.0f;
};

/** The master bus chain, in a fixed order: EQ, glue compressor, parallel
    crush compressor, tape, transient shaper, heat and air, limiter. Every stage fades in
    and out when it's switched, so bypassing never clicks. Stereo, in place.
    Audio thread, except prepare(). */
class MasterChain
{
public:
    void prepare (double sampleRate, int maxBlockSize);
    void reset() noexcept;
    void process (float* const* channels, int numSamples, const MasterSettings&) noexcept;

    /** The latency the chain adds with these settings: the limiter's
        lookahead when it's on (whether or not the limiter is bypassed, so
        bypassing it doesn't make the host re-align the track). */
    int getLatencySamples (bool lookahead) const noexcept    { return lookahead ? limiter.getLookaheadSamples() : 0; }

    float takeGlueReductionDb() noexcept         { return glue.takeMaxGainReductionDb(); }
    float takeCrushReductionDb() noexcept        { return crush.takeMaxGainReductionDb(); }
    float takeLimiterReductionDb() noexcept      { return limiter.takeMaxGainReductionDb(); }

    /** The crush stage's compressor settings for its controls. */
    static CompSettings crushCompressor (const CrushSettings&) noexcept;

private:
    ChannelEq eq;
    Compressor glue, crush;
    TapeSaturator tape;
    TransientShaper transient;
    HeatAir heatAir;
    Limiter limiter;
};

} // namespace lithium
