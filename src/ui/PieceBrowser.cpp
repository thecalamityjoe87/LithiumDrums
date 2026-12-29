#include "PieceBrowser.h"

#include "KitArt.h"
#include "PieceGear.h"
#include "SlotGrid.h"
#include "Theme.h"
#include "engine/PieceSwap.h"

#include <limits>

namespace lithium
{

namespace
{
    constexpr int windowWidth = 1160, windowHeight = 690;
    constexpr int titleHeight = 68, chosenWidth = 304;
    constexpr int kitNameHeight = 34, kitPadding = 8, tileHeight = 180, shelfGap = 10;
    constexpr int shelfHeight = kitNameHeight + tileHeight + kitPadding;
    constexpr int arrowWidth = 26;
    constexpr int pictureHeight = 168, nameHeight = 26, detailHeight = 19, numDetails = 4;
    constexpr int kitGap = 12;                      // between kits that share a shelf
    constexpr int columns = 4, tileGap = 6;         // the pieces side by side on a shelf
    constexpr int hitColumns = 2, hitsHeadingHeight = 32;

    /** A card like the Edit and Mixer pages' (see Module). */
    void drawCard (juce::Graphics& g, juce::Rectangle<int> area)
    {
        const auto bounds = area.toFloat();
        g.setColour (theme::colours::raised);
        g.fillRoundedRectangle (bounds, 8.0f);
        g.setColour (theme::colours::border);
        g.drawRoundedRectangle (bounds.reduced (0.5f), 8.0f, 1.0f);
    }
}

juce::String PieceBrowser::Choice::model() const
{
    return gear::modelOf (kitId, piece.id);
}

juce::Image PieceBrowser::Choice::picture() const
{
    return SlotGrid::pictureFor (kitId, piece.role, piece.id, piece.name, nth);
}

//==============================================================================
/** A piece on a shelf: its picture, its name and its kit. */
class PieceBrowser::Tile final : public juce::Button
{
public:
    Tile (const Choice& c, int choiceIndex, bool isCurrent)
        : juce::Button (c.kitName + " " + c.name()), index (choiceIndex), choice (c), current (isCurrent)
    {
        // The window keeps the keyboard, for its arrow keys.
        setWantsKeyboardFocus (false);
        setMouseClickGrabsKeyboardFocus (false);
        setMouseCursor (juce::MouseCursor::PointingHandCursor);
        setTooltip (choice.name() + ", " + choice.kitName + (current ? "\nIn this slot now." : "") + "\nClick to hear it (harder toward the top), then OK to use it.");
    }

    /** How hard the last click hit the piece: an ordinary hit on its name. */
    int getVelocity() const noexcept    { return velocity; }

    void mouseDown (const juce::MouseEvent& e) override
    {
        velocity = picture.isValid() && getPictureArea().contains (e.position)
                     ? kitart::strikeVelocity (picture, getPictureBounds(), e.position.y)
                     : PiecePreview::velocity;
        juce::Button::mouseDown (e);
    }

    void setChosen (bool c)
    {
        if (chosen != c)
        {
            chosen = c;
            repaint();
        }
    }

    void paintButton (juce::Graphics& g, bool isMouseOver, bool) override
    {
        using namespace theme;
        const auto bounds = getLocalBounds().toFloat().reduced (1.0f);
        g.setColour (chosen ? colours::raisedHigh : isMouseOver ? colours::panel : colours::background);
        g.fillRoundedRectangle (bounds, cornerRadius);

        if (chosen || isMouseOver)
        {
            g.setColour (chosen ? colours::accent : colours::borderStrong);
            g.drawRoundedRectangle (bounds, cornerRadius, chosen ? 1.5f : 1.0f);
        }

        auto area = getContentArea();
        auto lines = area.removeFromBottom (nameLineHeight + modelLineHeight + kitLineHeight);
        g.setColour (colours::text);
        g.setFont (body (13.5f, Weight::medium));
        g.drawText (choice.name(), lines.removeFromTop (nameLineHeight), juce::Justification::centred, true);

        // The model and the kit under the name. Without a model, the kit moves up.
        g.setColour (colours::textMuted);

        if (const auto model = choice.model(); model.isNotEmpty())
        {
            g.setFont (body (11.0f));
            g.drawFittedText (model, lines.removeFromTop (modelLineHeight), juce::Justification::centred, 1, 0.75f);
        }

        g.setFont (body (type::small));
        g.drawText (choice.kitName, lines.removeFromTop (kitLineHeight), juce::Justification::centred, true);

        // Read when it's first seen: an Extra slot lists every piece there is.
        if (std::exchange (pictureRead, true) == false)
            picture = choice.picture();

        if (picture.isValid())
        {
            g.setImageResamplingQuality (juce::Graphics::highResamplingQuality);
            g.drawImage (picture, getPictureBounds(), juce::RectanglePlacement::centred);
        }

        // The one in the slot now has a dot, as in the drop-down.
        if (current)
        {
            g.setColour (colours::accent);
            g.fillEllipse (bounds.getX() + 9.0f, bounds.getY() + 9.0f, 7.0f, 7.0f);
        }
    }

