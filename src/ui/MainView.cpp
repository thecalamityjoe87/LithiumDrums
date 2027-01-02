#include "MainView.h"

#include "Theme.h"

namespace lithium
{

MainView::MainView (LithiumDrumsProcessor& p)
    : header (p),
      libraryPage (p),
      kitPage (p),
      editPage (p),
      mixerPage (p),
      groovesPage (p),
      fxPage (p),
      aboutPanel (p),
      settingsPanel (p),
      midiPanel (p),
      pieceBrowser (p)
{
    header.onTabChanged = [this] (Tab t) { showTab (t); };
    header.onTabClickedAgain = [this] (Tab t)
    {
        // Coming from another tab, Kit keeps the view it was left in; clicked again, it's the stage.
        if (t == Tab::kit)
            kitPage.leaveSlots();
    };
    header.onShowAbout = [this] { showPanel (&aboutPanel); };
    header.onShowDisplay = [this] { showPanel (&displayPanel); };
    header.onShowSettings = [this] { showPanel (&settingsPanel); };
    header.onShowMidi = [this] { showPanel (&midiPanel); };
    header.onPrompt = [this] (PromptPanel::Request r) { showPrompt (std::move (r)); };
    midiPanel.onPrompt = [this] (PromptPanel::Request r) { showPrompt (std::move (r)); };
    prompt.onFinished = [this]
    {
        prompt.setVisible (false);

        // Asked from the MIDI panel: it takes the focus back, for Escape.
        if (midiPanel.isVisible())
            midiPanel.grabKeyboardFocus();
    };
    kitPage.onEditPiece = [this] { header.setTab (Tab::edit); };
    kitPage.onOpenGrooves = [this] { header.setTab (Tab::grooves); };
    kitPage.onBrowsePieces = [this] (int slot)
    {
        pieceBrowser.open (slot);
        showPanel (&pieceBrowser);
    };
    pieceBrowser.onClose = [this] { showPanel (nullptr); };
    pieceBrowser.onOpenLibrary = [this]
    {
        showPanel (nullptr);
        header.setTab (Tab::library);
    };
    kitPage.setGroovesPage (groovesPage);
    mixerPage.onOpenReturn = [this] (params::FxReturn r) { openReturn (r); };

    aboutPanel.onClose = [this] { showPanel (nullptr); };
    settingsPanel.onClose = [this] { showPanel (nullptr); };
    displayPanel.onClose = [this] { showPanel (nullptr); };
    libraryPage.onPrompt = [this] (PromptPanel::Request r) { showPrompt (std::move (r)); };
    libraryPage.onBack = [this] { header.leaveLibrary(); };
    midiPanel.onClose = [this] { showPanel (nullptr); };

    // Importing MIDI grooves: the page picks the folder, the card does the rest.
    groovesPage.onImportFolder = [this] (const juce::File& folder)
    {
        importPanel.showForm (folder);
        showPanel (&importPanel);
    };
    importPanel.onClose = [this] { showPanel (nullptr); };
    importPanel.onImported = [this] (const juce::File& packFolder) { groovesPage.showImportedPack (packFolder); };
    importPanel.onShowPack = [this] (const juce::String& name) { groovesPage.showPack (name); };
    importPanel.onShowStyle = [this] (const juce::String& key) { groovesPage.showStyle (key); };
    importPanel.onChooseFolder = [this] { groovesPage.chooseImportFolder(); };
    settingsPanel.onKitsFolderChanged = [this]
    {
        header.refreshKitBox();

        if (libraryPage.isVisible())
            libraryPage.refresh();
    };

    addAndMakeVisible (header);
    addChildComponent (libraryPage);
    addChildComponent (kitPage);
    addChildComponent (editPage);
    addChildComponent (mixerPage);
    addChildComponent (groovesPage);
    addChildComponent (fxPage);
    addChildComponent (aboutPanel);      // added last, so they sit on top
    addChildComponent (settingsPanel);
    addChildComponent (displayPanel);
    addChildComponent (midiPanel);
    addChildComponent (importPanel);
    addChildComponent (pieceBrowser);
    addChildComponent (prompt);          // over everything, even the other panels

    // Tab moves through the controls, with a visible outline (a mouse click
    // doesn't take the focus, so the outline only shows from the keyboard).
    enableKeyboardNavigation (*this);

    // With no kit installed there's nothing to play yet: start where they're downloaded.
    header.setTab (header.hasKits() ? Tab::kit : Tab::library);
    header.reportFailedUpdate();
}

void MainView::openReturn (params::FxReturn r)
{
    fxPage.selectModule ((int) r);
    header.setTab (Tab::fx);
}

void MainView::showPrompt (PromptPanel::Request request)
{
    prompt.show (std::move (request));
    prompt.setVisible (true);
    prompt.toFront (false);
    prompt.grabKeyboardFocus();
}

void MainView::showPanel (OverlayPanel* panel)
{
    if (panel == &aboutPanel)
        aboutPanel.refresh();
    else if (panel == &settingsPanel)
        settingsPanel.refresh();
    else if (panel == &displayPanel)
        displayPanel.refresh();
    else if (panel == &midiPanel)
        midiPanel.refresh();

    aboutPanel.setVisible (panel == &aboutPanel);
    settingsPanel.setVisible (panel == &settingsPanel);
    displayPanel.setVisible (panel == &displayPanel);
    midiPanel.setVisible (panel == &midiPanel);
    importPanel.setVisible (panel == &importPanel);
    pieceBrowser.setVisible (panel == &pieceBrowser);

    // It takes the focus, for Escape.
    if (panel != nullptr)
        panel->grabKeyboardFocus();
}

bool MainView::goBack()
{
    for (const auto* panel : std::initializer_list<const juce::Component*> { &aboutPanel, &settingsPanel, &displayPanel, &midiPanel, &importPanel, &pieceBrowser, &prompt })
        if (panel->isVisible())
            return false;

    if (libraryPage.isVisible())
    {
        header.leaveLibrary();
        return true;
    }

    return kitPage.isVisible() && kitPage.leaveSlots();
}

void MainView::showTab (Tab t)
{
    if (t == Tab::library)
        libraryPage.setBackDestination (header.getPageBeforeLibrary());

    libraryPage.setVisible (t == Tab::library);
    kitPage.setVisible (t == Tab::kit);
    editPage.setVisible (t == Tab::edit);
    mixerPage.setVisible (t == Tab::mixer);
    groovesPage.setVisible (t == Tab::grooves);
    fxPage.setVisible (t == Tab::fx);
}

void MainView::paint (juce::Graphics& g)
{
    g.fillAll (theme::colours::background);
}

void MainView::resized()
{
    auto area = getLocalBounds();
    header.setBounds (area.removeFromTop (theme::headerHeight));

    for (auto* page : std::initializer_list<juce::Component*> { &libraryPage, &kitPage, &editPage, &mixerPage, &groovesPage, &fxPage })
        page->setBounds (area);

    // The preset group sits over the kit on the Kit tab, on every tab.
    header.setPresetGroupCenter (juce::roundToInt (header.getLocalPoint (&kitPage, juce::Point<float> (kitPage.getKickCenterX(), 0.0f)).x));

    aboutPanel.setBounds (getLocalBounds());
    settingsPanel.setBounds (getLocalBounds());
    displayPanel.setBounds (getLocalBounds());
    midiPanel.setBounds (getLocalBounds());
    importPanel.setBounds (getLocalBounds());
    pieceBrowser.setBounds (getLocalBounds());
    prompt.setBounds (getLocalBounds());
}

} // namespace lithium
