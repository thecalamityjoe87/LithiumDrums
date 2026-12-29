#include "PluginProcessor.h"

#include "MidiMapLibrary.h"
#include "PluginEditor.h"
#include "StandaloneAudioFix.h"
#include "engine/StreamCache.h"
#include "grooves/GrooveMidi.h"
#include "grooves/GrooveTakes.h"
#include "importer/ModeledStrokes.h"
#include "engine/MidiMapping.h"

namespace lithium
{

namespace
{
    // 2: a kit preset's own changes are in the parameters (see params::addKitStarts).
    // 3: the piece parameters are in the Kit tab's order (see params::moveFromLegacyOrder).
    const juce::Identifier stateVersion { "stateVersion" };
    constexpr int currentStateVersion = 3;

    const juce::Identifier stateKitFolder { "kitFolder" };
    const juce::Identifier stateKitId { "kitId" };
    const juce::Identifier stateSelectedPiece { "selectedPiece" };
    const juce::Identifier stateMidiMap { "midiMap" };
    const juce::Identifier stateMidiMapModified { "midiMapModified" };
    const juce::Identifier statePresetFile { "presetFile" };
    const juce::Identifier stateRoomIrFile { "roomIrFile" };   // on the parameters' own state, so presets carry it
    const juce::Identifier stateFxAB { "fxAB" }, stateFxSlot { "slot" };
    const juce::Identifier fxPlainValues { "plainValues" };   // an A/B slot's values are in the parameters' units (1.0 on)
    const juce::Identifier grooveTempo { "tempo" }, grooveCustomBpm { "customBpm" }, grooveSpeed { "speed" }, grooveLoop { "loop" };

    constexpr double kitSwapFadeSeconds = 0.01;

    // A mic is unloaded once it has stayed muted this long, so quickly
    // toggling mute (or soloing around) doesn't reload gigabytes each time.
    constexpr double unloadAfterMutedMs = 2000.0;
}

juce::AudioProcessor::BusesProperties LithiumDrumsProcessor::createBuses()
{
    // A stereo main out, plus stereo aux outs for multi-output setups. The
    // aux outs are disabled until the host enables them. Any mic (and the
    // reverb return) can be routed to any aux out with its Output parameter;
    // several can share one, e.g. all the tom mics on "Aux 4".
    auto buses = BusesProperties().withOutput ("Main", juce::AudioChannelSet::stereo(), true);

    for (int i = 0; i < numAuxOuts; ++i)
        buses = buses.withOutput ("Aux " + juce::String (i + 1), juce::AudioChannelSet::stereo(), false);

    return buses;
}

LithiumDrumsProcessor::LithiumDrumsProcessor()
    : AudioProcessor (createBuses()),
      parameters (*this, nullptr, "LithiumDrums", params::createLayout (slotNames)),
      snapshot (parameters),
      loader (handoff),
      midiMap (midimaps::loadDefault (*settings))
{
    slotNames.set (nullptr);

    installStandaloneAudioFix();

    // The host's program list (see getNumPrograms). Only the file names are
    // read here, so it's quick.
    for (auto& entry : presets::scan())
        if (entry.factory)
            factoryPrograms.push_back (std::move (entry));

    // Runs on the loader thread; AsyncUpdater hops over to the message thread.
    loader.onLoadFinished = [this] { triggerAsyncUpdate(); };

    // A new instance starts with the default kit. If the host then restores a
    // project, its kit request simply replaces this one.
    if (const auto folder = kitlibrary::findDefaultKit (settings->getKitsFolder()); folder != juce::File())
        loadKit (folder, true);

    if (const auto log = juce::SystemStats::getEnvironmentVariable ("LITHIUM_HIT_LOG", {}); log.isNotEmpty())
    {
        hitLogFile = juce::File::getCurrentWorkingDirectory().getChildFile (log).createOutputStream();

        if (hitLogFile != nullptr)
        {
            hitLogFile->setPosition (hitLogFile->getFile().getSize());   // append
            *hitLogFile << "\n" << juce::Time::getCurrentTime().toString (true, true, true, true) << ": Lithium Drums started\n";
            hitLogFile->flush();
            hitLogOn = true;
        }
    }

    updateRoomIr();
    updateEmulatedRoom();

    for (const auto& r : importer::strokeRecipes())
        strokeRevisions[r.kitId] = strokeMaker->getRevision (r.kitId);

    strokeMaker->addChangeListener (this);
    startTimerHz (5);
}

LithiumDrumsProcessor::~LithiumDrumsProcessor()
{
    stopTimer();
    strokeMaker->removeChangeListener (this);

    // Closed in the middle of a take: keep what was played.
    if (isRecording())
    {
        recordingStoppedAt = 1.0;
        updateRecording();
    }
}

bool LithiumDrumsProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    if (! layouts.inputBuses.isEmpty() && layouts.getMainInputChannelSet() != juce::AudioChannelSet::disabled())
        return false;

    if (layouts.getMainOutputChannelSet() != juce::AudioChannelSet::stereo())
        return false;

    for (int i = 1; i < layouts.outputBuses.size(); ++i)
    {
        const auto& set = layouts.outputBuses.getReference (i);

        if (! set.isDisabled() && set != juce::AudioChannelSet::stereo())
            return false;
    }

    return true;
}

void LithiumDrumsProcessor::prepareToPlay (double sampleRate, int maximumExpectedSamplesPerBlock)
{
    currentSampleRate = sampleRate;
    engine.prepare (sampleRate);
    piecePreview.prepare (sampleRate);
    grooveRecorder.prepare (sampleRate);

    {
        // The IR loader hands the Room reverb new IRs from its own thread;
        // this keeps it from doing so while the reverb is being prepared.
        std::scoped_lock lock (irLoader.getEngineLock(), emulatedRoomLoader.getEngineLock());
        mixer.prepare (sampleRate, std::max (64, maximumExpectedSamplesPerBlock));
    }

    loadMeasurer.reset (sampleRate, maximumExpectedSamplesPerBlock);
    updateLatency();

    // The audio thread is guaranteed not to be running here, so a kit that
    // arrived while playback was stopped can be swapped in straight away.
    swapInWaitingKit();
    handoff.applyMicUpdates();
    applyNoteTables();
}

void LithiumDrumsProcessor::swapInWaitingKit() noexcept
{
    if (handoff.pollIncoming())
    {
        if (auto* current = handoff.getCurrent())
            engine.stopAll (*current);

        handoff.commitIncoming();
        kitSwapPending = false;
    }
}

