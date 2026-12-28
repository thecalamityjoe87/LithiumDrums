#pragma once

#include "InfoPanels.h"
#include "KitLibrary.h"
#include "RowList.h"

namespace lithium
{

/** A window over the UI with every piece your kits have for one of the Kit
    tab's slots, opened by the button in the slot's corner. On the left, which
    kits to look in; in the middle, the pieces, as pictures in their kits' own
    finishes; on the right, the chosen piece and a button for each of its
    hits, to hear it.

    Clicking a piece chooses it and plays it as it was recorded (see
    PiecePreview); the loaded kit doesn't change until OK, which swaps it into
    the slot (see engine/PieceSwap.h). A double-click only plays it twice, so
    trying pieces out never swaps one in by accident. The arrow keys go
    through the pieces, Return is OK and Escape is Cancel. */
class PieceBrowser final : public OverlayPanel, private juce::ChangeListener
{
public:
    explicit PieceBrowser (LithiumDrumsProcessor&);
    ~PieceBrowser() override;

    /** Lists the pieces for a slot (an index into kitslots::all()), with the
        one it plays now chosen. MainView then shows the window. */
    void open (int slot);

    /** Opens the Library page, for downloading more kits. */
    std::function<void()> onOpenLibrary;

    void paint (juce::Graphics&) override;
    bool keyPressed (const juce::KeyPress&) override;

private:
    class Tile;
    class HitButton;

    /** A piece of an installed kit that fits the slot. */
    struct Choice
    {
        KitSummary::Piece piece;
        juce::String kitId, kitName, packId, packName, author;
        juce::File folder;
        int nth = 0;                    // the nth of its role in its kit, for its picture
        bool own = false;               // the loaded kit's own piece for the slot

        juce::String name() const       { return piece.name.isNotEmpty() ? piece.name : piece.id; }
        juce::Image picture() const;
    };

    void layoutContent (juce::Rectangle<int>) override;
    void changeListenerCallback (juce::ChangeBroadcaster*) override;

    void findChoices (const kitlibrary::Library&);
    void showScope (const juce::String&);
    void select (int index, bool play);
    void step (int delta);
    void hear (const juce::String& articulationId);
    void use();

    juce::String swapKey() const;
    int currentChoice() const;          // what the slot plays now: an index into choices, or -1

    LithiumDrumsProcessor& processor;
    std::shared_ptr<const KitInfo> kit; // the loaded one
    int slot = 0;

    std::vector<Choice> choices;        // every piece for the slot
    int selected = -1;                  // an index into them
    juce::Image selectedPicture;

    juce::String scope { "all" };       // "all", or "pack:<id>"
    std::vector<RowList::Row> scopeRows;
    RowList scopeList;

    juce::Viewport view;
    juce::Component grid;               // the tiles' parent, scrolled by the viewport
    std::vector<std::unique_ptr<Tile>> tiles;
    std::vector<std::unique_ptr<HitButton>> hits;
    juce::TextButton okButton { "OK" };

    juce::Rectangle<int> gridArea, sideArea, hitsArea;
};

} // namespace lithium
