#include "PresetPanel.h"

#include "Controls.h"
#include "Theme.h"

namespace lithium
{

namespace
{
    constexpr int headingHeight = 22, actionBarHeight = 48;
    constexpr int scopeWidth = 196;
    constexpr int auditionDelayMs = 200;      // holding an arrow key down passes presets by without loading each

    const juce::String libraryPrefix { "library:" };
}

PresetPanel::PresetPanel (LithiumDrumsProcessor& p, Callbacks c)
    : processor (p), callbacks (std::move (c)),
      library (LibraryIndex::read (p.getKitsFolder())), collections (presets::loadCollections()),
      scopeList (scopeRows, [this] (const Row& r)
      {
          scope = r.scope;
          rebuildScopes();
          rebuildList();
      }),
      list (rows, [this] (const Row& r) { choose (r); })
{
    list.onStar = [this] (const Row& r)
    {
        const auto r2 = presets::editCollections ([&] (auto& all) { all.setFavorite (presets::keyFor (r.file), ! r.starred); });

        if (r2.failed())
            juce::Logger::writeToLog (r2.getErrorMessage());

        collections = presets::loadCollections();
        rebuildScopes();
        rebuildList (false);
    };

    for (auto* l : { &scopeList, &list })
    {
        addAndMakeVisible (*l);
        l->addKeyListener (this);
    }

    saveButton.setTooltip ("Save the changes into the current preset (your own presets only)");
    saveAsButton.setTooltip ("Save everything (the kit, swapped pieces and every setting) as a new preset");
    libraryButton.setTooltip ("Search every preset, download kits, and sort, rename or delete your presets");

    const std::pair<juce::TextButton*, std::function<void()>*> actions[] {
        { &saveButton, &callbacks.save }, { &saveAsButton, &callbacks.saveAs }, { &libraryButton, &callbacks.openLibrary },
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

    // It opens on the loaded kit, or the first one there is.
    const auto loaded = library.findShelfWithKit (processor.getKitFolder());
    scope = library.anyInstalled() ? libraryPrefix + library.shelves[(size_t) std::max (0, loaded)].pack.id : juce::String ("yours");

    setSize (width, height);
    rebuildScopes();
    rebuildList();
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
    // Once it's on screen it takes the keyboard, for the arrow keys.
    juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<PresetPanel> (this)]
    {
        if (safe != nullptr && safe->isShowing() && ! safe->hasKeyboardFocus (true))
            safe->grabKeyboardFocus();
    });
}

void PresetPanel::changeListenerCallback (juce::ChangeBroadcaster*)
{
    // A preset or kit has loaded, from here or the host.
    rebuildList (false);
    updateActions();
}

//==============================================================================
void PresetPanel::rebuildScopes()
{
    scopeRows.clear();

    const auto add = [this] (const juce::String& name, const juce::String& rowScope, int count)
    {
        auto row = Row::item (name, {}, rowScope == scope, juce::String (count));
        row.scope = rowScope;
        scopeRows.push_back (std::move (row));
    };

    for (const auto& s : library.shelves)
        if (s.missing == nullptr)
            add (s.pack.name, libraryPrefix + s.pack.id, s.numPresets);

    if (! library.anyInstalled())
        scopeRows.push_back (Row::note ("None yet: see the Library page."));

    // Counted as they're listed: only the ones that can be played.
    const auto count = [this] (auto&& wanted)
    {
        return (int) std::count_if (library.presets.begin(), library.presets.end(), [&] (const auto& p) { return p.available && wanted (p); });
    };

    scopeRows.push_back (Row::heading ("Your presets"));
    add ("Favorites", "favorites", count ([this] (const auto& p) { return collections.isFavorite (p.key); }));
    add ("Yours", "yours", count ([] (const auto& p) { return ! p.entry.factory; }));

    scopeList.refresh();
}

juce::File PresetPanel::shownPreset() const
{
    return pending != juce::File() ? pending : processor.getPresetFile();
}

