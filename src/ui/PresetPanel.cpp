#include "PresetPanel.h"

#include "Theme.h"
#include "packs/PackInstaller.h"

namespace lithium
{

namespace
{
    constexpr int listRowHeight = 26, columnHeadingHeight = 22, actionBarHeight = 48;
    constexpr float infoIconSize = 14.0f;
    constexpr int starWidth = 24;             // the favorite star's column, at a preset's right edge
    constexpr int scopeWidth = 170, presetWidth = 410;
    constexpr int auditionDelayMs = 200;      // holding an arrow key down passes presets by without loading each

    const juce::String collectionPrefix { "collection:" }, stylePrefix { "style:" };
}

//==============================================================================
/** One of the two lists: headings, items and notes, drawn alike. */
class PresetPanel::Column final : public juce::ListBox, private juce::ListBoxModel
{
public:
    Column (std::vector<Row>& r, std::function<void (const Row&)> chosen) : rows (r), onChosen (std::move (chosen))
    {
        setModel (this);
        setRowHeight (listRowHeight);
        setColour (juce::ListBox::backgroundColourId, juce::Colours::transparentBlack);
        setColour (juce::ListBox::outlineColourId, juce::Colours::transparentBlack);
        getVerticalScrollBar().setColour (juce::ScrollBar::thumbColourId, theme::colours::borderStrong);
        getViewport()->setScrollBarThickness (8);
        setMouseMoveSelectsRows (false);
    }

    ~Column() override    { setModel (nullptr); }

    std::function<void (const Row&)> onStar, onMenu;     // its star was clicked; it was right-clicked

    void refresh (bool scrollToCurrent = true)
    {
        updateContent();
        repaint();

        if (! scrollToCurrent)
            return;

        for (size_t i = 0; i < rows.size(); ++i)
            if (rows[i].current)
                scrollToEnsureRowIsOnscreen ((int) i);
    }

private:
    int getNumRows() override    { return (int) rows.size(); }

    void paintListBoxItem (int index, juce::Graphics& g, int w, int h, bool) override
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

                if (r.info)
                {
                    // A "?" after the text: click for help.
                    const auto icon = infoIconBounds (r, w, h);
                    const auto hover = isMouseOver (true) && getRowContainingPosition (getMouseXYRelative().x, getMouseXYRelative().y) == index;
                    drawHelpMark (g, icon, hover);
                }
                return;
            }

            case Row::Kind::item:
                break;
        }

        const auto mouse = getMouseXYRelative();
        const auto hover = r.available && isMouseOver (true) && getRowContainingPosition (mouse.x, mouse.y) == index;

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

        if (r.needsKit.isNotEmpty())
        {
            // A down arrow and "804 MB" at the right edge, in the same column as the kits' sizes: the
            // arrow just before the size, as on the kit browser's cards. The tooltip
            // says which kit.
            auto column = text.removeFromRight (72.0f);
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

    juce::String getTooltipForRow (int index) override
    {
        if (! juce::isPositiveAndBelow (index, (int) rows.size()))
            return {};

        const auto& r = rows[(size_t) index];

        if (r.needsKit.isEmpty())
            return r.tooltip;

        return "Requires " + r.needsKit + (r.detail.isNotEmpty() ? " (" + r.detail + " download)" : juce::String())
               + ", which isn't installed. Click to see it in the kit browser, where Download installs it.";
    }

    void listBoxItemClicked (int index, const juce::MouseEvent& e) override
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
        else if (r.info && onInfo)
        {
            // The whole note opens the help, not just its icon: a bigger target.
            const auto row = getRowPosition (index, true);
            onInfo (infoIconBounds (r, row.getWidth(), row.getHeight()).toNearestInt() + row.getPosition());
        }
    }

    void listBoxItemDoubleClicked (int, const juce::MouseEvent&) override {}

    juce::MouseCursor getMouseCursorForRow (int index) override
    {
        return juce::isPositiveAndBelow (index, (int) rows.size()) && rows[(size_t) index].info ? juce::MouseCursor::PointingHandCursor
                                                                                                : juce::MouseCursor::NormalCursor;
    }

    /** Where a note's help icon is, in its row: just after the text. */
    static juce::Rectangle<float> infoIconBounds (const Row& r, int w, int h)
    {
        const auto font = theme::body (theme::type::small);
        const auto textWidth = juce::GlyphArrangement::getStringWidth (font, r.text);
        const auto x = std::min (12.0f + textWidth + 7.0f, (float) w - infoIconSize - 4.0f);

        // Level with the middle of the text's capitals (where drawText's centred
        // line puts them), not the row's middle, which sits higher.
        juce::GlyphArrangement cap;
        cap.addLineOfText (font, "N", 0.0f, ((float) h - font.getHeight()) * 0.5f + font.getAscent());
        const auto centreY = cap.getBoundingBox (0, -1, true).getCentreY();
        return { x, centreY - infoIconSize * 0.5f, infoIconSize, infoIconSize };
    }

