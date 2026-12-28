#include "RowList.h"

#include "Controls.h"
#include "Theme.h"

namespace lithium
{

namespace
{
    constexpr int listRowHeight = 26;
    constexpr int starWidth = 24;             // the favorite star's column, at a preset's right edge
    constexpr int helpWidth = 24;             // the "?", beside it
    constexpr int chipHeight = 23, chipRowHeight = 28, maxChipRows = 2;

    /** The "?" on a row that has something to tell: the same button as beside
        the mixer's and the Edit page's headings. The rest of the row stays the
        list's to handle. */
    class RowHelp final : public juce::Component
    {
    public:
        explicit RowHelp (const RowList::Row& r) : button (r.aboutHeading, r.about)
        {
            button.setTooltip ({});
            setInterceptsMouseClicks (false, true);
            addAndMakeVisible (button);
        }

        void resized() override
        {
            button.setBounds (getLocalBounds().withTrimmedRight (starWidth).removeFromRight (helpWidth));
        }

    private:
        HelpButton button;
    };
}

RowList::Row RowList::Row::preset (const LibraryIndex::Preset& p, bool isCurrent, bool isModified, bool isStarred)
{
    auto r = item (p.entry.name + (isCurrent && isModified ? " *" : ""), p.entry.file, isCurrent, {}, p.available);
    r.canStar = true;
    r.starred = isStarred;
    r.kitName = p.kitName;
    r.aboutHeading = p.entry.name;

    if (p.details.description.isNotEmpty())
        r.about.add (p.details.description);

    juce::StringArray facts;

    if (p.entry.factory && p.entry.group.isNotEmpty())
        facts.add ("Style: " + p.entry.group);

    if (! p.details.tags.isEmpty())
        facts.add ("Sound: " + p.details.tags.joinIntoString (", "));

    const auto kit = p.details.kit.name.isNotEmpty() ? p.details.kit.name : p.kitName;
    facts.add ("Kit: " + kit + (p.available ? "" : " (not installed)"));
    r.about.add (facts.joinIntoString ("\n"));
    return r;
}

RowList::RowList (std::vector<Row>& r, std::function<void (const Row&)> chosen) : rows (r), onChosen (std::move (chosen))
{
    setModel (this);
    setRowHeight (listRowHeight);
    setColour (juce::ListBox::backgroundColourId, juce::Colours::transparentBlack);
    setColour (juce::ListBox::outlineColourId, juce::Colours::transparentBlack);
    getVerticalScrollBar().setColour (juce::ScrollBar::thumbColourId, theme::colours::borderStrong);
    getViewport()->setScrollBarThickness (8);
    setMouseMoveSelectsRows (false);
}

RowList::~RowList()    { setModel (nullptr); }

void RowList::refresh (bool scrollToCurrent)
{
    updateContent();
    repaint();

    if (! scrollToCurrent)
        return;

    for (size_t i = 0; i < rows.size(); ++i)
        if (rows[i].current)
            scrollToEnsureRowIsOnscreen ((int) i);
}

void RowList::paintListBoxItem (int index, juce::Graphics& g, int w, int h, bool)
{
    using namespace theme;

    if (! juce::isPositiveAndBelow (index, (int) rows.size()))
        return;

    const auto& r = rows[(size_t) index];
    auto area = juce::Rectangle<float> (0.0f, 0.0f, (float) w, (float) h);

    switch (r.kind)
    {
        case Row::Kind::heading:
            g.setColour (colours::textMuted);
            drawTrackedText (g, r.text.toUpperCase(), label (type::caption), 0.1f, area.reduced (8.0f, 0.0f).withTrimmedTop (6.0f),
                             juce::Justification::centredLeft);
            return;

        case Row::Kind::subheading:
            g.setColour (colours::text);
            drawTrackedText (g, r.text.toUpperCase(), label (type::caption), 0.1f,
                             area.reduced (14.0f, 0.0f).withTrimmedTop (4.0f), juce::Justification::centredLeft);
            return;

        case Row::Kind::note:
        {
            const auto font = body (type::small);
            auto text = area.reduced (12.0f, 0.0f);
            g.setColour (colours::textMuted);
            g.setFont (font);
            g.drawText (r.text, text, juce::Justification::centredLeft, true);
            return;
        }

        case Row::Kind::item:
            break;
    }

    const auto mouse = getMouseXYRelative();
    const auto hover = (r.available || r.download) && isMouseOver (true) && getRowContainingPosition (mouse.x, mouse.y) == index;

    if (r.current || hover)
    {
        g.setColour (r.current ? colours::raisedHigh : colours::raised);
        g.fillRoundedRectangle (area.reduced (2.0f, 1.0f), cornerRadius - 2.0f);
    }

    auto text = area.reduced (10.0f, 0.0f);

    if (r.current)
    {
        g.setColour (colours::accent);
        g.fillEllipse (text.removeFromLeft (7.0f).withSizeKeepingCentre (7.0f, 7.0f));
        text.removeFromLeft (8.0f);
    }
    else
    {
        text.removeFromLeft (15.0f);
    }

    if (r.canStar)
    {
        const auto middle = text.removeFromRight ((float) starWidth - 10.0f).getCentre();
        juce::Path star;
        star.addStar (middle, 5, 2.8f, 6.0f);
        g.setColour (r.starred ? colours::accent : colours::textMuted.withAlpha (hover ? 0.9f : 0.35f));

        if (r.starred)
            g.fillPath (star);
        else
            g.strokePath (star, juce::PathStrokeType (1.0f));

        text.removeFromRight (6.0f);
    }

    if (! r.about.isEmpty())
        text.removeFromRight ((float) helpWidth - 4.0f);     // RowHelp's

    if (r.download)
    {
        // A down arrow and "804 MB" at the right edge, in the same column as the other sizes.
        const auto detailWidth = juce::GlyphArrangement::getStringWidth (mono (type::caption), r.detail);
        auto column = text.removeFromRight (detailWidth + 14.0f);
        text.removeFromRight (6.0f);
        g.setColour (colours::textMuted);

        if (r.detail.isNotEmpty())
        {
            const auto sizeFont = mono (type::caption);
            g.setFont (sizeFont);
            g.drawText (r.detail, column.removeFromRight (juce::GlyphArrangement::getStringWidth (sizeFont, r.detail) + 1.0f),
                        juce::Justification::centredRight, false);
            column.removeFromRight (3.0f);
        }

        const juce::String arrow (juce::CharPointer_UTF8 ("\xe2\x86\x93"));
        const auto arrowFont = mono (12.0f);
        g.setFont (arrowFont);
        g.drawText (arrow, column.removeFromRight (juce::GlyphArrangement::getStringWidth (arrowFont, arrow) + 1.0f),
                    juce::Justification::centredRight, false);
    }
    else if (r.detail.isNotEmpty())
    {
        g.setColour (colours::textMuted);
        g.setFont (mono (type::caption));
        g.drawText (r.detail, text.removeFromRight (r.scope.isNotEmpty() ? 28.0f : 72.0f), juce::Justification::centredRight, false);
    }

    g.setColour (! r.available ? colours::textMuted.withAlpha (0.7f) : r.current ? colours::text : colours::text.withAlpha (0.88f));
    g.setFont (body (13.5f, r.current ? Weight::semibold : Weight::regular));
    g.drawText (r.text, text, juce::Justification::centredLeft, true);
}

juce::String RowList::getTooltipForRow (int index)
{
    return juce::isPositiveAndBelow (index, (int) rows.size()) ? rows[(size_t) index].tooltip : juce::String();
}

void RowList::listBoxItemClicked (int index, const juce::MouseEvent& e)
{
    if (! juce::isPositiveAndBelow (index, (int) rows.size()))
        return;

    // A copy: what a click does can rebuild the rows.
    const auto r = rows[(size_t) index];

    if (r.kind == Row::Kind::item && e.mods.isPopupMenu())
    {
        if (onMenu)
            onMenu (r);
    }
    else if (r.canStar && onStar && e.x >= getRowPosition (index, true).getWidth() - starWidth)
        onStar (r);
    else if (r.kind == Row::Kind::item)
        onChosen (r);
}

juce::Component* RowList::refreshComponentForRow (int index, bool, juce::Component* existing)
{
    // Made afresh each time, as the list uses its row components for other rows
    // when it scrolls. The list owns what's returned; an old one is ours to delete.
    delete existing;

    if (! juce::isPositiveAndBelow (index, (int) rows.size()) || rows[(size_t) index].about.isEmpty())
        return nullptr;

    return new RowHelp (rows[(size_t) index]);
}

//==============================================================================
void TagChips::set (const juce::StringArray& all, const juce::StringArray& on)
{
    chips.clear();

    for (const auto& t : all)
        chips.push_back ({ t, on.contains (t, true), {} });

    repaint();
}

int TagChips::layOut (int width)
{
    float x = 0.0f;
    int row = 0;

    for (auto& c : chips)
    {
        const auto w = theme::getTrackedTextWidth (c.name, theme::body (13.5f, theme::Weight::medium), 0.0f) + 30.0f;

        if (x > 0.0f && x + w > (float) width)
        {
            x = 0.0f;
            ++row;
        }

        // Rarer tags than fit are found by searching.
        c.bounds = row < maxChipRows ? juce::Rectangle<float> (x, (float) (row * chipRowHeight), w, (float) chipHeight) : juce::Rectangle<float>();
        x += w + 5.0f;
    }

    return chips.empty() ? 0 : std::min (row + 1, maxChipRows) * chipRowHeight;
}

void TagChips::paint (juce::Graphics& g)
{
    const auto mouse = getMouseXYRelative().toFloat();

    for (const auto& c : chips)
        if (! c.bounds.isEmpty())
            drawStyleChip (g, c.bounds, c.name, -1, c.on, isMouseOver() && c.bounds.contains (mouse));
}

void TagChips::mouseDown (const juce::MouseEvent& e)
{
    for (const auto& c : chips)
        if (c.bounds.contains (e.position))
        {
            // A copy: toggling it sets the chips again.
            const auto name = c.name;
            return onToggle (name);
        }
}

} // namespace lithium
