#include "PieceBrowser.h"

#include "SlotGrid.h"
#include "Theme.h"
#include "engine/PieceSwap.h"

namespace lithium
{

namespace
{
    constexpr int windowWidth = 1160, windowHeight = 690;
    constexpr int titleHeight = 60, scopeWidth = 226, sideWidth = 280;
    constexpr int columns = 3, tileHeight = 150, tileGap = 6;
    constexpr int pictureHeight = 168, nameHeight = 24, detailHeight = 19, numDetails = 3;

    const juce::String packPrefix { "pack:" };
}

juce::Image PieceBrowser::Choice::picture() const
{
    return SlotGrid::pictureFor (kitId, piece.role, piece.id, piece.name, nth);
}

//==============================================================================
/** A piece in the grid: its picture, its name and its kit. */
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
        setTooltip (choice.name() + ", " + choice.kitName + (current ? "\nIn this slot now." : "") + "\nClick to hear it, then OK to use it.");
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
        g.setColour (chosen ? colours::raisedHigh : isMouseOver ? colours::raised : colours::background.withAlpha (0.6f));
        g.fillRoundedRectangle (bounds, cornerRadius);
        g.setColour (chosen ? colours::accent : isMouseOver ? colours::borderStrong : colours::border);
        g.drawRoundedRectangle (bounds, cornerRadius, chosen ? 1.5f : 1.0f);

        auto area = getLocalBounds().reduced (space::sm, 7);
        g.setColour (colours::textMuted);
        g.setFont (body (type::small));
        g.drawText (choice.kitName, area.removeFromBottom (16), juce::Justification::centred, true);
        g.setColour (colours::text);
        g.setFont (body (13.5f, Weight::medium));
        g.drawText (choice.name(), area.removeFromBottom (18), juce::Justification::centred, true);

        // Read when it's first seen: an Extra slot lists every piece there is.
        if (std::exchange (pictureRead, true) == false)
            picture = choice.picture();