public:
    std::function<void (juce::Rectangle<int>)> onInfo;   // a note's help icon was clicked; its bounds, in the list

private:

    std::vector<Row>& rows;
    std::function<void (const Row&)> onChosen;
};

//==============================================================================
/** The tags of the presets in the chosen scope, as chips on up to two rows.
    Lit ones narrow the list down. */
class PresetPanel::TagChips final : public juce::Component
{
public:
    std::function<void (const juce::String&)> onToggle;

    void set (const juce::StringArray& all, const juce::StringArray& on)
    {
        chips.clear();

        for (const auto& t : all)
            chips.push_back ({ t, on.contains (t, true), {} });

        repaint();
    }

    /** Places the chips in this width; returns the height they need. */
    int layOut (int width)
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
            c.bounds = row < maxRows ? juce::Rectangle<float> (x, (float) (row * rowHeight), w, (float) chipHeight) : juce::Rectangle<float>();
            x += w + 5.0f;
        }

        return chips.empty() ? 0 : std::min (row + 1, maxRows) * rowHeight;
    }

    void paint (juce::Graphics& g) override
    {
        const auto mouse = getMouseXYRelative().toFloat();

        for (const auto& c : chips)
            if (! c.bounds.isEmpty())
                drawStyleChip (g, c.bounds, c.name, -1, c.on, isMouseOver() && c.bounds.contains (mouse));
    }

    void mouseMove (const juce::MouseEvent&) override    { repaint(); }
    void mouseExit (const juce::MouseEvent&) override    { repaint(); }

    void mouseDown (const juce::MouseEvent& e) override
    {
        for (const auto& c : chips)
            if (c.bounds.contains (e.position))
            {
                // A copy: toggling it sets the chips again.
                const auto name = c.name;
                return onToggle (name);
            }
    }

private:
    static constexpr int chipHeight = 23, rowHeight = 28, maxRows = 2;

    struct Chip
    {
        juce::String name;
        bool on;
        juce::Rectangle<float> bounds;
    };

    std::vector<Chip> chips;
};