//==============================================================================
void LithiumDrumsProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;
    const auto numSamples = buffer.getNumSamples();
    juce::AudioProcessLoadMeasurer::ScopedTimer loadTimer (loadMeasurer, numSamples);

    buffer.clear();

    // While the host exports or freezes (faster than real time), voices wait
    // for the disk rather than leave gaps. Hosts set this between blocks.
    streamStats->waitForDisk.store (isNonRealtime(), std::memory_order_relaxed);

    // A new kit replaces the current one only once its voices have faded out,
    // so a kit change never clicks. Notes are ignored for those few ms.
    if (handoff.pollIncoming())
    {
        auto* current = handoff.getCurrent();

        if (! kitSwapPending && current != nullptr)
            engine.fadeOutAll (kitSwapFadeSeconds);

        kitSwapPending = true;

        if (current == nullptr || engine.getNumActiveVoices() == 0)
            swapInWaitingKit();
    }

    handoff.applyMicUpdates();
    applyNoteTables();

    auto* kit = handoff.getCurrent();
    const auto acceptNotes = kit != nullptr && ! kitSwapPending;

    snapshot.read (engineParams);

    // A kit chosen from the menu plays with neutral settings until the
    // message thread confirms it has reset the parameters for it, so the new
    // kit never plays (even briefly) through the previous kit's mix.
    if (kit != nullptr && kit->resetToken > confirmedResetToken.load (std::memory_order_acquire))
        engineParams.resetForKit (*kit);

    // Output pointers. getBusBuffer() only wraps the host's channel pointers
    // (no allocation); disabled buses come back with no channels.
    auto mainBus = getBusBuffer (buffer, false, 0);
    const std::array<float*, 2> mainOut { mainBus.getWritePointer (0), mainBus.getWritePointer (1) };

    Mixer::AuxOutputs auxOuts {};

    for (int i = 0; i < numAuxOuts && i + 1 < getBusCount (false); ++i)
    {
        auto bus = getBusBuffer (buffer, false, i + 1);

        if (bus.getNumChannels() == 2)
            auxOuts[(size_t) i] = { bus.getWritePointer (0), bus.getWritePointer (1) };
    }

    // Where the host is, for the groove preview and the recorder.
    // getPosition() fills in a struct on the stack; nothing here allocates.
    GroovePlayer::Transport transport;
    GrooveRecorder::Transport recorderTransport;

    if (auto* host = getPlayHead())
    {
        if (const auto info = host->getPosition())
        {
            if (const auto bpm = info->getBpm())
            {
                transport.hostBpm = recorderTransport.bpm = engineParams.hostBpm = *bpm;
                hostBpm.store (*bpm, std::memory_order_relaxed);
            }

            if (const auto ppq = info->getPpqPosition())
                transport.hostPpq = recorderTransport.ppq = *ppq;

            if (const auto bar = info->getPpqPositionOfLastBarStart())
                recorderTransport.barStart = *bar;

            if (const auto meter = info->getTimeSignature())
            {
                recorderTransport.numerator = meter->numerator;
                recorderTransport.denominator = meter->denominator;
            }

            transport.hostPlaying = recorderTransport.playing = info->getIsPlaying();
        }
    }

    grooveRecorder.beginBlock (acceptNotes ? kit->serial : 0, recorderTransport, numSamples);

    // What a note or a pedal move just played goes into the take.
    const auto recordPlayed = [this] (int time)
    {
        if (const auto played = engine.takePlayedHit(); played.articulation >= 0)
            grooveRecorder.hit (time, played.articulation, played.velocity);
    };

    // Clicks on the UI play at the start of the block.
    AuditionRequest request;

    while (auditions.pop (request))
    {
        if (acceptNotes && request.note >= 0)
        {
            logHit (HitLogEntry::Source::key, request.note, request.velocity);
            engine.setTime (engineClock);
            engine.noteOn (*kit, request.note, request.velocity, engineParams);
            recordPlayed (0);
        }
        else if (acceptNotes && juce::isPositiveAndBelow (request.piece, (int) kit->pieces.size()))
        {
            logHit (HitLogEntry::Source::click, request.piece, request.velocity);
            // The request was made against the kit the UI knew about; if that
            // has changed since, the clamp keeps the index valid.
            const auto& piece = kit->pieces[(size_t) request.piece];
            const auto articulation = juce::jlimit (0, piece.numArticulations - 1, request.articulation);
            engine.trigger (*kit, piece.firstArticulation + articulation, request.velocity, engineParams);
            grooveRecorder.hit (0, piece.firstArticulation + articulation, request.velocity);
        }
    }

    // The groove preview's hits in this block.
    const auto numGrooveHits = groovePlayer.process (acceptNotes ? kit->serial : 0, transport, numSamples,
                                                     currentSampleRate, grooveHits);

    // Render up to each MIDI event (or groove hit), then apply it, so hits
    // land on the exact sample.
    int position = 0;
    int nextGrooveHit = 0;

    auto playGrooveHitsBefore = [&] (int time)
    {
        for (; nextGrooveHit < numGrooveHits && grooveHits[(size_t) nextGrooveHit].sampleOffset < time; ++nextGrooveHit)
        {
            const auto& hit = grooveHits[(size_t) nextGrooveHit];
            render (kit, position, hit.sampleOffset, mainOut, auxOuts);
            position = hit.sampleOffset;

            // The player only plays patterns made for this kit, but the
            // check costs nothing and guards the index.
            if (acceptNotes && juce::isPositiveAndBelow (hit.articulation, (int) kit->articulations.size()))
            {
                logHit (HitLogEntry::Source::groove, hit.articulation, hit.velocity);
                engine.trigger (*kit, hit.articulation, hit.velocity, engineParams);
            }
        }
    };

    for (const auto metadata : midi)
    {
        const auto eventTime = juce::jlimit (0, numSamples, metadata.samplePosition);
        playGrooveHitsBefore (eventTime);
        render (kit, position, eventTime, mainOut, auxOuts);
        position = eventTime;

        const auto message = metadata.getMessage();

        if (message.isNoteOn())
            logHit (HitLogEntry::Source::midiNote, message.getNoteNumber(), message.getVelocity());
        else if (message.isController())
            logHit (HitLogEntry::Source::midiController, message.getControllerNumber(), message.getControllerValue());

        // Drums are one-shots, so note-offs (and All Notes Off, which many hosts
        // send when the transport stops) leave ringing cymbals alone. Only All
        // Sound Off silences the kit.
        //
        // Messages are handled in the order they arrive, so the hi-hat
        // pedal's or a pad's position controller, which e-kit modules send
        // just before the note, is always latched before the note plays.
        engine.setTime (engineClock + eventTime);

        if (message.isAllSoundOff())
            engine.fadeOutAll (kitSwapFadeSeconds);
        else if (! acceptNotes)
            continue;
        else if (message.isNoteOn())
            engine.noteOn (*kit, message.getNoteNumber(), message.getVelocity(), engineParams, message.getChannel());
        else if (message.isAftertouch())
            engine.polyAftertouch (*kit, message.getNoteNumber(), message.getAfterTouchValue(), message.getChannel());
        else if (message.isController())
            engine.controlChange (*kit, message.getChannel(), message.getControllerNumber(), message.getControllerValue(), engineParams);

        recordPlayed (eventTime);
    }

    playGrooveHitsBefore (numSamples + 1);
    render (kit, position, numSamples, mainOut, auxOuts);
    grooveRecorder.endBlock (mainOut[0], mainOut[1]);   // the click
    engineClock += numSamples;

    if (hitLogOn)
        endHitLogBlock (mainBus.getMagnitude (0, numSamples), numSamples);

    piecePreview.process (mainOut[0], mainOut[1], numSamples, engineParams.masterGain);
}

//==============================================================================
void LithiumDrumsProcessor::logHit (HitLogEntry::Source source, int a, int b, float peakDb) noexcept
{
    if (! hitLogOn)
        return;

    if (source != HitLogEntry::Source::midiController && source != HitLogEntry::Source::lateBlock)
        samplesSinceHit = 0;

    hitLog.push ({ samplesPlayed.load (std::memory_order_relaxed), source, a, b, peakDb });   // dropped if the queue is full
}

void LithiumDrumsProcessor::endHitLogBlock (float peak, int numSamples) noexcept
{
    // A block that came well after the previous one: the audio device ran
    // short (an xrun), which can click or repeat a scrap of old audio.
    // (Reading the clock is a cheap system call, no locks or allocation.)
    const auto now = juce::Time::getMillisecondCounterHiRes();
    const auto blockMs = 1000.0 * numSamples / currentSampleRate;

    if (lastBlockMs > 0.0 && now - lastBlockMs > 2.0 * blockMs + 5.0)
        logHit (HitLogEntry::Source::lateBlock, juce::roundToInt (now - lastBlockMs), 0);

    lastBlockMs = now;

    // Sound after at least 0.3 s of silence, with no hit in the last 50 ms.
    const auto rate = (std::int64_t) currentSampleRate;

    if (peak > juce::Decibels::decibelsToGain (-50.0f) && quietSamples >= rate * 3 / 10 && samplesSinceHit > rate / 20)
        logHit (HitLogEntry::Source::noHit, 0, 0, juce::Decibels::gainToDecibels (peak));

    quietSamples = peak < juce::Decibels::decibelsToGain (-80.0f) ? quietSamples + numSamples : 0;
    samplesSinceHit += numSamples;
    samplesPlayed.fetch_add (numSamples, std::memory_order_relaxed);
}

