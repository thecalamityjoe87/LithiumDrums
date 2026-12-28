#pragma once

#include "Controls.h"
#include "InfoPanels.h"
#include "KitPicture.h"
#include "LibraryIndex.h"
#include "PresetCollections.h"
#include "RowList.h"
#include "importer/ModeledStrokes.h"
#include "packs/StrokeMaker.h"

#include <optional>

namespace lithium
{

/** The page behind the header's Library button: pick a kit library, see its kit and what it is, and load
    one of its sound presets.

    On the left, what to look at: your kit libraries, the ones you can
    download, your own presets, favorites and collections, and the styles
    (which list presets across every kit). In the middle, the kit: its
    picture (click a drum to hear it), description and credits, with Load,
    Remove or Download. On the right, the presets, with a search over all of
    them and tags; under them the library's plain kits.

    Under Expansions, the Extended Articulations have a page of their own in the same
    places: what they are and a button for each kit in the middle, the strokes
    on the right, to hear by clicking. A kit that has some also says so, with its
    button, on its own page.

    A library that isn't installed looks the same, with its presets grayed, so
    it's clear what a download brings. Choosing a preset loads it and stays on
    the page, to try one after another; so do the up and down arrow keys.
    Right-clicking a preset or a collection renames, sorts or deletes it.

    No tab is lit while it's open, so a back button at the top left names the
    page it was opened from and returns there. So does Escape. */
class LibraryPage final : public juce::Component,
                          private juce::KeyListener,
                          private juce::ChangeListener,
                          private juce::Timer
{
public:
    explicit LibraryPage (LithiumDrumsProcessor&);
    ~LibraryPage() override;

    /** Asks something, or reports a problem, over the whole UI (see PromptPanel). */
    std::function<void (PromptPanel::Request)> onPrompt;

    /** The back button, or Escape in an empty search. */
    std::function<void()> onBack;

    /** Names the page the back button goes to. */
    void setBackDestination (const juce::String& page)    { backButton.setDestination (page); resized(); }

    /** Re-reads the kits and presets. Showing the page does this too. */
    void refresh();

    /** What the left column has chosen: "library:<pack id>", "style:<name>",
        "yours", "favorites", "collection:<name>" or "expansion:strokes". */
    void showScope (const juce::String& newScope);

    void paint (juce::Graphics&) override;
    void resized() override;
    void visibilityChanged() override;

private:
    class Details;
    class StrokesPanel;
    using Row = RowList::Row;

    bool keyPressed (const juce::KeyPress& key) override                      { return keyPressed (key, this); }
    bool keyPressed (const juce::KeyPress&, juce::Component*) override;
    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void timerCallback() override;

    const LibraryIndex::Shelf* shownShelf() const;
    const LibraryIndex::Kit* shownKit() const;
    juce::File shownPreset() const;              // the one marked: about to load, or loaded
    bool inScope (const LibraryIndex::Preset&) const;

    void chooseDefaultScope();
    void lookAt (int shelf, const juce::String& kitName);
    void rebuildScopes();

    // The Extended Articulations expansion.
    bool showingStrokes() const;
    const LibraryIndex::Kit* installedKit (const juce::String& kitId) const;
    void listStrokes();
    void updateStrokes();
    void setStrokes (const juce::String& kitId, bool on);
    void setAllStrokes (bool on);
    void askRemoveStrokes();
    void rebuildList (bool scrollToCurrent = false);
    void updateMiddle();
    void updateInstall();

    void chooseRow (const Row&);
    void loadPreset (const juce::File&);
    void loadKit (const LibraryIndex::Kit&);
    void strike (const KitPicture::Target&, int velocity);
    void step (int delta);
    void mainAction();
    void removeShown();
    void changeCollections (const std::function<void (presets::Collections&)>&);
    void showPresetMenu (const juce::File&);
    void showCollectionMenu (const juce::String& name);
    void askNewCollection (const juce::String& presetKey);
    void renameCollection (const juce::String& name);
    void renamePreset (const juce::File&);
    void deletePreset (const juce::File&);
    void editTags (const juce::File&);
    void report (const juce::String& title, const juce::String& message);

    LithiumDrumsProcessor& processor;
    juce::SharedResourcePointer<packs::Installer> installer;
    juce::SharedResourcePointer<packs::StrokeMaker> strokeMaker;
    LibraryIndex library;
    presets::Collections collections;

    juce::String scope;
    juce::StringArray tags;                      // lit chips: a preset must have every one
    juce::String shelfId, kitName;               // the library and kit in the middle
    juce::String wanted;                         // a preset clicked whose kit isn't installed

    std::vector<Row> scopeRows, rows;
    std::vector<juce::File> listed;              // the listed presets that can load, in order
    int numListed = 0;                           // with those that can't
    juce::File pendingPreset;                    // marked by an arrow key, loaded in a moment

    struct PendingStrike
    {
        juce::File kit;
        KitPicture::Target target;
        int velocity;
    };

    std::optional<PendingStrike> pendingStrike;  // a drum clicked on a kit that has to load first

    BackButton backButton;
    RowList scopeList, list;
    juce::TextEditor search;
    TagChips tagChips;
    KitPicture picture;
    std::unique_ptr<Details> details;
    std::unique_ptr<StrokesPanel> strokesPanel;
    juce::Rectangle<int> scopeCard, middleCard, listCard;

    /** Loads the preset an arrow key stopped on (one shot). */
    struct AuditionTimer final : juce::Timer
    {
        std::function<void()> onTimer;
        void timerCallback() override    { stopTimer(); onTimer(); }
    };

    AuditionTimer auditionTimer;
};

} // namespace lithium