//==============================================================================
PresetPanel::PresetPanel (LithiumDrumsProcessor& p, const kitlibrary::Library& l, Callbacks c, std::shared_ptr<View> v)
    : processor (p), callbacks (std::move (c)), library (l), view (std::move (v))
{
    using namespace theme;

    search.setTextToShowWhenEmpty ("Search sound presets...", colours::textMuted);
    search.setFont (body (type::body));
    search.setIndents (10, 6);
    search.onTextChange = [this] { rebuildPresets(); };
    search.onEscapeKey = [this] { close(); };
    addAndMakeVisible (search);

    randomButton.onClick = [this] { loadRandom(); };
    addAndMakeVisible (randomButton);

    tagChips = std::make_unique<TagChips>();
    tagChips->onToggle = [this] (const juce::String& tag)
    {
        if (view->tags.contains (tag, true))
            view->tags.removeString (tag, true);
        else
            view->tags.add (tag);

        rebuildPresets();
    };
    addAndMakeVisible (*tagChips);

    scopeList = std::make_unique<Column> (scopeRows, [this] (const Row& r) { chooseScope (r); });
    scopeList->onMenu = [this] (const Row& r)
    {
        if (r.scope.startsWith (collectionPrefix))
            showCollectionMenu (r.scope.fromFirstOccurrenceOf (":", false, false));
    };

    presetList = std::make_unique<Column> (presetRows, [this] (const Row& r) { choosePreset (r); });
    presetList->onInfo = [this] (juce::Rectangle<int> icon) { showPresetHelp (icon); };
    presetList->onMenu = [this] (const Row& r) { showPresetMenu (r.file); };
    presetList->onStar = [this] (const Row& r)
    {
        const auto key = presets::keyFor (r.file);
        changeCollections ([key, on = ! r.starred] (auto& all) { all.setFavorite (key, on); });
    };

    kitList = std::make_unique<Column> (kitRows, [this] (const Row& r) { chooseKit (r); });

    for (auto* list : { scopeList.get(), presetList.get(), kitList.get() })
    {
        addAndMakeVisible (*list);
        list->addKeyListener (this);
    }

    search.addKeyListener (this);

    saveButton.setTooltip ("Save the changes into the current preset");
    saveAsButton.setTooltip ("Save everything (the kit, swapped pieces and every setting) as a new preset");
    tagsButton.setTooltip ("Describe how the current preset sounds, so the tags above find it (your own presets only)");
    collectButton.setTooltip ("Add the current preset to one of your collections, or take it out");
    deleteButton.setColour (juce::TextButton::textColourOffId, colours::warning);

    const std::pair<juce::TextButton*, std::function<void()>*> actions[] {
        { &saveButton, &callbacks.save }, { &saveAsButton, &callbacks.saveAs }, { &renameButton, &callbacks.rename },
        { &deleteButton, &callbacks.remove },
    };

    for (auto [button, action] : actions)
    {
        // Closed first: the action may show a dialog, which must not open under the call-out.
        button->onClick = [this, action]
        {
            auto run = *action;
            close();

            if (run)
                run();
        };
        addAndMakeVisible (*button);
    }

    tagsButton.onClick = [this] { askTags (processor.getPresetFile()); };
    collectButton.onClick = [this]
    {
        collectionsMenu (presets::keyFor (processor.getPresetFile()))
            .showMenuAsync (juce::PopupMenu::Options().withTargetComponent (collectButton).withDeletionCheck (*this));
    };
    addAndMakeVisible (tagsButton);
    addAndMakeVisible (collectButton);

    // The question that takes the actions' place.
    askLabel.setFont (body (type::body));
    askLabel.setColour (juce::Label::textColourId, colours::textMuted);
    askField.setFont (body (type::body));
    askField.setIndents (10, 6);
    askField.onReturnKey = [this] { finishAsking (true); };
    askField.onEscapeKey = [this] { finishAsking (false); };
    askOk.onClick = [this] { finishAsking (true); };
    askCancel.onClick = [this] { finishAsking (false); };

    for (auto* component : std::initializer_list<juce::Component*> { &askLabel, &askField, &askOk, &askCancel })
        addChildComponent (component);

    collections = presets::loadCollections();
    readPresets();

    // A collection or style that has gone since the panel was last open.
    if ((view->scope.startsWith (collectionPrefix) && collections.find (view->scope.fromFirstOccurrenceOf (":", false, false)) == nullptr)
        || (view->scope.startsWith (stylePrefix) && std::none_of (items.begin(), items.end(), [this] (const auto& i) { return inScope (i); })))
        view->scope = "all";

    setSize (width, height);
    rebuildScopes();
    rebuildPresets();
    rebuildKits();
    updateActions();
    enableKeyboardNavigation (*this);
    setWantsKeyboardFocus (true);
    processor.addChangeListener (this);
}

PresetPanel::~PresetPanel()
{
    processor.removeChangeListener (this);

    // Closed right after an arrow key: the marked preset still loads.
    if (pending != juce::File() && callbacks.loadPreset)
        juce::MessageManager::callAsync ([load = callbacks.loadPreset, file = pending] { load (file); });
}

