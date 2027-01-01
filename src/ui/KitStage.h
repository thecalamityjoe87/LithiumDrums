#pragma once

#include "MachineArt.h"
#include "PluginProcessor.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <map>
#include <optional>
#include <vector>

namespace lithium
{

/** The pre-rendered drum kit: click a piece to select and audition it,
    harder the closer to its top.

    Each of the nine stage slots is its own transparent PNG (see
    assets/renders/stage), drawn back to front over a picture of the room the kit
    stands in (see kitart::roomPicture()).
    The loaded kit's pieces are assigned to slots by role; a slot without a
    piece is drawn dimmed and can't be clicked. Clicks are hit-tested against
    the pixels' alpha, front to back, so a click on a transparent part of one
    piece falls through to whatever is behind it.

    A kit of synthesized sounds is drawn as the drum machine instead: its
    layers are then the machine's keys (see MachineArt.h). */
class KitStage final : public juce::Component,
                       private SelectionModel::Listener,
                       private juce::Timer
{
public:
    explicit KitStage (LithiumDrumsProcessor&);
    ~KitStage() override;

    void setKitInfo (std::shared_ptr<const KitInfo>);

    /** While the first kit loads: draws it as it will be, so the window
        doesn't open on another kit and room. Its pieces can't be clicked yet. */
    void showComingKit();

    /** The front-most slot with a visible pixel at a point in stage
        coordinates, or nothing if the point only hits transparent pixels. */
    std::optional<StageSlot> getSlotAt (juce::Point<float>) const;

    /** The kit piece (index) shown at a point, if any. Dimmed slots don't count. */
    std::optional<int> getPieceAt (juce::Point<float>) const;

    /** How hard a click at a point hits the piece there (see
        kitart::strikeVelocity()), or nothing if there's no piece. */
    std::optional<int> getVelocityAt (juce::Point<float>) const;

    /** Where a slot's piece is drawn, in this component's coordinates. */
    std::optional<juce::Rectangle<float>> getSlotBounds (StageSlot) const;

    /** With the GPU drawing, the scaled picture isn't kept as an image: the
        GPU scales the layers itself, and would have to be sent the whole
        image again after every flash. */
    void setDrawnByGpu (bool gpu)       { setBufferedToImage (! gpu); }

    void paint (juce::Graphics&) override;
    void resized() override;

    /** How much the stage is zoomed in, and on what point (in 1x stage
        coordinates): the kit, bigger, with the room's edges cut off. */
    static constexpr float kitZoom = 1.15f;
    static inline const juce::Point<float> kitCentre { 640.0f, 430.0f };
    void mouseMove (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;

private:
    struct Layer
    {
        struct Look
        {
            juce::Image image, glow, flash;      // glow and flash are made from the image
        };

        std::optional<StageSlot> slot;           // empty for the base layer (stands and floor)
        juce::String renderKey;                  // "kick", "tom1", ...: its file name
        juce::Image image, glow, flash;          // as it's drawn now: in the finish of its piece's kit
        std::map<juce::String, Look> looks;      // by room and finish, made the first time they're needed
        juce::Rectangle<int> renderRect;         // in render pixels (layout.json)
        juce::Rectangle<float> bounds, glowBounds, flashBounds;   // in this component's coordinates
        std::optional<machineart::Key> key;      // a key of the drum machine: no slot, and its flash is its lit picture
        float flashLevel = 0.0f;
        double flashStartMs = 0.0;
        std::uint32_t lastHitCount = 0;
    };

    void loadRenders();
    void showFinishes();
    int pieceIn (const Layer&) const noexcept;
    const Layer* layerAt (juce::Point<float>) const;
    void showMachine (bool);
    void startFlash (Layer&);
    void selectedPieceChanged (int piece) override;
    void timerCallback() override;

    LithiumDrumsProcessor& processor;
    juce::Image room;                            // opaque backdrop, the full stage at render scale
    juce::String litRoom;                        // the room whose light the hardware is in now
    std::vector<Layer> layers;                   // back to front
    std::vector<Layer> otherLayers;              // the drums while the machine is shown, or its keys while they are
    bool machine = false;                        // drawn as the drum machine
    float renderScale = 1.5f;
    float stageScale = 1.0f;                     // 1x stage coordinates to component coordinates
    juce::Point<float> stageOrigin;              // where the stage's top left lands (negative when cropped)
    int glowPadding = 0;
    std::array<int, numStageSlots> slotPiece {};   // the kit piece in each slot, -1 for none
    std::shared_ptr<const KitInfo> kitInfo;
    bool coming = false;                         // kitInfo only describes a kit that's still loading

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (KitStage)
};

} // namespace lithium
