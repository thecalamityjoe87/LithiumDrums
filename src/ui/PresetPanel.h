#pragma once

#include "LibraryIndex.h"
#include "PluginProcessor.h"
#include "PresetCollections.h"
#include "RowList.h"

namespace lithium
{

/** The preset box's drop-down: a quick way to another kit or preset from any
    page. Your kits are on the left, with your favorites and own presets under
    them; on the right, the chosen kit as it comes and its presets. It opens
    on the kit that's loaded. Everything else (searching, downloading, sorting
    presets into collections, renaming them) is on the Library page.

    Clicking a preset or kit loads it and closes the panel. The up and down
    arrow keys load presets and leave it open, to try one after another while
    a groove plays; Return closes it. It's shown in a call-out under the
    preset box. The header does the work through the callbacks, so it can ask
    for names and report problems. */
class PresetPanel final : public juce::Component,
                          private juce::KeyListener,
                          private juce::Timer,
                          private juce::ChangeListener
{
public:
    struct Callbacks
    {
        std::function<void (const juce::File&)> loadPreset, loadKit;
        std::function<void()> save, saveAs, openLibrary;
    };

    PresetPanel (LithiumDrumsProcessor&, Callbacks);
    ~PresetPanel() override;

    void paint (juce::Graphics&) override;
    void resized() override;

    static constexpr int width = 540, height = 470;

private:
    using Row = RowList::Row;

    bool keyPressed (const juce::KeyPress& key) override                      { return keyPressed (key, this); }
    bool keyPressed (const juce::KeyPress&, juce::Component*) override;
    void timerCallback() override;
    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void parentHierarchyChanged() override;

    void rebuildScopes();
    void rebuildList (bool scrollToCurrent = true);
    void updateActions();
    void choose (const Row&);

    juce::File shownPreset() const;              // the one marked: about to load, or loaded
    void step (int delta);
    void close();

    LithiumDrumsProcessor& processor;
    Callbacks callbacks;
    LibraryIndex library;
    presets::Collections collections;
    juce::String scope;                          // "library:<pack id>", "favorites" or "yours"
    std::vector<juce::File> listed;              // the listed presets, in order
    juce::File pending;                          // the preset about to be loaded by an arrow key
    std::vector<Row> scopeRows, rows;

    RowList scopeList, list;
    juce::TextButton saveButton { "Save" }, saveAsButton { "Save as..." }, libraryButton { "Open Library" };
};

} // namespace lithium