void PresetPanel::parentHierarchyChanged()
{
    // Once it's on screen it takes the keyboard, for the arrow keys. The
    // panel rather than the search field, so nothing is typed by accident.
    juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<PresetPanel> (this)]
    {
        if (safe != nullptr && safe->isShowing() && ! safe->hasKeyboardFocus (true))
            safe->grabKeyboardFocus();
    });
}

void PresetPanel::changeListenerCallback (juce::ChangeBroadcaster*)
{
    // A preset or kit has loaded, from here or the host.
    rebuildPresets (false);
    rebuildKits();
    updateActions();
}

void PresetPanel::readPresets()
{
    items.clear();
    missingKits.clear();

    for (const auto& e : presets::scan())
    {
        items.push_back ({ e, presets::readDetails (e.file), presets::keyFor (e.file) });
        const auto& kit = items.back().details.kit;

        if (! presets::isKitInstalled (kit, library))
            missingKits[e.file] = { kit.name, packs::findPackWithKit (kit.name) };
    }
}

bool PresetPanel::inScope (const Item& item) const
{
    const auto& scope = view->scope;
    const auto name = scope.fromFirstOccurrenceOf (":", false, false);

    if (scope == "yours")                      return ! item.entry.factory;
    if (scope == "favorites")                  return collections.isFavorite (item.key);

    // A preset of your own is in a style if it's tagged with it.
    if (scope.startsWith (stylePrefix))        return item.entry.group.equalsIgnoreCase (name) || item.hasTag (name);

    if (scope.startsWith (collectionPrefix))
        return std::any_of (collections.list.begin(), collections.list.end(),
                            [&] (const auto& c) { return c.name.equalsIgnoreCase (name) && c.keys.contains (item.key); });

    return true;
}

void PresetPanel::rebuildScopes()
{
    scopeRows.clear();

    const auto add = [this] (const juce::String& name, const juce::String& scope)
    {
        // How many it lists: the scope is tried on each preset.
        const auto chosen = std::exchange (view->scope, scope);
        const auto count = std::count_if (items.begin(), items.end(), [this] (const auto& i) { return inScope (i); });
        view->scope = chosen;

        auto row = Row::item (name, {}, scope == chosen, juce::String (count));
        row.scope = scope;
        scopeRows.push_back (std::move (row));
    };

    add ("All", "all");
    add ("Yours", "yours");
    add ("Favorites", "favorites");
    scopeRows.push_back (Row::heading ("Collections"));

    for (const auto& c : collections.list)
    {
        add (c.name, collectionPrefix + c.name);
        scopeRows.back().tooltip = juce::String (c.pinned ? "Pinned. " : "") + "Right-click to pin, rename or delete this collection.";
    }

    auto newRow = Row::item ("+ New collection", {}, false);
    newRow.scope = "new";
    scopeRows.push_back (std::move (newRow));
    scopeRows.push_back (Row::heading ("Styles"));

    juce::StringArray styles;

    for (const auto& i : items)
        if (i.entry.group.isNotEmpty())
            styles.addIfNotAlreadyThere (i.entry.group);

    for (const auto& s : styles)
        add (s, stylePrefix + s);

    scopeList->refresh (false);
}

void PresetPanel::chooseScope (const Row& r)
{
    if (r.scope == "new")
        return askNewCollection ({});

    view->scope = r.scope;
    rebuildScopes();
    rebuildPresets();
}

juce::File PresetPanel::shownPreset() const
{
    return pending != juce::File() ? pending : processor.getPresetFile();
}