    const int index;                    // into PieceBrowser::choices

private:
    static constexpr int nameLineHeight = 18, modelLineHeight = 15, kitLineHeight = 16;

    juce::Rectangle<int> getContentArea() const     { return getLocalBounds().reduced (theme::space::sm, 7); }

    /** The room above the names, and where the picture is drawn in it. */
    juce::Rectangle<float> getPictureArea() const
    {
        return getContentArea().withTrimmedBottom (nameLineHeight + modelLineHeight + kitLineHeight).toFloat().reduced (4.0f);
    }

    juce::Rectangle<float> getPictureBounds() const
    {
        return juce::RectanglePlacement (juce::RectanglePlacement::centred | juce::RectanglePlacement::onlyReduceInSize)
                   .appliedTo (picture.getBounds().toFloat(), getPictureArea());
    }

    const Choice& choice;               // PieceBrowser clears its tiles before its choices
    const bool current;
    bool chosen = false, pictureRead = false;
    juce::Image picture;
    int velocity = PiecePreview::velocity;
};

//==============================================================================
/** Plays one of the chosen piece's hits. */
class PieceBrowser::HitButton final : public juce::Button
{
public:
    explicit HitButton (const juce::String& name) : juce::Button (name)
    {
        setMouseClickGrabsKeyboardFocus (false);
        setMouseCursor (juce::MouseCursor::PointingHandCursor);
        setTooltip ("Play " + name);
    }

    void paintButton (juce::Graphics& g, bool isMouseOver, bool isDown) override
    {
        using namespace theme;
        const auto bounds = getLocalBounds().toFloat().reduced (0.5f);
        g.setColour (isDown ? colours::raisedHigh.brighter (0.05f) : isMouseOver ? colours::raisedHigh : colours::raised);
        g.fillRoundedRectangle (bounds, cornerRadius);
        g.setColour (isMouseOver || hasKeyboardFocus (false) ? colours::accent : colours::borderStrong);
        g.drawRoundedRectangle (bounds, cornerRadius, 1.0f);

        auto area = bounds.reduced (9.0f, 0.0f);
        const auto middle = area.removeFromLeft (14.0f).getCentre();
        juce::Path triangle;
        triangle.addTriangle (middle.x - 5.0f, middle.y - 5.0f, middle.x - 5.0f, middle.y + 5.0f, middle.x + 3.5f, middle.y);
        g.setColour (isMouseOver ? colours::accent : colours::textMuted);
        g.fillPath (triangle);
        g.setColour (colours::text);
        g.setFont (body (type::small, Weight::medium));
        g.drawText (getName(), area, juce::Justification::centredLeft, true);
    }
};

//==============================================================================
/** Shows a big kit's next or previous pieces. */
class PieceBrowser::ArrowButton final : public juce::Button
{
public:
    explicit ArrowButton (bool pointsRight) : juce::Button (pointsRight ? "Next pieces" : "Previous pieces"), right (pointsRight)
    {
        setWantsKeyboardFocus (false);
        setMouseClickGrabsKeyboardFocus (false);
        setMouseCursor (juce::MouseCursor::PointingHandCursor);
        setTooltip (getName());
    }