void LithiumDrumsProcessor::writeHitLog()
{
    if (hitLogFile == nullptr)
        return;

    const auto info = getKitInfo();

    // Articulation and piece names, by the kit's global articulation index.
    auto articulationName = [&] (int index) -> juce::String
    {
        if (info != nullptr)
            for (const auto& p : info->pieces)
                if (juce::isPositiveAndBelow (index - p.firstArticulation, (int) p.articulations.size()))
                    return p.name + " / " + p.articulations[(size_t) (index - p.firstArticulation)].name;

        return "?";
    };

    auto noteName = [&] (int note)
    {
        std::scoped_lock lock (stateMutex);
        const auto target = noteTable.targets[(size_t) juce::jlimit (0, 127, note)].articulation;
        return target >= 0 ? articulationName (target) : juce::String ("nothing");
    };

    const auto playedNow = samplesPlayed.load (std::memory_order_relaxed);
    const auto nowMs = juce::Time::currentTimeMillis();
    HitLogEntry e;

    while (hitLog.pop (e))
    {
        using Source = HitLogEntry::Source;
        const auto when = juce::Time (nowMs - (juce::int64) (1000.0 * (double) (playedNow - e.sample) / currentSampleRate));
        juce::String text;

        switch (e.source)
        {
            case Source::midiNote:       text << "MIDI note " << e.a << " vel " << e.b << " -> " << noteName (e.a); break;
            case Source::midiController: text << "MIDI CC " << e.a << " = " << e.b; break;
            case Source::click:          text << "click: " << (info != nullptr && e.a < (int) info->pieces.size() ? info->pieces[(size_t) e.a].name : juce::String (e.a)) << " vel " << e.b; break;
            case Source::key:            text << "on-screen key " << e.a << " vel " << e.b << " -> " << noteName (e.a); break;
            case Source::groove:         text << "groove: " << articulationName (e.a) << " vel " << e.b; break;
            case Source::noHit:          text << "*** SOUND WITH NO HIT, peak " << juce::String (e.peakDb, 1) << " dB"; break;
            case Source::lateBlock:      text << "late audio block: " << e.a << " ms since the last"; break;
        }

        *hitLogFile << when.formatted ("%H:%M:%S.") << juce::String (when.getMilliseconds()).paddedLeft ('0', 3) << "  " << text << "\n";
    }

    hitLogFile->flush();
}

void LithiumDrumsProcessor::render (Kit* kit, int from, int to, std::array<float*, 2> mainOut,
                                    const Mixer::AuxOutputs& auxOuts) noexcept
{
    if (kit == nullptr)
        return;   // the buffer is already clear

    // The mic bus was sized in prepareToPlay(). Hosts occasionally send bigger
    // blocks than they announced, so render in chunks that always fit.
    while (from < to)
    {
        const auto n = std::min (to - from, mixer.getMaxBlockSize());

        mixer.clearBuses (n);
        engine.render (*kit, mixer.getBuses(), 0, n, engineParams);

        Mixer::AuxOutputs offsetAux {};

        for (size_t i = 0; i < auxOuts.size(); ++i)
            if (auxOuts[i][0] != nullptr)
                offsetAux[i] = { auxOuts[i][0] + from, auxOuts[i][1] + from };

        mixer.process (*kit, n, engineParams, { mainOut[0] + from, mainOut[1] + from }, offsetAux);
        from += n;
    }
}

void LithiumDrumsProcessor::applyNoteTables() noexcept
{
    // Only the newest table matters; older ones are overwritten.
    NoteTableUpdate update;

    while (noteTableUpdates.pop (update))
    {
        waitingNoteTable = update;
        noteTableWaiting = true;
    }

    auto* kit = handoff.getCurrent();

    if (! noteTableWaiting || kit == nullptr)
        return;

    // Serials only ever grow, so a table for an older kit will never be
    // needed again. One for a newer kit waits until that kit is swapped in.
    if (waitingNoteTable.kitSerial == kit->serial)
        kit->notes = waitingNoteTable.table;

    if (waitingNoteTable.kitSerial <= kit->serial)
        noteTableWaiting = false;
}

//==============================================================================
void LithiumDrumsProcessor::audition (int piece, int velocity, int articulation)
{
    auditions.push ({ piece, articulation, velocity });   // if the queue is full the click is dropped, which is harmless
}

void LithiumDrumsProcessor::playNote (int note, int velocity)
{
    if (juce::isPositiveAndBelow (note, 128))
        auditions.push ({ -1, 0, juce::jlimit (1, 127, velocity), note });
}

MicMask LithiumDrumsProcessor::currentlyUnmutedMics() const
{
    MicMask mask = 0;
    const auto mutes = snapshot.readMicMutes();

    for (size_t i = 0; i < mutes.size(); ++i)
        if (! mutes[i])
            mask |= 1u << i;

    return mask;
}

void LithiumDrumsProcessor::loadKit (const juce::File& folder, bool resetMixer)
{
    auto force = false;

    if (resetMixer)
    {
        // Undoable once there's a kit to go back to (not the first one).
        if (getKitInfo() != nullptr || isKitLoading())
            history.recordSound ("Change kit");

        // A kit from the menu is a fresh start: its own pieces, no preset.
        presetFile = juce::File();
        presetChanged();
        pendingPreset.reset();
        legacyBaseline.reset();

        std::scoped_lock lock (stateMutex);
        force = ! pieceSwaps.empty();
        pieceSwaps.clear();
        legacyStateKit = juce::File();
    }

    requestKit ({ folder, resetMixer ? KitSettings::reset : KitSettings::keep, force });
}

std::uint64_t LithiumDrumsProcessor::requestKit (const KitRequest& r)
{
    if (r.folder == juce::File())
        return 0;

    KitLoader::Request request;
    request.streaming = settings->getStreaming();
    request.streamStats = streamStats;
    const auto reset = r.settings != KitSettings::keep;

    {
        std::scoped_lock lock (stateMutex);

        // Asking for the kit that's already loaded (or loading) doesn't load
        // it again; it only updates whether the mixer should be reset.
        if (! r.force && r.folder == kitFolder && (kitLoadPending || (kitInfo != nullptr && kitInfo->folder == r.folder)))
        {
            resetWanted = reset && kitLoadPending;
            return 0;
        }

        kitFolder = r.folder;
        resetWanted = reset;

        request.folder = r.folder;
        request.resetToken = reset ? ++lastResetToken : 0;
        request.midiMap = midiMap;
        request.swaps = pieceSwaps;

        // Muted mics of a restored project aren't loaded at all. A kit chosen
        // from the menu starts unmuted, so everything loads.
        request.mics = r.mics.value_or (r.settings == KitSettings::reset ? allMics : currentlyUnmutedMics());
    }

    kitLoadPending = true;
    loader.requestLoad (request);
    sendChangeMessage();   // safe from any thread: the message is delivered asynchronously
    return request.resetToken;
}

juce::File LithiumDrumsProcessor::getKitFolder() const
{
    std::scoped_lock lock (stateMutex);
    return kitFolder;
}

void LithiumDrumsProcessor::setKitsFolder (const juce::File& folder)
{
    settings->setKitsFolder (folder);
    sendChangeMessage();
}

void LithiumDrumsProcessor::setStreamingMode (StreamingMode mode)
{
    settings->setStreamingMode (mode);
    reloadKit();
}

void LithiumDrumsProcessor::setPreloadFrames (int frames)
{
    settings->setPreloadFrames (frames);
    reloadKit();
}

void LithiumDrumsProcessor::changeListenerCallback (juce::ChangeBroadcaster*)
{
    auto reload = false;

    for (auto& [kitId, seen] : strokeRevisions)
    {
        if (const auto now = strokeMaker->getRevision (kitId); std::exchange (seen, now) == now)
            continue;

        // The kit itself, a kit preset of it, or one of its pieces swapped into another kit.
        const auto root = juce::JSON::parse (getKitFolder().getChildFile ("kit.json"));
        const auto swapped = getPieceSwaps();
        reload = reload || root["id"].toString() == kitId || root["base"].toString() == kitId
                 || std::any_of (swapped.begin(), swapped.end(), [id = kitId] (const auto& s) { return s.sourceKit == id; });
    }

    if (reload)
        reloadKit();
}

int LithiumDrumsProcessor::clearStreamCache()
{
    // Deleting a pack that is open would pull the audio out from under a
    // playing kit (and fails on Windows), so those stay.
    const juce::SharedResourcePointer<DiskStreamer> streamer;
    return streamcache::clear (settings->getStreaming().cacheFolder, streamer->getPacksInUse());
}

void LithiumDrumsProcessor::handleAsyncUpdate()
{
    if (auto result = loader.takeResult())
        applyLoadResult (*result);

    applySelection();
}

