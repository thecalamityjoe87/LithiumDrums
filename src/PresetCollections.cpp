#include "PresetCollections.h"

#include "Presets.h"

namespace lithium::presets
{

namespace
{
    juce::File collectionsFile()    { return Settings::getPresetsFolder().getChildFile ("Collections.json"); }

    juce::StringArray toStrings (const juce::var& v)
    {
        juce::StringArray result;

        if (const auto* items = v.getArray())
            for (const auto& i : *items)
                result.addIfNotAlreadyThere (i.toString());

        result.removeEmptyStrings();
        return result;
    }

    juce::var toVar (const juce::StringArray& strings)
    {
        juce::Array<juce::var> items;

        for (const auto& s : strings)
            items.add (s);

        return items;
    }

    void setPresent (juce::StringArray& strings, const juce::String& s, bool present)
    {
        if (present)
            strings.addIfNotAlreadyThere (s);
        else
            strings.removeString (s);
    }

    /** Reads the file; false if it's there but isn't a collections file. */
    bool readFile (Collections& result)
    {
        result = {};
        const auto file = collectionsFile();

        if (! file.existsAsFile())
            return true;

        const auto json = juce::JSON::parse (file);

        if (! json.isObject())
            return false;

        result.favorites = toStrings (json["favorites"]);

        if (const auto* items = json["collections"].getArray())
            for (const auto& c : *items)
                if (result.add (c["name"].toString()))
                {
                    const auto name = c["name"].toString().trim();
                    result.find (name)->keys = toStrings (c["presets"]);
                    result.setPinned (name, (bool) c["pinned"]);
                }

        return true;
    }
}

void Collections::setFavorite (const juce::String& key, bool on)    { setPresent (favorites, key, on); }

Collection* Collections::find (const juce::String& name)
{
    for (auto& c : list)
        if (c.name.equalsIgnoreCase (name.trim()))
            return &c;

    return nullptr;
}

bool Collections::add (const juce::String& name)
{
    if (name.trim().isEmpty() || find (name) != nullptr)
        return false;

    list.push_back ({ name.trim(), false, {} });
    sort();
    return true;
}

bool Collections::rename (const juce::String& name, const juce::String& newName)
{
    auto* c = find (name);
    const auto* taken = find (newName);

    // Changing only the capitals finds the collection itself, which is fine.
    if (c == nullptr || newName.trim().isEmpty() || (taken != nullptr && taken != c))
        return false;

    c->name = newName.trim();
    sort();
    return true;
}

void Collections::remove (const juce::String& name)
{
    std::erase_if (list, [&] (const auto& c) { return c.name.equalsIgnoreCase (name.trim()); });
}

void Collections::setPinned (const juce::String& name, bool on)
{
    if (auto* c = find (name))
        c->pinned = on;

    sort();
}

void Collections::setMember (const juce::String& name, const juce::String& key, bool on)
{
    if (auto* c = find (name))
        setPresent (c->keys, key, on);
}

void Collections::replaceKey (const juce::String& oldKey, const juce::String& newKey)
{
    const auto replace = [&] (juce::StringArray& keys)
    {
        const auto i = keys.indexOf (oldKey);

        if (i < 0)
            return;

        if (newKey.isEmpty() || keys.contains (newKey))
            keys.remove (i);
        else
            keys.set (i, newKey);
    };

    replace (favorites);

    for (auto& c : list)
        replace (c.keys);
}

void Collections::sort()
{
    std::stable_sort (list.begin(), list.end(), [] (const Collection& a, const Collection& b)
    {
        return a.pinned != b.pinned ? a.pinned : a.name.compareNatural (b.name) < 0;
    });
}

//==============================================================================
juce::String keyFor (const juce::File& preset)
{
    if (preset == juce::File())
        return {};

    if (! isFactory (preset))
        return "user/" + nameOf (preset);

    const auto path = preset.getRelativePathFrom (Settings::getFactoryPresetsFolder()).replaceCharacter ('\\', '/');
    return "factory/" + path.upToLastOccurrenceOf (fileExtension, false, true);
}

Collections loadCollections()
{
    Collections result;
    readFile (result);
    return result;
}

juce::Result editCollections (const std::function<void (Collections&)>& change)
{
    // Another process (a second host) may have the file open too.
    juce::InterProcessLock lock ("LithiumDrumsCollections");
    const juce::InterProcessLock::ScopedLockType locked (lock);

    const auto file = collectionsFile();
    Collections collections;

    if (! readFile (collections) && ! file.moveFileTo (file.getSiblingFile (file.getFileName() + ".damaged")))
        return juce::Result::fail ("The collections file is damaged and couldn't be set aside: " + file.getFullPathName());

    change (collections);

    juce::Array<juce::var> list;

    for (const auto& c : collections.list)
    {
        auto item = std::make_unique<juce::DynamicObject>();
        item->setProperty ("name", c.name);
        item->setProperty ("pinned", c.pinned);
        item->setProperty ("presets", toVar (c.keys));
        list.add (juce::var (item.release()));
    }

    // The var takes ownership of the object.
    auto root = std::make_unique<juce::DynamicObject>();
    root->setProperty ("favorites", toVar (collections.favorites));
    root->setProperty ("collections", list);

    // replaceWithText writes a temporary file and moves it into place.
    if (! file.getParentDirectory().createDirectory() || ! file.replaceWithText (juce::JSON::toString (juce::var (root.release()))))
        return juce::Result::fail ("Couldn't write " + file.getFullPathName());

    return juce::Result::ok();
}

} // namespace lithium::presets