void PresetPanel::rebuildPresets (bool scrollToCurrent)
{
    presetRows.clear();
    listed.clear();

    // The tags the scope's presets have, the commonest first. Lit ones that
    // none of them has are let go of, or they'd hide everything.
    std::map<juce::String, int> counts;

    for (const auto& i : items)
        if (inScope (i))
            for (const auto& t : i.details.tags)
            {
                const auto known = std::find_if (counts.begin(), counts.end(), [&] (const auto& c) { return c.first.equalsIgnoreCase (t); });
                ++(known != counts.end() ? known->second : counts[t]);
            }

    std::vector<std::pair<juce::String, int>> byCount (counts.begin(), counts.end());
    std::stable_sort (byCount.begin(), byCount.end(), [] (const auto& a, const auto& b) { return a.second > b.second; });
    juce::StringArray tags;

    for (const auto& [tag, count] : byCount)
        tags.add (tag);

    for (int i = view->tags.size(); --i >= 0;)
        if (! tags.contains (view->tags[i], true))
            view->tags.remove (i);

    tagChips->set (tags, view->tags);

    const auto current = shownPreset();
    const auto modified = pending == juce::File() && processor.isPresetModified();

    juce::StringArray words;
    words.addTokens (search.getText(), " ", "\"");
    words.removeEmptyStrings();
    const auto narrowed = view->scope != "all" || ! view->tags.isEmpty() || ! words.isEmpty();

    for (const auto factory : { false, true })
    {
        const auto firstRow = presetRows.size();
        presetRows.push_back (Row::heading (factory ? "Factory" : "Your presets"));
        auto any = false, matched = false;
        juce::String group;

        for (const auto& item : items)
        {
            const auto& e = item.entry;

            if (e.factory != factory)
                continue;

            any = true;

            if (! inScope (item)
                || ! std::all_of (view->tags.begin(), view->tags.end(), [&] (const auto& t) { return item.hasTag (t); }))
                continue;

            // A word can match the preset's style or a tag too ("jazz", "dry").
            if (! std::all_of (words.begin(), words.end(), [&] (const auto& w)
                               { return e.name.containsIgnoreCase (w) || e.group.containsIgnoreCase (w)
                                     || item.details.tags.joinIntoString (" ").containsIgnoreCase (w); }))
                continue;

            // Factory presets are grouped by style, a sub-heading each under "Factory".
            if (e.group.isNotEmpty() && e.group != group)
            {
                group = e.group;
                presetRows.push_back (Row::subheading (group));
            }

            matched = true;
            const auto isCurrent = e.file == current;
            auto row = Row::item (e.name + (isCurrent && modified ? " *" : ""), e.file, isCurrent);
            row.canStar = true;
            row.starred = collections.isFavorite (item.key);
            row.tooltip = item.details.description;

            if (! item.details.tags.isEmpty())
                row.tooltip << (row.tooltip.isEmpty() ? "" : "\n") << item.details.tags.joinIntoString (", ");

            // Its kit isn't installed: greyed, with the kit it needs and that kit's download.
            if (const auto missing = missingKits.find (e.file); missing != missingKits.end())
            {
                const auto& [kitName, pack] = missing->second;
                row.available = false;
                row.needsKit = kitName.isNotEmpty() ? kitName : juce::String ("its kit");
                row.detail = pack != nullptr ? packs::formatSize (pack->downloadSize()) : juce::String();
            }
            else
            {
                listed.push_back (e.file);
            }

            presetRows.push_back (std::move (row));
        }

        if (matched)
            continue;

        // Narrowed down, a part with nothing to show is left out altogether.
        if (narrowed)
            presetRows.resize (firstRow);
        else if (! any && factory)
            presetRows.push_back (Row::note ("None installed yet."));
        else if (! any)
        {
            auto note = Row::note ("No custom presets yet.");
            note.info = true;
            presetRows.push_back (std::move (note));
        }
    }

    if (presetRows.empty())
        presetRows.push_back (Row::note (! view->tags.isEmpty() || ! words.isEmpty() ? "No presets match."
                                         : view->scope == "favorites" ? "Click a preset's star to add it here."
                                         : view->scope == "yours"     ? "No custom presets yet. Save as... makes one."
                                                                      : "Right-click a preset to add it here."));

    randomButton.setEnabled (! listed.empty());
    resized();     // the chips may need another row
    presetList->refresh (scrollToCurrent);
}