void LithiumDrumsProcessor::applyLoadResult (const KitLoader::Result& result)
{
    // What a kit's arrival changes (a reset mixer, a preset's settings)
    // belongs to the step that asked for the kit.
    const auto notRecorded = history.pause();

    std::shared_ptr<const KitInfo> info, previous;
    bool reset = false;

    {
        std::scoped_lock lock (stateMutex);
        previous = kitInfo;

        // Only the latest request counts; an older result that slipped
        // through is ignored.
        if (result.folder != kitFolder)
            return;

        kitLoadPending = false;

        if (result.info == nullptr)
        {
            kitError = result.error;
            pendingPreset.reset();

            // If an older kit is still playing, keep saving that one rather
            // than the folder that failed.
            if (kitInfo != nullptr)
                kitFolder = kitInfo->folder;

            sendChangeMessage();
            return;
        }

        kitInfo = info = result.info;
        loadedSwaps = result.swaps;
        kitError = {};
        reset = resetWanted && result.resetToken == lastResetToken;
        resetWanted = false;
        resetSelection = reset;
    }

    // A preset's settings go in once its kit is here; any other kit chosen
    // from the menu starts neutral.
    if (reset && pendingPreset != nullptr && pendingPreset->resetToken == result.resetToken)
    {
        addKitStarts (pendingPreset->contents, *info);
        parameters.replaceState (pendingPreset->contents.parameters.createCopy());
        applyPresetBaseline (pendingPreset->contents);
        pendingPreset.reset();
    }
    else if (reset)
    {
        params::resetForKit (parameters, *info);
    }
    else if (previous != nullptr && previous->folder == info->folder)
    {
        // The same kit with a slot filled or emptied: pieces may have moved,
        // so their settings move with them (matched by id).
        std::vector<int> from;
        auto moved = info->pieces.size() != previous->pieces.size();

        for (size_t i = 0; i < info->pieces.size(); ++i)
        {
            auto old = -1;

            for (size_t j = 0; j < previous->pieces.size() && old < 0; ++j)
                if (previous->pieces[j].id == info->pieces[i].id)
                    old = (int) j;

            from.push_back (old);
            moved = moved || old != (int) i;
        }

        if (moved)
            params::movePieces (parameters, *info, from);
    }

    // A project from before the current state version, now that its kit is
    // here; and the older preset file it was using, to tell whether it has
    // been changed since.
    migrateLegacyState (*info);

    if (legacyBaseline.has_value() && ! isKitLoading())
    {
        addKitStarts (*legacyBaseline, *info);
        applyPresetBaseline (*legacyBaseline);
        legacyBaseline.reset();
    }

    // Whether or not anything was reset, the audio thread can now use the
    // parameters for this kit.
    if (result.resetToken != 0)
        confirmedResetToken.store (std::max (confirmedResetToken.load(), result.resetToken), std::memory_order_release);

    // The kit was built with the map as it was when the load was requested;
    // send it the map as it is now.
    sendNoteTable();

    // A groove that's previewing carries on, on the new kit.
    sendGroovePattern (false);

    // Slot parameters are named after the kit's pieces and mics; tell the
    // host to re-read the names.
    slotNames.set (info.get());
    updateHostDisplay (ChangeDetails().withParameterInfoChanged (true));
    sendChangeMessage();
}

void LithiumDrumsProcessor::applySelection()
{
    std::shared_ptr<const KitInfo> info;
    juce::String selectId;
    bool fresh = false;

    {
        std::scoped_lock lock (stateMutex);

        if (kitInfo == nullptr || kitLoadPending)
            return;   // wait for the kit; the saved selection stays pending

        info = kitInfo;
        selectId = std::exchange (pendingSelection, {});
        fresh = std::exchange (resetSelection, false);
    }

    // Select the saved piece, or keep the selection if it still fits, or
    // fall back to the snare (or the first piece).
    const auto& pieces = info->pieces;
    auto selected = fresh ? -1 : selection.getSelected();

    for (size_t i = 0; i < pieces.size(); ++i)
        if (selectId.isNotEmpty() && pieces[i].id == selectId)
            selected = (int) i;

    if (! juce::isPositiveAndBelow (selected, (int) pieces.size()))
    {
        selected = 0;

        for (size_t i = 0; i < pieces.size(); ++i)
        {
            if (pieces[i].role == PieceRole::snare)
            {
                selected = (int) i;
                break;
            }
        }
    }

    selection.select (selected);
}

void LithiumDrumsProcessor::timerCallback()
{
    writeHitLog();
    updateRoomIr();
    updateEmulatedRoom();
    updateLatency();

    // Keep the loader's idea of which mics should be in RAM in line with the
    // mute buttons: unmuted mics load straight away, muted ones unload once
    // they've stayed muted for a moment.
    const auto now = juce::Time::getMillisecondCounterHiRes();
    const auto mutes = snapshot.readMicMutes();
    MicMask wanted = 0;

    for (size_t i = 0; i < mutes.size(); ++i)
    {
        if (! mutes[i])
            mutedSince[i] = 0.0;
        else if (mutedSince[i] <= 0.0)
            mutedSince[i] = now;

        if (! mutes[i] || now - mutedSince[i] < unloadAfterMutedMs)
            wanted |= 1u << i;
    }

    // An emulated mic that's on and unmuted hears the kit through its source
    // mics, so those stay loaded even while their own channels are muted.
    if (const auto info = getKitInfo())
    {
        for (const auto role : { MicRole::overheads, MicRole::room })
        {
            const auto slot = info->emulatedSlot (role);

            if (slot >= 0 && parameters.getRawParameterValue (params::emulateParam (role))->load() >= 0.5f && ! mutes[(size_t) slot])
                wanted |= info->emulationSources;
        }
    }

    loader.setWantedMics (wanted);

    bool unsent = false;

    {
        std::scoped_lock lock (stateMutex);
        unsent = noteTableUnsent;
    }

    if (unsent)
        sendNoteTable();

    updateRecording();
    groovePlayer.collectGarbage();

    if (unsentGroovePattern != nullptr)
        groovePlayer.send (unsentGroovePattern);
}

//==============================================================================
void LithiumDrumsProcessor::previewGroove (std::shared_ptr<const grooves::Clip> clip, const juce::String& noteMapId, int clipId)
{
    grooveClip = std::move (clip);
    grooveNoteMap = noteMapId;
    grooveClipId = clipId;
    sendGroovePattern (true);
    groovePlayer.playing = grooveClip != nullptr;
}

void LithiumDrumsProcessor::sendGroovePattern (bool restart)
{
    const auto info = getKitInfo();

    if (grooveClip == nullptr || info == nullptr)
        return;

    // Resolving allocates, so it happens here; the audio thread gets a
    // finished pattern it only has to read.
    auto pattern = std::make_unique<GroovePattern>();
    pattern->lengthBeats = grooveClip->lengthBeats;
    pattern->bpm = grooveClip->bpm;
    pattern->kitSerial = info->serial;
    pattern->clipId = grooveClipId;
    pattern->restart = restart;

    for (const auto& h : grooves::resolve (*grooveClip, MidiMap::factoryMap (grooveNoteMap), *info))
    {
        // Hits pushed ahead of the first bar line play at the end of the
        // loop, just before it comes round again.
        const auto beat = h.beat < 0.0 ? h.beat + pattern->lengthBeats : h.beat;
        pattern->events.push_back ({ beat, (std::int16_t) h.articulation, (std::uint8_t) h.velocity });
    }

    std::stable_sort (pattern->events.begin(), pattern->events.end(),
                      [] (const auto& a, const auto& b) { return a.beat < b.beat; });

    // Only the newest pattern matters, so an unsent older one is simply replaced.
    unsentGroovePattern = std::move (pattern);
    groovePlayer.send (unsentGroovePattern);
}

juce::MidiFile LithiumDrumsProcessor::grooveToMidi (const grooves::Clip& clip, const juce::String& noteMapId, bool isTake) const
{
    const auto info = getKitInfo();
    return grooves::toMidiFile (clip, MidiMap::factoryMap (noteMapId), info.get(), getNoteTable(), isTake);
}

//==============================================================================
bool LithiumDrumsProcessor::startRecording (double bpm, int countInBars)
{
    const auto info = getKitInfo();

    if (isRecording() || info == nullptr)
        return false;

    GrooveRecorder::Settings recording;
    recording.takeId = ++recordingId;
    recording.bpm = bpm;
    recording.countInBars = countInBars;
    recording.followHost = groovePlayer.tempoMode.load() == GrooveTempo::host;
    recording.kitSerial = info->serial;

    if (! grooveRecorder.start (recording))
        return false;

    stopGroove();

    // Every articulation has a note here: the map's own, or a spare.
    const auto numArticulations = info->pieces.empty() ? 0 : info->pieces.back().firstArticulation + (int) info->pieces.back().articulations.size();
    recordingNotes = grooves::notesForArticulations (resolveMidiMap (MidiMap::lithiumStandard(), *info), numArticulations);
    recordedHits.clear();
    recordingStoppedAt = 0.0;
    recordingKit = info;
    return true;
}