void PresetPanel::rebuildList (bool scrollToCurrent)
{
    rows.clear();
    listed.clear();

    const auto shelfIndex = scope.startsWith (libraryPrefix) ? library.findShelf (scope.substring (libraryPrefix.length())) : -1;

    // The kit as it comes, first.
    if (shelfIndex >= 0)
    {
        const auto& kits = library.shelves[(size_t) shelfIndex].kits;
        const auto noPreset = pending == juce::File() && processor.getPresetFile() == juce::File();
        const auto single = kits.size() == 1;

        if (! single)
            rows.push_back (Row::heading ("Plain kits"));

        for (const auto& k : kits)
        {
            auto row = Row::item (single ? juce::String ("Plain kit") : k.name(), k.folder, noPreset && k.folder == processor.getKitFolder());
            row.tooltip = k.name() + " with its own settings, without a preset";
            rows.push_back (std::move (row));
        }

        if (! single)
            rows.push_back (Row::heading ("Presets"));
    }

    const auto current = shownPreset();
    const auto modified = pending == juce::File() && processor.isPresetModified();

    for (const auto& p : library.presets)
    {
        const auto wanted = shelfIndex >= 0 ? p.shelf == shelfIndex
                          : scope == "favorites" ? collections.isFavorite (p.key) : ! p.entry.factory;

        if (! wanted || ! p.available)
            continue;

        rows.push_back (Row::preset (p, p.entry.file == current, modified, collections.isFavorite (p.key)));
        listed.push_back (p.entry.file);
    }

    if (listed.empty())
        rows.push_back (Row::note (shelfIndex >= 0 ? "No presets for this kit yet."
                                   : scope == "favorites" ? "Click a preset's star to add it here."
                                                          : "None yet. Save as... makes one."));

    list.refresh (scrollToCurrent);
    repaint();
}

void PresetPanel::updateActions()
{
    // Save only means something for a changed preset of your own.
    const auto preset = processor.getPresetFile();
    saveButton.setEnabled (preset.existsAsFile() && ! presets::isFactory (preset) && processor.isPresetModified());
    saveAsButton.setEnabled (processor.getKitInfo() != nullptr);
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

    if (at != listed.end() && listed[(size_t) next] == *at)
        return;

    pending = listed[(size_t) next];
    rebuildList();
    startTimer (auditionDelayMs);
}

void PresetPanel::timerCallback()
{
    stopTimer();

    if (const auto file = std::exchange (pending, juce::File()); file != juce::File() && callbacks.loadPreset)
        callbacks.loadPreset (file);

    rebuildList();
    updateActions();
}

void PresetPanel::choose (const Row& r)
{
    // Copied first: closing deletes this panel. What's clicked wins over a preset an arrow key had marked.
    const auto file = r.file;
    auto load = r.canStar ? callbacks.loadPreset : callbacks.loadKit;
    pending = juce::File();
    close();

    if (load)
        load (file);
}

void PresetPanel::close()
{
    // The call-out owns this panel; dismissing it deletes us asynchronously.
    if (auto* box = findParentComponentOfClass<juce::CallOutBox>())
        box->dismiss();
}

//==============================================================================
void PresetPanel::paint (juce::Graphics& g)
{
    using namespace theme;

    const auto shelf = scope.startsWith (libraryPrefix) ? library.findShelf (scope.substring (libraryPrefix.length())) : -1;
    const auto title = shelf >= 0 ? library.shelves[(size_t) shelf].pack.name : scope == "favorites" ? juce::String ("Favorites") : juce::String ("Yours");

    g.setColour (colours::textMuted);

    for (const auto& [column, text] : { std::pair { &scopeList, juce::String ("Kits") }, std::pair { &list, title } })
        drawTrackedText (g, text.toUpperCase(), label (12.5f, Weight::bold), 0.1f,
                         { (float) column->getX() + 8.0f, (float) space::sm, (float) column->getWidth() - 8.0f, (float) headingHeight },
                         juce::Justification::centredLeft);

    // A rule between the columns, and one over the actions.
    g.setColour (colours::border);
    g.fillRect (list.getX() - space::sm, space::sm, 1, getHeight() - actionBarHeight - 2 * space::sm);
    g.fillRect (space::md, getHeight() - actionBarHeight, getWidth() - 2 * space::md, 1);
}

void PresetPanel::resized()
{
    using namespace theme;

    auto area = getLocalBounds().reduced (space::md, 0);
    auto bar = area.removeFromBottom (actionBarHeight).withSizeKeepingCentre (area.getWidth(), size::button);
    area.removeFromTop (space::sm + headingHeight + space::xs);
    area.removeFromBottom (space::sm);

    scopeList.setBounds (area.removeFromLeft (scopeWidth));
    area.removeFromLeft (2 * space::sm);
    list.setBounds (area);

    saveButton.setBounds (bar.removeFromLeft (100));
    bar.removeFromLeft (space::sm);
    saveAsButton.setBounds (bar.removeFromLeft (100));
    libraryButton.setBounds (bar.removeFromRight (126));
}

} // namespace lithium
