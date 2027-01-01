#include "PluginEditor.h"

#include "ui/KitPicture.h"
#include "ui/KitStage.h"
#include "ui/Logo.h"

namespace lithium
{

namespace
{
    juce::Rectangle<int> windowBoundsAt (int percent)
    {
        return { juce::roundToInt (theme::windowWidth * percent / 100.0), juce::roundToInt (theme::windowHeight * percent / 100.0) };
    }

    /** The largest size, in percent, that fits in an area (if not even the
        smallest does, that). frameHeight is what the window adds to the
        editor's height. */
    int largestSizeIn (juce::Rectangle<float> area, int frameHeight, double hostScale = 1.0)
    {
        const auto fit = std::min (area.getWidth() / (theme::windowWidth * hostScale),
                                   (area.getHeight() - (float) frameHeight) / (theme::windowHeight * hostScale));
        return juce::jlimit (Settings::minWindowSize, Settings::maxWindowSize, (int) std::floor (fit * 100.0));
    }

    /** The saved window size, or the largest that fits on a screen (the
        window may have been sized for a monitor that's gone). */
    int openingSize (int saved, int frameHeight)
    {
        const auto& displays = juce::Desktop::getInstance().getDisplays().displays;

        if (displays.isEmpty())
            return saved;

        auto largest = Settings::minWindowSize;

        for (const auto& display : displays)
            largest = std::max (largest, largestSizeIn (display.userBounds, frameHeight));

        return std::min (saved, largest);
    }