void LithiumDrumsProcessor::stopRecording()
{
    if (isRecording() && recordingStoppedAt <= 0.0)
    {
        grooveRecorder.stop();
        recordingStoppedAt = juce::Time::getMillisecondCounterHiRes();
    }
}

void LithiumDrumsProcessor::updateRecording()
{
    if (! isRecording())
        return;

    auto finished = false;

    for (GrooveRecorder::Hit h; ! finished && grooveRecorder.pop (h);)
    {
        if (h.takeId != recordingId)
            continue;   // left over from a take that was given up on

        finished = h.finished;

        if (finished || ! juce::isPositiveAndBelow ((int) h.articulation, (int) recordingNotes.size()))
            continue;

        if (const auto note = recordingNotes[(size_t) h.articulation]; note >= 0)
        {
            const auto [p, local] = pieceAndArticulation (*recordingKit, h.articulation);
            recordedHits.push_back ({ h.beat, note, h.velocity,
                                      p >= 0 ? recordingKit->pieces[(size_t) p].articulations[(size_t) local].traits.openness : -1.0f });
        }
    }

    // The audio may have stopped before it could answer (the device was closed).
    if (! finished && recordingStoppedAt > 0.0)
        finished = juce::Time::getMillisecondCounterHiRes() - recordingStoppedAt > 1000.0;

    if (finished)
        finishTake();
}

void LithiumDrumsProcessor::finishTake()
{
    const auto& recorded = grooveRecorder.getFeedback();
    recordingKit = nullptr;
    ++lastTake.serial;
    lastTake.id = lastTake.error = {};

    if (recordedHits.empty())
    {
        lastTake.error = "Nothing was played, so there's no take to keep.";
        return;
    }

    grooves::RecordedTake take;
    take.hits = std::move (recordedHits);
    take.bpm = recorded.bpm.load();
    take.numerator = recorded.numerator.load();
    take.denominator = recorded.denominator.load();
    recordedHits.clear();

    if (const auto r = grooves::addTake (Settings::getGroovesFolder(), take, lastTake.id); r.failed())
        lastTake.error = "The take couldn't be saved. " + r.getErrorMessage();
}

//==============================================================================
void LithiumDrumsProcessor::setMidiMap (const MidiMap& map, bool modified)
{
    recordMidiMapStep (map, MidiMapEdit::other);

    if (! modified)
    {
        std::scoped_lock lock (stateMutex);
        savedMidiMap = map;
    }

    applyMidiMap (map, modified);
}

void LithiumDrumsProcessor::applyMidiMap (const MidiMap& map, bool modified)
{
    {
        std::scoped_lock lock (stateMutex);
        midiMap = map;
        midiMapModified = modified;
    }

    sendNoteTable();
}

void LithiumDrumsProcessor::changeMidiMap (const MidiMap& map, MidiMapEdit kind)
{
    recordMidiMapStep (map, kind);
    applyMidiMap (map, differsFromSaved (map));
}

bool LithiumDrumsProcessor::differsFromSaved (const MidiMap& map)
{
    {
        std::scoped_lock lock (stateMutex);

        if (savedMidiMap && savedMidiMap->id == map.id)
            return ! savedMidiMap->sameMapping (map);
    }

    // Not read yet (a project was restored, or undo went back to another
    // map). The file is read outside the lock.
    auto saved = midimaps::find (map.id);
    const auto differs = ! saved || ! saved->sameMapping (map);

    std::scoped_lock lock (stateMutex);
    savedMidiMap = std::move (saved);
    return differs;
}

void LithiumDrumsProcessor::refreshSavedMidiMap()
{
    const auto map = getMidiMap();

    if (auto saved = midimaps::find (map.id))
    {
        std::scoped_lock lock (stateMutex);
        midiMapModified = ! saved->sameMapping (map);
        savedMidiMap = std::move (saved);
    }
}

void LithiumDrumsProcessor::relabelMidiMap (const MidiMap& map, bool modified)
{
    {
        std::scoped_lock lock (stateMutex);

        for (auto step = midiMapSteps.rbegin(); step != midiMapSteps.rend() && step->map.id == midiMap.id; ++step)
        {
            step->map.id = map.id;
            step->map.name = map.name;
        }

        savedMidiMap = modified ? std::nullopt : std::optional (map);
    }

    applyMidiMap (map, modified);
}

void LithiumDrumsProcessor::recordMidiMapStep (const MidiMap& next, MidiMapEdit kind)
{
    const auto press = juce::Desktop::getInstance().getMainMouseSource().getLastMouseDownTime();
    const auto dragging = juce::ModifierKeys::currentModifiers.isAnyMouseButtonDown();
    const auto now = juce::Time::getMillisecondCounterHiRes();

    std::scoped_lock lock (stateMutex);

    // A slider being dragged, or turned with the wheel: still the same step,
    // which keeps the map from before the first change.
    if (kind != MidiMapEdit::other && ! midiMapSteps.empty())
    {
        if (auto& last = midiMapSteps.back(); last.kind == kind && last.mousePress == press
                                              && (dragging || now - last.time < UndoHistory::mergeWithinMs))
        {
            last.time = now;

            // Dragged back to where it was: nothing to undo.
            if (last.map.id == next.id && last.map.sameMapping (next))
                midiMapSteps.pop_back();

            return;
        }
    }

    if (midiMap.id == next.id && midiMap.sameMapping (next))
        return;

    midiMapSteps.push_back ({ midiMap, kind, press, now });

    if (midiMapSteps.size() > maxMidiMapSteps)
        midiMapSteps.pop_front();
}

void LithiumDrumsProcessor::undoMidiMap()
{
    MidiMap map;

    {
        std::scoped_lock lock (stateMutex);

        if (midiMapSteps.empty())
            return;

        map = std::move (midiMapSteps.back().map);
        midiMapSteps.pop_back();
    }

    applyMidiMap (map, differsFromSaved (map));
}

void LithiumDrumsProcessor::sendNoteTable()
{
    {
        // Pushed under the state lock: a host may restore state on its own
        // thread while the UI edits the map, and the queue only allows one
        // thread to push at a time. The audio thread, which pops, never
        // takes this lock.
        std::scoped_lock lock (stateMutex);

        if (kitInfo != nullptr)
        {
            noteTable = resolveMidiMap (midiMap, *kitInfo);

            // The queue copies the table, so nothing is shared with the audio
            // thread. If it's full (the map changed many times within one
            // block), the timer sends the newest table a moment later.
            noteTableUnsent = ! noteTableUpdates.push ({ kitInfo->serial, noteTable });
        }
    }

    midiMapBroadcaster.sendChangeMessage();   // asynchronous, so fine from any thread
}

void LithiumDrumsProcessor::editMidiMap (const std::function<void (MidiMap&, const KitInfo&)>& edit)
{
    const auto info = getKitInfo();

    if (info == nullptr)
        return;

    const auto before = editableCopy (getMidiMap(), *info);
    auto map = before;
    edit (map, *info);

    // An edit that changes nothing (learning the note a sound already has)
    // is no change: there's nothing to undo or revert.
    if (! map.sameMapping (before))
        changeMidiMap (map, MidiMapEdit::other);
}

void LithiumDrumsProcessor::learnNote (int note, int articulation)
{
    editMidiMap ([=] (MidiMap& map, const KitInfo& info) { map.assign (entryForArticulation (info, articulation, note)); });
}

void LithiumDrumsProcessor::forgetNote (int note)
{
    editMidiMap ([=] (MidiMap& map, const KitInfo&) { map.remove (note); });
}

void LithiumDrumsProcessor::setFollow (int articulation, Follow follow)
{
    const auto table = getNoteTable();

    editMidiMap ([&] (MidiMap& map, const KitInfo&)
    {
        for (auto& e : map.entries)
            if (table.targets[(size_t) e.note].articulation == articulation)
                e.follow = follow;
    });
}