        if (picture.isValid())
        {
            g.setImageResamplingQuality (juce::Graphics::highResamplingQuality);
            g.drawImage (picture, area.toFloat().reduced (4.0f), juce::RectanglePlacement::centred | juce::RectanglePlacement::onlyReduceInSize);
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
    const Choice& choice;               // PieceBrowser clears its tiles before its choices
    const bool current;
    bool chosen = false, pictureRead = false;
    juce::Image picture;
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
PieceBrowser::PieceBrowser (LithiumDrumsProcessor& p)
    : OverlayPanel ({}, windowWidth, windowHeight), processor (p),
      scopeList (scopeRows, [this] (const RowList::Row& row)
      {
          if (row.scope == "library")
          {
              if (onOpenLibrary)
                  onOpenLibrary();
          }
          else
          {
              showScope (juce::String (row.scope));   // a copy: it rebuilds the rows
          }
      })
{
    scopeList.setWantsKeyboardFocus (false);
    scopeList.setMouseClickGrabsKeyboardFocus (false);
    addAndMakeVisible (scopeList);

    view.setViewedComponent (&grid, false);   // not owned: a member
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

    tiles.clear();
    selected = -1;
    const auto library = kitlibrary::scan (processor.getKitsFolder());
    findChoices (library);

    // The kits to look in: only those that have something for this slot.
    scopeRows.clear();
    auto all = RowList::Row::item ("All kits", {}, false, juce::String (choices.size()));
    all.scope = "all";
    scopeRows.push_back (std::move (all));
    scopeRows.push_back (RowList::Row::heading ("Kits"));

    for (const auto& c : choices)
    {
        const auto itsScope = packPrefix + c.packId;

        if (std::any_of (scopeRows.begin(), scopeRows.end(), [&] (const auto& r) { return r.scope == itsScope; }))
            continue;

        const auto count = std::count_if (choices.begin(), choices.end(), [&] (const auto& other) { return other.packId == c.packId; });
        auto row = RowList::Row::item (c.packName, {}, false, juce::String (count));
        row.scope = itsScope;
        scopeRows.push_back (std::move (row));
    }

    scopeRows.push_back (RowList::Row::heading ("More"));
    auto more = RowList::Row::item ("Get more kits", {}, false);
    more.scope = "library";
    more.tooltip = "Opens the Library page, where kits are downloaded";
    scopeRows.push_back (std::move (more));

    showScope ("all");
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

void PieceBrowser::showScope (const juce::String& newScope)
{
    scope = newScope;

    for (auto& r : scopeRows)
        r.current = r.scope.isNotEmpty() && r.scope == scope;

    scopeList.refresh (false);
    tiles.clear();
    const auto current = currentChoice();

    for (int i = 0; i < (int) choices.size(); ++i)
    {
        if (scope != "all" && scope != packPrefix + choices[(size_t) i].packId)
            continue;

        auto tile = std::make_unique<Tile> (choices[(size_t) i], i, i == current);
        tile->onClick = [this, i] { select (i, true); };
        tile->setChosen (i == selected);
        grid.addAndMakeVisible (*tile);
        tiles.push_back (std::move (tile));
    }

    view.setViewPosition (0, 0);
    resized();
    repaint();
}

void PieceBrowser::select (int index, bool play)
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

        for (auto& t : tiles)
        {
            t->setChosen (t->index == selected);

            // Kept in sight, for the arrow keys.
            if (t->index == selected)
            {
                const auto y = view.getViewPositionY();
                view.setViewPosition (0, juce::jlimit (std::max (0, t->getBottom() - view.getHeight()), std::max (0, t->getY()), y));
            }
        }

        okButton.setEnabled (selected >= 0);
        resized();
        repaint();
    }

    if (play)
        hear ({});
}

void PieceBrowser::hear (const juce::String& articulationId)
{
    if (selected >= 0)
        processor.previewPiece (choices[(size_t) selected].folder, choices[(size_t) selected].piece.id, articulationId);
}

void PieceBrowser::step (int delta)
{
    if (tiles.empty())
        return;

    const auto at = std::find_if (tiles.begin(), tiles.end(), [this] (const auto& t) { return t->index == selected; });
    const auto next = at == tiles.end() ? 0 : (int) (at - tiles.begin()) + delta;

    if (juce::isPositiveAndBelow (next, (int) tiles.size()))
        select (tiles[(size_t) next]->index, true);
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
    else if (key == juce::KeyPress::upKey)      step (-columns);
    else if (key == juce::KeyPress::downKey)    step (columns);
    else return OverlayPanel::keyPressed (key);

    return true;
}

//==============================================================================
void PieceBrowser::layoutContent (juce::Rectangle<int>)
{
    using namespace theme;
    auto card = getCardBounds().withTrimmedTop (titleHeight);
    scopeList.setBounds (card.removeFromLeft (scopeWidth).reduced (space::sm, space::md));
    sideArea = card.removeFromRight (sideWidth);
    gridArea = card;
    view.setBounds (gridArea.reduced (space::sm, 1).withTrimmedRight (-space::sm + 2));

    const auto width = view.getMaximumVisibleWidth() - space::xs;
    const auto tileWidth = (width - (columns - 1) * tileGap) / columns;
    const auto numRows = ((int) tiles.size() + columns - 1) / columns;
    grid.setSize (width, std::max (1, space::sm * 2 + numRows * (tileHeight + tileGap) - tileGap));

    for (int i = 0; i < (int) tiles.size(); ++i)
        tiles[(size_t) i]->setBounds ((i % columns) * (tileWidth + tileGap), space::sm + (i / columns) * (tileHeight + tileGap), tileWidth, tileHeight);

    // The chosen piece's column: the picture, name and details are painted;
    // then its hits, and the buttons at the bottom.
    auto side = sideArea.reduced (20, 18);
    auto buttons = side.removeFromBottom (30);
    const auto buttonWidth = (buttons.getWidth() - space::sm) / 2;
    getCloseButton().setBounds (buttons.removeFromLeft (buttonWidth));
    okButton.setBounds (buttons.removeFromRight (buttonWidth));
    side.removeFromBottom (space::md);
    side.removeFromTop (pictureHeight + space::sm + nameHeight + space::sm + numDetails * detailHeight + space::lg);
    hitsArea = side;
    side.removeFromTop (22);    // the heading

    const auto hitRows = std::max (1, ((int) hits.size() + 1) / 2);
    const auto pitch = std::min (size::button + space::xs + 2, side.getHeight() / hitRows);
    const auto hitWidth = (side.getWidth() - space::xs - 2) / 2;

    for (int i = 0; i < (int) hits.size(); ++i)
        hits[(size_t) i]->setBounds (side.getX() + (i % 2) * (hitWidth + space::xs + 2), side.getY() + (i / 2) * pitch, hitWidth, pitch - space::xs - 2);
}

void PieceBrowser::paint (juce::Graphics& g)
{
    using namespace theme;
    OverlayPanel::paint (g);

    g.setColour (colours::background.withAlpha (0.45f));
    g.fillRect (gridArea.withTrimmedBottom (1));
    g.setColour (colours::border);
    g.fillRect (getCardBounds().getX() + 1, gridArea.getY() - 1, getCardBounds().getWidth() - 2, 1);
    g.fillRect (gridArea.getX(), gridArea.getY(), 1, gridArea.getHeight() - 1);
    g.fillRect (gridArea.getRight(), gridArea.getY(), 1, gridArea.getHeight() - 1);

    if (tiles.empty())
    {
        g.setColour (colours::textMuted);
        g.setFont (body (type::body));
        g.drawFittedText ("None of your kits has a piece for this slot.\nMore kits can be downloaded in the Library.", gridArea.reduced (40),
                          juce::Justification::centred, 3, 1.0f);
    }

    auto side = sideArea.reduced (20, 18);

    if (selected < 0)
    {
        g.setColour (colours::textMuted);
        g.setFont (body (type::body));
        g.drawFittedText (choices.empty() ? juce::String() : juce::String ("Click a piece to hear it."), side.removeFromTop (pictureHeight),
                          juce::Justification::centred, 2, 1.0f);
        return;
    }

    const auto& c = choices[(size_t) selected];
    const auto pictureArea = side.removeFromTop (pictureHeight);
    g.setImageResamplingQuality (juce::Graphics::highResamplingQuality);

    if (selectedPicture.isValid())
        g.drawImage (selectedPicture, pictureArea.toFloat(), juce::RectanglePlacement::centred | juce::RectanglePlacement::onlyReduceInSize);

    side.removeFromTop (space::sm);
    g.setColour (colours::text);
    g.setFont (body (16.0f, Weight::semibold));
    g.drawText (c.name(), side.removeFromTop (nameHeight), juce::Justification::centred, true);
    side.removeFromTop (space::sm);

    for (const auto& [heading, text] : { std::pair ("Kit", c.kitName), std::pair ("Library", c.packName), std::pair ("By", c.author) })
    {
        auto line = side.removeFromTop (detailHeight);
        g.setFont (body (type::small));
        g.setColour (colours::textMuted);
        g.drawText (heading, line.removeFromLeft (58), juce::Justification::centredLeft, false);
        g.setColour (colours::text);
        g.drawText (text, line, juce::Justification::centredLeft, true);
    }

    g.setColour (colours::textMuted);
    drawTrackedText (g, "HITS", label (type::caption), 0.1f, hitsArea.toFloat().withHeight (16.0f), juce::Justification::centredLeft);
}

} // namespace lithium
