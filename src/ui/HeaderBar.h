#pragma once

#include "Controls.h"
#include "InfoPanels.h"
#include "KitLibrary.h"
#include "PluginProcessor.h"
#include "PresetPanel.h"
#include "UpdateChecker.h"
#include "UpdateInstaller.h"
#include "packs/PackInstaller.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <optional>

namespace lithium
{

/** The pages. The Library has a button beside the preset box; the others are the tabs. */
enum class Tab { library, kit, edit, mixer, grooves, fx };

/** The 56 px bar across the top: logo, tabs, the preset box (with the kit
    under the preset's name, and its menu of presets and kits), live
    readouts and the MIDI, settings and info buttons. */
class HeaderBar final : public juce::Component,
                        public juce::TooltipClient,
                        private juce::ChangeListener,
                        private juce::Timer
{
public:
    explicit HeaderBar (LithiumDrumsProcessor&);
    ~HeaderBar() override;

    std::function<void (Tab)> onTabChanged;
    std::function<void (Tab)> onTabClickedAgain;    // a click on the tab that's already open
    std::function<void()> onShowAbout, onShowSettings, onShowDisplay, onShowMidi;
    std::function<void (PromptPanel::Request)> onPrompt;   // asks something (a preset's name), or reports a problem
    void setTab (Tab);

    /** From the Library, back to the page it was opened from. */
    void leaveLibrary();

    /** That page's name: a tab's, or Pieces for the Kit tab in that view. */
    juce::String getPageBeforeLibrary() const;

    /** Opens one of the menu's items: "MIDI mapping", "Settings", "About
        and credits", or "Update" when there's a new version. False if there's
        no such item. */
    bool openMenuItem (const juce::String& name);

    /** Says so if an update the standalone app quit for wasn't installed.
        Called once the window is up. */
    void reportFailedUpdate();

    /** Re-reads the kits folder (after it changes). */
    void refreshKitBox();

    /** Whether any kit is installed. */
    bool hasKits() const noexcept    { return ! library.kits.empty(); }

    /** Loads the next (or previous) preset in the menu's order. */
    void stepPreset (int delta);

    /** Loads another preset, any one whose kit is installed. */
    void loadRandomPreset();

    /** Where the middle of the preset group (undo, redo, the preset box and
        Library) goes, in the header's x: over the kit on the Kit tab's stage.
        Until it's set, the header's middle. */
    void setPresetGroupCenter (int x);

    void paint (juce::Graphics&) override;
    void resized() override;

    /** Explains the readout under the mouse. */
    juce::String getTooltip() override;

private:
    class TabButton;
    class UndoButton;
    class MenuButton;
    class PresetBox;

    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void timerCallback() override;
    void updatePresetBox();
    void tabChosen (Tab);
    void updateUndoButtons();
    void showMainMenu();
    void showUpdate();          // the menu's Update: the offer, the download, then installing it
    void showUpdateDownload();
    void showUpdateReady();
    void showUpdateProblem (const juce::String& message);
    void installUpdate();
    void updateMenuButton();
    void showPresetMenu();
    void loadPreset (const juce::File&);
    std::vector<juce::File> findPlayablePresets();
    void savePresetAs();
    void report (const juce::String& title, const juce::String& message);
    juce::Rectangle<int> getReadoutArea() const;
    juce::Rectangle<int> getReadoutBounds (int index) const;
    juce::Rectangle<int> getProgressArea() const;
    float getWordmarkRight() const;

    LithiumDrumsProcessor& processor;
    std::vector<std::unique_ptr<TabButton>> tabs;
    std::unique_ptr<PresetBox> presetBox;
    ChevronButton previousPreset { "Previous preset", ChevronButton::Direction::left };
    ChevronButton nextPreset { "Next preset", ChevronButton::Direction::right };
    RandomButton randomPreset { "Random preset", "Load a random preset from the kits you have", false };
    juce::TextButton libraryButton { "Library" };
    std::optional<Tab> shownTab;                    // none until the first setTab()
    Tab tabBeforeLibrary = Tab::kit;
    std::unique_ptr<UndoButton> undoButton, redoButton;
    std::unique_ptr<MenuButton> menuButton;
    std::optional<int> presetGroupCenter;
    kitlibrary::Library library;
    juce::SharedResourcePointer<packs::Installer> installer;
    juce::SharedResourcePointer<UpdateChecker> updateChecker;
    juce::SharedResourcePointer<UpdateInstaller> updateInstaller;

    int cpuPercent = 0, voices = 0;
    std::size_t sampleBytes = 0;
    float loadProgress = -1.0f;   // -1 while no kit is loading
    LoadPhase loadPhase = LoadPhase::reading;

    // Disk readout: bytes per second, worked out from the stream counters.
    std::uint64_t lastBytesRead = 0, lastDropouts = 0;
    double lastReadTime = 0.0, lastDropoutTime = -1.0e9;
    double diskBytesPerSecond = 0.0;
    bool streaming = false, recentDropouts = false;

};

} // namespace lithium