void LithiumDrumsProcessor::setControllers (const ControllerSettings& controllers)
{
    auto map = getMidiMap();

    if (map.controllers == controllers)
        return;

    map.controllers = controllers;
    changeMidiMap (map, MidiMapEdit::controllers);
}

void LithiumDrumsProcessor::setVelocity (const VelocitySettings& velocity)
{
    auto map = getMidiMap();

    if (map.velocity == velocity)
        return;

    map.velocity = velocity;
    changeMidiMap (map, MidiMapEdit::velocity);
}

//==============================================================================
void LithiumDrumsProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = parameters.copyState();
    params::addRoomIds (state);
    state.setProperty (stateVersion, currentStateVersion, nullptr);
    state.setProperty (stateKitFolder, getKitFolder().getFullPathName(), nullptr);

    // The id finds the kit again if its folder moves (a new kits folder, or
    // a re-import into a content pack).
    if (const auto info = getKitInfo(); info != nullptr && info->folder == getKitFolder())
        state.setProperty (stateKitId, info->id, nullptr);

    // The selection is saved by piece id, which stays right if the kit's
    // piece order ever changes.
    const auto selected = selection.getSelected();

    if (const auto info = getKitInfo(); info != nullptr && juce::isPositiveAndBelow (selected, (int) info->pieces.size()))
        state.setProperty (stateSelectedPiece, info->pieces[(size_t) selected].id, nullptr);

    // The whole map goes into the project, not just its name, so the project
    // plays the same on a machine without that saved map.
    {
        std::scoped_lock lock (stateMutex);
        state.appendChild (swaps::toValueTree (pieceSwaps), nullptr);
        state.setProperty (statePresetFile, presetFile.getFullPathName(), nullptr);
        state.setProperty (stateMidiMap, midiMap.toJson(), nullptr);
        state.setProperty (stateMidiMapModified, midiMapModified, nullptr);

        // FX A/B: which slot is live, and the other one's settings. Kept out
        // of the parameters' state, so presets don't carry it.
        juce::ValueTree ab (stateFxAB);
        ab.setProperty (stateFxSlot, fxSlot, nullptr);

        if (const auto& other = fxSlots[(size_t) (1 - fxSlot)]; other.isValid())
            ab.appendChild (other.createCopy(), nullptr);

        state.appendChild (ab, nullptr);

        auto grooves = grooveState.createCopy();
        grooves.setProperty (grooveTempo, (int) groovePlayer.tempoMode.load(), nullptr);
        grooves.setProperty (grooveCustomBpm, groovePlayer.customBpm.load(), nullptr);
        grooves.setProperty (grooveSpeed, groovePlayer.speed.load(), nullptr);
        grooves.setProperty (grooveLoop, groovePlayer.loop.load(), nullptr);
        state.appendChild (grooves, nullptr);
    }

    if (auto xml = state.createXml())
        copyXmlToBinary (*xml, destData);
}

void LithiumDrumsProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    const auto xml = getXmlFromBinary (data, sizeInBytes);

    if (xml == nullptr || ! xml->hasTagName (parameters.state.getType()))
        return;

    auto state = juce::ValueTree::fromXml (*xml);
    const auto savedFolder = state[stateKitFolder].toString();
    const auto savedId = state[stateKitId].toString();
    const auto selected = state[stateSelectedPiece].toString();
    const auto savedMap = state[stateMidiMap].toString();
    const auto savedMapModified = (bool) state[stateMidiMapModified];

    const auto savedPreset = state[statePresetFile].toString();
    const auto savedVersion = (int) state.getProperty (stateVersion, 1);

    for (const auto& id : { stateVersion, stateKitFolder, stateKitId, stateSelectedPiece, stateMidiMap, stateMidiMapModified, statePresetFile })
        state.removeProperty (id, nullptr);

    // Swapped pieces: projects from before piece swapping have none.
    auto swapsChanged = false;

    {
        auto savedSwaps = swaps::fromValueTree (state.getChildWithName (swaps::treeType));
        state.removeChild (state.getChildWithName (swaps::treeType), nullptr);

        std::scoped_lock lock (stateMutex);
        swapsChanged = savedSwaps != pieceSwaps;
        pieceSwaps = std::move (savedSwaps);
    }

    // FX A/B. The slots are the message thread's: on it (as VST3 hosts
    // restore) they're set at once; from another thread this hops over.
    // Setting them at once also keeps a host that restores state many times
    // in a row from piling up a message per restore.
    if (auto ab = state.getChildWithName (stateFxAB); ab.isValid())
    {
        state.removeChild (ab, nullptr);
        const auto slot = juce::jlimit (0, 1, (int) ab[stateFxSlot]);
        const auto other = ab.getChild (0).createCopy();

        auto restoreFxSlots = [this, slot, other]
        {
            std::scoped_lock lock (stateMutex);
            fxSlot = slot;
            fxSlots[(size_t) slot] = {};
            fxSlots[(size_t) (1 - slot)] = other;
        };

        if (juce::MessageManager::existsAndIsCurrentThread())
            restoreFxSlots();
        else
            juce::MessageManager::callAsync ([safe = juce::WeakReference<LithiumDrumsProcessor> (this), restoreFxSlots]
            {
                if (safe != nullptr)
                    restoreFxSlots();
            });
    }

    // The Grooves page's state isn't a parameter; it's kept apart from them.
    if (auto grooves = state.getChildWithName (grooveState.getType()); grooves.isValid())
    {
        state.removeChild (grooves, nullptr);
        groovePlayer.tempoMode = (GrooveTempo) juce::jlimit (0, 2, (int) grooves.getProperty (grooveTempo, 0));
        groovePlayer.customBpm = juce::jlimit (20.0f, 400.0f, (float) grooves.getProperty (grooveCustomBpm, 120.0f));
        groovePlayer.speed = juce::jlimit (0.5f, 2.0f, (float) grooves.getProperty (grooveSpeed, 1.0f));
        groovePlayer.loop = (bool) grooves.getProperty (grooveLoop, true);

        for (const auto& id : { grooveTempo, grooveCustomBpm, grooveSpeed, grooveLoop })
            grooves.removeProperty (id, nullptr);

        std::scoped_lock lock (stateMutex);
        grooveState.copyPropertiesFrom (grooves, nullptr);
    }

    params::applyRoomIds (state);
    params::addMissing (state, parameters);
    parameters.replaceState (state);

    // Projects saved before MIDI maps existed keep the instance's map.
    if (MidiMap map; savedMap.isNotEmpty() && MidiMap::parse (savedMap, map).wasOk())
    {
        // Like the sound's undo history, the map's starts again with the project.
        {
            std::scoped_lock lock (stateMutex);
            midiMapSteps.clear();
            savedMidiMap.reset();
        }

        applyMidiMap (map, savedMapModified);
    }

    {
        std::scoped_lock lock (stateMutex);
        pendingSelection = selected;
    }

    if (const auto folder = kitlibrary::resolveSavedKit (savedFolder, savedId, settings->getKitsFolder()); folder != juce::File())
    {
        {
            std::scoped_lock lock (stateMutex);
            legacyStateKit = savedVersion < currentStateVersion ? folder : juce::File();
            legacyStateVersion = savedVersion;
        }

        requestKit ({ folder, KitSettings::keep, swapsChanged });
    }

    // The preset the project was using, to tell whether it has been changed
    // since. The preset fields are the message thread's: from another thread
    // this hops over. On the message thread it happens at once, as a host
    // reads the current program straight after restoring the state (and
    // VST3 hosts restore on the message thread).
    auto restorePreset = [this, savedPreset]
    {
        pendingPreset.reset();
        legacyBaseline.reset();
        history.clear();   // a restored project starts a new history
        presetFile = juce::File::isAbsolutePath (savedPreset) ? juce::File (savedPreset) : juce::File();
        presetValues.clear();

        // If the kit was loaded already (the project plays the kit that
        // was playing), nothing else will add its starts.
        const auto info = getKitInfo();
        const auto kitHere = info != nullptr && ! isKitLoading() && info->folder == getKitFolder();

        if (kitHere)
            migrateLegacyState (*info);

        if (presets::Contents contents; presetFile.existsAsFile() && presets::read (presetFile, contents).wasOk())
        {
            params::addMissing (contents.parameters, parameters);

            // An older file's values only mean something with its kit (its
            // piece order, and its starts).
            if (contents.version >= presets::formatVersion || kitHere)
            {
                if (kitHere)
                    addKitStarts (contents, *info);

                applyPresetBaseline (contents);
            }
            else
            {
                legacyBaseline = std::move (contents);
            }
        }

        sendChangeMessage();
    };

    if (juce::MessageManager::existsAndIsCurrentThread())
        restorePreset();
    else
        juce::MessageManager::callAsync ([safe = juce::WeakReference<LithiumDrumsProcessor> (this), restorePreset]
        {
            if (safe != nullptr)
                restorePreset();
        });

    triggerAsyncUpdate();   // applies the saved selection once the kit is there
}

