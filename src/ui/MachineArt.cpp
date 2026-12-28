#include "MachineArt.h"

#include "KitArt.h"
#include "LithiumAssets.h"
#include "engine/Articulations.h"
#include "engine/DrumEngine.h"

namespace lithium::machineart
{

Machine load()
{
    Machine machine;
    machine.picture = kitart::load ("machine.webp");

    const auto json = juce::JSON::parse (juce::String::fromUTF8 (LithiumAssets::machine_json, LithiumAssets::machine_jsonSize));
    const auto rectOf = [] (const juce::var& r) { return juce::Rectangle<int> ((int) r[0], (int) r[1], (int) r[2], (int) r[3]); };
    machine.renderScale = (float) (double) json["renderScale"];
    machine.body = rectOf (json["body"]);

    if (const auto* keys = json["keys"].getArray())
    {
        for (const auto& k : *keys)
        {
            Key key;
            key.slot = kitslots::find (k["slot"].toString());
            key.articulation = k["articulation"].toString();
            key.image = kitart::load (k["picture"].toString() + ".webp");
            key.lit = kitart::load (k["picture"].toString() + "-lit.webp");
            key.rect = rectOf (k["rect"]);
            key.litRect = rectOf (k["litRect"]);
            jassert (key.slot >= 0 && key.image.getBounds() == key.rect.withZeroOrigin() && key.lit.getBounds() == key.litRect.withZeroOrigin());
            machine.keys.push_back (std::move (key));
        }
    }

    return machine;
}

juce::String ownKitOf (const KitInfo& kit)
{
    for (const auto& p : kit.pieces)
        if (p.swappedFrom.isEmpty())
            return p.recordedIn;

    return {};
}

int pieceFor (const Key& key, const KitInfo& kit) noexcept
{
    for (size_t i = 0; i < kit.pieces.size(); ++i)
        if (kit.pieces[i].slot == key.slot)
            return (int) i;

    return -1;
}

int articulationFor (const Key& key, const KitPieceInfo& piece) noexcept
{
    if (key.articulation.isNotEmpty())
        for (const auto wanted : articulations::matchesFor (piece.role, key.articulation.toRawUTF8()))
            for (size_t i = 0; i < piece.articulations.size(); ++i)
                if (! wanted.empty() && piece.articulations[i].id == juce::CharPointer_UTF8 (wanted.data()))
                    return (int) i;

    return 0;
}

bool lights (const Key& key, const KitPieceInfo& piece, std::uint64_t lastHit) noexcept
{
    if (key.articulation.isEmpty())
        return true;

    const auto hit = LastHit::unpack (lastHit);
    const auto local = hit.has_value() ? hit->articulation - piece.firstArticulation : 0;
    const auto open = juce::isPositiveAndBelow (local, (int) piece.articulations.size())
                          && piece.articulations[(size_t) local].id.contains ("open");
    return open == key.articulation.contains ("open");
}

} // namespace lithium::machineart