void PresetPanel::rebuildKits()
{
    // The kits, grouped by content pack, each pack's kits before its presets.
    kitRows.clear();
    const auto currentKit = processor.getKitFolder();
    const auto noPreset = processor.getPresetFile() == juce::File();
    int lastPack = std::numeric_limits<int>::min();

    for (const auto& kit : library.kits)
    {
        if (kit.pack != lastPack)
        {
            const auto* pack = library.packOf (kit);
            kitRows.push_back (Row::subheading (pack != nullptr ? pack->name : juce::String ("Other kits")));
            lastPack = kit.pack;
        }

        kitRows.push_back (Row::item (kit.credits().name, kit.folder, noPreset && kit.folder == currentKit));
    }

    // Libraries that aren't installed: grayed, with their download size. Choosing one opens the kit browser.
    auto headed = false;

    for (const auto& pack : packs::catalog())
    {
        if (pack.type != packs::CatalogPack::Type::kits
            || std::any_of (library.packs.begin(), library.packs.end(), [&] (const auto& lp) { return lp.id == pack.id; }))
            continue;

        if (! headed)
            kitRows.push_back (Row::subheading ("Not installed: download in Browse"));

        headed = true;
        kitRows.push_back (Row::item (pack.name, {}, false, packs::formatSize (pack.downloadSize()), false));
    }

    if (library.kits.empty() && ! headed)
        kitRows.push_back (Row::note ("No kits in the kits folder."));

    kitList->refresh (false);
}

void PresetPanel::updateActions()
{
    // Save only means something for a changed preset of your own.
    const auto preset = processor.getPresetFile();
    const auto isUserPreset = preset.existsAsFile() && ! presets::isFactory (preset);
    saveButton.setEnabled (isUserPreset && processor.isPresetModified());
    saveAsButton.setEnabled (processor.getKitInfo() != nullptr);
    renameButton.setEnabled (isUserPreset);
    deleteButton.setEnabled (isUserPreset);
    tagsButton.setEnabled (isUserPreset);
    collectButton.setEnabled (preset.existsAsFile());
}

//==============================================================================
bool PresetPanel::keyPressed (const juce::KeyPress& key, juce::Component*)
{
    if (key == juce::KeyPress::upKey)      { step (-1); return true; }
    if (key == juce::KeyPress::downKey)    { step (1);  return true; }

    if (key == juce::KeyPress::returnKey)
    {
        close();
        return true;
    }

    return false;
}

void PresetPanel::step (int delta)
{
    if (listed.empty())
        return;

    const auto at = std::find (listed.begin(), listed.end(), shownPreset());
    const auto last = (int) listed.size() - 1;
    const auto next = at == listed.end() ? (delta > 0 ? 0 : last)
                                         : juce::jlimit (0, last, (int) (at - listed.begin()) + delta);

    if (at == listed.end() || listed[(size_t) next] != *at)
        audition (listed[(size_t) next], auditionDelayMs);
}

void PresetPanel::loadRandom()
{
    auto choices = listed;
    std::erase (choices, shownPreset());

    if (! choices.empty())
        audition (choices[(size_t) juce::Random::getSystemRandom().nextInt ((int) choices.size())], 1);
}

void PresetPanel::audition (const juce::File& file, int delayMs)
{
    pending = file;
    rebuildPresets();
    startTimer (delayMs);
}

void PresetPanel::timerCallback()
{
    stopTimer();

    if (const auto file = std::exchange (pending, juce::File()); file != juce::File() && callbacks.loadPreset)
        callbacks.loadPreset (file);

    rebuildPresets();
    rebuildKits();
    updateActions();
}

//==============================================================================
void PresetPanel::changeCollections (const std::function<void (presets::Collections&)>& change)
{
    if (const auto r = presets::editCollections (change); r.failed())
        juce::Logger::writeToLog (r.getErrorMessage());

    collections = presets::loadCollections();
    rebuildScopes();
    rebuildPresets (false);
}

juce::PopupMenu PresetPanel::collectionsMenu (const juce::String& key)
{
    juce::PopupMenu menu;

    for (const auto& c : collections.list)
    {
        const auto isIn = c.keys.contains (key);
        menu.addItem (c.name, true, isIn, [this, name = c.name, key, isIn]
        {
            changeCollections ([&] (auto& all) { all.setMember (name, key, ! isIn); });
        });
    }

    if (! collections.list.empty())
        menu.addSeparator();

    menu.addItem ("New collection...", [this, key] { askNewCollection (key); });
    return menu;
}

