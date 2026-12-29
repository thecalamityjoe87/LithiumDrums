#pragma once

#include "InfoPanels.h"
#include "KitLibrary.h"

namespace lithium
{

/** A window over the UI with every piece your kits have for one of the Kit
    tab's slots, opened by the button in the slot's corner. The pieces are
    pictures on shelves, in their kits' own finishes, with each kit's name
    above its pieces: small kits share a shelf, and a big one scrolls along
    its own. On the right is the chosen piece, with a button for each of its
    hits, to hear it.

    Clicking a piece chooses it and plays it as it was recorded (see
    PiecePreview), harder the closer to the top of its picture; the loaded kit doesn't change until OK, which swaps it into
    the slot (see engine/PieceSwap.h). A double-click only plays it twice, so
    trying pieces out never swaps one in by accident. Left and right go through
    the pieces, up and down through the shelves; Return is OK and Escape is
    Cancel. */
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
    class ArrowButton;
    class KitPieces;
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
        juce::String model() const;     // its make, model and size, if they're known (see PieceGear.h)
        juce::Image picture() const;
    };

    void layoutContent (juce::Rectangle<int>) override;
    void changeListenerCallback (juce::ChangeBroadcaster*) override;

    void findChoices (const kitlibrary::Library&);
    void fillShelves();
    void select (int index, bool play, int velocity = PiecePreview::velocity);
    void step (int delta);
    void stepShelf (int delta);
    std::pair<int, int> findSelected() const;   // its kit's part of the shelves and its place there, or -1s
    void hear (const juce::String& articulationId, int velocity = PiecePreview::velocity);
    void use();

    juce::String swapKey() const;
    int currentChoice() const;          // what the slot plays now: an index into choices, or -1

    LithiumDrumsProcessor& processor;
    std::shared_ptr<const KitInfo> kit; // the loaded one
    int slot = 0;

    std::vector<Choice> choices;        // every piece for the slot
    int selected = -1;                  // an index into them
    juce::Image selectedPicture;

    juce::TextEditor search;
    juce::TextButton moreButton { "Get more kits" };
    juce::Viewport view;
    juce::Component shelfHolder;        // the kits' parent, scrolled by the viewport
    std::vector<std::unique_ptr<KitPieces>> shelves;
    std::vector<std::unique_ptr<HitButton>> hits;
    juce::TextButton okButton { "OK" };

    juce::Rectangle<int> shelfArea, pictureArea, textArea, hitsArea;
};

} // namespace lithium
