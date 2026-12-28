#pragma once

#include "PluginProcessor.h"
#include "packs/PackInstaller.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <functional>
#include <optional>
#include <vector>

namespace lithium
{

/** A picture of any kit, loaded or not, from the same renders as the Kit
    tab's stage: each piece in the finish of the kit it was recorded from, and
    the spots without a piece faded, as there. Clicking a drum reports its slot
    and how hard the click hits it, as on the stage.
    While it shows the loaded kit, pieces flash as they're hit. */
class KitPicture final : public juce::Component, public juce::SettableTooltipClient, private juce::Timer
{
public:
    struct Look
    {
        std::array<juce::String, numStageSlots> pieces;   // the kit id whose finish each slot's piece has; empty for no piece
        juce::String ownFinish;                           // the kit's own, for the faded spots without a piece

        bool operator== (const Look&) const = default;
    };

    explicit KitPicture (LithiumDrumsProcessor&);

    /** `loaded` is the loaded kit, if that's the one shown. */
    void show (const Look&, std::shared_ptr<const KitInfo> loaded);

    /** A drum was clicked: its slot and the hit's velocity. */
    std::function<void (StageSlot, int velocity)> onStrike;

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;

    /** The look of a kit from its pieces, all in one finish. */
    static Look lookOf (const KitSummary&, const juce::String& finish);

    /** The look of the loaded kit, with its swapped pieces as they are. */
    static Look lookOf (const KitInfo&);

    /** The look of a kit that isn't installed. */
    static Look lookOf (const packs::CatalogPack&);

private:
    struct Layer
    {
        std::optional<StageSlot> slot;       // none for the stands and other hardware
        juce::String renderKey;
        juce::Image image, flash;            // flash: made the first time it's needed
        bool faded = false;                  // the kit has no piece here
        juce::Rectangle<int> renderRect;     // in render pixels
        juce::Rectangle<float> bounds;       // in this component
        std::uint32_t lastHitCount = 0;
        double flashStartMs = 0.0;
        float flashLevel = 0.0f;
    };

    std::optional<StageSlot> getSlotAt (juce::Point<float>) const;
    std::uint32_t hitsOf (const Layer&) const;
    void startFlash (Layer&);
    void timerCallback() override;

    LithiumDrumsProcessor& processor;
    std::shared_ptr<const KitInfo> kitInfo;
    Look look;
    juce::Image room;
    juce::String litRoom;                    // the room whose light the layers are in
    std::vector<Layer> layers;               // back to front
    float renderScale = 1.0f, stageScale = 1.0f;
    juce::Point<float> stageOrigin;
};

} // namespace lithium
