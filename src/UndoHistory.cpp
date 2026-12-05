#include "UndoHistory.h"

namespace lithium
{

UndoHistory::UndoHistory (juce::AudioProcessor& p, Callbacks c)
    : processor (p),
      parameters (p.getParameters()),
      callbacks (std::move (c))
{
    processor.addListener (this);
}

UndoHistory::~UndoHistory()
{
    processor.removeListener (this);
    cancelPendingUpdate();
}

//==============================================================================
// Recording

void UndoHistory::audioProcessorParameterChangeGestureBegin (juce::AudioProcessor*, int index)
{
    // Gestures come from the editor, on the message thread. Anything else
    // (a host, or undo itself putting values back) isn't recorded.
    if (applying || ! juce::MessageManager::existsAndIsCurrentThread() || ! juce::isPositiveAndBelow (index, parameters.size()))
        return;

    if (! open)
        openStep();

    touch (index);
    ++gesturesGoing;
}

void UndoHistory::audioProcessorParameterChangeGestureEnd (juce::AudioProcessor*, int)
{
    if (applying || ! juce::MessageManager::existsAndIsCurrentThread() || ! open)
        return;

    gesturesGoing = std::max (0, gesturesGoing - 1);

    // Closed once the message thread is done with whatever it's doing, so
    // that changes made together are one step.
    if (gesturesGoing == 0)
        triggerAsyncUpdate();
}

void UndoHistory::recordSound (const juce::String& name)
{
    if (applying)
        return;

    if (! open)
        openStep();

    // Every parameter, as a kit or preset can change any of them. Those the
    // step had touched already keep their earlier values.
    if (! open->sound)
    {
        open->sound = callbacks.capture();

        for (int i = 0; i < parameters.size(); ++i)
            touch (i);
    }

    open->name = name;
    triggerAsyncUpdate();
}

void UndoHistory::nameNextStep (const juce::String& name)
{
    if (open && ! open->sound)
        open->name = name;
    else if (! open)
        pendingName = name;
}

void UndoHistory::openStep()
{
    open = Step {};
    open->name = std::exchange (pendingName, {});
    touched.assign ((size_t) parameters.size(), false);
}

void UndoHistory::touch (int index)
{
    if (touched[(size_t) index])
        return;

    touched[(size_t) index] = true;
    open->values.emplace_back (index, valueOf (index));
}

void UndoHistory::handleAsyncUpdate()
{
    if (open && gesturesGoing == 0)
        closeStep();
}

void UndoHistory::closeStep()
{
    auto step = std::move (*open);
    open.reset();
    gesturesGoing = 0;
    pendingName = {};

    const auto changed = std::any_of (step.values.begin(), step.values.end(), [this] (const auto& v) { return ! juce::exactlyEqual (valueOf (v.first), v.second); })
                         || (step.sound && step.sound->differsFrom (callbacks.capture()));

    if (! changed)
        return;

    if (step.name.isEmpty())
        step.name = nameFor (step.values);

    step.onlyParameter = (! step.sound && step.values.size() == 1) ? step.values.front().first : -1;
    step.time = juce::Time::getMillisecondCounterHiRes();

    // The same control again, straight away: still the same step, which
    // keeps the values from before the first change.
    if (auto& last = undoSteps; step.onlyParameter >= 0 && redoSteps.empty() && ! last.empty()
                                && last.back().onlyParameter == step.onlyParameter && step.time - last.back().time < mergeWithinMs)
        last.back().time = step.time;
    else
        push (undoSteps, std::move (step));

    redoSteps.clear();

    sendChangeMessage();
}

juce::String UndoHistory::nameFor (const std::vector<std::pair<int, float>>& values) const
{
    auto name = [this] (int index) { return parameters[index]->getName (64); };

    if (values.size() == 1)
        return name (values.front().first);

    // Several parameters: the words their names start with, as in "Mixer EQ
    // Band 2" for a band's frequency and gain; or the first and a count.
    auto common = juce::StringArray::fromTokens (name (values.front().first), " ", {});

    for (const auto& [index, value] : values)
    {
        const auto words = juce::StringArray::fromTokens (name (index), " ", {});
        int n = 0;

        while (n < common.size() && n < words.size() && common[n] == words[n])
            ++n;

        common.removeRange (n, common.size() - n);
    }

    if (! common.isEmpty())
        return common.joinIntoString (" ");

    return name (values.front().first) + " and " + juce::String ((int) values.size() - 1) + " more";
}

//==============================================================================
// Undoing

bool UndoHistory::canUndo() const
{
    return ! undoSteps.empty() && ! (callbacks.busy && callbacks.busy());
}

bool UndoHistory::canRedo() const
{
    return ! redoSteps.empty() && ! (callbacks.busy && callbacks.busy());
}

void UndoHistory::undo()
{
    // A change still being recorded is the latest step.
    if (open)
        closeStep();

    if (! canUndo())
        return;

    auto step = std::move (undoSteps.back());
    undoSteps.pop_back();
    push (redoSteps, inverseOf (step));
    apply (step);

    sendChangeMessage();
}

void UndoHistory::redo()
{
    if (open)
        closeStep();

    if (! canRedo())
        return;

    auto step = std::move (redoSteps.back());
    redoSteps.pop_back();
    push (undoSteps, inverseOf (step));
    apply (step);

    sendChangeMessage();
}

UndoHistory::Step UndoHistory::inverseOf (const Step& step) const
{
    // The same parameters (and the sound, if the step has one), as they are now.
    Step inverse;
    inverse.name = step.name;
    inverse.onlyParameter = step.onlyParameter;
    inverse.values.reserve (step.values.size());

    for (const auto& [index, value] : step.values)
        inverse.values.emplace_back (index, valueOf (index));

    if (step.sound)
        inverse.sound = callbacks.capture();

    return inverse;
}

void UndoHistory::apply (const Step& step)
{
    // With gestures, as a control would, so hosts writing automation record
    // the change. The values go in before the sound: the kit loads the mics
    // they leave unmuted.
    const juce::ScopedValueSetter<bool> notRecording (applying, true);

    for (const auto& [index, value] : step.values)
    {
        if (auto* p = parameters[index]; ! juce::exactlyEqual (p->getValue(), value))
        {
            p->beginChangeGesture();
            p->setValueNotifyingHost (value);
            p->endChangeGesture();
        }
    }

    if (step.sound)
        callbacks.restore (*step.sound);
}

void UndoHistory::push (std::deque<Step>& steps, Step step)
{
    steps.push_back (std::move (step));

    while ((int) steps.size() > maxSteps)
        steps.pop_front();
}

float UndoHistory::valueOf (int index) const
{
    return parameters[index]->getValue();
}

//==============================================================================

void UndoHistory::clear()
{
    undoSteps.clear();
    redoSteps.clear();
    open.reset();
    gesturesGoing = 0;
    pendingName = {};
    cancelPendingUpdate();

    sendChangeMessage();
}

void UndoHistory::presetRenamed (const juce::File& from, const juce::File& to)
{
    for (auto* steps : { &undoSteps, &redoSteps })
        for (auto& step : *steps)
            if (step.sound && step.sound->presetFile == from)
                step.sound->presetFile = to;
}

} // namespace lithium