void PresetPanel::showPresetMenu (const juce::File& file)
{
    const auto key = presets::keyFor (file);
    const auto isFavorite = collections.isFavorite (key);

    juce::PopupMenu menu;
    menu.addItem ("Favorite", true, isFavorite, [this, key, isFavorite]
    {
        changeCollections ([&] (auto& all) { all.setFavorite (key, ! isFavorite); });
    });
    menu.addSubMenu ("Add to collection", collectionsMenu (key));

    if (! presets::isFactory (file))
        menu.addItem ("Tags...", [this, file] { askTags (file); });

    menu.showMenuAsync (juce::PopupMenu::Options().withMousePosition().withDeletionCheck (*this));
}

void PresetPanel::showCollectionMenu (const juce::String& name)
{
    const auto* c = collections.find (name);

    if (c == nullptr)
        return;

    juce::PopupMenu menu;
    menu.addItem ("Pin to the top", true, c->pinned, [this, name, pin = ! c->pinned]
    {
        changeCollections ([&] (auto& all) { all.setPinned (name, pin); });
    });
    menu.addItem ("Rename...", [this, name]
    {
        ask ("Rename the collection:", name, [this, name] (const juce::String& text) -> juce::String
        {
            auto renamed = false;
            const auto wasShown = view->scope == collectionPrefix + name;
            changeCollections ([&] (auto& all) { renamed = all.rename (name, text); });

            if (! renamed)
                return "That name is taken. Another one:";

            if (wasShown)
                view->scope = collectionPrefix + text;

            rebuildScopes();
            rebuildPresets (false);
            return {};
        });
    });
    menu.addItem ("Delete (keeps the presets)", [this, name]
    {
        if (view->scope == collectionPrefix + name)
            view->scope = "all";

        changeCollections ([&] (auto& all) { all.remove (name); });
    });
    menu.showMenuAsync (juce::PopupMenu::Options().withMousePosition().withDeletionCheck (*this));
}

void PresetPanel::askNewCollection (const juce::String& presetKey)
{
    ask ("Name the collection:", {}, [this, presetKey] (const juce::String& text) -> juce::String
    {
        auto added = false;
        changeCollections ([&] (auto& all)
        {
            added = all.add (text);

            if (added && presetKey.isNotEmpty())
                all.setMember (text, presetKey, true);
        });

        return added ? juce::String() : juce::String ("That name is taken. Another one:");
    });
}

void PresetPanel::askTags (const juce::File& file)
{
    ask ("Tags, with commas between:", presets::readDetails (file).tags.joinIntoString (", "), [this, file] (const juce::String& text) -> juce::String
    {
        if (const auto r = presets::writeTags (file, presets::parseTags (text)); r.failed())
            return r.getErrorMessage();

        readPresets();
        rebuildScopes();
        rebuildPresets (false);
        return {};
    });
}

void PresetPanel::ask (const juce::String& question, const juce::String& text, std::function<juce::String (const juce::String&)> onOk)
{
    onAsked = std::move (onOk);
    askLabel.setText (question, juce::dontSendNotification);
    askField.setText (text, false);
    resized();
    askField.grabKeyboardFocus();
    askField.selectAll();
}

void PresetPanel::finishAsking (bool ok)
{
    const auto text = askField.getText().trim();

    // Tags may be cleared; a collection's name can't be empty, and says so itself.
    if (ok && onAsked)
        if (const auto problem = onAsked (text); problem.isNotEmpty())
            return askLabel.setText (problem, juce::dontSendNotification);

    onAsked = nullptr;
    resized();
    grabKeyboardFocus();
}

void PresetPanel::showPresetHelp (juce::Rectangle<int> icon)
{
    // In a call-out of its own, pointing at the icon. The preset menu stays
    // open under it; a click anywhere else closes the help.
    HelpPopover::show (*presetList, icon, "Your presets",
                       { "A sound preset saves your whole sound: the kit, any pieces you swapped in, how each drum is tuned "
                         "and shaped, the mix and the effects. Your MIDI map and the Grooves page aren't part of it.",
                         "To make one, change anything you like on the Kit, Edit, Mixer or FX pages, then open this menu and "
                         "click Save as... at the bottom. It's listed here from then on, and loads in any project.",
                         "Tags... describes how it sounds, so the tags above find it. Right-click any preset to add it to a collection." });
}