    void paintButton (juce::Graphics& g, bool isMouseOver, bool) override
    {
        using namespace theme;
        const auto bounds = getLocalBounds().toFloat().reduced (2.0f);

        if (isMouseOver && isEnabled())
        {
            g.setColour (colours::raisedHigh);
            g.fillRoundedRectangle (bounds, cornerRadius);
        }

        const auto middle = bounds.getCentre();
        const auto x = right ? 2.5f : -2.5f;
        juce::Path chevron;
        chevron.startNewSubPath (middle.x - x, middle.y - 5.0f);
        chevron.lineTo (middle.x + x, middle.y);
        chevron.lineTo (middle.x - x, middle.y + 5.0f);
        g.setColour (! isEnabled() ? colours::borderStrong : isMouseOver ? colours::accent : colours::text);
        g.strokePath (chevron, juce::PathStrokeType (2.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }

private:
    const bool right;
};

//==============================================================================
/** A kit's pieces in a row, on a card. A kit with more than a shelf holds
    shows some at a time; its arrows (or a sideways scroll) show the others. */
class PieceBrowser::KitPieces final : public juce::Component
{
public:
    explicit KitPieces (const juce::String& kitName) : juce::Component (kitName)
    {
        for (auto* arrow : { &previous, &next })
            addChildComponent (*arrow);

        previous.onClick = [this] { showFrom (first - columns); };
        next.onClick = [this] { showFrom (first + columns); };
    }

    void add (std::unique_ptr<Tile> tile)
    {
        addChildComponent (*tile);
        tiles.push_back (std::move (tile));
    }

    const std::vector<std::unique_ptr<Tile>>& getTiles() const noexcept   { return tiles; }
    int getNumShown() const noexcept                                      { return std::min (columns, (int) tiles.size()); }

    /** Scrolls along just far enough to show a piece. */
    void reveal (int index)
    {
        showFrom (juce::jlimit (index - columns + 1, index, first));
    }

    void paint (juce::Graphics& g) override
    {
        using namespace theme;
        drawCard (g, getLocalBounds());

        auto area = getLocalBounds().removeFromTop (kitNameHeight).reduced (kitPadding + space::xs, 0);
        g.setFont (body (type::small));
        g.setColour (colours::textMuted);

        if ((int) tiles.size() > columns)
            g.drawText (juce::String (first + 1) + juce::String (juce::CharPointer_UTF8 ("\xe2\x80\x93")) + juce::String (first + columns)
                            + " of " + juce::String (tiles.size()),
                        area.withTrimmedRight (2 * arrowWidth), juce::Justification::centredRight, false);

        g.setFont (label (12.0f).withExtraKerningFactor (0.12f));
        g.drawFittedText (getName().toUpperCase(), area, juce::Justification::centredLeft, 1, 0.75f);   // a long name is squeezed
    }

    void resized() override
    {
        using namespace theme;
        auto area = getLocalBounds();
        auto top = area.removeFromTop (kitNameHeight);
        area = area.reduced (kitPadding, 0).withTrimmedBottom (kitPadding);
        top = top.withTrimmedRight (space::xs).withSizeKeepingCentre (top.getWidth() - space::xs, arrowWidth);
        next.setBounds (top.removeFromRight (arrowWidth));
        previous.setBounds (top.removeFromRight (arrowWidth));
        const auto shown = std::max (1, getNumShown());
        const auto tileWidth = (area.getWidth() - (shown - 1) * tileGap) / shown;

        for (int i = 0; i < (int) tiles.size(); ++i)
        {
            const auto column = i - first;
            tiles[(size_t) i]->setVisible (juce::isPositiveAndBelow (column, columns));
            tiles[(size_t) i]->setBounds (area.getX() + column * (tileWidth + tileGap), area.getY(), tileWidth, area.getHeight());
        }

        // An arrow at its end stays, dimmed, so the other doesn't move.
        for (auto* arrow : { &previous, &next })
            arrow->setVisible ((int) tiles.size() > columns);

        previous.setEnabled (first > 0);
        next.setEnabled (first + columns < (int) tiles.size());
    }

    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override
    {
        // Up and down scrolls through the shelves, so that's passed on.
        const auto sideways = std::abs (wheel.deltaX) > std::abs (wheel.deltaY) ? wheel.deltaX : e.mods.isShiftDown() ? wheel.deltaY : 0.0f;

        if (juce::exactlyEqual (sideways, 0.0f) || (int) tiles.size() <= columns)
        {
            juce::Component::mouseWheelMove (e, wheel);
            return;
        }

        // A trackpad sends many small moves: they add up to whole pieces.
        scrolled -= sideways * 6.0f;
        const auto whole = (int) scrolled;
        scrolled -= (float) whole;
        showFrom (first + whole);
    }

private:
    void showFrom (int index)
    {
        const auto newFirst = juce::jlimit (0, std::max (0, (int) tiles.size() - columns), index);

        if (std::exchange (first, newFirst) != newFirst)
        {
            resized();
            repaint();
        }
    }

    std::vector<std::unique_ptr<Tile>> tiles;
    ArrowButton previous { false }, next { true };
    int first = 0;                      // the leftmost piece shown
    float scrolled = 0.0f;
};

//==============================================================================
PieceBrowser::PieceBrowser (LithiumDrumsProcessor& p)
    : OverlayPanel ({}, windowWidth, windowHeight), processor (p)
{
    search.setTextToShowWhenEmpty ("Search pieces and kits...", theme::colours::textMuted);
    search.setFont (theme::body (theme::type::body));
    search.setIndents (10, 6);
    search.onTextChange = [this] { fillShelves(); };
    search.onReturnKey = [this] { grabKeyboardFocus(); };    // back to the arrow keys: only a second Return is OK
    search.onEscapeKey = [this]
    {
        if (search.isEmpty())
        {
            if (onClose)
                onClose();
        }
        else
        {
            search.clear();
            fillShelves();
        }
    };
    addAndMakeVisible (search);

    moreButton.setTooltip ("Opens the Library page, where kits are downloaded");
    moreButton.onClick = [this] { if (onOpenLibrary) onOpenLibrary(); };
    addAndMakeVisible (moreButton);

    view.setViewedComponent (&shelfHolder, false);   // not owned: a member
    view.setScrollBarsShown (true, false);
    view.setScrollBarThickness (8);
    view.setWantsKeyboardFocus (false);
    view.getVerticalScrollBar().setColour (juce::ScrollBar::thumbColourId, theme::colours::borderStrong);
    addAndMakeVisible (view);

    okButton.setTooltip ("Use this piece in the slot");
    okButton.setColour (juce::TextButton::buttonColourId, theme::colours::accent);
    okButton.setColour (juce::TextButton::textColourOffId, theme::colours::background);
    okButton.onClick = [this] { use(); };
    addAndMakeVisible (okButton);
    getCloseButton().setButtonText ("Cancel");

    processor.addChangeListener (this);
}

PieceBrowser::~PieceBrowser()
{
    processor.removeChangeListener (this);
}

void PieceBrowser::open (int newSlot)
{
    if (! juce::isPositiveAndBelow (newSlot, kitslots::numSlots))
        return;

    slot = newSlot;
    kit = processor.getKitInfo();
    setTitle (juce::String ("Piece browser") + juce::String (juce::CharPointer_UTF8 (" \xe2\x80\x94 ")) + kitslots::all()[(size_t) slot].name);

    shelves.clear();                    // before the choices they show
    selected = -1;
    findChoices (kitlibrary::scan (processor.getKitsFolder()));
    search.setText ({}, false);
    fillShelves();
    select (currentChoice(), false);
}

void PieceBrowser::findChoices (const kitlibrary::Library& library)
{
    choices.clear();

    if (kit == nullptr)
        return;

    const auto kind = kitslots::all()[(size_t) slot].kind;
    const auto& owner = kit->slotOwners[(size_t) slot].id;

    // Kit presets reuse their kits' recordings, so only kits are listed.
    for (const auto& k : library.kits)
    {
        if (k.summary.isPreset)
            continue;

        const auto isLoaded = kit->isPreset ? k.credits().name == kit->credits.basedOn : k.summary.id == kit->id;
        const auto* pack = library.packOf (k);
        std::array<int, numPieceRoles> seen {};

        for (const auto& p : k.summary.pieces)
        {
            const auto nth = seen[(size_t) p.role]++;

            if (kitslots::accepts (kind, p.role, kitslots::isSplash (p.role, p.id, p.name)))
                choices.push_back ({ p, k.summary.id, k.credits().name, pack != nullptr ? pack->id : juce::String(),
                                     pack != nullptr ? pack->name : juce::String ("Other kits"), k.credits().author, k.folder, nth,
                                     isLoaded && owner.isNotEmpty() && p.id == owner });
        }
    }
}

void PieceBrowser::fillShelves()
{
    shelves.clear();
    const auto current = currentChoice();
    const auto words = juce::StringArray::fromTokens (search.getText(), " ", "");
    std::vector<juce::String> packs;    // each of the shelves' kits

    for (int i = 0; i < (int) choices.size(); ++i)
    {
        const auto& c = choices[(size_t) i];
        const auto text = c.name() + " " + c.model() + " " + c.kitName + " " + c.packName + " " + c.author;

        if (! std::all_of (words.begin(), words.end(), [&] (const auto& w) { return text.containsIgnoreCase (w); }))
            continue;

        auto at = (size_t) (std::find (packs.begin(), packs.end(), c.packId) - packs.begin());

        if (at == packs.size())
        {
            packs.push_back (c.packId);
            shelves.push_back (std::make_unique<KitPieces> (c.packName));
            shelfHolder.addAndMakeVisible (*shelves.back());
        }

        auto tile = std::make_unique<Tile> (c, i, i == current);
        tile->onClick = [this, i, t = tile.get()] { select (i, true, t->getVelocity()); };
        tile->setChosen (i == selected);
        shelves[at]->add (std::move (tile));
    }

    view.setViewPosition (0, 0);
    resized();
    repaint();
}

std::pair<int, int> PieceBrowser::findSelected() const
{
    for (size_t s = 0; s < shelves.size(); ++s)
    {
        const auto& tiles = shelves[s]->getTiles();

        for (size_t i = 0; i < tiles.size(); ++i)
            if (tiles[i]->index == selected)
                return { (int) s, (int) i };
    }

    return { -1, -1 };
}

void PieceBrowser::select (int index, bool play, int velocity)
{
    if (index != selected || hits.empty())
    {
        selected = juce::isPositiveAndBelow (index, (int) choices.size()) ? index : -1;
        selectedPicture = selected >= 0 ? choices[(size_t) selected].picture() : juce::Image();
        hits.clear();

        if (selected >= 0)
        {
            for (const auto& a : choices[(size_t) selected].piece.articulations)
            {
                auto button = std::make_unique<HitButton> (a.name);
                button->onClick = [this, id = a.id] { hear (id); };
                addAndMakeVisible (*button);
                hits.push_back (std::move (button));
            }
        }

        for (auto& shelf : shelves)
            for (auto& t : shelf->getTiles())
                t->setChosen (t->index == selected);

        // Kept in sight, for the arrow keys.
        if (const auto [shelfIndex, place] = findSelected(); shelfIndex >= 0)
        {
            auto& shelf = *shelves[(size_t) shelfIndex];
            shelf.reveal (place);
            view.setViewPosition (0, juce::jlimit (std::max (0, shelf.getBottom() - view.getHeight()), std::max (0, shelf.getY()), view.getViewPositionY()));
        }

        okButton.setEnabled (selected >= 0);
        resized();
        repaint();
    }

    // A click on a piece takes the keyboard back from the search.
    if (search.hasKeyboardFocus (true))
        grabKeyboardFocus();

    if (play)
        hear ({}, velocity);
}

void PieceBrowser::hear (const juce::String& articulationId, int velocity)
{
    if (selected >= 0)
        processor.previewPiece (choices[(size_t) selected].folder, choices[(size_t) selected].piece.id, articulationId, velocity);
}

void PieceBrowser::step (int delta)
{
    if (shelves.empty())
        return;

    auto [shelf, place] = findSelected();

    if (shelf < 0)
        shelf = place = 0;
    else
        place += delta;

    // Past a kit's end is the next one's start.
    if (place < 0 && shelf > 0)
        place = (int) shelves[(size_t) --shelf]->getTiles().size() - 1;
    else if (place >= (int) shelves[(size_t) shelf]->getTiles().size() && shelf + 1 < (int) shelves.size())
    {
        ++shelf;
        place = 0;
    }

    if (const auto& tiles = shelves[(size_t) shelf]->getTiles(); juce::isPositiveAndBelow (place, (int) tiles.size()))
        select (tiles[(size_t) place]->index, true);
}

void PieceBrowser::stepShelf (int delta)
{
    const auto [shelf, place] = findSelected();

    if (shelf < 0)
    {
        step (delta);
        return;
    }

    // The nearest piece on the next shelf up or down.
    const auto& from = *shelves[(size_t) shelf];
    const auto x = from.getX() + from.getTiles()[(size_t) place]->getBounds().getCentreX();
    const auto y = from.getY() + delta * (shelfHeight + shelfGap);
    auto nearest = -1, distance = std::numeric_limits<int>::max();

    for (const auto& kitPieces : shelves)
    {
        if (kitPieces->getY() != y)
            continue;

        for (const auto& t : kitPieces->getTiles())
        {
            const auto d = std::abs (kitPieces->getX() + t->getBounds().getCentreX() - x);

            if (t->isVisible() && d < distance)
            {
                nearest = t->index;
                distance = d;
            }
        }
    }

    if (nearest >= 0)
        select (nearest, true);
}

juce::String PieceBrowser::swapKey() const
{
    if (kit != nullptr && kit->slotOwners[(size_t) slot].id.isNotEmpty())
        return kit->slotOwners[(size_t) slot].id;

    return kitslots::addedPieceId (slot);
}

int PieceBrowser::currentChoice() const
{
    const auto swap = swaps::find (processor.getPieceSwaps(), swapKey());

    for (size_t i = 0; i < choices.size(); ++i)
    {
        const auto& c = choices[i];

        if (swap.has_value() ? ! swap->removed && c.kitId == swap->sourceKit && c.piece.id == swap->sourcePiece : c.own)
            return (int) i;
    }

    return -1;
}

void PieceBrowser::use()
{
    if (selected < 0)
        return;

    if (selected != currentChoice())
    {
        const auto& c = choices[(size_t) selected];
        const auto old = swaps::find (processor.getPieceSwaps(), swapKey());

        // The kit's own piece is no swap at all.
        processor.setPieceSwap ({ swapKey(), c.own ? juce::String() : c.kitId, c.own ? juce::String() : c.piece.id,
                                  ! old.has_value() || old->ambience });
    }

    if (onClose)
        onClose();
}

void PieceBrowser::changeListenerCallback (juce::ChangeBroadcaster*)
{
    // Another kit was loaded under the window (by the host, say): its slots
    // are other ones, so what's listed no longer holds.
    if (isVisible() && processor.getKitInfo() != kit && onClose)
        onClose();
}

bool PieceBrowser::keyPressed (const juce::KeyPress& key)
{
    if (key == juce::KeyPress::returnKey)       use();
    else if (key == juce::KeyPress::leftKey)    step (-1);
    else if (key == juce::KeyPress::rightKey)   step (1);
    else if (key == juce::KeyPress::upKey)      stepShelf (-1);
    else if (key == juce::KeyPress::downKey)    stepShelf (1);
    else return OverlayPanel::keyPressed (key);

    return true;
}

//==============================================================================
void PieceBrowser::layoutContent (juce::Rectangle<int>)
{
    using namespace theme;
    auto card = getCardBounds();
    auto top = card.removeFromTop (titleHeight).withTrimmedTop (24).withHeight (size::button).reduced (20, 0);
    search.setBounds (top.removeFromRight (260));
    top.removeFromRight (space::sm);
    moreButton.setBounds (top.removeFromRight (120));

    // In line with the search above it.
    auto chosen = card.removeFromRight (chosenWidth).withTrimmedLeft (space::lg).withTrimmedRight (20)
                      .withTrimmedTop (space::lg).withTrimmedBottom (space::lg);
    shelfArea = card;
    view.setBounds (shelfArea.withTrimmedLeft (space::lg).withTrimmedRight (2).reduced (0, 1));

    // Each kit takes the room its pieces need, and starts a new shelf when
    // there isn't enough left on this one.
    const auto width = view.getWidth() - view.getScrollBarThickness() - space::xs;   // the same with or without a scroll bar
    const auto pitchX = (width + kitGap) / columns;
    auto column = 0, row = 0;

    for (auto& kitPieces : shelves)
    {
        const auto shown = kitPieces->getNumShown();

        if (column + shown > columns)
        {
            column = 0;
            ++row;
        }

        kitPieces->setBounds (column * pitchX, space::xs + row * (shelfHeight + shelfGap), shown * pitchX - kitGap, shelfHeight);
        column += shown;
    }

    shelfHolder.setSize (width, space::xs + (row + 1) * (shelfHeight + shelfGap) - shelfGap + space::xs);

    // The chosen piece: its picture and details are painted; then its hits,
    // and the buttons in the corner.
    auto buttons = chosen.removeFromBottom (30);
    const auto buttonWidth = (buttons.getWidth() - space::sm) / 2;
    getCloseButton().setBounds (buttons.removeFromLeft (buttonWidth));
    okButton.setBounds (buttons.removeFromRight (buttonWidth));
    chosen.removeFromBottom (kitGap);

    pictureArea = chosen.removeFromTop (pictureHeight);
    chosen.removeFromTop (space::md);
    textArea = chosen.removeFromTop (nameHeight + space::xs + numDetails * detailHeight);
    chosen.removeFromTop (space::md);
    hitsArea = chosen;
    chosen.removeFromTop (hitsHeadingHeight);

    const auto hitRows = std::max (1, ((int) hits.size() + hitColumns - 1) / hitColumns);
    const auto gap = space::xs + 2;
    const auto pitch = std::min (size::button + gap, (chosen.getHeight() + gap) / hitRows);
    const auto hitWidth = (chosen.getWidth() - (hitColumns - 1) * gap) / hitColumns;

    for (int i = 0; i < (int) hits.size(); ++i)
        hits[(size_t) i]->setBounds (chosen.getX() + (i % hitColumns) * (hitWidth + gap), chosen.getY() + (i / hitColumns) * pitch, hitWidth, pitch - gap);
}

void PieceBrowser::paint (juce::Graphics& g)
{
    using namespace theme;
    OverlayPanel::paint (g);

    g.setColour (colours::background);
    juce::Path behindShelves;           // round only in the window's own corner
    behindShelves.addRoundedRectangle ((float) shelfArea.getX() + 1.0f, (float) shelfArea.getY(), (float) shelfArea.getWidth() - 1.0f, (float) shelfArea.getHeight() - 1.0f,
                                       9.0f, 9.0f, false, false, true, false);
    g.fillPath (behindShelves);
    g.setColour (colours::border);
    g.fillRect (getCardBounds().getX() + 1, shelfArea.getY() - 1, getCardBounds().getWidth() - 2, 1);
    g.fillRect (shelfArea.getRight(), shelfArea.getY(), 1, shelfArea.getHeight() - 1);

    if (shelves.empty())
    {
        g.setColour (colours::textMuted);
        g.setFont (body (type::body));
        g.drawFittedText (choices.empty() ? "None of your kits has a piece for this slot.\nMore kits can be downloaded in the Library." : "Nothing matches.",
                          shelfArea.reduced (40), juce::Justification::centred, 3, 1.0f);
    }

    if (selected < 0)
    {
        g.setColour (colours::textMuted);
        g.setFont (body (type::body));

        if (! choices.empty())
            g.drawText ("Click a piece to hear it.", pictureArea, juce::Justification::centred, true);

        return;
    }

    const auto& c = choices[(size_t) selected];
    g.setImageResamplingQuality (juce::Graphics::highResamplingQuality);

    if (selectedPicture.isValid())
        g.drawImage (selectedPicture, pictureArea.toFloat(), juce::RectanglePlacement::centred | juce::RectanglePlacement::onlyReduceInSize);

    auto lines = textArea;
    g.setColour (colours::text);
    g.setFont (body (16.0f, Weight::semibold));
    g.drawText (c.name(), lines.removeFromTop (nameHeight), juce::Justification::centredLeft, true);
    lines.removeFromTop (space::xs);

    for (const auto& [heading, text] : { std::pair ("Model", c.model()), std::pair ("Kit", c.kitName), std::pair ("Library", c.packName), std::pair ("By", c.author) })
    {
        if (text.isEmpty())
            continue;   // its model isn't known

        auto line = lines.removeFromTop (detailHeight);
        g.setFont (body (type::small));
        g.setColour (colours::textMuted);
        g.drawText (heading, line.removeFromLeft (52), juce::Justification::centredLeft, false);
        g.setColour (colours::text);
        g.drawText (text, line, juce::Justification::centredLeft, true);
    }

    g.setColour (colours::textMuted);
    drawTrackedText (g, "HITS", label (12.0f), 0.12f, hitsArea.withHeight (hitsHeadingHeight).toFloat(), juce::Justification::centredLeft);
}

} // namespace lithium
