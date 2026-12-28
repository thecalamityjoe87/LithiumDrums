#include "KitPicture.h"

#include "KitArt.h"
#include "KitStage.h"
#include "LithiumAssets.h"
#include "Theme.h"
#include "engine/KitSlots.h"

namespace lithium
{

namespace
{
    constexpr int hitAlphaThreshold = 48;     // as on the Kit tab's stage
}

KitPicture::KitPicture (LithiumDrumsProcessor& p) : processor (p)
{
    const auto json = juce::JSON::parse (juce::String::fromUTF8 (LithiumAssets::layout_json, LithiumAssets::layout_jsonSize));
    renderScale = (float) (double) json["renderScale"];
    room = kitart::load ("room.webp");

    if (const auto* order = json["drawOrderBackToFront"].getArray())
    {
        for (const auto& name : *order)
        {
            const auto& rect = json["pieces"][juce::Identifier (name.toString())];
            Layer layer;
            layer.renderKey = name.toString();
            layer.slot = slotFromRenderKey (layer.renderKey.toStdString());
            layer.renderRect = { (int) rect["x"], (int) rect["y"], (int) rect["w"], (int) rect["h"] };

            if (! layer.slot.has_value())
                layer.image = kitart::load (layer.renderKey + ".webp");

            layers.push_back (std::move (layer));
        }
    }

    // Scaling the renders with good resampling is slow, so the result is
    // kept; a flash redraws only its own part.
    setBufferedToImage (true);
}

KitPicture::Look KitPicture::lookOf (const KitSummary& kit, const juce::String& finish)
{
    std::vector<PieceRole> roles;
    std::vector<bool> splash;

    for (const auto& p : kit.pieces)
    {
        roles.push_back (p.role);
        splash.push_back (kitslots::isSplash (p.role, p.id, p.name));
    }

    const auto slots = assignStageSlots (roles, splash);
    Look result;
    result.ownFinish = finish;

    // An empty finish draws the default one, so give the id something that isn't "no piece".
    for (size_t i = 0; i < slots.size(); ++i)
        if (slots[i] >= 0)
            result.pieces[i] = finish.isNotEmpty() ? finish : juce::String ("default");

    return result;
}

KitPicture::Look KitPicture::lookOf (const KitInfo& kit)
{
    Look result;

    // Its own finish is that of its pieces that weren't swapped in.
    for (const auto& p : kit.pieces)
        if (p.swappedFrom.isEmpty())
        {
            result.ownFinish = p.recordedIn;
            break;
        }

    for (size_t i = 0; i < result.pieces.size(); ++i)
        if (const auto piece = kit.slotPiece[i]; piece >= 0)
        {
            const auto& from = kit.pieces[(size_t) piece].recordedIn;
            result.pieces[i] = from.isNotEmpty() ? from : juce::String ("default");
        }

    return result;
}

KitPicture::Look KitPicture::lookOf (const packs::CatalogPack& pack)
{
    Look result;
    result.ownFinish = pack.finish;

    for (const auto& s : slotInfos)
        if (! pack.without.contains (juce::String (s.renderKey.data(), s.renderKey.size())))
            result.pieces[(size_t) index (s.slot)] = pack.finish.isNotEmpty() ? pack.finish : juce::String ("default");

    return result;
}

void KitPicture::show (const Look& newLook, std::shared_ptr<const KitInfo> loaded)
{
    const auto kitChanged = kitInfo != loaded;
    kitInfo = std::move (loaded);

    if (newLook != look)
    {
        look = newLook;
        room = kitart::roomPicture (look.ownFinish);
        const auto roomName = kitart::roomFor (look.ownFinish);
        const auto roomChanged = std::exchange (litRoom, roomName) != roomName;

        for (auto& l : layers)
        {
            if (! l.slot.has_value())
            {
                if (roomChanged)
                    l.image = kitart::litFor (roomName, kitart::load (l.renderKey + ".webp"));

                continue;
            }

            const auto& finish = look.pieces[(size_t) index (*l.slot)];
            l.faded = finish.isEmpty();
            l.image = kitart::litFor (roomName, kitart::stageLayer (l.faded ? look.ownFinish : finish, l.renderKey));
            l.flash = {};
            l.flashLevel = 0.0f;
        }

        repaint();
    }

    // Hits from before this kit was shown don't flash.
    if (kitChanged)
        for (auto& l : layers)
            l.lastHitCount = hitsOf (l);

    if (kitInfo != nullptr)
        startTimerHz (30);
}

void KitPicture::resized()
{
    // The same view as the Kit tab: the stage covers the component, zoomed in on the kit.
    const auto w = (float) getWidth(), h = (float) getHeight();
    const auto cover = std::max (w / (float) theme::windowWidth, h / (float) theme::stageHeight);
    const juce::Point<float> origin { (w - (float) theme::windowWidth * cover) * 0.5f, (h - (float) theme::stageHeight * cover) * 0.5f };
    const auto focus = origin + KitStage::kitCentre * cover;
    stageScale = cover * KitStage::kitZoom;
    stageOrigin = focus - KitStage::kitCentre * stageScale;

    for (auto& l : layers)
        l.bounds = l.renderRect.toFloat() * (stageScale / renderScale) + stageOrigin;
}

void KitPicture::paint (juce::Graphics& g)
{
    // Rounded at the top only: it sits at the top of its card.
    juce::Path shape;
    const auto r = getLocalBounds().toFloat();
    shape.addRoundedRectangle (r.getX(), r.getY(), r.getWidth(), r.getHeight(), theme::cornerRadius + 2.0f, theme::cornerRadius + 2.0f,
                               true, true, false, false);
    g.reduceClipRegion (shape);
    g.setImageResamplingQuality (juce::Graphics::highResamplingQuality);
    g.drawImage (room, juce::Rectangle<float> (stageOrigin.x, stageOrigin.y, (float) theme::windowWidth * stageScale,
                                               (float) theme::stageHeight * stageScale), juce::RectanglePlacement::stretchToFit);

    for (const auto& l : layers)
    {
        if (! l.image.isValid())
            continue;

        g.setOpacity (l.faded ? 0.3f : 1.0f);     // as on the Kit tab's stage
        g.drawImage (l.image, l.bounds);

        if (l.flashLevel > 0.0f)
        {
            g.setOpacity (l.flashLevel * 0.8f);
            g.drawImage (l.flash, l.bounds);
        }
    }
}

std::optional<StageSlot> KitPicture::getSlotAt (juce::Point<float> position) const
{
    // Front to back, by the pictures' own pixels.
    for (auto it = layers.rbegin(); it != layers.rend(); ++it)
    {
        if (! it->slot.has_value() || ! it->image.isValid() || ! it->bounds.contains (position))
            continue;

        const auto pixel = ((position - stageOrigin) * (renderScale / stageScale)).toInt() - it->renderRect.getPosition();

        if (it->image.getBounds().contains (pixel) && it->image.getPixelAt (pixel.x, pixel.y).getAlpha() >= hitAlphaThreshold)
            return it->faded ? std::nullopt : it->slot;   // a faded one does nothing, but still covers what's behind it
    }

    return std::nullopt;
}

void KitPicture::mouseMove (const juce::MouseEvent& e)
{
    setMouseCursor (getSlotAt (e.position).has_value() ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
}

void KitPicture::mouseDown (const juce::MouseEvent& e)
{
    if (const auto slot = getSlotAt (e.position); slot.has_value() && onStrike)
        for (const auto& l : layers)
            if (l.slot == slot)
            {
                // Last: what it calls may show another kit here, with other layers.
                onStrike (*slot, kitart::strikeVelocity (l.image, l.bounds, e.position.y));
                return;
            }
}

std::uint32_t KitPicture::hitsOf (const Layer& l) const
{
    const auto piece = kitInfo != nullptr && l.slot.has_value() ? kitInfo->slotPiece[(size_t) index (*l.slot)] : -1;
    return piece >= 0 ? processor.getFeedback().pieceHits[(size_t) piece].load (std::memory_order_relaxed) : 0;
}

void KitPicture::startFlash (Layer& l)
{
    if (! l.flash.isValid())
        l.flash = kitart::makeFlashImage (l.image);

    l.flashStartMs = juce::Time::getMillisecondCounterHiRes();
    l.flashLevel = 1.0f;
    repaint (l.bounds.getSmallestIntegerContainer().expanded (2));
}

void KitPicture::timerCallback()
{
    const auto now = juce::Time::getMillisecondCounterHiRes();
    auto flashing = false;

    for (auto& l : layers)
    {
        if (const auto hits = hitsOf (l); hits != l.lastHitCount)
        {
            l.lastHitCount = hits;

            if (isShowing() && l.image.isValid())
                startFlash (l);
        }
        else if (l.flashLevel > 0.0f)
        {
            l.flashLevel = (float) std::max (0.0, 1.0 - (now - l.flashStartMs) / kitart::flashDurationMs);
            repaint (l.bounds.getSmallestIntegerContainer().expanded (2));
        }

        flashing = flashing || l.flashLevel > 0.0f;
    }

    if (kitInfo == nullptr && ! flashing)
        stopTimer();
}

} // namespace lithium
