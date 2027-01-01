#include "KitStage.h"

#include "KitArt.h"
#include "LithiumAssets.h"
#include "Theme.h"

namespace lithium
{

namespace
{
    using kitart::flashDurationMs;
    using kitart::makeFlashImage;
    constexpr int hitAlphaThreshold = 48;     // pixels fainter than this (soft shadows, antialiasing) don't count

    juce::Image loadRender (const juce::String& name)
    {
        int size = 0;

        if (const auto* data = LithiumAssets::getNamedResource ((name + "_webp").toRawUTF8(), size))
            return juce::ImageFileFormat::loadFrom (data, (size_t) size);

        jassertfalse;   // a render (room, or a layer named in layout.json) has no matching render in the binary data
        return {};
    }

    // A soft glow following the piece's alpha edge: its alpha mask, blurred
    // and tinted with the accent colour. The piece is first copied into a
    // padded image, because the blur can't spread past the image it works on.
    juce::Image makeGlowImage (const juce::Image& src, int padding)
    {
        juce::Image padded (juce::Image::ARGB, src.getWidth() + 2 * padding, src.getHeight() + 2 * padding, true);

        {
            juce::Graphics g (padded);
            g.drawImageAt (src, padding, padding);
        }

        juce::Image glow (juce::Image::ARGB, padded.getWidth(), padded.getHeight(), true);

        {
            juce::Graphics g (glow);
            // A wide, soft halo (drawn twice to build up strength) plus a tight rim.
            const juce::DropShadow halo (theme::colours::accent.withAlpha (0.85f), padding * 3 / 4, {});
            halo.drawForImage (g, padded);
            halo.drawForImage (g, padded);
            juce::DropShadow (theme::colours::accent, padding / 5, {}).drawForImage (g, padded);
        }

        return glow;
    }
}

//==============================================================================
KitStage::KitStage (LithiumDrumsProcessor& p) : processor (p)
{
    slotPiece.fill (-1);

    // Known before the pictures are made, so they're made once, for the right kit.
    if (processor.getKitInfo() == nullptr && processor.isKitLoading())
    {
        kitInfo = processor.describeComingKit();
        coming = kitInfo != nullptr;
    }
    else
    {
        kitInfo = processor.getKitInfo();
    }

    if (kitInfo != nullptr)
        slotPiece = kitInfo->slotPiece;

    loadRenders();

    processor.getSelection().addListener (this);
    selectedPieceChanged (processor.getSelection().getSelected());

    // Rendering ten large images with high-quality resampling is expensive,
    // so the stage is cached as an image. Repainting just a flashing piece's
    // area only redraws that part of the cache.
    setBufferedToImage (true);
    setOpaque (true);
    startTimerHz (60);
}

KitStage::~KitStage()
{
    processor.getSelection().removeListener (this);
}

void KitStage::loadRenders()
{
    const auto json = juce::JSON::parse (juce::String::fromUTF8 (LithiumAssets::layout_json, LithiumAssets::layout_jsonSize));
    renderScale = (float) (double) json["renderScale"];
    glowPadding = juce::roundToInt (24.0f * renderScale);
    room = loadRender ("room");   // the studio, until a kit says otherwise (see showFinishes)

    const auto* order = json["drawOrderBackToFront"].getArray();
    jassert (order != nullptr && renderScale > 0.0f);

    for (const auto& nameVar : *order)
    {
        const auto name = nameVar.toString();
        const auto& rect = json["pieces"][juce::Identifier (name)];

        Layer layer;
        layer.slot = slotFromRenderKey (name.toStdString());
        layer.renderKey = name;
        layer.image = loadRender (name);
        layer.renderRect = { (int) rect["x"], (int) rect["y"], (int) rect["w"], (int) rect["h"] };

        // The PNG's own size is the truth; the layout rect just positions it.
        jassert (layer.image.getWidth() == layer.renderRect.getWidth() && layer.image.getHeight() == layer.renderRect.getHeight());

        layers.push_back (std::move (layer));
    }

    showFinishes();   // the default finish, until there's a kit
}

void KitStage::showFinishes()
{
    // Each piece in the finish of the kit its recordings come from, so a kit
    // with swapped pieces shows them as they are: MuldjordKit's black snare
    // among DRSKit's orange toms. A finish's layers have the same size and
    // place as the default's, so only the pictures change.
    // An empty spot (a kit with one rack tom) is faded in the kit's own
    // finish: that of its pieces that weren't swapped in (for a preset, its
    // base kit's).
    const auto ownKit = kitInfo != nullptr ? machineart::ownKitOf (*kitInfo) : juce::String();
    showMachine (kitart::isMachine (ownKit));

    if (machine)
        return;   // its keys are always the machine's, whatever plays from them

    // And all of it in the light of the room the kit stands in.
    room = kitart::roomPicture (ownKit);
    const auto roomName = kitart::roomFor (ownKit);
    const auto roomChanged = std::exchange (litRoom, roomName) != roomName;

    for (auto& l : layers)
    {
        if (! l.slot.has_value())
        {
            if (roomChanged)
                l.image = kitart::litFor (roomName, loadRender (l.renderKey));

            continue;
        }

        const auto piece = pieceIn (l);
        const auto kitId = kitInfo == nullptr ? juce::String()
                         : piece >= 0         ? kitInfo->pieces[(size_t) piece].recordedIn
                                              : ownKit;
        // Kits without a finish of their own (and pieces a finish doesn't
        // cover, like the cymbals) use the default.
        const auto own = kitart::load ("finish-" + kitart::finishFor (kitId) + "-" + l.renderKey + ".webp");
        const auto finish = own.isValid() && own.getBounds() == l.renderRect.withZeroOrigin() ? kitart::finishFor (kitId) : juce::String();
        const auto key = roomName + "/" + finish;
        auto look = l.looks.find (key);

        if (look == l.looks.end())
        {
            const auto image = kitart::litFor (roomName, finish.isNotEmpty() ? own : loadRender (l.renderKey));
            look = l.looks.emplace (key, Layer::Look { image, makeGlowImage (image, glowPadding), makeFlashImage (image) }).first;
        }

        l.image = look->second.image;
        l.glow = look->second.glow;
        l.flash = look->second.flash;
    }
}

void KitStage::showMachine (bool show)
{
    if (show == machine)
        return;

    machine = show;
    std::swap (layers, otherLayers);

    if (machine)
    {
        const auto art = machineart::load();
        room = art.picture;
        jassert (juce::exactlyEqual (art.renderScale, renderScale));

        if (layers.empty())   // the first time
        {
            for (const auto& key : art.keys)
            {
                Layer layer;
                layer.key = key;
                layer.image = key.image;
                layer.flash = key.lit;
                layer.glow = makeGlowImage (key.image, glowPadding);
                layer.renderRect = key.rect;
                layers.push_back (std::move (layer));
            }
        }
    }

    resized();
}

void KitStage::resized()
{
    // The renders are of a 1280 x 744 stage, near the Kit tab's size. It's scaled
    // to cover the whole component, centred, so a component of another shape
    // crops the room's edges rather than squashing the kit.
    const auto cover = std::max ((float) getWidth() / (float) theme::windowWidth, (float) getHeight() / (float) theme::stageHeight);
    stageOrigin = { ((float) getWidth() - (float) theme::windowWidth * cover) * 0.5f,
                    ((float) getHeight() - (float) theme::stageHeight * cover) * 0.5f };

    // Then zoomed in on the kit, which stays where it was on the page; the
    // room's edges go past the sides. (The renders are 1.5x, so they stay
    // sharp at this zoom.)
    // The machine's picture is framed as it should be seen.
    const auto focus = stageOrigin + kitCentre * cover;
    stageScale = machine ? cover : cover * kitZoom;
    stageOrigin = focus - kitCentre * stageScale;

    // layout.json is in render pixels; divide by renderScale for 1x stage
    // coordinates, then scale and place them like the stage.
    const auto toStage = stageScale / renderScale;

    for (auto& l : layers)
    {
        l.bounds = (l.renderRect.toFloat() * toStage) + stageOrigin;
        l.glowBounds = (l.renderRect.expanded (glowPadding).toFloat() * toStage) + stageOrigin;
        l.flashBounds = l.key.has_value() ? (l.key->litRect.toFloat() * toStage) + stageOrigin : l.bounds;
    }
}

void KitStage::showComingKit()
{
    const auto folder = processor.getKitFolder();

    if (coming && kitInfo != nullptr && kitInfo->folder == folder)
        return;

    setKitInfo (processor.describeComingKit());
    coming = kitInfo != nullptr;
}

void KitStage::setKitInfo (std::shared_ptr<const KitInfo> info)
{
    coming = false;
    kitInfo = std::move (info);

    if (kitInfo != nullptr)
        slotPiece = kitInfo->slotPiece;
    else
        slotPiece.fill (-1);

    showFinishes();

    // Start each slot's hit counter from now, so a kit change doesn't flash everything.
    for (auto& l : layers)
        if (const auto piece = pieceIn (l); piece >= 0)
            l.lastHitCount = processor.getFeedback().pieceHits[(size_t) piece].load();

    repaint();
}

int KitStage::pieceIn (const Layer& l) const noexcept
{
    if (l.key.has_value())
        return kitInfo != nullptr ? machineart::pieceFor (*l.key, *kitInfo) : -1;

    return l.slot.has_value() ? slotPiece[(size_t) index (*l.slot)] : -1;
}

//==============================================================================
void KitStage::paint (juce::Graphics& g)
{
    g.setImageResamplingQuality (juce::Graphics::highResamplingQuality);
    g.drawImage (room, juce::Rectangle<float> (stageOrigin.x, stageOrigin.y, (float) theme::windowWidth * stageScale,
                                               (float) theme::stageHeight * stageScale), juce::RectanglePlacement::stretchToFit);

    const auto selected = processor.getSelection().getSelected();

    for (const auto& l : layers)
    {
        const auto piece = pieceIn (l);
        const auto dimmed = l.slot.has_value() && piece < 0;

        if (piece >= 0 && piece == selected)
        {
            g.setOpacity (1.0f);
            g.drawImage (l.glow, l.glowBounds);
        }

        if (l.key.has_value())
        {
            // The picture behind has the key already: it's drawn again only over the glow, or darkened for an empty slot.
            g.setOpacity (1.0f);

            if (piece >= 0 && piece == selected)
                g.drawImage (l.image, l.bounds);

            if (piece < 0)
            {
                g.setColour (juce::Colours::black.withAlpha (0.65f));
                g.drawImage (l.image, l.bounds, juce::RectanglePlacement::stretchToFit, true);
            }
        }
        else
        {
            g.setOpacity (dimmed ? 0.3f : 1.0f);
            g.drawImage (l.image, l.bounds);
        }

        if (l.flashLevel > 0.0f)
        {
            g.setOpacity (l.key.has_value() ? l.flashLevel : l.flashLevel * 0.8f);
            g.drawImage (l.flash, l.flashBounds);
        }
    }

    g.setOpacity (1.0f);
}

std::optional<juce::Rectangle<float>> KitStage::getSlotBounds (StageSlot slot) const
{
    for (const auto& l : layers)
        if (l.slot == slot)
            return l.bounds;

    return std::nullopt;
}

const KitStage::Layer* KitStage::layerAt (juce::Point<float> position) const
{
    const auto toRender = renderScale / stageScale;

    for (auto it = layers.rbegin(); it != layers.rend(); ++it)
    {
        if ((! it->slot.has_value() && ! it->key.has_value()) || ! it->bounds.contains (position))
            continue;

        const auto pixel = ((position - stageOrigin) * toRender).toInt() - it->renderRect.getPosition();

        if (it->image.getBounds().contains (pixel)
            && it->image.getPixelAt (pixel.x, pixel.y).getAlpha() >= hitAlphaThreshold)
            return &*it;
    }

    return nullptr;
}

std::optional<StageSlot> KitStage::getSlotAt (juce::Point<float> position) const
{
    const auto* layer = layerAt (position);
    return layer != nullptr ? layer->slot : std::nullopt;
}

std::optional<int> KitStage::getPieceAt (juce::Point<float> position) const
{
    if (coming)
        return std::nullopt;

    // A dimmed slot (no piece) still blocks what's behind it: the click lands
    // on something visibly in front, it just does nothing.
    if (const auto* layer = layerAt (position))
        if (const auto piece = pieceIn (*layer); piece >= 0)
            return piece;

    return std::nullopt;
}

std::optional<int> KitStage::getVelocityAt (juce::Point<float> position) const
{
    if (const auto* layer = layerAt (position); layer != nullptr && pieceIn (*layer) >= 0)
        return kitart::strikeVelocity (layer->image, layer->bounds, position.y);

    return std::nullopt;
}

void KitStage::mouseMove (const juce::MouseEvent& e)
{
    setMouseCursor (getPieceAt (e.position).has_value() ? juce::MouseCursor::PointingHandCursor
                                                     : juce::MouseCursor::NormalCursor);
}

void KitStage::mouseDown (const juce::MouseEvent& e)
{
    if (coming)
        return;

    const auto* hit = layerAt (e.position);
    const auto piece = hit != nullptr ? pieceIn (*hit) : -1;

    if (piece < 0)
        return;

    const auto articulation = hit->key.has_value() ? machineart::articulationFor (*hit->key, kitInfo->pieces[(size_t) piece]) : 0;
    processor.getSelection().select (piece);
    processor.audition (piece, getVelocityAt (e.position).value_or (LithiumDrumsProcessor::auditionVelocity), articulation);
    startFlash (layers[(size_t) (hit - layers.data())]);   // immediate feedback, even before the audio thread reports the hit
}

void KitStage::startFlash (Layer& l)
{
    l.flashStartMs = juce::Time::getMillisecondCounterHiRes();
    l.flashLevel = 1.0f;
    repaint (l.flashBounds.getSmallestIntegerContainer().expanded (2));
}

void KitStage::selectedPieceChanged (int)
{
    repaint();
}

void KitStage::timerCallback()
{
    // Hits from MIDI (and auditions) arrive as counter changes from the audio thread.
    const auto& feedback = processor.getFeedback();

    for (auto& l : layers)
    {
        const auto piece = pieceIn (l);

        if (piece < 0)
            continue;

        const auto count = feedback.pieceHits[(size_t) piece].load (std::memory_order_acquire);

        if (count != l.lastHitCount)
        {
            l.lastHitCount = count;

            if (! l.key.has_value() || machineart::lights (*l.key, kitInfo->pieces[(size_t) piece],
                                                           feedback.lastHit[(size_t) piece].load (std::memory_order_relaxed)))
                startFlash (l);
        }
    }

    const auto now = juce::Time::getMillisecondCounterHiRes();

    for (auto& l : layers)
    {
        if (l.flashLevel <= 0.0f)
            continue;

        l.flashLevel = (float) juce::jmax (0.0, 1.0 - (now - l.flashStartMs) / flashDurationMs);
        repaint (l.flashBounds.getSmallestIntegerContainer().expanded (2));
    }
}

} // namespace lithium
