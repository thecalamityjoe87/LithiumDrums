#include "HeaderBar.h"

#include "LithiumLookAndFeel.h"
#include "Logo.h"
#include "ModelPicker.h"
#include "PresetCollections.h"
#include "PresetPanel.h"
#include "Theme.h"

#include <numeric>

namespace lithium
{

namespace
{
    // The logo and tabs are kept narrow, so the preset group fits in the
    // middle of the header between them and the readouts: tall letters,
    // tracked only a little, to fill the header's height without the width.
    constexpr float wordmarkSize = 20.0f;
    constexpr float markSize = 28.0f, markLeft = 20.0f, wordmarkLeft = 58.0f;
    constexpr int wordmarkToTabs = 12, tabPadding = 20;
    constexpr float wordmarkTracking = 0.08f;
    constexpr float tabTracking = 0.06f;
    // CPU, RAM, DISK and POLY: each as wide as its longest value ("100%",
    // "1023 MB", "123 MB/s", "64" in 14 px IBM Plex Mono), with a clear gap
    // between them and before the buttons.
    constexpr std::array<int, 4> readoutWidths { 44, 64, 80, 40 };
    constexpr int readoutGap = 16;
    constexpr int readoutsToButtons = 24;
    constexpr int presetBoxWidth = 208, arrowWidth = 24, randomWidth = 32, libraryWidth = 72, undoWidth = 26;
    constexpr double dropoutHighlightMs = 4000.0;   // how long the disk readout stays red after a dropout
    constexpr int iconSize = 30;
    constexpr int numIcons = 1;

    // The menu's items, by the names the snapshot tool also opens them by.
    const juce::StringArray menuItems { "MIDI mapping", "Display", "Settings", "About and credits" };
    constexpr double midiLightMs = 120.0;   // how long the MIDI light stays on after a note

    juce::String formatBytes (std::size_t bytes)
    {
        const auto mb = (double) bytes / (1024.0 * 1024.0);
        return mb >= 1000.0 ? juce::String (mb / 1024.0, 2) + " GB" : juce::String (juce::roundToInt (mb)) + " MB";
    }
}

//==============================================================================
class HeaderBar::TabButton final : public juce::Button
{
public:
    TabButton (const juce::String& name, Tab t) : juce::Button (name), tab (t)
    {
        setClickingTogglesState (true);
        setRadioGroupId (1);
    }

    int getIdealWidth() const
    {
        return juce::roundToInt (theme::getTrackedTextWidth (getName().toUpperCase(), font(), tabTracking)) + tabPadding;
    }

    void paintButton (juce::Graphics& g, bool isMouseOver, bool) override
    {
        // Spelled out in full: inside a Button, plain "text" would be Button::text.
        const auto& textColour = theme::colours::text;
        const auto active = getToggleState();

        g.setColour (active ? textColour : (isMouseOver ? textColour.withAlpha (0.85f) : theme::colours::textMuted));
        theme::drawTrackedText (g, getName().toUpperCase(), font(), tabTracking,
                                getLocalBounds().toFloat(), juce::Justification::centred);

        if (active)
        {
            g.setColour (theme::colours::accent);
            g.fillRect (getLocalBounds().removeFromBottom (2).reduced (tabPadding / 2 + 2, 0));
        }
    }

    const Tab tab;

private:
    static juce::Font font()      { return theme::label (15.0f, theme::Weight::semibold); }
};

//==============================================================================
/** Undo or redo: a curved arrow turning back to the left (undo) or on to
    the right (redo), in a box like the preset arrows'. */
class HeaderBar::UndoButton final : public juce::Button
{
public:
    explicit UndoButton (bool isRedo) : juce::Button (isRedo ? "Redo" : "Undo"), redo (isRedo) {}

