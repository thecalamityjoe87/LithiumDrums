#include "MasterChain.h"

#include <cmath>

namespace lithium
{

namespace
{
    constexpr double switchSeconds = 0.02;
    constexpr float tapeBias = 0.18f;            // how far off centre the tape curve sits

    float dbToGain (float db) noexcept           { return std::exp2 (db / 6.0205999f); }
}

//==============================================================================
namespace
{
    // Each style's curve, on its own so the loop over the samples can have it
    // built in. Off-center ones are brought back through zero, and all but
    // tape's (which came first) to a slope of one there.
    float tapeCurve (float x) noexcept        { return Saturator::shape (x + tapeBias) - Saturator::shape (tapeBias); }
    float consoleCurve (float x) noexcept     { return x / std::sqrt (1.0f + x * x); }

    float tubeCurve (float x) noexcept
    {
        constexpr float bias = 0.6f, atZero = 0.5429f, slope = 0.7347f;   // the curve and its slope at the bias
        return (Saturator::shape (x + bias) - atZero) / slope;
    }

    float fourTrackCurve (float x) noexcept   { return 0.5f * tapeCurve (2.0f * x); }
    float digitalCurve (float x) noexcept     { return std::clamp (x, -1.0f, 1.0f); }
}

float TapeSaturator::curve (TapeStyle s, float x) noexcept
{
    switch (s)
    {
        case TapeStyle::tape:      return tapeCurve (x);
        case TapeStyle::console:   return consoleCurve (x);
        case TapeStyle::tube:      return tubeCurve (x);
        case TapeStyle::fourTrack: return fourTrackCurve (x);
        case TapeStyle::digital:   return digitalCurve (x);
    }

    return x;
}

void TapeSaturator::prepare (double newSampleRate, int maxBlockSize)
{
    sampleRate = newSampleRate;
    oversampling.initProcessing ((size_t) maxBlockSize);
    dry.setSize (2, maxBlockSize);

    for (auto* v : { &wet, &drive, &output, &focus })
        v->reset (sampleRate, switchSeconds);

    // The small tape machine's range.
    bandCoefficients[2] = dsp::designSvf (dsp::SvfType::highPass, 70.0, 0.0, 0.7071, sampleRate);
    bandCoefficients[3] = dsp::designSvf (dsp::SvfType::lowPass, 9000.0, 0.0, 0.7071, sampleRate);
    lastTone = 100.0f;
    lastFocusLow = lastFocusHigh = -1.0f;
    reset();
}

void TapeSaturator::reset() noexcept
{
    oversampling.reset();
    wet.setCurrentAndTargetValue (0.0f);

    for (auto& stage : tone)
        for (auto& s : stage)
            s.reset();

    for (auto& stage : bands)
        for (auto& s : stage)
            s.reset();
}

template <typename Curve>
void TapeSaturator::saturate (juce::dsp::AudioBlock<float>& up, float focusStart, float focusEnd, Curve&& shape) noexcept
{
    const auto n = up.getNumSamples();

    for (size_t ch = 0; ch < up.getNumChannels(); ++ch)
    {
        auto* x = up.getChannelPointer (ch);

        // With a focus, only what the curve changed is kept.
        if (focusStart > 0.0f || focusEnd > 0.0f)
        {
            const auto step = (focusEnd - focusStart) / (float) n;

            for (size_t i = 0; i < n; ++i)
                x[i] = shape (x[i]) - (focusStart + step * (float) i) * x[i];
        }
        else
        {
            for (size_t i = 0; i < n; ++i)
                x[i] = shape (x[i]);
        }
    }
}

void TapeSaturator::process (float* const* channels, int numSamples, const TapeSettings& s) noexcept
{
    const auto isSilent = [this] { return ! wet.isSmoothing() && juce::exactlyEqual (wet.getCurrentValue(), 0.0f); };

    // A new style waits for the old one to fade out.
    if (s.style != style && isSilent())
        style = s.style;

    wet.setTargetValue (s.enabled && s.style == style ? 1.0f : 0.0f);
    drive.setTargetValue (dbToGain (s.driveDb));
    output.setTargetValue (dbToGain (s.outputDb));
    focus.setTargetValue (s.isFocused() ? 1.0f : 0.0f);

    if (isSilent())
    {
        drive.skip (numSamples);
        output.skip (numSamples);
        focus.setCurrentAndTargetValue (focus.getTargetValue());
        return;
    }

    if (! juce::exactlyEqual (s.tone, lastTone))
    {
        lastTone = s.tone;
        const auto t = juce::jlimit (-1.0f, 1.0f, s.tone);

        // A tilt around 1 kHz: one shelf goes up as the other goes down.
        toneCoefficients[0] = dsp::designSvf (dsp::SvfType::lowShelf, 250.0, -3.0 * t, 0.7071, sampleRate);
        toneCoefficients[1] = dsp::designSvf (dsp::SvfType::highShelf, 4000.0, 4.0 * t, 0.7071, sampleRate);
        // The off-centre curve adds a little DC; a 10 Hz high-pass takes it out.
        toneCoefficients[2] = dsp::designSvf (dsp::SvfType::highPass, 10.0, 0.0, 0.7071, sampleRate);
    }

    if (! juce::exactlyEqual (s.focusLowHz, lastFocusLow))
        bandCoefficients[0] = dsp::designSvf (dsp::SvfType::highPass, lastFocusLow = s.focusLowHz, 0.0, 0.7071, sampleRate);

    if (! juce::exactlyEqual (s.focusHighHz, lastFocusHigh))
        bandCoefficients[1] = dsp::designSvf (dsp::SvfType::lowPass, lastFocusHigh = s.focusHighHz, 0.0, 0.7071, sampleRate);

    for (int ch = 0; ch < 2; ++ch)
        dry.copyFrom (ch, 0, channels[ch], numSamples);

    const auto filter = [&] (size_t band)
    {
        for (size_t ch = 0; ch < 2; ++ch)
            for (int i = 0; i < numSamples; ++i)
                channels[ch][i] = bands[band][ch].process (bandCoefficients[band], channels[ch][i]);
    };

    if (s.isFocused() && s.focusLowHz > TapeSettings::focusLowOff + 0.5f)
        filter (0);

    if (s.isFocused() && s.focusHighHz < TapeSettings::focusHighOff - 50.0f)
        filter (1);

    // Drive in, per sample at the base rate (the smoothing is cheap there).
    auto driveNow = drive;

    for (int i = 0; i < numSamples; ++i)
    {
        const auto d = driveNow.getNextValue();
        channels[0][i] *= d;
        channels[1][i] *= d;
    }

    // Clip at four times the rate. AudioBlock just wraps the channel pointers.
    juce::dsp::AudioBlock<float> block (channels, 2, (size_t) numSamples);
    auto up = oversampling.processSamplesUp (block);
    auto focusAfter = focus;
    focusAfter.skip (numSamples);
    const auto f0 = focus.getCurrentValue(), f1 = focusAfter.getCurrentValue();

    switch (style)
    {
        case TapeStyle::tape:      saturate (up, f0, f1, [] (float x) { return tapeCurve (x); }); break;
        case TapeStyle::console:   saturate (up, f0, f1, [] (float x) { return consoleCurve (x); }); break;
        case TapeStyle::tube:      saturate (up, f0, f1, [] (float x) { return tubeCurve (x); }); break;
        case TapeStyle::fourTrack: saturate (up, f0, f1, [] (float x) { return fourTrackCurve (x); }); break;
        case TapeStyle::digital:   saturate (up, f0, f1, [] (float x) { return digitalCurve (x); }); break;
    }

    oversampling.processSamplesDown (block);

    if (style == TapeStyle::fourTrack)
    {
        filter (2);
        filter (3);
    }

    // Back to the input's level (quiet signals pass unchanged), the tone tilt and the output.
    for (int ch = 0; ch < 2; ++ch)
    {
        auto d = drive, o = output, w = wet;
        auto low = tone[0][(size_t) ch], high = tone[1][(size_t) ch], dc = tone[2][(size_t) ch];
        const auto* in = dry.getReadPointer (ch);
        const auto focusStep = (f1 - f0) / (float) numSamples;
        auto* x = channels[ch];

        for (int i = 0; i < numSamples; ++i)
        {
            auto y = x[i] / d.getNextValue() + (f0 + focusStep * (float) i) * in[i];
            y = dc.process (toneCoefficients[2], high.process (toneCoefficients[1], low.process (toneCoefficients[0], y)));
            y *= o.getNextValue();
            x[i] = in[i] + w.getNextValue() * (y - in[i]);
        }

        tone[0][(size_t) ch] = low;
        tone[1][(size_t) ch] = high;
        tone[2][(size_t) ch] = dc;
    }

    drive.skip (numSamples);
    output.skip (numSamples);
    wet.skip (numSamples);
    focus = focusAfter;
}

//==============================================================================
void HeatAir::prepare (double sampleRate)
{
    heat.reset (sampleRate, switchSeconds);
    air.reset (sampleRate, switchSeconds);
    lowBandCoefficients = dsp::designSvf (dsp::SvfType::lowPass, 180.0, 0.0, 0.7071, sampleRate);
    dcBlockCoefficients = dsp::designSvf (dsp::SvfType::highPass, 15.0, 0.0, 0.7071, sampleRate);

    const auto g = std::tan (juce::MathConstants<double>::pi * std::min (10000.0, sampleRate * 0.45) / sampleRate);
    airCoefficient = (float) (g / (1.0 + g));
    airAttack = (float) (1.0 - std::exp (-1.0 / (0.0005 * sampleRate)));
    airRelease = (float) (1.0 - std::exp (-1.0 / (0.06 * sampleRate)));
    reset();
}

void HeatAir::reset() noexcept
{
    heat.setCurrentAndTargetValue (0.0f);
    air.setCurrentAndTargetValue (0.0f);

    for (auto* states : { &lowBand, &dcBlock })
        for (auto& s : *states)
            s.reset();

    airState.fill (0.0f);
    airLevel = 0.0f;
}

void HeatAir::process (float* const* channels, int numSamples, const HeatAirSettings& s) noexcept
{
    heat.setTargetValue (s.enabled ? s.heat : 0.0f);
    air.setTargetValue (s.enabled ? s.air : 0.0f);

    const auto isOff = [] (const auto& v) { return ! v.isSmoothing() && juce::exactlyEqual (v.getCurrentValue(), 0.0f); };

    // Each half is skipped while it's at zero, and starts afresh after.
    if (isOff (heat))
    {
        for (auto* states : { &lowBand, &dcBlock })
            for (auto& state : *states)
                state.reset();
    }
    else
    {
        constexpr float amount = 0.7f, drive = 3.0f;
        const auto zero = Saturator::shape (tapeBias);
        // The curve's slope where it's centered, so quiet lows come back at their own level.
        const auto slope = (Saturator::shape (tapeBias + 0.001f) - Saturator::shape (tapeBias - 0.001f)) / 0.002f;
        const auto scale = amount / (drive * slope);

        for (size_t ch = 0; ch < 2; ++ch)
        {
            auto h = heat;
            auto* x = channels[ch];

            for (int i = 0; i < numSamples; ++i)
            {
                const auto low = lowBand[ch].process (lowBandCoefficients, x[i]);
                const auto shaped = (Saturator::shape (low * drive + tapeBias) - zero) * scale;
                x[i] += h.getNextValue() * dcBlock[ch].process (dcBlockCoefficients, shaped);
            }
        }

        heat.skip (numSamples);
    }

    if (isOff (air))
    {
        airState.fill (0.0f);
        airLevel = 0.0f;
        return;
    }

    constexpr float loud = 0.12f;      // the level of the highs at which the boost is half as much

    for (int i = 0; i < numSamples; ++i)
    {
        std::array<float, 2> highs;

        for (size_t ch = 0; ch < 2; ++ch)
        {
            const auto v = (channels[ch][i] - airState[ch]) * airCoefficient;
            const auto low = v + airState[ch];
            airState[ch] = low + v;
            highs[ch] = channels[ch][i] - low;
        }

        const auto level = std::max (std::abs (highs[0]), std::abs (highs[1]));
        airLevel += (level > airLevel ? airAttack : airRelease) * (level - airLevel);
        const auto g = air.getNextValue() * loud / (loud + airLevel);

        for (size_t ch = 0; ch < 2; ++ch)
            channels[ch][i] += g * highs[ch];
    }
}

//==============================================================================
void Limiter::prepare (double newSampleRate)
{
    sampleRate = newSampleRate;
    lookahead = std::max (1, (int) std::lround (lookaheadMs * 0.001 * sampleRate));

    // The windows hold lookahead + 1 values (see process()). The queue's
    // ring has a spare slot, as head == tail means it's empty.
    const auto window = (size_t) lookahead + 1;

    for (auto& d : delay)
        d.assign ((size_t) lookahead, 0.0f);

    minValues.assign (window + 1, 1.0f);
    minIndices.assign (window + 1, 0);
    averageRing.assign (window, 1.0f);
    wet.reset (sampleRate, switchSeconds);
    lastReleaseMs = -1.0f;
    reset();
}

void Limiter::reset() noexcept
{
    for (auto& d : delay)
        std::fill (d.begin(), d.end(), 0.0f);

    std::fill (averageRing.begin(), averageRing.end(), 1.0f);
    averageSum = (double) averageRing.size();
    minHead = minTail = averagePosition = delayPosition = 0;
    sampleIndex = 0;
    envelope = 1.0f;
    wet.setCurrentAndTargetValue (0.0f);
}

void Limiter::process (float* const* channels, int numSamples, const LimiterSettings& s) noexcept
{
    if (s.lookahead != usedLookahead)
    {
        // The delay changes length (the host is told of the new latency on
        // the message thread); start the windows afresh.
        usedLookahead = s.lookahead;
        const auto w = wet.getTargetValue();
        reset();
        wet.setCurrentAndTargetValue (w);
    }

    wet.setTargetValue (s.enabled ? 1.0f : 0.0f);

    if (! juce::exactlyEqual (s.releaseMs, lastReleaseMs))
        releaseCoefficient = (float) std::exp (-1.0 / (std::max (1.0f, lastReleaseMs = s.releaseMs) * 0.001 * sampleRate));

    const auto ceiling = dbToGain (juce::jlimit (-24.0f, 0.0f, s.ceilingDb));
    const auto window = lookahead + 1;
    const auto ringSize = (int) minValues.size();
    auto* left = channels[0];
    auto* right = channels[1];
    auto lowest = 1.0f;

    // Bypassed without lookahead: nothing to do, and no delay to keep.
    if (! s.lookahead && ! wet.isSmoothing() && juce::exactlyEqual (wet.getCurrentValue(), 0.0f))
    {
        envelope = 1.0f;
        return;
    }

    for (int i = 0; i < numSamples; ++i)
    {
        const auto peak = std::max (std::abs (left[i]), std::abs (right[i]));
        const auto needed = peak > ceiling ? ceiling / peak : 1.0f;
        float gain = needed;
        auto l = left[i], r = right[i];

        if (s.lookahead)
        {
            // The lowest gain needed over the last `window` samples. The
            // queue keeps candidates in increasing order of gain: a new value
            // knocks out every larger one behind it, and the front drops off
            // once it's older than the window.
            while (minTail != minHead && minValues[(size_t) ((minTail - 1 + ringSize) % ringSize)] >= needed)
                minTail = (minTail - 1 + ringSize) % ringSize;

            minValues[(size_t) minTail] = needed;
            minIndices[(size_t) minTail] = sampleIndex;
            minTail = (minTail + 1) % ringSize;

            if (minIndices[(size_t) minHead] <= sampleIndex - window)
                minHead = (minHead + 1) % ringSize;

            const auto held = minValues[(size_t) minHead];

            // The moving average over the same window. Every value averaged
            // here covers the sample leaving the delay line now, and each is
            // at most the gain it needs, so the average is too: the ceiling
            // holds, and the gain arrives at it smoothly.
            averageSum += held - averageRing[(size_t) averagePosition];
            averageRing[(size_t) averagePosition] = held;
            averagePosition = (averagePosition + 1) % window;
            gain = (float) (averageSum / window);

            l = delay[0][(size_t) delayPosition];
            r = delay[1][(size_t) delayPosition];
            delay[0][(size_t) delayPosition] = left[i];
            delay[1][(size_t) delayPosition] = right[i];
            delayPosition = (delayPosition + 1) % lookahead;
            ++sampleIndex;
        }

        // Down at once, back up at the release rate (never above what's needed).
        envelope = gain < envelope ? gain : gain + releaseCoefficient * (envelope - gain);

        const auto w = wet.getNextValue();
        const auto g = 1.0f + w * (envelope - 1.0f);
        left[i] = l * g;
        right[i] = r * g;

        // Rounding in the running sum could let a peak overshoot by a hair.
        if (w >= 1.0f)
        {
            left[i] = juce::jlimit (-ceiling, ceiling, left[i]);
            right[i] = juce::jlimit (-ceiling, ceiling, right[i]);
        }

        lowest = std::min (lowest, g);
    }

    maxReductionDb = std::max (maxReductionDb, -juce::Decibels::gainToDecibels (lowest, -60.0f));
}

//==============================================================================
CompSettings MasterChain::crushCompressor (const CrushSettings& c) noexcept
{
    // Hard and fast: a 20:1 ratio with the threshold pulled down by the
    // drive, and most of the lost level made up, so the crushed bus sits
    // under the clean one at a similar loudness. The blend is the mix.
    CompSettings s;
    s.enabled = c.enabled;
    s.thresholdDb = -c.driveDb;
    s.ratio = 20.0f;
    s.attackMs = c.attackMs;
    s.releaseMs = c.releaseMs;
    s.makeupDb = c.driveDb * 0.8f;
    s.mix = c.blend;
    return s;
}

void MasterChain::prepare (double sampleRate, int maxBlockSize)
{
    eq.prepare (sampleRate);
    glue.prepare (sampleRate);
    crush.prepare (sampleRate);
    tape.prepare (sampleRate, maxBlockSize);
    transient.prepare (sampleRate);
    heatAir.prepare (sampleRate);
    limiter.prepare (sampleRate);
}

void MasterChain::reset() noexcept
{
    eq.reset();
    glue.reset();
    crush.reset();
    tape.reset();
    transient.reset();
    heatAir.reset();
    limiter.reset();
}

void MasterChain::process (float* const* channels, int numSamples, const MasterSettings& s) noexcept
{
    eq.process (channels, 2, numSamples, s.eq);
    glue.process (channels, 2, numSamples, s.glue);
    crush.process (channels, 2, numSamples, crushCompressor (s.crush));
    tape.process (channels, numSamples, s.tape);
    transient.process (channels, 2, numSamples, s.transient);
    heatAir.process (channels, numSamples, s.heatAir);
    limiter.process (channels, numSamples, s.limiter);
}

} // namespace lithium
