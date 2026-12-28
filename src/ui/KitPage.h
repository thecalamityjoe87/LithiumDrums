#pragma once

#include "KitStage.h"
#include "SlotGrid.h"

namespace lithium
{

class GroovesPage;

/** The Kit tab, in one of two views:
      - Stage: the rendered kit, filling the tab. Clicking a piece selects
        and plays it; a card at the bottom left has the selected piece's model,
        volume, mute and solo, and a way to the Edit tab. A card at the
        bottom right plays and stops the groove picked on the Grooves tab.
        The Pieces button at the top right opens the other view.
      - Pieces: a card per piece (see SlotGrid), for building a kit of your
        own by swapping pieces in from other kits. A back button at the top
        left returns to the stage. So do Escape and a click on the Kit tab. */
class KitPage final : public juce::Component, private juce::ChangeListener
{
public:
    explicit KitPage (LithiumDrumsProcessor&);
    ~KitPage() override;

    std::function<void()> onEditPiece;
    std::function<void()> onOpenGrooves;
    std::function<void (int slot)> onBrowsePieces;    // a slot's browse button

    /** The page whose groove selection the stage's groove card plays. */
    void setGroovesPage (GroovesPage&);

    /** Goes from the Pieces view back to the stage. False if it was there already. */
    bool leaveSlots();

    /** The middle of the kick drum on the stage, across this page: the
        kit's visual middle, which the header's preset group lines up with. */
    float getKickCenterX() const;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    class PieceCard;
    class GrooveCard;
    class HihatIndicator;

    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void updateKitInfo();
    void showSlots (bool);

    LithiumDrumsProcessor& processor;
    std::shared_ptr<const KitInfo> shownKit;

    KitStage stage;
    std::unique_ptr<PieceCard> card;
    std::unique_ptr<GrooveCard> grooveCard;
    std::unique_ptr<HihatIndicator> hihat;
    juce::TextButton piecesButton { "Pieces" };  // from Stage to Pieces
    BackButton backButton;                       // from Pieces to Stage
    juce::Viewport slotView;
    SlotGrid slots;
};

/** Placeholder for the tabs that later milestones fill in. */
class ComingSoonPage final : public juce::Component
{
public:
    ComingSoonPage (juce::String title, juce::String description);
    void paint (juce::Graphics&) override;

private:
    juce::String title, description;
};

} // namespace lithium
