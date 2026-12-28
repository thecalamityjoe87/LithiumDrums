#include "PiecePreview.h"

#include "dsp/Pan.h"

#include <cmath>
#include <map>

namespace lithium
{

namespace
{
    constexpr int fadeSamples = 512;                // when one sound replaces another
    constexpr double tailFadeSeconds = 0.5;         // at the end of a sound that was cut to maxSeconds
}

PiecePreview::PiecePreview() : juce::Thread ("Lithium piece preview") {}

PiecePreview::~PiecePreview()
{
    // The audio thread has stopped by now, so everything left is ours.
    stopThread (10000);

    for (Sound* s = nullptr; incoming.pop (s);)
        delete s;

    deleteRetired();
    delete current;
    delete fading;
}

void PiecePreview::play (const juce::File& folder, const juce::String& pieceId, const juce::String& articulationId, int hitVelocity)
{
    {
        const std::scoped_lock lock (mutex);
        request = Request { folder, pieceId, articulationId, hitVelocity };
    }

    // Started by the first use: most instances never need it.
    if (! isThreadRunning())
        startThread();

    notify();
}

void PiecePreview::deleteRetired()
{
    for (Sound* s = nullptr; retired.pop (s);)
        delete s;
}

void PiecePreview::run()
{
    while (! threadShouldExit())
    {
        deleteRetired();
        std::optional<Request> next;

        {
            const std::scoped_lock lock (mutex);
            next = std::exchange (request, std::nullopt);
        }

        if (! next.has_value())
        {
            // Only sleeps while there's nothing to do; a sound that's still
            // playing is deleted when the next one is asked for.
            wait (-1);
            continue;
        }

        // Its modeled strokes come and go beside it.
        const auto time = next->folder.getChildFile ("kit.json").getLastModificationTime()
                          + juce::RelativeTime::milliseconds (modeledStrokesFile (next->folder).getLastModificationTime().toMilliseconds());

        if (kit == nullptr || next->folder != kitFolder || time != kitTime)
        {
            auto parsed = std::make_unique<KitManifest>();

            if (const auto r = KitManifest::parse (next->folder, *parsed); r.failed())
            {
                juce::Logger::writeToLog ("Piece preview: " + r.getErrorMessage());
                continue;
            }

            kit = std::move (parsed);
            kitFolder = next->folder;
            kitTime = time;
        }

        auto sound = std::make_unique<Sound>();

        if (const auto r = render (*kit, next->pieceId, next->hitVelocity, numPlayed++, sampleRate, sound->audio, next->articulationId); r.failed())
        {
            juce::Logger::writeToLog ("Piece preview: " + r.getErrorMessage());
            continue;
        }

        {
            // Another was chosen while this one was being read: that one plays instead.
            const std::scoped_lock lock (mutex);

            if (request.has_value())
                continue;
        }

        // The queue is only full while the host isn't running the audio: then
        // nothing would be heard, and the sound is dropped.
        if (incoming.push (sound.get()))
            sound.release();
    }
}

//==============================================================================
juce::Result PiecePreview::render (const KitManifest& kit, const juce::String& pieceId, int hitVelocity, int roundRobin,
                                   double targetRate, juce::AudioBuffer<float>& result, const juce::String& articulationId)
{
    const auto index = kit.findPiece (pieceId);

    if (index < 0 || kit.pieces[(size_t) index].articulations.empty())
        return juce::Result::fail ("no piece " + pieceId + " in " + kit.credits.name);

    const auto& piece = kit.pieces[(size_t) index];
    const auto articulation = articulationId.isEmpty() ? piece.articulations.begin()
                                                       : std::find_if (piece.articulations.begin(), piece.articulations.end(),
                                                                       [&] (const auto& a) { return a.id == articulationId; });

    if (articulation == piece.articulations.end())
        return juce::Result::fail (pieceId + " has no articulation " + articulationId);

    const auto& zones = articulation->zones;
    const ZoneManifest* zone = nullptr;

    for (const auto& z : zones)
        if (! z.roundRobins.empty() && (zone == nullptr || z.velocityLow <= hitVelocity))
            zone = &z;

    if (zone == nullptr)
        return juce::Result::fail (pieceId + " has no recordings");

    // The level the engine would give this velocity within its zone.
    const auto t = zone->velocityHigh > zone->velocityLow
                     ? juce::jlimit (0.0f, 1.0f, (float) (hitVelocity - zone->velocityLow) / (float) (zone->velocityHigh - zone->velocityLow))
                     : 1.0f;
    const auto pieceGain = juce::Decibels::decibelsToGain (zone->gainDb - zone->velocityRangeDb * (1.0f - t)
                                                           + piece.volumeDb + piece.start.volumeDb, -200.0f);
    const auto& hit = zone->roundRobins[(size_t) roundRobin % zone->roundRobins.size()];

    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    std::map<juce::String, std::unique_ptr<juce::AudioFormatReader>> readers;   // one file often holds several mics
    juce::AudioBuffer<float> mixed;
    auto rate = kit.sampleRate;
    juce::String problem;

    for (const auto& source : hit.sources)
    {
        const auto file = kit.folderOf (source.source).getChildFile (source.file);
        auto& reader = readers[file.getFullPathName()];

        if (reader == nullptr)
            reader.reset (formats.createReaderFor (file));

        if (reader == nullptr)
        {
            problem = "can't read " + file.getFullPathName();
            continue;
        }

        rate = reader->sampleRate;
        const auto length = (int) std::min ((double) (reader->lengthInSamples - source.start), maxSeconds * rate);

        if (length <= 0)
            continue;

        juce::AudioBuffer<float> file32 ((int) reader->numChannels, length);
        reader->read (&file32, 0, length, source.start, true, true);

        if (length > mixed.getNumSamples())
            mixed.setSize (2, length, true, true);

        const auto& mic = kit.mics[(size_t) source.mic];
        const auto gain = pieceGain * juce::Decibels::decibelsToGain (mic.volumeDb + mic.startVolumeDb, -200.0f)
                        * (mic.invertPolarity ? -1.0f : 1.0f);
        const auto pans = dsp::panGains (mic.pan + mic.startPan, mic.channels);

        for (int side = 0; side < 2; ++side)
        {
            const auto fileChannel = source.fileChannels[mic.channels > 1 ? (size_t) side : 0] - 1;

            if (juce::isPositiveAndBelow (fileChannel, file32.getNumChannels()))
                mixed.addFrom (side, 0, file32, fileChannel, 0, length, gain * (side == 0 ? pans.first : pans.second));
        }
    }

    if (mixed.getNumSamples() == 0)
        return juce::Result::fail (problem.isNotEmpty() ? problem : pieceId + " has no recordings");

    if (mixed.getNumSamples() >= (int) (maxSeconds * rate) - 1)
    {
        const auto fade = (int) (tailFadeSeconds * rate);
        mixed.applyGainRamp (mixed.getNumSamples() - fade, fade, 1.0f, 0.0f);
    }

    // To the host's rate, and to the tuning the kit gives the piece.
    const auto ratio = rate / targetRate * std::exp2 ((piece.tuneSemitones + piece.start.tuneSemitones) / 12.0);

    if (std::abs (ratio - 1.0) < 1.0e-6)
    {
        result = std::move (mixed);
        return juce::Result::ok();
    }

    // The interpolator reads a little past the end, so there has to be some silence there.
    const auto length = (int) (mixed.getNumSamples() / ratio);
    mixed.setSize (2, mixed.getNumSamples() + 16, true, true);
    result.setSize (2, length);

    for (int side = 0; side < 2; ++side)
    {
        juce::LagrangeInterpolator interpolator;
        interpolator.process (ratio, mixed.getReadPointer (side), result.getWritePointer (side), length);
    }

    return juce::Result::ok();
}

//==============================================================================
bool PiecePreview::mix (Sound& s, float* left, float* right, int numSamples, float gain) const noexcept
{
    const auto n = std::min (numSamples, s.audio.getNumSamples() - s.position);
    const auto* l = s.audio.getReadPointer (0, s.position);
    const auto* r = s.audio.getReadPointer (1, s.position);

    for (int i = 0; i < n; ++i)
    {
        auto g = gain;

        if (s.fadeLeft >= 0)
        {
            if (s.fadeLeft == 0)
                return false;

            g *= (float) s.fadeLeft-- / (float) fadeSamples;
        }

        left[i] += l[i] * g;
        right[i] += r[i] * g;
    }

    s.position += n;
    return s.position < s.audio.getNumSamples();
}

void PiecePreview::process (float* left, float* right, int numSamples, float gain) noexcept
{
    for (Sound* next = nullptr; incoming.pop (next);)
    {
        if (fading != nullptr)
            retired.push (fading);

        fading = std::exchange (current, next);

        if (fading != nullptr)
            fading->fadeLeft = fadeSamples;
    }

    for (auto* sound : { &current, &fading })
        if (*sound != nullptr && ! mix (**sound, left, right, numSamples, gain))
            retired.push (std::exchange (*sound, nullptr));
}

} // namespace lithium