//==============================================================================
void LithiumDrumsProcessor::setPieceSwap (const PieceSwap& swap)
{
    history.recordSound ("Swap piece");

    {
        std::scoped_lock lock (stateMutex);
        auto swaps = pieceSwaps;
        swaps::set (swaps, swap);

        if (swaps == pieceSwaps)
            return;

        pieceSwaps = std::move (swaps);
    }

    requestKit ({ getKitFolder(), KitSettings::keep, true });
}

juce::Result LithiumDrumsProcessor::loadPreset (const juce::File& file)
{
    presets::Contents contents;

    if (const auto r = presets::read (file, contents); r.failed())
        return r;

    params::addMissing (contents.parameters, parameters);
    const auto folder = kitlibrary::resolveSavedKit (contents.kitPath, contents.kitId, settings->getKitsFolder());

    if (folder == juce::File() || ! folder.getChildFile ("kit.json").existsAsFile())
        return juce::Result::fail ("This preset plays " + (contents.kitName.isNotEmpty() ? contents.kitName : contents.kitId)
                                   + ", which isn't installed. Download it in the Library, then load the preset again.");

    history.recordSound ("Load " + presets::nameOf (file));
    presetFile = file;
    presetChanged();
    legacyBaseline.reset();

    {
        // The preset's settings replace a restored project's.
        std::scoped_lock lock (stateMutex);
        legacyStateKit = juce::File();
    }

    // The same kit, with the same pieces: just the settings, at once. (The
    // mixer and EQ smooth their changes, so this doesn't click.)
    const auto info = getKitInfo();
    bool sameKit = false;

    {
        std::scoped_lock lock (stateMutex);
        sameKit = ! kitLoadPending && info != nullptr && info->folder == folder && loadedSwaps == contents.swaps
                  && pieceSwaps == contents.swaps;
    }

    if (sameKit)
    {
        pendingPreset.reset();
        addKitStarts (contents, *info);
        parameters.replaceState (contents.parameters.createCopy());
        applyPresetBaseline (contents);
        sendChangeMessage();
        return juce::Result::ok();
    }

    // Another kit: it loads in the background, with only the mics the
    // preset has unmuted, and the settings go in when it arrives. Until
    // then the current kit plays on as it was.
    MicMask mics = 0;

    for (int m = 0; m < maxMics; ++m)
    {
        const auto mute = contents.parameters.getChildWithProperty ("id", params::micParamId (m, "mute"));

        if (! mute.isValid() || ! (bool) mute["value"])
            mics |= 1u << m;
    }

    {
        std::scoped_lock lock (stateMutex);
        pieceSwaps = contents.swaps;
    }

    auto pending = std::make_unique<PendingPreset>();
    pending->contents = std::move (contents);
    pendingPreset = std::move (pending);
    pendingPreset->resetToken = requestKit ({ folder, KitSettings::preset, true, mics });
    sendChangeMessage();
    return juce::Result::ok();
}

juce::Result LithiumDrumsProcessor::savePreset (const juce::File& file)
{
    if (presets::isFactory (file))
        return juce::Result::fail ("Factory presets can't be overwritten. Save it under another name.");

    const auto info = getKitInfo();

    if (info == nullptr)
        return juce::Result::fail ("Load a kit before saving a preset.");

    presets::Contents contents;
    contents.kitId = info->id;
    contents.kitPath = info->folder.getFullPathName();
    contents.kitName = info->credits.name;
    contents.swaps = getPieceSwaps();
    contents.parameters = parameters.copyState();

    // Saving over a preset keeps its tags and description; a new one saved
    // from another starts with that one's tags (and a factory one's style).
    if (file.existsAsFile())
    {
        const auto details = presets::readDetails (file);
        contents.tags = details.tags;
        contents.description = details.description;
    }
    else if (presetFile.existsAsFile())
    {
        contents.tags = presets::readDetails (presetFile).tags;

        if (const auto style = presetFile.getParentDirectory(); presets::isFactory (presetFile) && style != Settings::getFactoryPresetsFolder())
            contents.tags.insert (0, style.getFileName());
    }

    if (const auto r = presets::write (file, contents); r.failed())
        return r;

    presetFile = file;
    presetChanged();
    pendingPreset.reset();
    legacyBaseline.reset();
    applyPresetBaseline (contents);
    return juce::Result::ok();
}

void LithiumDrumsProcessor::presetChanged()
{
    sendChangeMessage();
    updateHostDisplay (ChangeDetails().withProgramChanged (true));
}

UndoHistory::Callbacks LithiumDrumsProcessor::historyCallbacks()
{
    UndoHistory::Callbacks c;
    c.capture = [this] { return captureSound(); };
    c.restore = [this] (const SoundState& s) { restoreSound (s); };
    c.busy = [this] { return isKitLoading() || isPresetLoading(); };
    return c;
}

SoundState LithiumDrumsProcessor::captureSound() const
{
    SoundState s;
    s.presetFile = presetFile;
    s.presetKitId = presetKitId;
    s.presetSwaps = presetSwaps;
    s.presetValues = presetValues;
    s.roomIrFile = parameters.state[stateRoomIrFile];

    std::scoped_lock lock (stateMutex);
    s.kitFolder = kitFolder;
    s.swaps = pieceSwaps;
    s.fxSlot = fxSlot;
    s.fxSlots = fxSlots;
    return s;
}

void LithiumDrumsProcessor::restoreSound (const SoundState& s)
{
    // The parameters are back already (UndoHistory puts them in first); the
    // kit loads keeping them, as a restored project's does.
    pendingPreset.reset();
    legacyBaseline.reset();
    auto kitChanged = false;

    {
        std::scoped_lock lock (stateMutex);
        legacyStateKit = juce::File();
        kitChanged = s.kitFolder != kitFolder || s.swaps != pieceSwaps;
        pieceSwaps = s.swaps;
        fxSlot = s.fxSlot;
        fxSlots = s.fxSlots;
    }

    if (kitChanged)
        requestKit ({ s.kitFolder, KitSettings::keep, true });

    if (s.roomIrFile != parameters.state[stateRoomIrFile])
    {
        parameters.state.setProperty (stateRoomIrFile, s.roomIrFile, nullptr);
        updateRoomIr();
    }

    // A preset deleted since is no longer the sound's.
    const auto presetHere = s.presetFile.existsAsFile();
    presetFile = presetHere ? s.presetFile : juce::File();
    presetKitId = presetHere ? s.presetKitId : juce::String();
    presetSwaps = presetHere ? s.presetSwaps : PieceSwaps();
    presetValues = presetHere ? s.presetValues : decltype (presetValues)();
    updateLatency();
    presetChanged();
}

int LithiumDrumsProcessor::getCurrentProgram()
{
    for (size_t i = 0; i < factoryPrograms.size(); ++i)
        if (factoryPrograms[i].file == presetFile)
            return (int) i + 1;

    return 0;   // "Custom"
}

const juce::String LithiumDrumsProcessor::getProgramName (int index)
{
    if (index <= 0 || index > (int) factoryPrograms.size())
        return "Custom";

    const auto& entry = factoryPrograms[(size_t) index - 1];
    return entry.group.isNotEmpty() ? entry.group + ": " + entry.name : entry.name;
}

void LithiumDrumsProcessor::setCurrentProgram (int index)
{
    JUCE_ASSERT_MESSAGE_THREAD

    if (index == getCurrentProgram())
        return;

    // "Custom": the sound stays as it is, it just isn't the factory preset
    // any more. (Without this, a host that chose "Custom" would still read
    // the factory preset back as the current program.)
    if (index <= 0 || index > (int) factoryPrograms.size())
    {
        if (getCurrentProgram() != 0)
        {
            presetFile = juce::File();
            presetChanged();
        }

        return;
    }

    const auto& entry = factoryPrograms[(size_t) index - 1];

    if (const auto r = loadPreset (entry.file); r.failed())
    {
        // The sound stays, and the host is told it's still the old program.
        // An open editor shows why; with none open, a message popping up
        // later would only puzzle, so there's none.
        if (getActiveEditor() != nullptr)
            hostPresetError = HostPresetError { entry.name, r.getErrorMessage() };

        presetChanged();
    }
}

