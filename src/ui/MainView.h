#pragma once

#include "EditPage.h"
#include "FxPage.h"
#include "GrooveImportPanel.h"
#include "GroovesPage.h"
#include "HeaderBar.h"
#include "InfoPanels.h"
#include "KitPage.h"
#include "LibraryPage.h"
#include "MidiPanel.h"
#include "MixerPage.h"
#include "PieceBrowser.h"

namespace lithium
{

/** The whole UI, laid out at 1280x800. The editor scales it as one piece. */
class MainView final : public juce::Component
{
public:
    explicit MainView (LithiumDrumsProcessor&);

    void showTab (Tab);

    /** Escape: from the Library back to the page before it, or from Pieces to
        the stage. False if there's nothing to go back from, or a panel is
        open on top (which Escape closes by itself). */
    bool goBack();

    void paint (juce::Graphics&) override;
    void resized() override;

    /** Asks something over the whole UI (see PromptPanel). */
    void showPrompt (PromptPanel::Request);

    /** For the editor, which owns the window the panel is about. */
    DisplayPanel& getDisplayPanel() noexcept        { return displayPanel; }

private:
    void showPanel (OverlayPanel*);
    void openReturn (params::FxReturn);

    HeaderBar header;
    LibraryPage libraryPage;
    KitPage kitPage;
    EditPage editPage;
    MixerPage mixerPage;
    GroovesPage groovesPage;
    FxPage fxPage;
    AboutPanel aboutPanel;
    SettingsPanel settingsPanel;
    DisplayPanel displayPanel;
    MidiPanel midiPanel;
    GrooveImportPanel importPanel;
    PieceBrowser pieceBrowser;
    PromptPanel prompt;
};

} // namespace lithium