    void paintButton (juce::Graphics& g, bool isMouseOver, bool isDown) override
    {
        getLookAndFeel().drawButtonBackground (g, *this, {}, isMouseOver && isEnabled(), isDown);

        // Drawn as undo, around the center; redo is its mirror image. The
        // arc runs from lower right over the top to the left, where the
        // arrowhead points down.
        const auto c = getLocalBounds().toFloat().getCentre();
        constexpr float r = 5.0f;
        juce::Path arrow;
        arrow.addCentredArc (0.0f, 0.0f, r, r, 0.0f, 2.4f, -juce::MathConstants<float>::halfPi, true);
        arrow.startNewSubPath (-r - 3.0f, -1.5f);
        arrow.lineTo (-r, 1.8f);
        arrow.lineTo (-r + 3.0f, -1.5f);
        arrow.applyTransform (juce::AffineTransform::scale (redo ? -1.0f : 1.0f, 1.0f).translated (c.x, c.y + 0.5f));

        const auto colour = isMouseOver ? theme::colours::text : theme::colours::textMuted;
        g.setColour (isEnabled() ? colour : colour.withMultipliedAlpha (0.4f));
        g.strokePath (arrow, juce::PathStrokeType (1.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }

private:
    const bool redo;
};

//==============================================================================
/** The menu: MIDI mapping, Settings, About. Its ring lights up as notes
    come in, so it doubles as a MIDI activity light: the first thing to
    check when an e-kit seems to do nothing. */
class HeaderBar::MenuButton final : public juce::Button,
                                    private juce::Timer
{
public:
    explicit MenuButton (const EngineFeedback& f) : juce::Button ("Menu"), feedback (f)
    {
        setNewVersion ({});
        seen = feedback.lastNote.load();
        startTimerHz (25);
    }

    /** Marks the button with a dot while there's a new version (empty: none). */
    void setNewVersion (const juce::String& version)
    {
        hasUpdate = version.isNotEmpty();
        setTooltip ((hasUpdate ? "Lithium Drums " + version + " is out.\n" : juce::String())
                    + "MIDI mapping, settings, about and credits. Lights up when MIDI notes come in.");
        repaint();
    }

    void paintButton (juce::Graphics& g, bool isMouseOver, bool isDown) override
    {
        using namespace theme;
        const auto bounds = getLocalBounds().toFloat().reduced (1.0f);
        const auto lit = juce::Time::getMillisecondCounterHiRes() < litUntil;

        g.setColour (isDown ? colours::raisedHigh : (isMouseOver ? colours::raised : colours::panel));
        g.fillEllipse (bounds);
        g.setColour (lit || isMouseOver ? colours::accent : colours::borderStrong);
        g.drawEllipse (bounds, lit ? 2.0f : 1.0f);

        // Three lines: a menu.
        const auto c = bounds.getCentre();
        g.setColour (lit ? colours::accent : (isMouseOver ? colours::text : colours::textMuted));

        for (const auto dy : { -4.5f, 0.0f, 4.5f })
            g.fillRoundedRectangle (juce::Rectangle<float> (12.0f, 1.8f).withCentre ({ c.x, c.y + dy }), 0.9f);

        // The dot for an update, on the ring at the upper right, with a gap
        // around it so it stands apart from the ring when that lights up.
        if (hasUpdate)
        {
            const auto dot = juce::Rectangle<float> (8.0f, 8.0f).withCentre ({ getWidth() - 5.0f, 5.0f });
            g.setColour (colours::panel);
            g.fillEllipse (dot.expanded (2.0f));
            g.setColour (colours::accent);
            g.fillEllipse (dot);
        }
    }

private:
    void timerCallback() override
    {
        const auto now = juce::Time::getMillisecondCounterHiRes();

        if (const auto bits = feedback.lastNote.load (std::memory_order_relaxed); bits != seen)
        {
            seen = bits;
            litUntil = now + midiLightMs;
            wasLit = true;
            repaint();
        }
        else if (wasLit && now >= litUntil)
        {
            wasLit = false;
            repaint();
        }
    }

    const EngineFeedback& feedback;
    std::uint32_t seen = 0;
    double litUntil = 0.0;
    bool wasLit = false, hasUpdate = false;
};

//==============================================================================
/** The preset box: the preset's name (with an asterisk once it's been
    changed) over the kit it plays, with room for the random button at its left. Clicking it opens the menu of presets
    and kits. */
class HeaderBar::PresetBox final : public juce::Button
{
public:
    PresetBox() : juce::Button ("Presets and kits") {}

    void setLines (const juce::String& top, const juce::String& bottom, bool isModified, bool topDimmed)
    {
        if (top != title || bottom != subtitle || isModified != modified || topDimmed != dimmed)
        {
            title = top;
            subtitle = bottom;
            modified = isModified;
            dimmed = topDimmed;
            repaint();
        }
    }

    void paintButton (juce::Graphics& g, bool isMouseOver, bool isDown) override
    {
        using namespace theme;
        const auto bounds = getLocalBounds().toFloat().reduced (0.5f);

        g.setColour (isDown ? colours::raisedHigh.brighter (0.05f) : (isMouseOver ? colours::raisedHigh : colours::raised));
        g.fillRoundedRectangle (bounds, cornerRadius);
        g.setColour (isMouseOver ? colours::borderStrong : colours::border);
        g.drawRoundedRectangle (bounds, cornerRadius, 1.0f);

        if (hasKeyboardFocus (false))
            LithiumLookAndFeel::drawFocusRing (g, bounds, cornerRadius);

        // The chevron, as on the drop-downs.
        const auto cx = bounds.getRight() - 14.0f, cy = bounds.getCentreY();
        juce::Path chevron;
        chevron.startNewSubPath (cx - 4.0f, cy - 2.0f);
        chevron.lineTo (cx, cy + 2.0f);
        chevron.lineTo (cx + 4.0f, cy - 2.0f);
        g.setColour (colours::textMuted);
        g.strokePath (chevron, juce::PathStrokeType (1.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

        // Two lines; long names end in an ellipsis (the tooltip has them whole).
        auto lines = bounds.reduced (0.0f, 3.0f).withTrimmedLeft ((float) randomWidth + 2.0f).withTrimmedRight (28.0f);
        const auto mark = modified ? juce::String (" *") : juce::String();
        const auto titleFont = body (13.5f, Weight::semibold);
        auto top = lines.removeFromTop (lines.getHeight() * 0.55f);

        g.setFont (titleFont);
        const auto markWidth = juce::GlyphArrangement::getStringWidth (titleFont, mark);
        const auto titleWidth = std::min (juce::GlyphArrangement::getStringWidth (titleFont, title) + 1.0f, top.getWidth() - markWidth);
        g.setColour (dimmed ? colours::textMuted : colours::text);
        g.drawText (title, top.removeFromLeft (titleWidth), juce::Justification::bottomLeft, true);
        g.setColour (colours::accent);
        g.drawText (mark, top, juce::Justification::bottomLeft, false);

        g.setColour (colours::textMuted);
        g.setFont (body (11.5f));
        g.drawText (subtitle, lines, juce::Justification::topLeft, true);
    }

private:
    juce::String title, subtitle;
    bool modified = false, dimmed = false;
};

//==============================================================================
HeaderBar::HeaderBar (LithiumDrumsProcessor& p)
    : processor (p),
      presetBox (std::make_unique<PresetBox>()),
      undoButton (std::make_unique<UndoButton> (false)),
      redoButton (std::make_unique<UndoButton> (true)),
      menuButton (std::make_unique<MenuButton> (p.getFeedback()))
{
    const std::pair<const char*, Tab> tabNames[] { { "Kit", Tab::kit }, { "Edit", Tab::edit }, { "Mixer", Tab::mixer },
                                                   { "Grooves", Tab::grooves }, { "FX", Tab::fx } };

    for (const auto& [name, tab] : tabNames)
    {
        auto button = std::make_unique<TabButton> (name, tab);
        button->onClick = [this, b = button.get()]
        {
            // Also called as another tab switches this one off.
            if (! b->getToggleState())
                return;

            if (shownTab != b->tab)
                tabChosen (b->tab);
            else if (onTabClickedAgain)
                onTabClickedAgain (b->tab);
        };
        addAndMakeVisible (*button);
        tabs.push_back (std::move (button));
    }

    presetBox->onClick = [this] { showPresetMenu(); };
    addAndMakeVisible (*presetBox);

    // One of the tabs' group, though it looks like a button: it's lit while
    // the Library is open, and no tab is. A second click goes back.
    libraryButton.setClickingTogglesState (true);
    libraryButton.setRadioGroupId (1);
    libraryButton.setTooltip ("Every kit and preset, and more kits to download");
    libraryButton.onClick = [this]
    {
        // Also called as a tab switches this one off.
        if (! libraryButton.getToggleState())
            return;

        if (shownTab == Tab::library)
            leaveLibrary();
        else
            tabChosen (Tab::library);
    };
    addAndMakeVisible (libraryButton);

    previousPreset.onClick = [this] { stepPreset (-1); };
    nextPreset.onClick = [this] { stepPreset (1); };
    addAndMakeVisible (previousPreset);
    addAndMakeVisible (nextPreset);

    randomPreset.onClick = [this] { loadRandomPreset(); };
    addAndMakeVisible (randomPreset);

    undoButton->onClick = [this] { processor.getUndoHistory().undo(); };
    redoButton->onClick = [this] { processor.getUndoHistory().redo(); };
    addAndMakeVisible (*undoButton);
    addAndMakeVisible (*redoButton);

    menuButton->onClick = [this] { showMainMenu(); };
    addAndMakeVisible (*menuButton);

    processor.addChangeListener (this);
    processor.getUndoHistory().addChangeListener (this);
    installer->addChangeListener (this);
    updateChecker->addChangeListener (this);
    updateChecker->checkIfDue();
    updateMenuButton();
    refreshKitBox();
    updateUndoButtons();
    startTimerHz (4);
}

HeaderBar::~HeaderBar()
{
    updateChecker->removeChangeListener (this);
    installer->removeChangeListener (this);
    processor.getUndoHistory().removeChangeListener (this);
    processor.removeChangeListener (this);
}

void HeaderBar::tabChosen (Tab t)
{
    if (t == Tab::library && shownTab != Tab::library)
        tabBeforeLibrary = shownTab.value_or (Tab::kit);

    shownTab = t;

    if (onTabChanged)
        onTabChanged (t);
}

void HeaderBar::setTab (Tab t)
{
    if (t == Tab::library && shownTab != Tab::library)
        libraryButton.setToggleState (true, juce::sendNotificationSync);

    for (auto& b : tabs)
        if (b->tab == t)
            b->setToggleState (true, juce::sendNotificationSync);
}

void HeaderBar::leaveLibrary()
{
    if (shownTab == Tab::library)
        setTab (tabBeforeLibrary);
}

juce::String HeaderBar::getPageBeforeLibrary() const
{
    if (tabBeforeLibrary == Tab::kit && processor.kitSlotsView)
        return "Pieces";

    for (const auto& b : tabs)
        if (b->tab == tabBeforeLibrary)
            return b->getName();

    return {};
}

//==============================================================================
void HeaderBar::refreshKitBox()
{
    library = kitlibrary::scan (processor.getKitsFolder());
    updatePresetBox();
}

void HeaderBar::updatePresetBox()
{
    const auto current = processor.getKitFolder();
    const auto info = processor.getKitInfo();
    auto kitName = current.getFileName();

    if (const auto* entry = library.find (current))
        kitName = entry->credits().name;

    // Top line: the preset, or the kit when there's no preset. Bottom line:
    // the kit, or what's happening to it.
    const auto presetFile = processor.getPresetFile();
    auto top = presetFile != juce::File() ? presets::nameOf (presetFile) : kitName;
    juce::String bottom = presetFile != juce::File() ? kitName : juce::String ("No preset");
    auto dimmed = false;

    if (processor.isKitLoading())
    {
        // Decoding a big kit into the stream cache takes a while the first
        // time, so say so.
        const auto caching = processor.getKitLoadPhase() == LoadPhase::caching;
        bottom = (caching ? "Caching " : "Loading ") + kitName + "...";
    }
    else if (processor.getKitError().isNotEmpty() && (info == nullptr || info->folder != current))
    {
        bottom = "Kit failed to load: hover for why";
    }
    else if (current == juce::File())
    {
        top = library.kits.empty() ? "No kits installed" : "Choose a kit";
        bottom = library.kits.empty() ? "Download one in the Library" : juce::String();
        dimmed = true;
    }

    presetBox->setLines (top, bottom, processor.isPresetModified(), dimmed);

    // The tooltip carries the details a kit author needs: load errors, or the
    // folder plus any warnings from kit.json.
    auto tooltip = juce::String ("Presets and kits (click for the menu)\n");
    tooltip << (processor.getKitError().isNotEmpty() ? processor.getKitError() : current.getFullPathName());

    if (info != nullptr && ! info->warnings.isEmpty())
        tooltip << "\n" << info->warnings.joinIntoString ("\n");

    presetBox->setTooltip (tooltip);
}

void HeaderBar::showPresetMenu()
{
    PresetPanel::Callbacks callbacks;
    auto safe = juce::Component::SafePointer (this);

    callbacks.loadPreset = [safe] (const juce::File& f) { if (safe != nullptr) safe->loadPreset (f); };
    callbacks.loadKit = [safe] (const juce::File& folder)
    {
        // Choosing a kit starts it with neutral settings and no preset.
        if (safe != nullptr)
        {
            safe->processor.loadKit (folder, true);
            safe->updatePresetBox();
        }
    };
    callbacks.save = [safe]
    {
        if (safe == nullptr)
            return;

        if (const auto r = safe->processor.savePreset (safe->processor.getPresetFile()); r.failed())
            safe->report ("Couldn't save the preset", r.getErrorMessage());

        safe->updatePresetBox();
    };
    callbacks.saveAs = [safe] { if (safe != nullptr) safe->savePresetAs(); };
    callbacks.openLibrary = [safe] { if (safe != nullptr) safe->setTab (Tab::library); };

    // In a call-out pointing at the box; the call-out owns the panel and
    // deletes it when it closes (a click outside, Escape, or a choice).
    if (auto* parent = findOverlayParent (*presetBox))
        juce::CallOutBox::launchAsynchronously (std::make_unique<PresetPanel> (processor, std::move (callbacks)),
                                                parent->getLocalArea (presetBox.get(), presetBox->getLocalBounds()), parent);
}

void HeaderBar::loadPreset (const juce::File& file)
{
    if (const auto r = processor.loadPreset (file); r.failed())
        report ("Couldn't load \"" + presets::nameOf (file) + "\"", r.getErrorMessage());

    updatePresetBox();
}

std::vector<juce::File> HeaderBar::findPlayablePresets()
{
    // Only presets whose kit is installed: the others can't load. With none, it says why.
    const auto kits = kitlibrary::scan (processor.getKitsFolder());
    const auto all = presets::scan();
    std::vector<juce::File> playable;

    for (const auto& e : all)
        if (presets::isKitInstalled (presets::readKit (e.file), kits))
            playable.push_back (e.file);

    if (playable.empty())
    {
        if (all.empty())
            report ("No presets yet", "Save the current sound with Save as... in the preset menu, and it will be here to choose.");
        else
            report ("No presets to choose from", "None of the presets' kits are installed yet. Download a kit in the Library, and its presets will be here.");
    }

    return playable;
}

void HeaderBar::stepPreset (int delta)
{
    const auto all = findPlayablePresets();

    if (all.empty())
        return;

    const auto current = std::find (all.begin(), all.end(), processor.getPresetFile());
    const auto n = (int) all.size();
    const auto next = current == all.end() ? (delta > 0 ? 0 : n - 1) : ((int) (current - all.begin()) + delta + n) % n;
    loadPreset (all[(size_t) next]);
}

void HeaderBar::loadRandomPreset()
{
    auto choices = findPlayablePresets();
    std::erase (choices, processor.getPresetFile());

    if (! choices.empty())
        loadPreset (choices[(size_t) juce::Random::getSystemRandom().nextInt ((int) choices.size())]);
}

void HeaderBar::savePresetAs()
{
    if (! onPrompt)
        return;

    const auto current = processor.getPresetFile();
    PromptPanel::Request request;
    request.title = "Save preset";
    request.message = "A preset keeps the kit, its swapped pieces and every setting of the mixer and the pieces.";
    request.okText = "Save";
    request.withTextField = true;
    request.text = current != juce::File() ? presets::nameOf (current) : (processor.getKitInfo() != nullptr ? processor.getKitInfo()->credits.name : juce::String());
    request.onOk = [safe = juce::Component::SafePointer (this)] (const juce::String& name)
    {
        if (safe == nullptr)
            return;

        const auto file = presets::userFileFor (name);

        if (file == juce::File())
            return safe->report ("Couldn't save the preset", "That name can't be used for a file. Try letters and numbers.");

        auto save = [safe, file]
        {
            if (safe == nullptr)
                return;

            if (const auto r = safe->processor.savePreset (file); r.failed())
                safe->report ("Couldn't save the preset", r.getErrorMessage());

            safe->updatePresetBox();
        };

        if (! file.existsAsFile() || file == safe->processor.getPresetFile())
            return save();

        // Asked from inside the first prompt's callback, after it has closed.
        PromptPanel::Request confirm;
        confirm.title = "Replace preset";
        confirm.message = "There's already a preset called \"" + presets::nameOf (file) + "\". Replace it with the current sound?";
        confirm.okText = "Replace";
        confirm.destructive = true;
        confirm.onOk = [save] (const juce::String&) { save(); };
        safe->onPrompt (confirm);
    };

    onPrompt (request);
}

void HeaderBar::report (const juce::String& title, const juce::String& message)
{
    if (! onPrompt)
        return;

    PromptPanel::Request request;
    request.title = title;
    request.message = message;
    request.cancellable = false;
    onPrompt (request);
}

void HeaderBar::showMainMenu()
{
    // In a call-out pointing at the button, like the preset box's.
    std::vector<MenuPopover::Item> items;

    if (const auto version = updateChecker->getAvailableVersion(); version.isNotEmpty())
        items.push_back ({ "Update available", [safe = juce::Component::SafePointer<HeaderBar> (this)] { if (safe != nullptr) safe->showUpdate(); }, true, true });

    for (const auto& name : menuItems)
        items.push_back ({ name, [safe = juce::Component::SafePointer<HeaderBar> (this), name] { if (safe != nullptr) safe->openMenuItem (name); } });

    // The area it points at has the preset box's top and bottom, so the two
    // hang from the header at the same height.
    const auto target = menuButton->getBounds().withY (presetBox->getY()).withHeight (presetBox->getHeight());

    MenuPopover::show (*this, target, std::move (items), 180);
}

void HeaderBar::showUpdate()
{
    const auto version = updateChecker->getAvailableVersion();

    if (version.isEmpty() || ! onPrompt)
        return;

    using State = UpdateInstaller::State;

    // Downloaded, then "Later"; or being downloaded from another window.
    if (const auto state = updateInstaller->getState(); state == State::ready || state == State::installed)
        return showUpdateReady();
    else if (state == State::downloading)
        return showUpdateDownload();

    // A copy that can't update itself (from a zip, say) gets the download page.
    const bool canInstall = UpdateInstaller::isSupported();

    PromptPanel::Request request;
    request.title = "Software update";
    request.message = "Lithium Drums " + version + " is available.\nYou're using version " LITHIUM_VERSION_STRING "."
                        + (canInstall ? "" : " You can get the new one from the download page.");
    request.okText = canInstall ? "Update" : "Download";
    request.onOk = [safe = juce::Component::SafePointer<HeaderBar> (this), canInstall] (const juce::String&)
    {
        if (! canInstall)
            UpdateChecker::openDownloadPage();
        else if (safe != nullptr)
            safe->showUpdateDownload();
    };
    request.cancelText = "Skip";
    request.onCancelClicked = [version] { juce::SharedResourcePointer<UpdateChecker>()->skip (version); };
    onPrompt (request);
}

void HeaderBar::showUpdateDownload()
{
    if (updateInstaller->getState() != UpdateInstaller::State::downloading)
        updateInstaller->start();

    PromptPanel::Request request;
    request.title = "Downloading update";
    request.message = "Lithium Drums " + updateChecker->getAvailableVersion();
    request.progress = [installer = updateInstaller]() mutable -> std::optional<float>
    {
        if (installer->getState() != UpdateInstaller::State::downloading)
            return std::nullopt;

        return installer->getProgress();
    };
    request.onProgressEnded = [safe = juce::Component::SafePointer<HeaderBar> (this)]
    {
        if (safe == nullptr)
            return;

        const auto state = safe->updateInstaller->getState();

        if (state == UpdateInstaller::State::failed)
            safe->showUpdateProblem (safe->updateInstaller->getError());
        else if (state != UpdateInstaller::State::idle)   // idle: canceled from another window
            safe->showUpdateReady();
    };
    request.onCancelClicked = [installer = updateInstaller]() mutable { installer->cancel(); };
    onPrompt (request);
}

void HeaderBar::showUpdateReady()
{
    const auto version = updateInstaller->getVersion();

    if (updateInstaller->getState() == UpdateInstaller::State::installed)
        return report ("Update installed", "Restart your DAW to start using Lithium Drums " + version + ".");

    const bool standalone = processor.wrapperType == juce::AudioProcessor::wrapperType_Standalone;

    PromptPanel::Request request;
    request.title = "Update ready";
    request.message = "Lithium Drums " + version + " is ready to install.\n";

   #if JUCE_MAC
    request.message += standalone ? "Lithium Drums will close, and the installer will open."
                                  : "The installer will open. Restart your DAW when it has finished.";
    request.okText = "Install";
   #else
    request.message += standalone ? "Lithium Drums will restart to finish the update."
                                  : "The installer will open. Close your DAW before you click Install.";
    request.okText = standalone ? "Restart" : "Install";
   #endif

    request.onOk = [safe = juce::Component::SafePointer<HeaderBar> (this)] (const juce::String&)
    {
        if (safe != nullptr)
            safe->installUpdate();
    };
    request.cancelText = "Later";
    onPrompt (request);
}

void HeaderBar::installUpdate()
{
    const auto version = updateInstaller->getVersion();

    if (! updateInstaller->launch())
        return showUpdateProblem ("The installer couldn't be started.");

    // In a DAW the installer is open now, and the user takes it from there.
    if (processor.wrapperType != juce::AudioProcessor::wrapperType_Standalone)
        return;

    updateChecker->setInstalling (version);

    if (auto* app = juce::JUCEApplicationBase::getInstance())
        app->systemRequestedQuit();
}

void HeaderBar::showUpdateProblem (const juce::String& message)
{
    if (! onPrompt)
        return;

    PromptPanel::Request request;
    request.title = "Update failed";
    request.message = message + " You can also get it from the download page.";
    request.okText = "Download";
    request.onOk = [] (const juce::String&) { UpdateChecker::openDownloadPage(); };
    request.cancelText = "Close";
    onPrompt (request);
}

void HeaderBar::reportFailedUpdate()
{
    if (processor.wrapperType != juce::AudioProcessor::wrapperType_Standalone)
        return;

    if (const auto version = updateChecker->takeFailedInstall(); version.isNotEmpty())
        showUpdateProblem ("Lithium Drums " + version + " wasn't installed. You're still using version " LITHIUM_VERSION_STRING ".");
}

void HeaderBar::updateMenuButton()
{
    menuButton->setNewVersion (updateChecker->getAvailableVersion());
}

bool HeaderBar::openMenuItem (const juce::String& name)
{
    if (name == "Update" && updateChecker->getAvailableVersion().isNotEmpty())
    {
        showUpdate();
        return true;
    }

    const std::function<void()>* actions[] { &onShowMidi, &onShowDisplay, &onShowSettings, &onShowAbout };
    const auto index = menuItems.indexOf (name);

    if (index < 0 || ! *actions[index])
        return false;

    (*actions[index])();
    return true;
}

void HeaderBar::updateUndoButtons()
{
    const auto& history = processor.getUndoHistory();
    undoButton->setEnabled (history.canUndo());
    redoButton->setEnabled (history.canRedo());
    undoButton->setTooltip (history.getUndoName().isNotEmpty() ? "Undo " + history.getUndoName() : "Undo");
    redoButton->setTooltip (history.getRedoName().isNotEmpty() ? "Redo " + history.getRedoName() : "Redo");
}

void HeaderBar::changeListenerCallback (juce::ChangeBroadcaster* source)
{
    if (source == &updateChecker.get())
        return updateMenuButton();

    updateUndoButtons();

    // A step added, undone or redone: nothing else here changes.
    if (source == &processor.getUndoHistory())
        return;

    // A new instance with nothing installed loads a kit as soon as there is one.
    if (source == &installer.get() && processor.getKitInfo() == nullptr && ! processor.isKitLoading())
        if (const auto folder = kitlibrary::findDefaultKit (processor.getKitsFolder()); folder != juce::File())
            processor.loadKit (folder, true);

    // A preset the host chose from its program list that couldn't load.
    if (const auto error = processor.takeHostPresetError())
        report ("Couldn't load \"" + error->preset + "\"", error->message);

    refreshKitBox();
}

void HeaderBar::timerCallback()
{
    const auto newCpu = juce::roundToInt (processor.getCpuLoadPercent());
    const auto newVoices = processor.getFeedback().activeVoices.load (std::memory_order_relaxed);
    const auto newBytes = processor.getSampleMemoryUsage();

    // Disk throughput over the last tick, and whether a voice has had to
    // play silence lately because the disk didn't keep up.
    const auto& stats = processor.getStreamStats();
    const auto now = juce::Time::getMillisecondCounterHiRes();
    const auto bytesRead = stats.bytesRead.load (std::memory_order_relaxed);
    const auto dropouts = stats.dropouts.load (std::memory_order_relaxed);

    if (lastReadTime > 0.0 && now > lastReadTime)
        diskBytesPerSecond = (double) (bytesRead - lastBytesRead) * 1000.0 / (now - lastReadTime);

    if (dropouts != lastDropouts)
        lastDropoutTime = now;

    lastBytesRead = bytesRead;
    lastDropouts = dropouts;
    lastReadTime = now;

    const auto info = processor.getKitInfo();
    streaming = info != nullptr && info->streaming;
    recentDropouts = now - lastDropoutTime < dropoutHighlightMs;

    // The asterisk comes and goes as settings change.
    updatePresetBox();

    // Repainting four numbers is cheap; just do it every tick.
    cpuPercent = newCpu;
    voices = newVoices;
    sampleBytes = newBytes;
    repaint (getReadoutArea());

    const auto loading = processor.isKitLoading();
    const auto newProgress = loading ? processor.getKitLoadProgress() : -1.0f;
    const auto newPhase = processor.getKitLoadPhase();

    if (std::abs (newProgress - loadProgress) > 0.001f)
    {
        loadProgress = newProgress;
        repaint (getProgressArea());
    }

    loadPhase = newPhase;
}

//==============================================================================
float HeaderBar::getWordmarkRight() const
{
    const auto font = theme::label (wordmarkSize, theme::Weight::bold);
    return wordmarkLeft + theme::getTrackedTextWidth ("LITHIUM", font, wordmarkTracking) + 6.0f
           + theme::getTrackedTextWidth ("DRUMS", theme::label (wordmarkSize, theme::Weight::semibold), wordmarkTracking);
}

juce::Rectangle<int> HeaderBar::getReadoutArea() const
{
    const auto width = std::accumulate (readoutWidths.begin(), readoutWidths.end(), 0) + readoutGap * ((int) readoutWidths.size() - 1);
    return getLocalBounds().withTrimmedRight (20 + numIcons * iconSize + (numIcons - 1) * 8 + readoutsToButtons).removeFromRight (width);
}

juce::Rectangle<int> HeaderBar::getReadoutBounds (int index) const
{
    auto area = getReadoutArea();

    for (int i = 0; i < index; ++i)
        area.removeFromLeft (readoutWidths[(size_t) i] + readoutGap);

    return area.withWidth (readoutWidths[(size_t) index]);
}

juce::String HeaderBar::getTooltip()
{
    const auto mouse = getMouseXYRelative();
    int readout = 0;

    while (readout < (int) readoutWidths.size() && ! getReadoutBounds (readout).expanded (readoutGap / 2, 0).contains (mouse))
        ++readout;

    const auto info = processor.getKitInfo();
    const auto& stats = processor.getStreamStats();

    switch (readout)
    {
        case 0:
            return "Audio processing load";

        case 1:
            if (info != nullptr && info->streaming)
                return "Sample data in RAM: " + formatBytes (sampleBytes) + ", of which "
                       + formatBytes (info->streamBufferBytes) + " is stream buffers.\nThe rest of the kit streams from disk; "
                       "fully in RAM it would take " + formatBytes (info->fullMemoryBytes) + ".\nMuted mics are unloaded after a couple of seconds.";

            return "Sample data in RAM. Muted mics are unloaded after a couple of seconds.";

        case 2:
        {
            auto text = streaming ? juce::String ("Reading from the stream cache.")
                                  : juce::String ("This kit is held in RAM, so nothing streams.");
            const auto dropouts = stats.dropouts.load (std::memory_order_relaxed);

            if (dropouts > 0)
                text << "\n" << (juce::int64) dropouts << " dropouts since this instance started ("
                     << juce::String ((double) stats.dropoutFrames.load (std::memory_order_relaxed) / (info != nullptr ? info->sampleRate : 44100.0), 2)
                     << " s of audio played as silence). A larger preload in Settings helps.";

            return text;
        }

        case 3:
            return "Polyphony: how many sounds are playing right now, out of " + juce::String (DrumEngine::numVoices)
                   + ".\nEvery hit is one, and a ringing cymbal keeps its own until it fades.";

        default:
            return {};
    }
}

juce::Rectangle<int> HeaderBar::getProgressArea() const
{
    // A thin bar just under the preset box.
    return presetBox->getBounds().withY (presetBox->getBottom() + 3).withHeight (3).reduced (6, 0);
}

void HeaderBar::paint (juce::Graphics& g)
{
    using namespace theme;

    g.fillAll (colours::panel);
    g.setColour (colours::border);
    g.fillRect (getLocalBounds().removeFromBottom (1));

    logo::drawMark (g, juce::Rectangle<float> (markLeft, 0.0f, markSize, markSize).withCentre ({ markLeft + markSize * 0.5f, (float) getHeight() * 0.5f }),
                    colours::accent, colours::panel);

    const auto boldFont = label (wordmarkSize, Weight::bold);
    const auto lithiumWidth = getTrackedTextWidth ("LITHIUM", boldFont, wordmarkTracking);
    const auto row = juce::Rectangle<float> (wordmarkLeft, 0.0f, 400.0f, (float) getHeight());

    g.setColour (colours::text);
    drawTrackedText (g, "LITHIUM", boldFont, wordmarkTracking, row, juce::Justification::centredLeft);
    g.setColour (colours::textMuted);
    drawTrackedText (g, "DRUMS", label (wordmarkSize, Weight::semibold), wordmarkTracking,
                     row.withTrimmedLeft (lithiumWidth + 6.0f), juce::Justification::centredLeft);

    // Readouts: a small label above a monospaced value.
    const auto diskValue = streaming ? juce::String (diskBytesPerSecond / (1024.0 * 1024.0), diskBytesPerSecond < 10.0 * 1024 * 1024 ? 1 : 0) + " MB/s"
                                     : juce::String ("-");
    const std::tuple<juce::String, juce::String, juce::Colour> readouts[] {
        { "CPU", juce::String (cpuPercent) + "%", colours::text },
        { "RAM", formatBytes (sampleBytes), colours::text },     // sample data; muted mics are unloaded
        { "DISK", diskValue, recentDropouts ? colours::warning : colours::text },
        { "POLY", juce::String (voices), colours::text },
    };

    for (const auto& [i, readout] : juce::enumerate (readouts))
    {
        const auto& [name, value, colour] = readout;
        auto r = getReadoutBounds ((int) i).toFloat().withSizeKeepingCentre ((float) readoutWidths[(size_t) i], 34.0f);
        g.setColour (colours::textMuted);
        drawTrackedText (g, name, label (11.0f, Weight::semibold), 0.12f, r.removeFromTop (14.0f),
                         juce::Justification::centredRight);
        g.setColour (colour);
        g.setFont (mono (14.0f, Weight::medium));
        g.drawText (value, r, juce::Justification::centredRight, false);
    }

    if (loadProgress >= 0.0f)
    {
        const auto bar = getProgressArea().toFloat();
        g.setColour (colours::border);
        g.fillRoundedRectangle (bar, 1.5f);
        g.setColour (colours::accent);
        g.fillRoundedRectangle (bar.withWidth (bar.getWidth() * juce::jlimit (0.02f, 1.0f, loadProgress)), 1.5f);
    }
}

void HeaderBar::setPresetGroupCenter (int x)
{
    if (presetGroupCenter != x)
    {
        presetGroupCenter = x;
        resized();
    }
}

void HeaderBar::resized()
{
    auto x = juce::roundToInt (getWordmarkRight()) + wordmarkToTabs;

    for (auto& t : tabs)
    {
        const auto w = t->getIdealWidth();
        t->setBounds (x, 0, w, getHeight());
        x += w;
    }

    // Undo Redo  ‹ [preset box] ›  Library, all the same height, centered
    // where MainView says (over the kit). (The editor always lays the header out 1280 wide and
    // scales it, so it fits; the limits only keep it clear of the tabs and
    // the readouts if the sizes above ever change.)
    using namespace theme;
    const auto boxHeight = 36;
    const auto room = juce::Range<int> (x + space::lg, getReadoutArea().getX() - space::lg);
    const auto groupWidth = std::min (undoWidth * 2 + space::xs + space::sm
                                          + arrowWidth * 2 + presetBoxWidth + space::xs * 2 + space::sm + libraryWidth,
                                      std::max (0, room.getLength()));
    const auto left = juce::jlimit (room.getStart(), room.getEnd() - groupWidth, presetGroupCenter.value_or (getWidth() / 2) - groupWidth / 2);
    auto middle = juce::Rectangle<int> (left, (getHeight() - boxHeight) / 2, groupWidth, boxHeight);
    undoButton->setBounds (middle.removeFromLeft (undoWidth));
    middle.removeFromLeft (space::xs);
    redoButton->setBounds (middle.removeFromLeft (undoWidth));
    middle.removeFromLeft (space::sm);
    previousPreset.setBounds (middle.removeFromLeft (arrowWidth));
    middle.removeFromLeft (space::xs);
    libraryButton.setBounds (middle.removeFromRight (libraryWidth));
    middle.removeFromRight (space::sm);
    nextPreset.setBounds (middle.removeFromRight (arrowWidth));
    middle.removeFromRight (space::xs);
    presetBox->setBounds (middle);
    randomPreset.setBounds (middle.removeFromLeft (randomWidth));    // inside the box, on top of it

    // The menu, at the right.
    auto icons = getLocalBounds().withTrimmedRight (20).removeFromRight (numIcons * iconSize + (numIcons - 1) * 8);
    menuButton->setBounds (icons.removeFromLeft (iconSize).withSizeKeepingCentre (iconSize, iconSize));
}

} // namespace lithium