    /** Tells the kit pictures how they're drawn (see KitStage::setDrawnByGpu). */
    void setPicturesDrawnByGpu (juce::Component& root, bool gpu)
    {
        for (auto* child : root.getChildren())
        {
            if (auto* stage = dynamic_cast<KitStage*> (child))
                stage->setDrawnByGpu (gpu);
            else if (auto* picture = dynamic_cast<KitPicture*> (child))
                picture->setDrawnByGpu (gpu);

            setPicturesDrawnByGpu (*child, gpu);
        }
    }
}

LithiumDrumsEditor::LithiumDrumsEditor (LithiumDrumsProcessor& p)
    : AudioProcessorEditor (p), view (p)
{
    // Set on the editor, the LookAndFeel applies to every child component.
    setLookAndFeel (&lookAndFeel);
    addAndMakeVisible (view);

    setResizable (true, true);
    const auto smallest = windowBoundsAt (Settings::minWindowSize);
    const auto largest = windowBoundsAt (Settings::maxWindowSize);
    setResizeLimits (smallest.getWidth(), smallest.getHeight(), largest.getWidth(), largest.getHeight());
    getConstrainer()->setFixedAspectRatio ((double) theme::windowWidth / (double) theme::windowHeight);

    // The app's window doesn't exist yet, so this allows for its title bar
    // and border (34 px on Linux).
    const auto frameHeight = p.wrapperType == juce::AudioProcessor::wrapperType_Standalone ? 40 : 0;
    const auto opening = windowBoundsAt (openingSize (settings->getWindowSize(), frameHeight));
    setSize (opening.getWidth(), opening.getHeight());

    auto& panel = view.getDisplayPanel();
    panel.getWindowSize = [this] { return juce::roundToInt (getWidth() * 100.0 / theme::windowWidth); };
    panel.getLargestWindowSize = [this] { return getLargestWindowSize(); };
    panel.onWindowSizeChosen = [this] (int percent) { setWindowSize (percent); };
    panel.getGpuRendering = [this] { return openGl.isAttached(); };
    panel.onGpuRenderingChosen = [this] (bool on) { setGpuRendering (on); };

    if (DisplayPanel::offersGpu && settings->getGpuRendering())
        setGpuRendering (true);

    // Undo and redo keys reach the editor from whichever control has the
    // keyboard focus. In a DAW the host usually keeps the keyboard (and its
    // own Ctrl+Z), so the header's buttons are the sure way; the standalone
    // app's window takes the focus itself, so the keys always work there.
    if (p.wrapperType == juce::AudioProcessor::wrapperType_Standalone)
        setWantsKeyboardFocus (true);
}

int LithiumDrumsEditor::getLargestWindowSize() const
{
    const auto onScreen = getScreenBounds();
    const auto* display = juce::Desktop::getInstance().getDisplays().getDisplayForRect (onScreen);

    if (display == nullptr || getWidth() <= 0)
        return Settings::maxWindowSize;

    // The app's own window adds its title bar. What a host puts around a
    // plugin isn't known. And a host can scale the editor itself (for the
    // display's scale), so that's measured.
    return largestSizeIn (display->userBounds, standaloneWindow != nullptr ? standaloneWindow->getHeight() - getHeight() : 0,
                          (double) onScreen.getWidth() / getWidth());
}

void LithiumDrumsEditor::setGpuRendering (bool on)
{
    if (on == openGl.isAttached())
        return;

    gpuCheck.stopTimer();

    if (on)
    {
        gpuReady = false;
        openGl.setRenderer (this);
        openGl.setContinuousRepainting (false);

        // The stage's layers, glows and flashes, all kept on the GPU. JUCE's
        // default of 8 MB is less than the room's picture alone.
        openGl.setImageCacheSize (256 * 1024 * 1024);
        openGl.attachTo (*this);
        gpuCheck.startTimer (250);
        gpuWaitStart = juce::Time::getMillisecondCounter();
    }
    else
    {
        openGl.detach();
        openGl.setRenderer (nullptr);
        settings->setGpuRendering (false);
    }

    setPicturesDrawnByGpu (view, on);
    repaint();
}

void LithiumDrumsEditor::checkGpu()
{
    // It's saved only once it works, so a driver that crashes on it doesn't
    // do so again every time the window opens.
    if (gpuReady)
    {
        gpuCheck.stopTimer();
        settings->setGpuRendering (true);
    }
    else if (! isShowing())
    {
        gpuWaitStart = juce::Time::getMillisecondCounter();     // the context waits for the window
    }
    else if (juce::Time::getMillisecondCounter() - gpuWaitStart > 3000)
    {
        setGpuRendering (false);    // no usable OpenGL here: the window would stay blank
    }
}

void LithiumDrumsEditor::setWindowSize (int percent)
{
    settings->setWindowSize (percent);

    // The wrapper sees the editor's new size and asks the host (or, in the
    // standalone app, its window) to follow.
    const auto size = windowBoundsAt (percent);
    setSize (size.getWidth(), size.getHeight());

    // The app's window grows to the right and down, maybe past the screen's
    // edge: move it back in. A host looks after its own windows.
    if (standaloneWindow != nullptr)
        if (const auto* display = juce::Desktop::getInstance().getDisplays().getDisplayForRect (standaloneWindow->getBounds()))
            standaloneWindow->setBounds (standaloneWindow->getBounds().constrainedWithin (display->userBounds.toNearestInt()));
}

bool LithiumDrumsEditor::keyPressed (const juce::KeyPress& key)
{
    // Ctrl+Z / Cmd+Z, and Shift with it or Ctrl+Y to redo. (KeyPress
    // compares letters regardless of case.)
    using juce::ModifierKeys;
    auto& history = static_cast<LithiumDrumsProcessor&> (processor).getUndoHistory();

    if (key == juce::KeyPress ('z', ModifierKeys::commandModifier, 0))
    {
        history.undo();
        return true;
    }

    if (key == juce::KeyPress ('z', ModifierKeys::commandModifier | ModifierKeys::shiftModifier, 0)
        || key == juce::KeyPress ('y', ModifierKeys::commandModifier, 0))
    {
        history.redo();
        return true;
    }

    // Reaches here from any control that has no use for it itself.
    if (key == juce::KeyPress::escapeKey)
        return view.goBack();

    return false;
}

LithiumDrumsEditor::~LithiumDrumsEditor()
{
    // Stops the thread that paints the components, before they go.
    openGl.detach();

    // Components keep a pointer to their LookAndFeel; clear it before the
    // LookAndFeel members are destroyed. The standalone window outlives the
    // editor (the editor goes when the window closes, or when the plugin's
    // settings recreate it), so it gets its default look back.
    if (standaloneWindow != nullptr)
        standaloneWindow->setLookAndFeel (nullptr);

    setLookAndFeel (nullptr);
}

void LithiumDrumsEditor::resized()
{
    const auto scale = (float) getWidth() / (float) theme::windowWidth;
    view.setBounds (0, 0, theme::windowWidth, theme::windowHeight);
    view.setTransform (juce::AffineTransform::scale (scale));
}

void LithiumDrumsEditor::parentHierarchyChanged()
{
    // As a standalone app the editor sits in JUCE's own window. A plugin's
    // window belongs to the host, so it's left alone.
    if (processor.wrapperType != juce::AudioProcessor::wrapperType_Standalone)
        return;

    auto* window = findParentComponentOfClass<juce::DocumentWindow>();

    if (window == nullptr || window == standaloneWindow)
        return;

    standaloneWindow = window;

    // Both wait until the window is built: this runs while JUCE is still
    // putting the window together, before it has its size. Changing the
    // window's LookAndFeel makes it lay its content out again at its
    // current size, which at this point would squeeze the editor to its
    // minimum. And the app icon for the taskbar and window switcher goes to
    // the window system directly (DocumentWindow::setIcon would only draw it
    // in the title bar), which needs the native window to exist.
    juce::MessageManager::callAsync ([editor = juce::Component::SafePointer<LithiumDrumsEditor> (this),
                                      safe = juce::Component::SafePointer<juce::DocumentWindow> (window)]
    {
        if (editor == nullptr || safe == nullptr)
            return;

        const auto bounds = safe->getBounds();
        safe->setLookAndFeel (&editor->titleBarLookAndFeel);
        safe->setBounds (bounds);   // a no-op unless the relayout moved it

        if (auto* peer = safe->getPeer())
            peer->setIcon (logo::renderIcon (256));
    });
}

} // namespace lithium