void PresetPanel::close()
{
    // The call-out owns this panel; dismissing it deletes us asynchronously.
    if (auto* box = findParentComponentOfClass<juce::CallOutBox>())
        box->dismiss();
}

void PresetPanel::choosePreset (const Row& r)
{
    // Callbacks copied first: closing deletes this panel.
    const auto file = r.file;
    const auto kitName = r.available ? juce::String() : missingKits[file].name;
    auto load = r.available ? callbacks.loadPreset : nullptr;
    auto showKit = callbacks.showKit;
    close();

    if (load)
        load (file);
    else if (showKit)
        showKit (kitName);
}

void PresetPanel::chooseKit (const Row& r)
{
    const auto file = r.file;
    auto action = r.available ? callbacks.loadKit : nullptr;
    auto browse = callbacks.browse;
    close();

    if (action)
        action (file);
    else if (browse)
        browse();
}

void PresetPanel::paint (juce::Graphics& g)
{
    using namespace theme;

    g.setColour (colours::textMuted);

    const std::pair<const juce::Component*, const char*> headings[] {
        { scopeList.get(), "SHOW" }, { &search, "SOUND PRESETS" }, { kitList.get(), "START FROM A KIT" },
    };

    for (const auto& [column, text] : headings)
        drawTrackedText (g, text, label (12.5f, Weight::bold), 0.1f,
                         { (float) column->getX(), (float) space::sm, 200.0f, (float) columnHeadingHeight }, juce::Justification::centredLeft);

    // A rule between the columns, and one over the action bar.
    g.setColour (colours::border);

    for (const auto* column : { static_cast<const juce::Component*> (&search), static_cast<const juce::Component*> (kitList.get()) })
        g.fillRect (column->getX() - space::md, space::sm, 1, getHeight() - actionBarHeight - 2 * space::sm);

    g.fillRect (space::md, getHeight() - actionBarHeight, getWidth() - 2 * space::md, 1);
}

void PresetPanel::resized()
{
    using namespace theme;

    auto area = getLocalBounds().reduced (space::md, 0);
    auto bar = area.removeFromBottom (actionBarHeight).withSizeKeepingCentre (area.getWidth(), size::button);
    area.removeFromTop (space::sm + columnHeadingHeight + space::xs);
    area.removeFromBottom (space::sm);

    scopeList->setBounds (area.removeFromLeft (scopeWidth));
    area.removeFromLeft (2 * space::md);
    auto middle = area.removeFromLeft (presetWidth);
    area.removeFromLeft (2 * space::md);
    kitList->setBounds (area);

    auto top = middle.removeFromTop (size::button);
    randomButton.setBounds (top.removeFromRight (size::button));
    top.removeFromRight (space::sm);
    search.setBounds (top);
    middle.removeFromTop (space::sm);
    tagChips->setBounds (middle.removeFromTop (tagChips->layOut (middle.getWidth())));
    middle.removeFromTop (space::xs);
    presetList->setBounds (middle);

    // The actions, one width for all; or, while it asks something, the question.
    constexpr int buttonWidth = 104;
    juce::Component* const actions[] { &saveButton, &saveAsButton, &renameButton, &deleteButton, &tagsButton, &collectButton };
    const auto asking = onAsked != nullptr;
    auto actionArea = bar;

    for (auto* b : actions)
    {
        b->setVisible (! asking);
        b->setBounds (actionArea.removeFromLeft (buttonWidth));
        actionArea.removeFromLeft (space::sm);
    }

    for (auto* c : std::initializer_list<juce::Component*> { &askLabel, &askField, &askOk, &askCancel })
        c->setVisible (asking);

    askLabel.setBounds (bar.removeFromLeft (230));
    askCancel.setBounds (bar.removeFromRight (80));
    bar.removeFromRight (space::sm);
    askOk.setBounds (bar.removeFromRight (80));
    bar.removeFromRight (space::sm);
    askField.setBounds (bar);
}

} // namespace lithium
