#include "Presets.h"

#include "KitLibrary.h"
#include "Parameters.h"

namespace lithium::presets
{

namespace
{
    const juce::Identifier rootType { "LithiumPreset" };
    const juce::Identifier versionId { "formatVersion" }, kitIdId { "kitId" }, kitPathId { "kitPath" }, kitNameId { "kitName" };
    const juce::Identifier descriptionId { "description" }, tagsId { "tags" };

    /** Written next to the file and moved over it, so a failed save never
        leaves half a preset behind. */
    juce::Result writeXml (const juce::XmlElement& xml, const juce::File& file)
    {
        juce::TemporaryFile temp (file);

        if (! xml.writeTo (temp.getFile()) || ! temp.overwriteTargetFileWithTemporary())
            return juce::Result::fail ("Couldn't write " + file.getFullPathName());

        return juce::Result::ok();
    }

    std::vector<Entry> scanFolder (const juce::File& folder, bool factory)
    {
        std::vector<Entry> result;

        for (const auto& f : folder.findChildFiles (juce::File::findFiles, false, juce::String ("*") + fileExtension))
            result.push_back ({ nameOf (f), f, factory, {} });

        // Factory presets come grouped by style, a subfolder each.
        if (factory)
            for (const auto& sub : folder.findChildFiles (juce::File::findDirectories, false))
                for (const auto& f : sub.findChildFiles (juce::File::findFiles, false, juce::String ("*") + fileExtension))
                    result.push_back ({ nameOf (f), f, factory, sub.getFileName() });

        std::sort (result.begin(), result.end(), [] (const Entry& a, const Entry& b)
        {
            if (const auto byGroup = a.group.compareNatural (b.group); byGroup != 0)
                return byGroup < 0;

            return a.name.compareNatural (b.name) < 0;
        });

        return result;
    }
}

std::vector<Entry> scan()
{
    auto result = scanFolder (Settings::getPresetsFolder(), false);
    const auto factory = scanFolder (Settings::getFactoryPresetsFolder(), true);
    result.insert (result.end(), factory.begin(), factory.end());
    return result;
}

juce::String nameOf (const juce::File& file)
{
    return file.getFileNameWithoutExtension();
}

bool isFactory (const juce::File& file)
{
    return file.isAChildOf (Settings::getFactoryPresetsFolder());
}

juce::File userFileFor (const juce::String& name)
{
    // createLegalFileName drops characters no OS allows; trimming keeps "  "
    // or "." from becoming a hidden or empty name.
    const auto safe = juce::File::createLegalFileName (name.trim()).trimCharactersAtStart (".").trim();

    if (safe.isEmpty())
        return {};

    return Settings::getPresetsFolder().getChildFile (safe + fileExtension);
}

juce::Result read (const juce::File& file, Contents& result)
{
    const auto xml = juce::XmlDocument::parse (file);

    if (xml == nullptr || ! xml->hasTagName (rootType.toString()))
        return juce::Result::fail ("\"" + nameOf (file) + "\" isn't a Lithium Drums preset, or it's damaged.");

    if (xml->getIntAttribute (versionId) > formatVersion)
        return juce::Result::fail ("\"" + nameOf (file) + "\" was saved by a newer version of Lithium Drums.");

    const auto tree = juce::ValueTree::fromXml (*xml);
    result = {};
    result.kitId = tree[kitIdId].toString();
    result.kitPath = tree[kitPathId].toString();
    result.kitName = tree[kitNameId].toString();
    result.description = tree[descriptionId].toString();
    result.tags = parseTags (tree[tagsId].toString());
    result.version = (int) tree.getProperty (versionId, 1);
    result.swaps = swaps::fromValueTree (tree.getChildWithName (swaps::treeType));

    for (const auto& child : tree)
        if (! child.hasType (swaps::treeType))
            result.parameters = child.createCopy();

    if (! result.parameters.isValid() || (result.kitId.isEmpty() && result.kitPath.isEmpty()))
        return juce::Result::fail ("\"" + nameOf (file) + "\" is missing its kit or settings.");

    params::applyRoomIds (result.parameters);

    return juce::Result::ok();
}

Details readDetails (const juce::File& file)
{
    // true: parse only the outer element's attributes, not the parameters inside.
    const auto xml = juce::XmlDocument (file).getDocumentElement (true);

    if (xml == nullptr || ! xml->hasTagName (rootType.toString()))
        return {};

    return { { xml->getStringAttribute (kitIdId), xml->getStringAttribute (kitPathId), xml->getStringAttribute (kitNameId) },
             xml->getStringAttribute (descriptionId), parseTags (xml->getStringAttribute (tagsId)) };
}

KitRef readKit (const juce::File& file)
{
    return readDetails (file).kit;
}

juce::StringArray parseTags (const juce::String& commaSeparated)
{
    auto tags = juce::StringArray::fromTokens (commaSeparated, ",", {});
    tags.trim();
    tags.removeEmptyStrings();
    tags.removeDuplicates (true);
    return tags;
}

juce::Result writeTags (const juce::File& file, const juce::StringArray& tags)
{
    if (isFactory (file))
        return juce::Result::fail ("Factory presets can't be changed. Save it under another name to tag it.");

    const auto xml = juce::XmlDocument::parse (file);

    if (xml == nullptr || ! xml->hasTagName (rootType.toString()))
        return juce::Result::fail ("\"" + nameOf (file) + "\" isn't a Lithium Drums preset, or it's damaged.");

    if (tags.isEmpty())
        xml->removeAttribute (tagsId);
    else
        xml->setAttribute (tagsId, tags.joinIntoString (", "));

    return writeXml (*xml, file);
}

bool isKitInstalled (const KitRef& kit, const kitlibrary::Library& library)
{
    if (kit.id.isEmpty() && kit.path.isEmpty())
        return false;

    const auto folder = kitlibrary::resolveSavedKit (kit.path, kit.id, library);
    return folder != juce::File() && folder.getChildFile ("kit.json").existsAsFile();
}

juce::Result write (const juce::File& file, const Contents& contents)
{
    juce::ValueTree tree (rootType, { { versionId, formatVersion }, { kitIdId, contents.kitId },
                                      { kitPathId, contents.kitPath }, { kitNameId, contents.kitName } });

    if (contents.description.isNotEmpty())
        tree.setProperty (descriptionId, contents.description, nullptr);

    if (! contents.tags.isEmpty())
        tree.setProperty (tagsId, contents.tags.joinIntoString (", "), nullptr);

    tree.appendChild (swaps::toValueTree (contents.swaps), nullptr);
    auto parameters = contents.parameters.createCopy();
    params::addRoomIds (parameters);
    tree.appendChild (parameters, nullptr);

    const auto xml = tree.createXml();

    if (xml == nullptr || ! file.getParentDirectory().createDirectory())
        return juce::Result::fail ("Couldn't create the presets folder " + file.getParentDirectory().getFullPathName());

    return writeXml (*xml, file);
}

} // namespace lithium::presets
