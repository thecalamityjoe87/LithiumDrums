#include "GrooveRecorder.h"

#include <cmath>

namespace lithium
{

namespace
{
    constexpr float clickGain = 0.3f;
    constexpr double accentHz = 1600.0, beatHz = 1050.0;
    constexpr double clickDecaySeconds = 0.010;
}

bool GrooveRecorder::start (const Settings& s) noexcept    { return commands.push ({ true, s }); }
bool GrooveRecorder::stop() noexcept                       { return commands.push ({}); }

void GrooveRecorder::prepare (double newSampleRate) noexcept
{
    sampleRate = newSampleRate;
    clickLevel = 0.0f;
    clickDecay = (float) std::exp (-1.0 / (clickDecaySeconds * sampleRate));
}

void GrooveRecorder::begin (const Settings& s, const Transport& host) noexcept
{
    current = s;
    bpm = juce::jlimit (20.0, 400.0, s.bpm);
    numerator = denominator = 4;

    // A meter the click and the groove list can handle; anything else is 4/4.
    if (s.followHost && host.numerator >= 1 && host.numerator <= 32
        && (host.denominator == 2 || host.denominator == 4 || host.denominator == 8 || host.denominator == 16))
    {
        numerator = host.numerator;
        denominator = host.denominator;
    }

    const auto beatsPerBar = numerator * 4.0 / denominator;
    synced = s.followHost && host.playing && host.ppq.has_value() && host.bpm.value_or (0.0) > 0.0;

    if (synced)
    {
        // From the host's next bar line (or this one, if it's right here).
        auto intoBar = std::fmod (*host.ppq - host.barStart.value_or (0.0), beatsPerBar);

        if (intoBar < 0.0)
            intoBar += beatsPerBar;

        position = intoBar < 1.0e-6 ? 0.0 : intoBar - beatsPerBar;
        state = State::countIn;
    }
    else if (s.countInBars <= 0)
    {
        position = 0.0;
        state = State::waiting;
    }
    else
    {
        position = -beatsPerBar * s.countInBars;
        state = State::countIn;
    }
}

void GrooveRecorder::finish() noexcept
{
    if (state == State::idle)
        return;

    state = State::idle;
    unsentFinish = true;
}

void GrooveRecorder::beginBlock (std::uint64_t kitSerial, const Transport& host, int numSamples) noexcept
{
    for (Command c; ! unsentFinish && commands.pop (c);)
    {
        if (c.isStart)
            begin (c.settings, host);
        else
            finish();
    }

    if (state != State::idle && (kitSerial != current.kitSerial || (synced && ! host.playing)))
        finish();

    // After the last hit, so the message thread has every hit once it sees this.
    if (unsentFinish)
    {
        Hit end;
        end.takeId = current.takeId;
        end.finished = true;
        unsentFinish = ! hits.push (end);
    }

    if (synced && host.bpm.value_or (0.0) > 0.0)
        bpm = *host.bpm;

    beatsPerSample = bpm / (60.0 * sampleRate);
    blockSize = numSamples;
}

void GrooveRecorder::hit (int sampleOffset, int articulation, int velocity) noexcept
{
    if (state == State::idle)
        return;

    if (state == State::waiting)
    {
        // This hit is beat 0, so the block began a little before it.
        position = -sampleOffset * beatsPerSample;
        state = State::recording;
    }

    const auto beat = position + sampleOffset * beatsPerSample;

    if (beat < -earlyStartBeats)
        return;   // tapping along with the count-in

    Hit h;
    h.takeId = current.takeId;
    h.beat = std::max (0.0, beat);
    h.articulation = (std::int16_t) articulation;
    h.velocity = (std::uint8_t) juce::jlimit (1, 127, velocity);
    hits.push (h);
}

void GrooveRecorder::endBlock (float* left, float* right) noexcept
{
    const auto running = state == State::countIn || state == State::recording;
    const auto end = position + blockSize * beatsPerSample;
    const auto clickOn = click.load (std::memory_order_relaxed);
    const auto step = 4.0 / denominator;
    auto next = running ? std::ceil (position / step) : 0.0;    // the next click, counted from the start of the take

    // The sample a click starts at, or past the block if there's none left in it.
    const auto offsetOf = [&] (double count)
    {
        return running && beatsPerSample > 0.0 && count * step < end
                 ? juce::jlimit (0, juce::jmax (0, blockSize - 1), (int) ((count * step - position) / beatsPerSample)) : blockSize;
    };

    auto nextOffset = offsetOf (next);

    if (clickLevel > 1.0e-4f || nextOffset < blockSize)
    {
        for (int i = 0; i < blockSize; ++i)
        {
            while (i == nextOffset)
            {
                // The count-in is what sets the tempo, so it always clicks;
                // the host has a click of its own for the bar before a synced take.
                if (clickOn || (next < 0.0 && ! synced))
                {
                    clickPhase = 0.0;
                    clickStep = juce::MathConstants<double>::twoPi * ((std::int64_t) next % numerator == 0 ? accentHz : beatHz) / sampleRate;
                    clickLevel = clickGain;
                }

                next += 1.0;
                const auto after = offsetOf (next);
                nextOffset = after == i ? i + 1 : after;   // never twice on one sample
            }

            const auto x = clickLevel * (float) std::sin (clickPhase);
            clickPhase += clickStep;
            clickLevel *= clickDecay;
            left[i] += x;
            right[i] += x;
        }

        if (clickLevel <= 1.0e-4f)
            clickLevel = 0.0f;
    }

    if (running)
    {
        position = end;

        if (state == State::countIn && position >= 0.0)
            state = State::recording;
    }

    feedback.position.store (position, std::memory_order_relaxed);
    feedback.bpm.store (bpm, std::memory_order_relaxed);
    feedback.numerator.store (numerator, std::memory_order_relaxed);
    feedback.denominator.store (denominator, std::memory_order_relaxed);
    feedback.hostSynced.store (synced, std::memory_order_relaxed);
    feedback.state.store (state, std::memory_order_release);
}

} // namespace lithium