void LithiumDrumsProcessor::addKitStarts (presets::Contents& contents, const KitInfo& info)
{
    // Files before version 3 have the pieces in the kit's own order...
    if (contents.version < 3)
        params::moveFromLegacyOrder (contents.parameters, info);

    // ... and version 1 files played a kit preset's own changes inside the kit.
    if (contents.version < 2)
        params::addKitStarts (contents.parameters, parameters, info);

    contents.version = presets::formatVersion;
}

void LithiumDrumsProcessor::migrateLegacyState (const KitInfo& info)
{
    int version = currentStateVersion;

    {
        std::scoped_lock lock (stateMutex);

        if (legacyStateKit == juce::File() || legacyStateKit != info.folder)
            return;

        legacyStateKit = juce::File();
        version = legacyStateVersion;
    }

    // In the order the saves were made in: first the pieces back in the
    // order of the kit as it's loaded now, then the starts by that order.
    auto state = parameters.copyState();

    if (version < 3)
        params::moveFromLegacyOrder (state, info);

    if (version < 2)
        params::addKitStarts (state, parameters, info);

    parameters.replaceState (state);
}

void LithiumDrumsProcessor::applyPresetBaseline (const presets::Contents& contents)
{
    // What "unmodified" means: the preset's kit, its swaps and every
    // parameter's value (see params::addMissing for those it doesn't hold).
    presetKitId = contents.kitId;
    presetSwaps = contents.swaps;
    presetValues.clear();

    for (const auto& child : contents.parameters)
        if (auto* p = parameters.getParameter (child["id"].toString()))
            presetValues.emplace_back (p, p->convertTo0to1 ((float) child["value"]));
}

bool LithiumDrumsProcessor::isPresetModified() const
{
    if (presetFile == juce::File() || pendingPreset != nullptr || isKitLoading())
        return false;

    const auto info = getKitInfo();

    if (info == nullptr || (presetKitId.isNotEmpty() && info->id != presetKitId))
        return true;

    auto sorted = [] (PieceSwaps s)
    {
        std::sort (s.begin(), s.end(), [] (const PieceSwap& a, const PieceSwap& b) { return a.piece < b.piece; });
        return s;
    };

    if (sorted (getPieceSwaps()) != sorted (presetSwaps))
        return true;

    // Normalised values, so one tolerance suits every range.
    return std::any_of (presetValues.begin(), presetValues.end(), [] (const auto& pv)
    {
        return std::abs (pv.first->getValue() - pv.second) > 1.0e-4f;
    });
}

//==============================================================================
void LithiumDrumsProcessor::updateRoomIr()
{
    // The IR choice and Decay are parameters, but changing them means
    // loading or re-trimming an IR, which the loader's thread does; it
    // ignores requests for what it already has.
    const auto choice = juce::roundToInt (parameters.getRawParameterValue (params::roomIr)->load());
    const auto decay = parameters.getRawParameterValue (params::roomDecay)->load() / 100.0f;
    const auto custom = choice >= (int) irs::builtIn().size();

    IrLoader::Request request;
    request.builtIn = custom ? -1 : choice;
    request.file = custom ? getRoomIrFile() : juce::File();
    request.decay = decay;

    // A custom choice with no file yet (picked from the menu before choosing
    // one) keeps the first built-in IR until a file is chosen.
    if (custom && request.file == juce::File())
        request.builtIn = 0;

    irLoader.request (request);
}

void LithiumDrumsProcessor::updateEmulatedRoom()
{
    // As updateRoomIr(): the loader ignores requests for what it already has.
    // The emulated room is always a built-in IR, at its full length.
    IrLoader::Request request;
    request.builtIn = juce::jlimit (0, (int) irs::builtIn().size() - 1,
                                    juce::roundToInt (parameters.getRawParameterValue (params::emulatedRoomIr)->load()));
    emulatedRoomLoader.request (request);
}

void LithiumDrumsProcessor::updateLatency()
{
    // Hosts are told about latency from the message thread, never the audio
    // thread. It only changes when the limiter's lookahead is switched (or
    // the sample rate changes), and hosts re-align the track when it does.
    if (const auto latency = mixer.getLatencySamples (snapshot.readLookahead()); latency != getLatencySamples())
        setLatencySamples (latency);
}

void LithiumDrumsProcessor::setRoomIrFile (const juce::File& file)
{
    history.recordSound ("Room IR file");
    parameters.state.setProperty (stateRoomIrFile, file.getFullPathName(), nullptr);

    if (auto* p = parameters.getParameter (params::roomIr))
    {
        p->beginChangeGesture();
        p->setValueNotifyingHost (p->convertTo0to1 ((float) irs::builtIn().size()));
        p->endChangeGesture();
    }

    updateRoomIr();
}

juce::File LithiumDrumsProcessor::getRoomIrFile() const
{
    const auto path = parameters.state[stateRoomIrFile].toString();
    return juce::File::isAbsolutePath (path) ? juce::File (path) : juce::File();
}

juce::ValueTree LithiumDrumsProcessor::captureFx() const
{
    juce::ValueTree tree ("fx");

    // AudioProcessor's own list of parameters (getParameters() on this class is the APVTS).
    for (auto* p : AudioProcessor::getParameters())
    {
        if (auto* ranged = dynamic_cast<juce::RangedAudioParameter*> (p); ranged != nullptr && params::isFxParameter (ranged->getParameterID()))
        {
            juce::ValueTree child ("PARAM");
            child.setProperty ("id", ranged->getParameterID(), nullptr);
            // In the parameter's own units, as the APVTS saves them, so a
            // range that changes in a later version doesn't move the value.
            child.setProperty ("value", ranged->convertFrom0to1 (ranged->getValue()), nullptr);
            tree.appendChild (child, nullptr);
        }
    }

    tree.setProperty (fxPlainValues, true, nullptr);
    tree.setProperty (stateRoomIrFile, parameters.state[stateRoomIrFile], nullptr);
    params::addRoomIds (tree);
    return tree;
}

void LithiumDrumsProcessor::applyFx (const juce::ValueTree& saved)
{
    parameters.state.setProperty (stateRoomIrFile, saved[stateRoomIrFile], nullptr);

    // Slots saved before 1.0 hold normalized (0..1) values and no IR ids.
    auto tree = saved.createCopy();
    const auto plain = (bool) tree[fxPlainValues];

    if (plain)
        params::applyRoomIds (tree);

    for (const auto& child : tree)
    {
        if (auto* p = parameters.getParameter (child["id"].toString()))
        {
            const auto value = (float) child["value"];
            p->beginChangeGesture();
            p->setValueNotifyingHost (plain ? p->convertTo0to1 (value) : value);
            p->endChangeGesture();
        }
    }

    updateRoomIr();
    updateLatency();
}

void LithiumDrumsProcessor::selectFxSlot (int slot)
{
    slot = juce::jlimit (0, 1, slot);

    if (slot == fxSlot)
        return;

    history.recordSound (slot == 0 ? "Switch to FX A" : "Switch to FX B");

    // The other slot starts as a copy of this one, the first time it's used.
    // (The slots are under the state lock, as hosts may save from other threads.)
    auto leaving = captureFx();
    juce::ValueTree coming;

    {
        std::scoped_lock lock (stateMutex);
        fxSlots[(size_t) fxSlot] = std::move (leaving);
        coming = fxSlots[(size_t) slot];
        fxSlot = slot;
    }

    if (coming.isValid())
        applyFx (coming);
}

void LithiumDrumsProcessor::copyFxSlot()
{
    history.recordSound (fxSlot == 0 ? "Copy FX A to B" : "Copy FX B to A");
    auto live = captureFx();
    std::scoped_lock lock (stateMutex);
    fxSlots[(size_t) (1 - fxSlot)] = std::move (live);
}

juce::AudioProcessorEditor* LithiumDrumsProcessor::createEditor()
{
    return new LithiumDrumsEditor (*this);
}

} // namespace lithium

// JUCE's plugin wrappers call this to create the processor.
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new lithium::LithiumDrumsProcessor();
}
