#pragma once

#include "Controls.h"
#include "KitLibrary.h"
#include "PluginProcessor.h"
#include "PresetCollections.h"
#include "packs/PackInstaller.h"

#include <map>

namespace lithium
{

/** The preset box's drop-down. On the left, which presets to list: all,
    yours, favorites, one of your collections or one style. In the middle, the
    presets (yours, then factory), with a search field, tags to narrow them
    down and a die to pick one at random. On the right, the kits (by content
    pack; choosing one starts afresh from it). The preset actions are along
    the bottom. (The kit browser has its own button beside the box.)

    Clicking a preset loads it and closes the panel. The up and down arrow
    keys and the die load presets and leave it open, to try one after another
    while a groove plays; Return closes it. A preset whose kit
    isn't installed is greyed, with the kit it needs; choosing it opens the
    kit browser on that kit, to download it. It's
    shown in a call-out under the preset box and closes when something is
    chosen. The header does the work through the callbacks, so it can ask
    for names and report problems. */
class PresetPanel final : public juce::Component,
                          private juce::KeyListener,
                          private juce::Timer,
                          private juce::ChangeListener
{
public:
    struct Callbacks
    {
        std::function<void (const juce::File&)> loadPreset, loadKit;
        std::function<void()> save, saveAs, rename, remove, browse;
        std::function<void (const juce::String& kitName)> showKit;   // opens the kit browser on that kit
    };

    /** What the lists are narrowed down to. The header keeps it, so the panel
        opens the way it was left. */
    struct View
    {
        juce::String scope = "all";     // "all", "yours", "favorites", "collection:<name>" or "style:<name>"
        juce::StringArray tags;         // a preset must have every one
    };

    PresetPanel (LithiumDrumsProcessor&, const kitlibrary::Library&, Callbacks, std::shared_ptr<View>);
    ~PresetPanel() override;

    void paint (juce::Graphics&) override;
    void resized() override;

    static constexpr int width = 920, height = 520;

private:
    struct Row
    {
        enum class Kind { heading, subheading, item, note };

        Kind kind = Kind::item;
        juce::String text, detail;      // detail: shown muted on the right (a pack's size)
        juce::File file;                // the preset, or the kit
        bool current = false;
        bool available = true;          // a kit that isn't installed yet is listed, greyed
        juce::String needsKit;          // a preset whose kit isn't installed: that kit's name
        juce::String tooltip;
        juce::String scope;             // on the left: the View::scope it chooses, or "new"
        bool canStar = false, starred = false;   // a preset: its favorite star
        bool info = false;              // a note with a "?" icon, which opens the preset help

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
    };

    class Column;
    class TagChips;

    struct MissingKit
    {
        juce::String name;              // the kit's name, as the preset saved it
        const packs::CatalogPack* pack = nullptr;   // the pack that installs it, if the catalog has one
    };

    /** A preset, with what the lists need of its file, read once on opening. */
    struct Item
    {
        presets::Entry entry;
        presets::Details details;
        juce::String key;               // see presets::keyFor()

        bool hasTag (const juce::String& tag) const    { return details.tags.contains (tag, true); }
    };

    bool keyPressed (const juce::KeyPress& key) override                      { return keyPressed (key, this); }
    bool keyPressed (const juce::KeyPress&, juce::Component*) override;
    void timerCallback() override;
    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void parentHierarchyChanged() override;

    void readPresets();
    void rebuildScopes();
    void rebuildPresets (bool scrollToCurrent = true);
    void rebuildKits();
    void updateActions();
    bool inScope (const Item&) const;
    void chooseScope (const Row&);

    juce::File shownPreset() const;              // the one marked: about to load, or loaded
    void audition (const juce::File&, int delayMs);
    void step (int delta);
    void loadRandom();

    void changeCollections (const std::function<void (presets::Collections&)>&);
    void showPresetMenu (const juce::File&);
    void showCollectionMenu (const juce::String& name);
    juce::PopupMenu collectionsMenu (const juce::String& key);
    void askNewCollection (const juce::String& presetKey);
    void askTags (const juce::File&);

    /** Asks for a line of text in place of the actions. A question over the
        editor would open under the call-out. onOk returns what's wrong with
        the text, or nothing if it was used. */
    void ask (const juce::String& question, const juce::String& text, std::function<juce::String (const juce::String&)> onOk);
    void finishAsking (bool ok);

    void showPresetHelp (juce::Rectangle<int> icon);
    void close();
    void choosePreset (const Row&);
    void chooseKit (const Row&);

    LithiumDrumsProcessor& processor;
    Callbacks callbacks;
    const kitlibrary::Library& library;
    std::shared_ptr<View> view;
    presets::Collections collections;
    std::vector<Item> items;
    std::vector<juce::File> listed;                   // the listed presets that can load, in order
    juce::File pending;                               // the preset about to be auditioned
    std::vector<Row> scopeRows, presetRows, kitRows;
    std::map<juce::File, MissingKit> missingKits;     // presets whose kit isn't installed, read once on opening

    juce::TextEditor search;
    DiceButton randomButton { "Random preset", "Load a random preset from the ones listed" };
    std::unique_ptr<TagChips> tagChips;
    std::unique_ptr<Column> scopeList, presetList, kitList;
    juce::TextButton saveButton { "Save" }, saveAsButton { "Save as..." }, renameButton { "Rename..." },
        deleteButton { "Delete..." }, tagsButton { "Tags..." }, collectButton { "Add to..." };

    juce::Label askLabel;
    juce::TextEditor askField;
    juce::TextButton askOk { "OK" }, askCancel { "Cancel" };
    std::function<juce::String (const juce::String&)> onAsked;   // set while asking
};

} // namespace lithium
