#pragma once

#include "LibraryIndex.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <vector>

namespace lithium
{

/** A scrolling list of headings, items and notes, as the preset menu and the
    Library page show presets, kits and what to list. The owner keeps the rows
    and calls refresh() after changing them. */
class RowList final : public juce::ListBox, private juce::ListBoxModel
{
public:
    struct Row
    {
        enum class Kind { heading, subheading, item, note };

        Kind kind = Kind::item;
        juce::String text, detail;      // detail: shown muted on the right (a count, a size)
        juce::File file;                // the preset, or the kit
        bool current = false;
        bool available = true;          // false: grayed, for something that isn't installed yet
        bool download = false;          // a down arrow before the detail, which is then a download's size
        juce::String tooltip;
        juce::String scope;             // what choosing it lists, for a list of lists (see LibraryPage::showScope())
        juce::String kitName;           // the kit it plays or is, to find one that isn't installed
        bool canStar = false, starred = false;   // a preset: its favorite star
        juce::String aboutHeading;      // with either of these, a "?" beside the star opens them (see HelpPopover)
        juce::StringArray about;

        static Row heading (const juce::String& t)    { Row r; r.kind = Kind::heading; r.text = t; return r; }
        static Row subheading (const juce::String& t) { Row r; r.kind = Kind::subheading; r.text = t; return r; }
        static Row note (const juce::String& t)       { Row r; r.kind = Kind::note; r.text = t; return r; }

        static Row item (const juce::String& t, const juce::File& f, bool isCurrent, const juce::String& d = {}, bool isAvailable = true)
        {
            Row r;
            r.text = t;
            r.file = f;
            r.current = isCurrent;
            r.detail = d;
            r.available = isAvailable;
            return r;
        }

        /** A preset, with its star and a "?" that says what it sounds like. */
        static Row preset (const LibraryIndex::Preset&, bool isCurrent, bool isModified, bool isStarred);
    };

    RowList (std::vector<Row>&, std::function<void (const Row&)> onChosen);
    ~RowList() override;

    std::function<void (const Row&)> onStar, onMenu;     // its star was clicked; it was right-clicked

    /** Shows the rows as they are now. */
    void refresh (bool scrollToCurrent = true);

private:
    int getNumRows() override    { return (int) rows.size(); }
    void paintListBoxItem (int index, juce::Graphics&, int w, int h, bool) override;
    juce::String getTooltipForRow (int index) override;
    void listBoxItemClicked (int index, const juce::MouseEvent&) override;
    void listBoxItemDoubleClicked (int, const juce::MouseEvent&) override {}
    juce::Component* refreshComponentForRow (int index, bool, juce::Component* existing) override;

    std::vector<Row>& rows;
    std::function<void (const Row&)> onChosen;
};

/** Tags as chips on up to two rows. Lit ones narrow a list down. */
class TagChips final : public juce::Component
{
public:
    std::function<void (const juce::String&)> onToggle;

    void set (const juce::StringArray& all, const juce::StringArray& on);

    /** Places the chips in this width; returns the height they need. */
    int layOut (int width);

    void paint (juce::Graphics&) override;
    void mouseMove (const juce::MouseEvent&) override    { repaint(); }
    void mouseExit (const juce::MouseEvent&) override    { repaint(); }
    void mouseDown (const juce::MouseEvent&) override;

private:
    struct Chip
    {
        juce::String name;
        bool on;
        juce::Rectangle<float> bounds;
    };

    std::vector<Chip> chips;
};

} // namespace lithium
