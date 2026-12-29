#include "PieceGear.h"

#include "LithiumAssets.h"

#include <map>

namespace lithium::gear
{

namespace
{
    using Models = std::map<juce::String, juce::String>;   // by piece id

    std::map<juce::String, Models> readKits()
    {
        std::map<juce::String, Models> result;

        // Kept in a variable: getDynamicObject() points into it.
        const auto json = juce::JSON::parse (juce::String::fromUTF8 (LithiumAssets::kitgear_json, LithiumAssets::kitgear_jsonSize));
        const auto* kits = json["kits"].getDynamicObject();

        if (kits == nullptr)
            return result;

        for (const auto& kit : kits->getProperties())
        {
            // A kit id in place of a list: the same gear as that kit.
            const auto pieces = kit.value.isString() ? kits->getProperty (juce::Identifier (kit.value.toString())) : kit.value;

            if (const auto* list = pieces.getDynamicObject())
                for (const auto& piece : list->getProperties())
                    result[kit.name.toString()][piece.name.toString()] = piece.value.toString();
        }

        return result;
    }
}

juce::String modelOf (const juce::String& kitId, const juce::String& pieceId)
{
    // Read once, the first time it's needed. (Plain maps rather than a
    // juce::var, so nothing of JUCE's outlives it at shutdown.)
    static const auto kits = readKits();

    if (const auto kit = kits.find (kitId); kit != kits.end())
        if (const auto piece = kit->second.find (pieceId); piece != kit->second.end())
            return piece->second;

    return {};
}

juce::String modelOf (const KitPieceInfo& piece)
{
    return modelOf (piece.recordedIn, piece.recordedAs);
}

} // namespace lithium::gear
