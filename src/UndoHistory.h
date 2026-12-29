#pragma once

#include "engine/PieceSwap.h"

#include <juce_audio_processors/juce_audio_processors.h>

#include <array>
#include <deque>
#include <functional>
#include <optional>
#include <utility>
#include <vector>

namespace lithium
{

/** What an undo step brings back besides parameter values: the kit and its
    swapped pieces, the preset the sound came from, the Room's own IR file
    and the FX A/B slots. The processor fills it in and applies it. */
struct SoundState
{
    juce::File kitFolder;
    PieceSwaps swaps;
    juce::File presetFile;
    juce::String presetKitId;
    PieceSwaps presetSwaps;
    std::vector<std::pair<juce::RangedAudioParameter*, float>> presetValues;   // the preset as loaded, to tell if it's modified
    juce::var roomIrFile;
    int fxSlot = 0;
    std::array<juce::ValueTree, 2> fxSlots;

    /** Whether the sound differs. (The preset's baseline goes with its file,
        and the FX slots are replaced, never edited, so comparing them as
        objects is enough.) */
    bool differsFrom (const SoundState& o) const
    {
        return kitFolder != o.kitFolder || swaps != o.swaps || presetFile != o.presetFile || roomIrFile != o.roomIrFile
               || fxSlot != o.fxSlot || fxSlots[0] != o.fxSlots[0] || fxSlots[1] != o.fxSlots[1];
    }
};

/** Undo and redo of the sound: every change made in the editor (a knob
    dragged, a switch flipped, an FX preset) and the bigger ones the
    processor reports (a kit, a preset, a swapped piece, the FX A/B slots).
    Not the MIDI map (which has its own undo, see undoMidiMap()), the grooves
    or the selection, which are the player's setup rather than the sound.

    Changes are recorded from parameter gestures: the editor's controls
    begin and end one around every change, and host automation never does,
    so playing automation back doesn't fill the history. Everything that
    happens in one go (an FX preset setting a dozen parameters, a kit load
    resetting the mixer) is one step: a step stays open until the message
    thread has finished what it was doing and no gesture is still going.
    Nudging one control again within a second adds to the same step, so a
    scroll wheel makes one step, not twenty.

    A step keeps the values from before it; undoing it keeps the values it
    replaces, for redo. Only the parameters the step touched are put back,
    so undoing a fader move leaves automated parameters alone. A step that
    changes the kit or preset keeps every parameter and the SoundState.

    Message thread only. The processor owns it, so the history outlives the
    editor window; a restored project starts a new one. It sends a change
    message when a step is added, undone or redone. */
class UndoHistory final : public juce::ChangeBroadcaster,
                          private juce::AudioProcessorListener,
                          private juce::AsyncUpdater
{
public:
    struct Callbacks
    {
        std::function<SoundState()> capture;
        std::function<void (const SoundState&)> restore;
        std::function<bool()> busy;           // a kit or preset is loading: undo and redo wait
    };

    static constexpr int maxSteps = 100;
    static constexpr double mergeWithinMs = 1000.0;

    UndoHistory (juce::AudioProcessor&, Callbacks);
    ~UndoHistory() override;

    /** Called before the processor changes the sound itself (a kit, a
        preset, a swap). The whole sound is kept, and the step is named
        after the change. */
    void recordSound (const juce::String& name);

    /** Names the step the next parameter changes make (an FX preset, say);
        otherwise it's named after the parameters. */
    void nameNextStep (const juce::String& name);

    bool canUndo() const;
    bool canRedo() const;
    juce::String getUndoName() const       { return undoSteps.empty() ? juce::String() : undoSteps.back().name; }
    juce::String getRedoName() const       { return redoSteps.empty() ? juce::String() : redoSteps.back().name; }

    void undo();
    void redo();

    /** While the returned object lives, parameter changes aren't recorded:
        for what the processor changes by itself as the result of a step
        recorded already (a new kit resetting the mixer when it arrives).
        Undoing that step puts those back too, as it keeps every value. */
    [[nodiscard]] juce::ScopedValueSetter<bool> pause()   { return juce::ScopedValueSetter<bool> (applying, true); }

    /** Records the step being made now, rather than when the message
        thread gets round to it (for the tests, which run no message loop). */
    void flush()                           { handleUpdateNowIfNeeded(); }

    /** Forgets every step (a project was restored). */
    void clear();

    /** A preset file was renamed: steps that bring it back use the new name. */
    void presetRenamed (const juce::File& from, const juce::File& to);

private:
    struct Step
    {
        juce::String name;
        std::vector<std::pair<int, float>> values;   // parameter index, normalized value
        std::optional<SoundState> sound;
        int onlyParameter = -1;                       // the one parameter it changes, for merging; -1 if more
        double time = 0.0;                            // when it was last added to
    };

    void audioProcessorParameterChanged (juce::AudioProcessor*, int, float) override {}
    void audioProcessorChanged (juce::AudioProcessor*, const ChangeDetails&) override {}
    void audioProcessorParameterChangeGestureBegin (juce::AudioProcessor*, int index) override;
    void audioProcessorParameterChangeGestureEnd (juce::AudioProcessor*, int index) override;
    void handleAsyncUpdate() override;

    void openStep();
    void touch (int index);
    void closeStep();
    juce::String nameFor (const std::vector<std::pair<int, float>>& touched) const;
    Step inverseOf (const Step&) const;
    void apply (const Step&);
    void push (std::deque<Step>&, Step);
    float valueOf (int index) const;

    juce::AudioProcessor& processor;
    const juce::Array<juce::AudioProcessorParameter*>& parameters;
    Callbacks callbacks;

    std::deque<Step> undoSteps, redoSteps;

    // The step being recorded.
    std::optional<Step> open;
    std::vector<bool> touched;     // by parameter index, in the open step
    juce::String pendingName;
    int gesturesGoing = 0;
    bool applying = false;         // undoing, redoing or paused: changes aren't recorded
};

} // namespace lithium
