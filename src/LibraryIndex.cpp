#include "LibraryIndex.h"

#include "PresetCollections.h"

#include <algorithm>
#include <map>

namespace lithium
{

const LibraryIndex::Kit* LibraryIndex::Shelf::findKit (const juce::String& name) const
{
    const auto it = std::find_if (kits.begin(), kits.end(), [&] (const auto& k) { return k.name() == name; });
    return it != kits.end() ? &*it : nullptr;
}

int LibraryIndex::findShelf (const juce::String& packId) const
{
    const auto it = std::find_if (shelves.begin(), shelves.end(), [&] (const auto& s) { return s.pack.id == packId; });
    return it != shelves.end() ? (int) (it - shelves.begin()) : -1;
}

int LibraryIndex::findShelfWithKit (const juce::String& kitName) const
{
    const auto it = std::find_if (shelves.begin(), shelves.end(), [&] (const auto& s) { return s.findKit (kitName) != nullptr; });
    return kitName.isNotEmpty() && it != shelves.end() ? (int) (it - shelves.begin()) : -1;
}

int LibraryIndex::findShelfWithKit (const juce::File& kitFolder) const
{
    const auto it = std::find_if (shelves.begin(), shelves.end(), [&] (const auto& s)
    {
        return std::any_of (s.kits.begin(), s.kits.end(), [&] (const auto& k) { return k.folder == kitFolder; });
    });
    return kitFolder != juce::File() && it != shelves.end() ? (int) (it - shelves.begin()) : -1;
}

bool LibraryIndex::anyInstalled() const
{
    return std::any_of (shelves.begin(), shelves.end(), [] (const auto& s) { return s.missing == nullptr; });
}

LibraryIndex LibraryIndex::read (const juce::File& kitsFolder)
{
    return make (kitlibrary::scan (kitsFolder), presets::scan(), packs::catalog());
}

LibraryIndex LibraryIndex::make (const kitlibrary::Library& library, const std::vector<presets::Entry>& entries,
                                 const std::vector<packs::CatalogPack>& catalog)
{
    LibraryIndex result;

    // The installed packs, then the kits that aren't in one.
    for (const auto& p : library.packs)
        result.shelves.emplace_back().pack = p;

    Shelf loose;
    loose.pack.name = "Other kits";

    for (const auto& e : library.kits)
        (e.pack >= 0 ? result.shelves[(size_t) e.pack] : loose).kits.push_back ({ e.summary, e.folder, e.summary.id });

    // A pack whose kits have all gone has nothing to show or load.
    std::erase_if (result.shelves, [] (const auto& s) { return s.kits.empty(); });

    if (! loose.kits.empty())
        result.shelves.push_back (std::move (loose));

    // A kit preset is drawn in its base kit's finish.
    for (auto& s : result.shelves)
        for (auto& k : s.kits)
            if (k.summary.isPreset)
                if (const auto* base = s.findKit (k.summary.credits.basedOn))
                    k.finish = base->summary.id;

    // Then what can be downloaded.
    const auto firstMissing = (std::ptrdiff_t) result.shelves.size();

    for (const auto& c : catalog)
    {
        if (c.type != packs::CatalogPack::Type::kits || result.findShelf (c.id) >= 0)
            continue;

        Shelf s;
        s.missing = &c;
        s.pack.id = c.id;
        s.pack.name = c.name;
        s.pack.author = c.author;
        s.pack.sourceUrl = c.homepage;
        s.pack.description = c.description;
        s.pack.licenseName = c.licenseName;
        s.pack.licenseUrl = c.licenseUrl;
        s.pack.shareAlike = c.shareAlike;

        const auto add = [&s, &c] (const juce::String& name, bool isPreset)
        {
            Kit k;
            k.finish = c.finish;
            k.summary.isPreset = isPreset;
            auto& credits = k.summary.credits;
            credits.name = name;
            credits.author = c.author;
            credits.sourceUrl = c.homepage;
            credits.licenseName = c.licenseName;
            credits.licenseUrl = c.licenseUrl;
            credits.shareAlike = c.shareAlike;
            credits.description = c.description;
            credits.basedOn = isPreset && ! c.kits.isEmpty() ? c.kits[0] : juce::String();
            s.kits.push_back (std::move (k));
        };

        for (const auto& k : c.kits)
            add (k, false);

        for (const auto& k : c.presets)
            add (k, true);

        result.shelves.push_back (std::move (s));
    }

    // In name order, as the installed ones are, but the recommended one first.
    std::sort (result.shelves.begin() + firstMissing, result.shelves.end(), [] (const auto& a, const auto& b)
    {
        const auto firstA = a.pack.id == recommendedPack, firstB = b.pack.id == recommendedPack;
        return firstA != firstB ? firstA : a.pack.name.compareNatural (b.pack.name) < 0;
    });

    // Each preset goes with the library its kit is in.
    std::vector<std::map<juce::String, int>> stylesOf (result.shelves.size());

    for (const auto& e : entries)
    {
        Preset p;
        p.entry = e;
        p.details = presets::readDetails (e.file);
        p.key = presets::keyFor (e.file);
        const auto& kit = p.details.kit;

        // By id first: it's the usual case, and needs no more files read.
        auto folder = juce::File();

        if (const auto* byId = kit.id.isNotEmpty() ? library.findById (kit.id) : nullptr)
            folder = byId->folder;
        else if (presets::isKitInstalled (kit, library))
            folder = kitlibrary::resolveSavedKit (kit.path, kit.id, library);

        p.available = folder != juce::File();
        p.shelf = p.available ? result.findShelfWithKit (folder) : result.findShelfWithKit (kit.name);
        p.kitName = kit.name;

        if (p.shelf >= 0)
        {
            auto& s = result.shelves[(size_t) p.shelf];

            // The kit's name now, in case it differs from when the preset was saved.
            for (const auto& k : s.kits)
                if (p.available && k.folder == folder)
                    p.kitName = k.name();

            ++s.numPresets;

            if (e.group.isNotEmpty())
                ++stylesOf[(size_t) p.shelf][e.group];
        }

        if (e.group.isNotEmpty())
            result.styles.addIfNotAlreadyThere (e.group);

        result.presets.push_back (std::move (p));
    }

    result.styles.sortNatural();

    for (size_t i = 0; i < result.shelves.size(); ++i)
    {
        std::vector<std::pair<juce::String, int>> byCount (stylesOf[i].begin(), stylesOf[i].end());
        std::stable_sort (byCount.begin(), byCount.end(), [] (const auto& a, const auto& b) { return a.second > b.second; });

        for (const auto& [style, count] : byCount)
            result.shelves[i].styles.add (style);
    }

    return result;
}

} // namespace lithium
