#pragma once

#include "PluginProcessor.h"
#include "Settings.h"
#include "ui/LithiumLookAndFeel.h"
#include "ui/MainView.h"

#include <atomic>

#include <juce_opengl/juce_opengl.h>

namespace lithium
{

/** The plugin window. It lays the UI out once at 1280x800 and scales it with
    an AffineTransform, so every size (and every display scale) looks the
    same; the window keeps a fixed aspect ratio while resizing. It opens at the
    size picked in the Display panel; dragging its corner changes only this window.

    With GPU rendering on, JUCE's OpenGL renderer draws the components: paint()
    then runs on the context's own thread, which holds the message manager's
    lock meanwhile, so it never runs alongside message-thread code. */
class LithiumDrumsEditor final : public juce::AudioProcessorEditor, private juce::OpenGLRenderer
{
public:
    explicit LithiumDrumsEditor (LithiumDrumsProcessor&);
    ~LithiumDrumsEditor() override;

    void resized() override;
    void parentHierarchyChanged() override;
    bool keyPressed (const juce::KeyPress&) override;

    /** Draws with OpenGL, and remembers it if it works. */
    void setGpuRendering (bool);

private:
    // OpenGLRenderer, called on the context's thread. The components are all
    // there is to draw; this only tells that the context works.
    void newOpenGLContextCreated() override     { gpuReady = true; }
    void renderOpenGL() override                {}
    void openGLContextClosing() override        {}

    void checkGpu();
    int getLargestWindowSize() const;
    void setWindowSize (int percent);

    /** For the standalone app's window: JUCE draws that window's title bar
        itself, with the app name (and an icon, if given one) between the
        buttons. The header already says what this is, so the title bar keeps
        only its background and the window buttons. */
    struct BareTitleBarLookAndFeel final : public juce::LookAndFeel_V4
    {
        void drawDocumentWindowTitleBar (juce::DocumentWindow&, juce::Graphics& g, int, int, int, int,
                                         const juce::Image*, bool) override
        {
            g.fillAll (getCurrentColourScheme().getUIColour (ColourScheme::widgetBackground));
        }
    };

    // The LookAndFeels must outlive every component using them, so they are
    // declared first (constructed first, destroyed last).
    juce::SharedResourcePointer<Settings> settings;
    LithiumLookAndFeel lookAndFeel;
    BareTitleBarLookAndFeel titleBarLookAndFeel;
    MainView view;
    juce::TooltipWindow tooltips { this, 600 };
    juce::OpenGLContext openGl;
    std::atomic<bool> gpuReady { false };
    juce::uint32 gpuWaitStart = 0;
    juce::TimedCallback gpuCheck { [this] { checkGpu(); } };
    juce::Component::SafePointer<juce::DocumentWindow> standaloneWindow;   // once it has the icon and the bare title bar
};

} // namespace lithium
