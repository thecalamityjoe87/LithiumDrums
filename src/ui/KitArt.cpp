#include "KitArt.h"

#include "LithiumAssets.h"
#include "Theme.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <vector>

namespace lithium::kitart
{

namespace
{
    /** An embedded file's bytes by its original file name (the resource
        names are made from it, but not reversibly). */
    const char* findData (const juce::String& fileName, int& size)
    {
        for (int i = 0; i < LithiumAssets::namedResourceListSize; ++i)
            if (fileName == LithiumAssets::getNamedResourceOriginalFilename (LithiumAssets::namedResourceList[i]))
                return LithiumAssets::getNamedResource (LithiumAssets::namedResourceList[i], size);

        return nullptr;
    }
}

juce::Image load (const juce::String& fileName)
{
    int size = 0;

    if (const auto* data = findData (fileName, size))
        return juce::ImageCache::getFromMemory (data, size);

    return {};
}

namespace
{
    /** One of kit-finishes.json's lists of names by kit id. */
    std::map<juce::String, juce::String> readNames (const char* list)
    {
        std::map<juce::String, juce::String> result;
        int size = 0;

        // The parsed var is kept in a variable: getDynamicObject() points
        // into it, so a temporary would leave the pointer dangling.
        const auto* data = findData ("kit-finishes.json", size);
        const auto json = data != nullptr ? juce::JSON::parse (juce::String::fromUTF8 (data, size)) : juce::var();

        if (const auto* object = json[list].getDynamicObject())
            for (const auto& p : object->getProperties())
                result[p.name.toString()] = p.value.toString();

        return result;
    }
}

juce::String finishFor (const juce::String& kitId)
{
    // Read once; it's a few lines of JSON. (A function-local static is
    // initialized the first time through, safely even across threads.)
    // A plain std::map rather than a juce::var, so nothing of JUCE's
    // outlives it at shutdown (its leak checks would complain).
    static const auto aliases = readNames ("aliases");

    const auto alias = aliases.find (kitId);
    return alias != aliases.end() ? alias->second : kitId;
}

bool isMachine (const juce::String& kitId)
{
    static const auto machines = readNames ("machines");
    return machines.contains (finishFor (kitId));
}

juce::String roomFor (const juce::String& kitId)
{
    static const auto rooms = readNames ("rooms");
    const auto room = rooms.find (finishFor (kitId));
    return room != rooms.end() ? room->second : juce::String ("studio");
}

juce::Image roomPicture (const juce::String& kitId)
{
    if (const auto image = load ("room-" + roomFor (kitId) + ".webp"); image.isValid())
        return image;

    return load ("room.webp");   // the studio
}

juce::Image litFor (const juce::String& room, const juce::Image& layer)
{
    int size = 0;
    const auto* data = findData ("kit-finishes.json", size);
    const auto json = data != nullptr ? juce::JSON::parse (juce::String::fromUTF8 (data, size)) : juce::var();
    const auto light = json["roomLight"][juce::Identifier (room)];

    if (! layer.isValid() || ! light.isObject())
        return layer;

    // What each value of a channel becomes.
    using Table = std::array<juce::uint8, 256>;
    const auto makeTable = [&] (const char* channel)
    {
        Table table {};

        for (size_t i = 0; i < table.size(); ++i)
            table[i] = (juce::uint8) juce::jlimit (0, 255, juce::roundToInt (255.0 * (double) light[channel]
                                                                             * std::pow ((double) i / 255.0, (double) light["contrast"])));
        return table;
    };

    const auto red = makeTable ("red"), green = makeTable ("green"), blue = makeTable ("blue");
    auto result = layer.convertedToFormat (juce::Image::ARGB);
    result.duplicateIfShared();   // the original stays in the image cache as it was
    const juce::Image::BitmapData pixels (result, juce::Image::BitmapData::readWrite);

    for (int y = 0; y < pixels.height; ++y)
    {
        for (int x = 0; x < pixels.width; ++x)
        {
            auto& pixel = *reinterpret_cast<juce::PixelARGB*> (pixels.getPixelPointer (x, y));

            if (pixel.getAlpha() == 0)
                continue;

            // Stored multiplied by the alpha, which the tables aren't for.
            pixel.unpremultiply();
            pixel.setARGB (pixel.getAlpha(), red[pixel.getRed()], green[pixel.getGreen()], blue[pixel.getBlue()]);
            pixel.premultiply();
        }
    }

    return result;
}

juce::Image stageLayer (const juce::String& kitId, const juce::String& renderKey)
{
    if (const auto image = load ("finish-" + finishFor (kitId) + "-" + renderKey + ".webp"); image.isValid())
        return image;

    return load (renderKey + ".webp");
}

juce::Image slotPicture (const juce::String& kitId, const juce::String& name)
{
    if (const auto image = load ("finish-" + finishFor (kitId) + "-slot-" + name + ".webp"); image.isValid())
        return image;

    return load ("slot-" + name + ".webp");
}

juce::Image makeFlashImage (const juce::Image& src)
{
    if (! src.isValid())
        return {};

    auto out = src.createCopy();
    const juce::Image::BitmapData data (out, juce::Image::BitmapData::readWrite);
    const auto tint = juce::Colours::white.interpolatedWith (theme::colours::accent, 0.35f);

    for (int y = 0; y < data.height; ++y)
    {
        for (int x = 0; x < data.width; ++x)
        {
            const auto c = data.getPixelColour (x, y);

            if (c.getAlpha() > 0)
                data.setPixelColour (x, y, c.interpolatedWith (tint.withAlpha (c.getAlpha()), 0.6f));
        }
    }

    return out;
}

int strikeVelocity (const juce::Image& image, juce::Rectangle<float> drawnAt, float y)
{
    if (! image.isValid() || drawnAt.isEmpty())
        return hardestStrike;

    // The rows the drum or cymbal itself takes up: those with a good part of
    // the widest row's pixels. A rod or a clamp is much narrower.
    constexpr juce::uint8 visibleAlpha = 48;
    constexpr int widthDivisor = 4;
    const juce::Image::BitmapData data (image, juce::Image::BitmapData::readOnly);
    std::vector<int> widths ((size_t) data.height);

    for (int row = 0; row < data.height; ++row)
        for (int x = 0; x < data.width; ++x)
            widths[(size_t) row] += data.getPixelColour (x, row).getAlpha() >= visibleAlpha ? 1 : 0;

    const auto widest = *std::max_element (widths.begin(), widths.end());
    const auto isBody = [widest] (int width) { return width > 0 && width * widthDivisor >= widest; };
    const auto first = std::find_if (widths.begin(), widths.end(), isBody);

    if (first == widths.end())
        return hardestStrike;           // nothing visible

    const auto top = (float) (first - widths.begin());
    const auto bottom = (float) (widths.rend() - std::find_if (widths.rbegin(), widths.rend(), isBody));

    // Both ends have some room, so full strength and the softest hit don't
    // need a click on the very edge.
    constexpr float hardestUntil = 0.15f, softestFrom = 0.95f;
    const auto row = (y - drawnAt.getY()) / drawnAt.getHeight() * (float) data.height;
    const auto down = juce::jlimit (hardestUntil, softestFrom, (row - top) / (bottom - top));
    return juce::roundToInt (juce::jmap (down, hardestUntil, softestFrom, (float) hardestStrike, (float) softestStrike));
}

} // namespace lithium::kitart
