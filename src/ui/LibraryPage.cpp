#include "LibraryPage.h"

#include "Settings.h"
#include "Theme.h"

#include <map>

namespace lithium
{

namespace
{
    constexpr int scopeWidth = 236, listWidth = 320;
    constexpr int headingHeight = 24;
    constexpr int detailsHeight = 312;
    constexpr int auditionDelayMs = 200;      // holding an arrow key down passes presets by without loading each

    const juce::String libraryPrefix { "library:" }, collectionPrefix { "collection:" }, stylePrefix { "style:" };
    const juce::String strokesScope { "expansion:strokes" };   // the Extended Articulations expansion
    const juce::String strokePrefix { "stroke:" };             // a stroke in its list: "stroke:<piece>:<articulation>"

    using packs::Installer;

    juce::String formatRam (std::int64_t bytes)
    {
        if (bytes <= 0)
            return "-";

        const auto mb = (double) bytes / (1024.0 * 1024.0);
        return mb >= 1000.0 ? juce::String (mb / 1024.0, 1) + " GB" : juce::String (juce::roundToInt (mb)) + " MB";
    }

    juce::String countOf (int n, const juce::String& thing)    { return juce::String (n) + " " + thing + (n == 1 ? "" : "s"); }

    /** What an install is doing, in a few words. */
    juce::String describe (const Installer::Status& s)
    {
        switch (s.phase)
        {
            case Installer::Phase::queued:      return "Waiting for the download before it";
            case Installer::Phase::downloading:
            {
                // No percentage: the list shows one, of the whole install.
                juce::String text ("Downloading");

                if (s.bytesTotal > 0)
                    text << " " << packs::formatSize (s.bytesDone) << " of " << packs::formatSize (s.bytesTotal);

                if (s.bytesPerSecond > 0.0)
                    text << "   " << packs::formatSize ((std::int64_t) s.bytesPerSecond) << "/s";

                return text;
            }
            case Installer::Phase::unpacking:   return "Unpacking";
            case Installer::Phase::importing:   return "Importing";
            case Installer::Phase::done:        return "Installed";
            case Installer::Phase::cancelled:   return "Canceled";
            case Installer::Phase::failed:      break;
        }

        return s.message;
    }

    /** The progress of an install as one number, for a bar: downloading is most of it. */
    double overallProgress (const Installer::Status& s)
    {
        switch (s.phase)
        {
            case Installer::Phase::downloading: return 0.8 * s.progress;
            case Installer::Phase::unpacking:   return 0.8 + 0.15 * s.progress;
            case Installer::Phase::importing:   return 0.95;
            case Installer::Phase::done:        return 1.0;
            case Installer::Phase::queued:
            case Installer::Phase::failed:
            case Installer::Phase::cancelled:   break;
        }

        return 0.0;
    }

    /** A kit's modeled strokes, as its button and the words beside it show them. */
    struct StrokesView
    {
        const importer::StrokeRecipe* recipe = nullptr;
        bool installed = false;               // the kit is
        importer::StrokeState state = importer::StrokeState::none;
        std::int64_t diskBytes = 0;
        std::optional<packs::StrokeMaker::Status> status;

        bool isActive() const    { return status.has_value() && status->active; }

        /** What the button does: make them (or make them again, if there's a newer version), or remove or cancel. */
        bool buttonAdds() const  { return ! isActive() && state != importer::StrokeState::made; }
        bool failed() const      { return status.has_value() && status->error.isNotEmpty(); }

        juce::String detail() const
        {
            if (! installed)    return "Kit not installed";
            if (isActive())     return "Making them: " + juce::String (juce::roundToInt (status->progress * 100.0)) + "%";
            if (failed())       return "Didn't work: " + status->error;
            if (state == importer::StrokeState::outdated)    return "Added, newer version available";
            return (state == importer::StrokeState::made ? "Added, " : "Takes ") + packs::formatSize (diskBytes);
        }

        /** For the line on a kit's page, which has no room to spare: only what the button doesn't say. */
        juce::String shortDetail() const
        {
            return isActive() || failed() ? detail() : state == importer::StrokeState::outdated ? "New version" : juce::String();
        }

        void update (juce::TextButton& b) const
        {
            const auto outdated = state == importer::StrokeState::outdated;
            b.setButtonText (isActive() ? "Cancel" : ! buttonAdds() ? "Remove" : outdated ? "Update" : "Add");
            b.setColour (juce::TextButton::textColourOffId, buttonAdds() || isActive() ? theme::colours::text : theme::colours::warning);
            b.setEnabled (installed);
            b.setTooltip (! installed || isActive() ? juce::String()
                          : buttonAdds() ? "Make " + recipe->summary() + " for " + recipe->kitName + ". Takes " + packs::formatSize (diskBytes) + ", and can take a minute."
                                         : "Delete " + recipe->kitName + "'s extended articulations. You can add them again at any time.");
        }
    };

    /** The strokes a kit can have: its own, or for a kit preset, its base kit's. */
    const importer::StrokeRecipe* recipeFor (const LibraryIndex::Kit& kit)
    {
        for (const auto& r : importer::strokeRecipes())
            if (r.kitId == kit.summary.id || (kit.summary.isPreset && r.kitName == kit.summary.credits.basedOn))
                return &r;

        return nullptr;
    }

    StrokesView viewOf (const importer::StrokeRecipe& recipe, const LibraryIndex::Kit* kit, const packs::StrokeMaker& maker)
    {
        StrokesView v;
        v.recipe = &recipe;
        v.installed = kit != nullptr;
        v.diskBytes = recipe.diskBytes;
        v.status = maker.getStatus (recipe.kitId);

        if (kit != nullptr)
            v.state = importer::strokeState (kit->folder, recipe);

        return v;
    }

    void drawCard (juce::Graphics& g, juce::Rectangle<int> r)
    {
        g.setColour (theme::colours::panel);
        g.fillRoundedRectangle (r.toFloat(), theme::cornerRadius + 2.0f);
        g.setColour (theme::colours::border);
        g.drawRoundedRectangle (r.toFloat().reduced (0.5f), theme::cornerRadius + 2.0f, 1.0f);
    }
}

//==============================================================================
/** Under the picture: the library's name, description and credits, and what
    can be done with it. */
class LibraryPage::Details final : public juce::Component
{
public:
    Details()
    {
        for (auto* link : { &sourceLink, &licenseLink })
        {
            link->setFont (theme::body (13.0f), false, juce::Justification::centredLeft);
            link->setColour (juce::HyperlinkButton::textColourId, theme::colours::accent);
            addChildComponent (*link);
        }

        mainButton.setColour (juce::TextButton::buttonColourId, theme::colours::accent);
        mainButton.setColour (juce::TextButton::textColourOffId, theme::colours::background);
        mainButton.onClick = [this] { if (onMain) onMain(); };
        addChildComponent (mainButton);

        removeButton.setColour (juce::TextButton::textColourOffId, theme::colours::warning);
        removeButton.setTooltip ("Delete this library's files from your kits folder");
        removeButton.onClick = [this] { if (onRemove) onRemove(); };
        addChildComponent (removeButton);

        strokesButton.onClick = [this] { if (onStrokes) onStrokes (content.strokes.buttonAdds()); };
        addChildComponent (strokesButton);

        aboutStrokes.setTooltip ("What extended articulations are, and which kits have them");
        aboutStrokes.onClick = [this] { if (onAboutStrokes) onAboutStrokes(); };
        addChildComponent (aboutStrokes);
    }

    std::function<void()> onMain, onRemove, onAboutStrokes;
    std::function<void (bool on)> onStrokes;

    struct Content
    {
        const LibraryIndex::Shelf* shelf = nullptr;
        const LibraryIndex::Kit* kit = nullptr;
        bool loaded = false, loading = false;
        bool firstKit = false;            // the recommended one, and nothing is installed yet
        juce::String wanted;              // the preset it's needed for
        std::optional<Installer::Status> status;
        StrokesView strokes;              // no recipe: the kit has none
    };

    void show (Content c)
    {
        content = std::move (c);
        const auto has = content.shelf != nullptr && content.kit != nullptr;
        const auto missing = has && content.shelf->missing != nullptr;
        const auto active = content.status.has_value() && content.status->isActive();
        const auto failed = content.status.has_value() && content.status->phase == Installer::Phase::failed;

        mainButton.setVisible (has);
        removeButton.setVisible (has && ! missing);
        sourceLink.setVisible (false);
        licenseLink.setVisible (false);
        strokesButton.setVisible (hasStrokes());
        aboutStrokes.setVisible (hasStrokes());

        if (hasStrokes())
            content.strokes.update (strokesButton);

        if (has)
        {
            if (missing)
                mainButton.setButtonText (active ? "Cancel" : failed ? "Try again"
                                                 : "Download  " + packs::formatSize (content.shelf->missing->downloadSize()));
            else
                mainButton.setButtonText (content.loading ? "Loading..." : content.loaded ? "Loaded" : "Load kit");

            mainButton.setEnabled (missing || (! content.loaded && ! content.loading));
            mainButton.setTooltip (missing || content.loaded ? juce::String() : "Load " + content.kit->name() + " with its own settings, without a preset");

            const auto& c2 = content.kit->summary.credits;
            sourceLink.setButtonText ("Source");
            sourceLink.setURL (juce::URL (c2.sourceUrl));
            sourceLink.setTooltip (c2.sourceUrl);
            sourceLink.setVisible (c2.sourceUrl.isNotEmpty());
            licenseLink.setButtonText (c2.licenseName.isNotEmpty() ? c2.licenseName : juce::String ("License"));
            licenseLink.setURL (juce::URL (c2.licenseUrl));
            licenseLink.setTooltip (c2.licenseUrl);
            licenseLink.setVisible (c2.licenseUrl.isNotEmpty());
        }

        resized();
        repaint();
    }

    void paint (juce::Graphics& g) override
    {
        using namespace theme;

        if (content.shelf == nullptr || content.kit == nullptr)
            return;

        const auto& shelf = *content.shelf;
        const auto& kit = *content.kit;
        const auto& credits = kit.summary.credits;
        const auto* missing = shelf.missing;
        auto area = getLocalBounds().reduced (space::lg, space::md);

        // The name, and which of its kits this is.
        auto top = area.removeFromTop (44).withTrimmedRight (getWidth() - space::lg - buttonsLeft);
        g.setColour (colours::text);
        g.setFont (body (type::title, Weight::semibold));
        const auto single = shelf.pack.id.isEmpty() || shelf.kits.size() == 1;
        g.drawText (single ? kit.name() : shelf.pack.name, top.removeFromTop (26), juce::Justification::centredLeft, true);

        juce::String line;

        if (missing != nullptr)
            line = content.firstKit ? "A good first kit: a small download with " + countOf (shelf.numPresets, "preset")
                                    : "Not installed. Comes with " + countOf (shelf.numPresets, "preset");
        else if (! single)
            line = kit.name() + (kit.summary.isPreset && credits.basedOn.isNotEmpty() ? ", a kit preset of " + credits.basedOn : juce::String());
        else
            line = credits.author;

        g.setColour (content.firstKit ? colours::accent : colours::textMuted);
        g.setFont (body (13.0f));
        g.drawText (line, top, juce::Justification::centredLeft, true);

        // What the download is doing, went wrong with, or is for.
        if (missing != nullptr)
        {
            auto status = area.removeFromTop (statusHeight).toFloat().withTrimmedTop (4.0f);
            g.setFont (body (type::small));

            if (content.status.has_value() && content.status->isActive())
            {
                auto bar = status.removeFromTop (6.0f);
                g.setColour (colours::raisedHigh);
                g.fillRoundedRectangle (bar, 3.0f);
                g.setColour (colours::accent);
                g.fillRoundedRectangle (bar.withWidth (bar.getWidth() * (float) juce::jlimit (0.0, 1.0, overallProgress (*content.status))), 3.0f);
                g.setColour (colours::text.withAlpha (0.85f));
                g.drawText (describe (*content.status), status, juce::Justification::centredLeft, true);
            }
            else
            {
                const auto failed = content.status.has_value() && content.status->phase == Installer::Phase::failed;
                g.setColour (failed ? colours::warning : content.wanted.isNotEmpty() ? colours::text : colours::textMuted);
                g.drawFittedText (failed ? content.status->message
                                  : content.wanted.isNotEmpty() ? "\"" + content.wanted + "\" plays " + shelf.pack.name + ". Download it to use the preset."
                                                                : juce::String ("Download fetches it from its authors' site and installs it."),
                                  status.toNearestInt(), juce::Justification::centredLeft, 2, 0.9f);
            }
        }

        if (hasStrokes())
        {
            // One line for the kit's modeled strokes, with their switch (see resized()).
            auto strip = area.removeFromTop (strokesHeight).toFloat();
            g.setColour (colours::raised);
            g.fillRoundedRectangle (strip, cornerRadius);
            strip = strip.reduced (10.0f, 0.0f).withTrimmedRight (strip.getRight() - (float) aboutStrokes.getX() + (float) theme::space::sm);
            const auto detail = content.strokes.shortDetail();
            const auto detailFont = body (12.0f);
            g.setColour (content.strokes.failed() ? colours::warning : colours::textMuted);
            g.setFont (detailFont);
            g.drawText (detail, strip.removeFromRight (std::min (strip.getWidth() * 0.5f, getTrackedTextWidth (detail, detailFont, 0.0f) + 4.0f)),
                        juce::Justification::centredRight, true);
            g.setColour (colours::text);
            g.setFont (body (13.0f));
            g.drawText ("Extended articulations: " + content.strokes.recipe->summary(), strip, juce::Justification::centredLeft, true);
        }

        area.removeFromTop (space::sm);
        auto right = area.removeFromRight (creditsWidth);
        area.removeFromRight (space::xl);

        // On the left: the description, the styles it has presets in, and its sizes.
        auto readouts = area.removeFromBottom (36);
        area.removeFromBottom (space::sm);
        g.setColour (colours::text.withAlpha (0.9f));
        g.setFont (body (13.5f));
        const auto description = credits.description.isNotEmpty() ? credits.description : shelf.pack.description;
        g.drawFittedText (description, area.removeFromTop (72), juce::Justification::topLeft, 4, 1.0f);
        area.removeFromTop (space::xs);
        drawPills (g, area, shelf.styles);

        const auto& s = kit.summary;
        using Readout = std::pair<juce::String, juce::String>;
        const auto values = missing != nullptr
            ? std::array<Readout, 3> { { { "DOWNLOAD", packs::formatSize (missing->downloadSize()) },
                                         { "ON DISK", packs::formatSize (missing->unpackedSize) },
                                         { "KITS", juce::String (missing->kits.size() + missing->presets.size()) } } }
            : std::array<Readout, 3> { { { "PIECES", juce::String (s.numPieces) }, { "MICS", juce::String (s.numMics) },
                                         { "RAM", formatRam (s.ramBytes) } } };
        const auto readoutWidth = readouts.getWidth() / 3;

        for (const auto& [name, value] : values)
        {
            auto r = readouts.removeFromLeft (readoutWidth).toFloat();
            g.setColour (colours::textMuted);
            drawTrackedText (g, name, label (type::caption), 0.12f, r.removeFromTop (14.0f), juce::Justification::centredLeft);
            g.setColour (colours::text);
            g.setFont (mono (15.0f, Weight::medium));
            g.drawText (value, r, juce::Justification::centredLeft, false);
        }

        // On the right: the credits the licenses ask for.
        right.removeFromBottom (linksHeight);
        g.setColour (colours::textMuted);
        drawTrackedText (g, "CREDITS", label (type::caption), 0.1f, right.removeFromTop (18).toFloat(), juce::Justification::centredLeft);
        g.setColour (colours::text);
        g.setFont (body (13.0f, Weight::medium));
        g.drawFittedText (credits.author.isNotEmpty() ? credits.author : juce::String ("Unknown author"), right.removeFromTop (34),
                          juce::Justification::topLeft, 2, 0.9f);

        if (credits.shareAlike)
        {
            g.setColour (colours::groupCymbals.withAlpha (0.9f));
            g.setFont (body (12.0f));
            g.drawFittedText ("Share-alike: if you pass this kit on, it must keep this license, as a content pack of its own. "
                              "Music made with it isn't affected.",
                              right.removeFromBottom (48), juce::Justification::topLeft, 3, 1.0f);
            right.removeFromBottom (space::xs);
        }

        g.setColour (colours::text.withAlpha (0.8f));
        g.setFont (body (12.5f));
        g.drawFittedText (credits.credits, right, juce::Justification::topLeft, std::max (1, right.getHeight() / 16), 1.0f);

        // A small dot between the links.
        if (licenseLink.isVisible() && sourceLink.isVisible())
        {
            g.setColour (colours::textMuted);
            g.fillEllipse (juce::Rectangle<float> (3.0f, 3.0f).withCentre ({ (float) (licenseLink.getRight() + sourceLink.getX()) * 0.5f,
                                                                             (float) sourceLink.getBounds().getCentreY() + 1.0f }));
        }
    }

    void resized() override
    {
        auto area = getLocalBounds().reduced (theme::space::lg, theme::space::md);
        auto buttons = area.removeFromTop (30);
        mainButton.setBounds (buttons.removeFromRight (150));
        buttons.removeFromRight (theme::space::sm);
        buttonsLeft = mainButton.getX() - theme::space::sm;

        if (removeButton.isVisible())
        {
            removeButton.setBounds (buttons.removeFromRight (90));
            buttonsLeft = removeButton.getX() - theme::space::sm;
        }

        // The strokes' strip starts where paint() has it: 44 below the top.
        auto strip = getLocalBounds().reduced (theme::space::lg, theme::space::md).withTrimmedTop (44).withHeight (strokesHeight).reduced (6, 0);
        strokesButton.setBounds (strip.removeFromRight (buttonWidth).reduced (0, 4));
        strip.removeFromRight (theme::space::sm);
        aboutStrokes.setBounds (strip.removeFromRight (58).reduced (0, 4));

        auto links = area.removeFromBottom (linksHeight - 4).removeFromRight (creditsWidth);
        const auto width = [] (const juce::HyperlinkButton& l)
        {
            return (int) std::ceil (theme::getTrackedTextWidth (l.getButtonText(), theme::body (13.0f), 0.0f)) + 2;
        };

        if (licenseLink.isVisible())
        {
            licenseLink.setBounds (links.removeFromLeft (std::min (width (licenseLink), links.getWidth())));
            links.removeFromLeft (14);
        }

        sourceLink.setBounds (links.removeFromLeft (std::min (width (sourceLink), links.getWidth())));
    }

private:
    static constexpr int creditsWidth = 270, linksHeight = 26, statusHeight = 34, strokesHeight = 32, buttonWidth = 76;

    bool hasStrokes() const    { return content.kit != nullptr && content.strokes.recipe != nullptr && content.strokes.installed; }

    /** The styles, as many as fit on two rows. */
    static void drawPills (juce::Graphics& g, juce::Rectangle<int> area, const juce::StringArray& names)
    {
        const auto font = theme::body (12.0f);
        auto x = (float) area.getX(), y = (float) area.getY();

        for (const auto& name : names)
        {
            const auto w = theme::getTrackedTextWidth (name, font, 0.0f) + 14.0f;

            if (x + w > (float) area.getRight())
            {
                x = (float) area.getX();
                y += 23.0f;
            }

            const juce::Rectangle<float> r (x, y, w, 19.0f);

            if (r.getBottom() > (float) area.getBottom())
                return;

            g.setColour (theme::colours::raisedHigh);
            g.fillRoundedRectangle (r, 9.5f);
            g.setColour (theme::colours::textMuted);
            g.setFont (font);
            g.drawText (name, r, juce::Justification::centred, false);
            x += w + 5.0f;
        }
    }

    Content content;
    int buttonsLeft = 0;
    juce::HyperlinkButton sourceLink, licenseLink;
    juce::TextButton mainButton { "Load kit" }, removeButton { "Remove..." };
    juce::TextButton strokesButton { "Add" }, aboutStrokes { "About" };
};

//==============================================================================
/** The Extended Articulations expansion, where a kit's details are otherwise: what it
    is, and a button for each kit it has strokes for. */
class LibraryPage::StrokesPanel final : public juce::Component
{
public:
    StrokesPanel()
    {
        addButton.setColour (juce::TextButton::buttonColourId, theme::colours::accent);
        addButton.setColour (juce::TextButton::textColourOffId, theme::colours::background);
        addButton.onClick = [this] { if (onAll) onAll (true); };
        addAndMakeVisible (addButton);

        removeButton.setColour (juce::TextButton::textColourOffId, theme::colours::warning);
        removeButton.setTooltip ("Delete every kit's extended articulations");
        removeButton.onClick = [this] { if (onAll) onAll (false); };
        addChildComponent (removeButton);

        rows.onKit = [this] (const juce::String& kitId, bool on) { if (onKit) onKit (kitId, on); };
        rowsView.setViewedComponent (&rows, false);
        rowsView.setScrollBarsShown (true, false);
        rowsView.setScrollBarThickness (8);
        rowsView.getVerticalScrollBar().setColour (juce::ScrollBar::thumbColourId, theme::colours::borderStrong);
        addAndMakeVisible (rowsView);
    }

    std::function<void (bool on)> onAll;
    std::function<void (const juce::String& kitId, bool on)> onKit;

    void show (std::vector<StrokesView> newViews)
    {
        auto anyOn = false, anyToMake = false, anyOutdated = false;
        std::int64_t bytesToMake = 0;

        for (const auto& v : newViews)
        {
            if (v.installed && ! v.isActive() && v.state != importer::StrokeState::made)
                bytesToMake += v.diskBytes;

            anyOn = anyOn || (v.installed && v.state != importer::StrokeState::none);
            anyToMake = anyToMake || (v.installed && ! v.isActive() && v.state != importer::StrokeState::made);
            anyOutdated = anyOutdated || (v.installed && ! v.isActive() && v.state == importer::StrokeState::outdated);
        }

        removeButton.setVisible (anyOn);
        addButton.setEnabled (anyToMake);
        addButton.setButtonText (anyOutdated ? "Update" : anyOn && ! anyToMake ? "All added" : "Add to all kits");
        addButton.setTooltip (anyToMake ? "Takes " + packs::formatSize (bytesToMake) + ", and a few minutes with many kits" : juce::String());
        rows.show (std::move (newViews));
    }

    void paint (juce::Graphics& g) override
    {
        using namespace theme;
        auto area = getLocalBounds().reduced (space::lg, space::md);
        auto top = area.removeFromTop (titleHeight);
        g.setColour (colours::text);
        g.setFont (body (type::title, Weight::semibold));
        g.drawText ("Extended Articulations", top.removeFromTop (26), juce::Justification::centredLeft, true);
        g.setColour (colours::textMuted);
        g.setFont (body (13.0f));
        g.drawText ("An expansion for kits you have.", top, juce::Justification::centredLeft, true);
        area.removeFromTop (space::sm);
        g.setColour (colours::text.withAlpha (0.9f));
        g.setFont (body (13.5f));
        g.drawFittedText ("Adding the expansion builds rimshots, sidesticks and edge hits from a kit's own drums, "
                          "and extends the kit with these modeled sounds.",
                          area.removeFromTop (textHeight), juce::Justification::topLeft, 3, 1.0f);
    }

    void resized() override
    {
        auto buttons = getLocalBounds().reduced (theme::space::lg, theme::space::md).removeFromTop (30);
        addButton.setBounds (buttons.removeFromRight (150));
        buttons.removeFromRight (theme::space::sm);
        removeButton.setBounds (buttons.removeFromRight (110));

        rowsView.setBounds (getLocalBounds().reduced (theme::space::lg, theme::space::md).withTrimmedTop (titleHeight + theme::space::sm + textHeight));
        rows.setSize (rowsView.getWidth() - rowsView.getScrollBarThickness() - 4, rows.getHeight());
    }

private:
    static constexpr int titleHeight = 44, textHeight = 44;

    /** The kits, one under the other, in a view that scrolls. */
    class Rows final : public juce::Component
    {
    public:
        Rows()
        {
            for (size_t n = 0; n < importer::strokeRecipes().size(); ++n)
            {
                auto& b = buttons.emplace_back (std::make_unique<juce::TextButton>());
                b->onClick = [this, n] { if (n < views.size() && onKit) onKit (views[n].recipe->kitId, views[n].buttonAdds()); };
                addAndMakeVisible (*b);
            }

            setSize (100, (int) buttons.size() * rowStep);
        }

        std::function<void (const juce::String& kitId, bool on)> onKit;

        void show (std::vector<StrokesView> newViews)
        {
            views = std::move (newViews);

            for (size_t i = 0; i < views.size() && i < buttons.size(); ++i)
                views[i].update (*buttons[i]);

            repaint();
        }

        void paint (juce::Graphics& g) override
        {
            using namespace theme;

            for (size_t i = 0; i < views.size(); ++i)
            {
                const auto& v = views[i];
                auto row = rowBounds ((int) i).toFloat();
                g.setColour (colours::raised);
                g.fillRoundedRectangle (row, cornerRadius);

                if (v.isActive())
                {
                    auto bar = row.withTop (row.getBottom() - 3.0f);
                    g.setColour (colours::accent);
                    g.fillRoundedRectangle (bar.withWidth (bar.getWidth() * (float) juce::jlimit (0.0, 1.0, v.status->progress)), 1.5f);
                }

                row = row.reduced (12.0f, 0.0f).withTrimmedRight (82.0f);
                g.setColour (v.installed ? colours::text : colours::textMuted);
                g.setFont (body (13.5f, Weight::medium));
                g.drawText (v.recipe->kitName, row.removeFromLeft (row.getWidth() * 0.29f), juce::Justification::centredLeft, true);
                g.setColour (colours::textMuted);
                g.setFont (body (13.0f));
                g.drawText (v.recipe->summary(), row.removeFromLeft (row.getWidth() * 0.70f), juce::Justification::centredLeft, true);
                g.setColour (v.failed() ? colours::warning : colours::textMuted);
                g.drawText (v.detail(), row, juce::Justification::centredRight, true);
            }
        }

        void resized() override
        {
            for (size_t i = 0; i < buttons.size(); ++i)
                buttons[i]->setBounds (rowBounds ((int) i).reduced (6, 4).removeFromRight (76));
        }

    private:
        static constexpr int rowHeight = 32, rowStep = rowHeight + 4;

        juce::Rectangle<int> rowBounds (int i) const    { return { 0, i * rowStep, getWidth(), rowHeight }; }

        std::vector<StrokesView> views;           // one per recipe, in their order
        std::vector<std::unique_ptr<juce::TextButton>> buttons;
    };

    Rows rows;
    juce::Viewport rowsView;                      // after what it shows
    juce::TextButton addButton, removeButton { "Remove all..." };
};

//==============================================================================
LibraryPage::LibraryPage (LithiumDrumsProcessor& p)
    : processor (p),
      scopeList (scopeRows, [this] (const Row& r)
      {
          if (r.scope == "new")
              askNewCollection ({});
          else
              showScope (r.scope);
      }),
      list (rows, [this] (const Row& r) { chooseRow (r); }),
      picture (p),
      details (std::make_unique<Details>()),
      strokesPanel (std::make_unique<StrokesPanel>())
{
    using namespace theme;

    search.setTextToShowWhenEmpty ("Search all presets and kits...", colours::textMuted);
    search.setFont (body (type::body));
    search.setIndents (10, 6);
    search.onTextChange = [this] { rebuildList(); };
    search.onEscapeKey = [this]
    {
        // The first Escape clears the search, the next leaves the page.
        if (search.isEmpty())
        {
            if (onBack)
                onBack();

            return;
        }

        search.clear();
        rebuildList();
    };
    addAndMakeVisible (search);

    backButton.onClick = [this] { if (onBack) onBack(); };
    addAndMakeVisible (backButton);

    tagChips.onToggle = [this] (const juce::String& tag)
    {
        if (tags.contains (tag, true))
            tags.removeString (tag, true);
        else
            tags.add (tag);

        rebuildList();
    };
    addAndMakeVisible (tagChips);

    list.onStar = [this] (const Row& r)
    {
        const auto key = presets::keyFor (r.file);
        changeCollections ([key, on = ! r.starred] (auto& all) { all.setFavorite (key, on); });
    };
    list.onMenu = [this] (const Row& r)
    {
        if (r.canStar)
            showPresetMenu (r.file);
    };

    scopeList.onMenu = [this] (const Row& r)
    {
        if (r.scope.startsWith (collectionPrefix))
            showCollectionMenu (r.scope.substring (collectionPrefix.length()));
    };

    for (auto* l : { &scopeList, &list })
    {
        addAndMakeVisible (*l);
        l->addKeyListener (this);
    }

    picture.onStrike = [this] (const KitPicture::Target& target, int velocity) { strike (target, velocity); };
    addAndMakeVisible (picture);

    details->onMain = [this] { mainAction(); };
    details->onRemove = [this] { removeShown(); };
    details->onStrokes = [this] (bool on)
    {
        if (const auto* kit = shownKit())
            if (const auto* recipe = recipeFor (*kit))
                setStrokes (recipe->kitId, on);
    };
    details->onAboutStrokes = [this] { showScope (strokesScope); };
    addAndMakeVisible (*details);

    strokesPanel->onKit = [this] (const juce::String& kitId, bool on) { setStrokes (kitId, on); };
    strokesPanel->onAll = [this] (bool on) { setAllStrokes (on); };
    addChildComponent (*strokesPanel);

    auditionTimer.onTimer = [this]
    {
        if (const auto file = std::exchange (pendingPreset, juce::File()); file != juce::File())
            loadPreset (file);
    };

    setWantsKeyboardFocus (true);
    processor.addChangeListener (this);
    installer->addChangeListener (this);
    strokeMaker->addChangeListener (this);
}

LibraryPage::~LibraryPage()
{
    strokeMaker->removeChangeListener (this);
    installer->removeChangeListener (this);
    processor.removeChangeListener (this);
}

void LibraryPage::visibilityChanged()
{
    if (isVisible())
        refresh();
}

//==============================================================================
void LibraryPage::refresh()
{
    library = LibraryIndex::read (processor.getKitsFolder());
    collections = presets::loadCollections();

    // What was chosen may have gone: a library removed, a collection deleted.
    const auto name = scope.fromFirstOccurrenceOf (":", false, false);

    if (scope.isEmpty()
        || (scope.startsWith (libraryPrefix) && library.findShelf (name) < 0)
        || (scope.startsWith (collectionPrefix) && collections.find (name) == nullptr)
        || (scope.startsWith (stylePrefix) && ! library.styles.contains (name)))
        chooseDefaultScope();
    else if (const auto* shelf = shownShelf(); shelf == nullptr || shownKit() == nullptr)
        lookAt (shelf != nullptr ? library.findShelf (shelfId) : 0, {});

    rebuildScopes();
    rebuildList (true);
    updateMiddle();

    if (installer->isBusy() || strokeMaker->isBusy())
        startTimerHz (8);
}

void LibraryPage::chooseDefaultScope()
{
    // The loaded kit's library; without one, the first installed; with none, the one to start with.
    auto shelf = library.findShelfWithKit (processor.getKitFolder());

    if (shelf < 0 && ! library.shelves.empty())
        shelf = 0;

    if (shelf < 0)
    {
        scope = "yours";
        shelfId = kitName = {};
        return;
    }

    scope = libraryPrefix + library.shelves[(size_t) shelf].pack.id;
    lookAt (shelf, {});
}

const LibraryIndex::Shelf* LibraryPage::shownShelf() const
{
    const auto i = library.findShelf (shelfId);
    return i >= 0 ? &library.shelves[(size_t) i] : nullptr;
}

const LibraryIndex::Kit* LibraryPage::shownKit() const
{
    const auto* shelf = shownShelf();
    return shelf != nullptr ? shelf->findKit (kitName) : nullptr;
}

/** Puts a library in the middle, with one of its kits: the named one, or the
    loaded one if it's there, or its first. */
void LibraryPage::lookAt (int shelf, const juce::String& name)
{
    if (! juce::isPositiveAndBelow (shelf, (int) library.shelves.size()))
        return;

    const auto& s = library.shelves[(size_t) shelf];
    shelfId = s.pack.id;
    const auto* kit = s.findKit (name);
    const auto loaded = processor.getKitFolder();

    for (const auto& k : s.kits)
        if (kit == nullptr && k.folder != juce::File() && k.folder == loaded)
            kit = &k;

    if (kit == nullptr && ! s.kits.empty())
        kit = &s.kits.front();

    kitName = kit != nullptr ? kit->name() : juce::String();
}

void LibraryPage::showScope (const juce::String& newScope)
{
    scope = newScope;
    wanted = {};
    search.setText ({}, false);

    if (scope.startsWith (libraryPrefix))
        lookAt (library.findShelf (scope.fromFirstOccurrenceOf (":", false, false)), {});

    rebuildScopes();
    rebuildList();
    list.scrollToEnsureRowIsOnscreen (0);
    updateMiddle();
}

bool LibraryPage::inScope (const LibraryIndex::Preset& p) const
{
    const auto name = scope.fromFirstOccurrenceOf (":", false, false);

    if (scope == "yours")                     return ! p.entry.factory;
    if (scope == "favorites")                 return collections.isFavorite (p.key);
    if (scope.startsWith (libraryPrefix))     return p.shelf >= 0 && p.shelf == library.findShelf (name);
    if (scope.startsWith (stylePrefix))       return p.inStyle (name);

    return std::any_of (collections.list.begin(), collections.list.end(),
                        [&] (const auto& c) { return c.name.equalsIgnoreCase (name) && c.keys.contains (p.key); });
}

//==============================================================================
void LibraryPage::rebuildScopes()
{
    scopeRows.clear();

    const auto add = [this] (const juce::String& name, const juce::String& rowScope, int count)
    {
        auto row = Row::item (name, {}, rowScope == scope, juce::String (count));
        row.scope = rowScope;
        scopeRows.push_back (std::move (row));
    };

    const auto count = [this] (const juce::String& s)
    {
        const auto chosen = std::exchange (scope, s);
        const auto n = (int) std::count_if (library.presets.begin(), library.presets.end(), [this] (const auto& p) { return inScope (p); });
        scope = chosen;
        return n;
    };

    scopeRows.push_back (Row::heading ("Kits"));

    for (const auto& s : library.shelves)
        if (s.missing == nullptr)
        {
            add (s.pack.name, libraryPrefix + s.pack.id, s.numPresets);
            scopeRows.back().tooltip = countOf (s.numPresets, "preset") + ", " + countOf ((int) s.kits.size(), "kit");
        }

    if (! library.anyInstalled())
        scopeRows.push_back (Row::note ("None yet: download one below."));

    auto headed = false;

    for (const auto& s : library.shelves)
    {
        if (s.missing == nullptr)
            continue;

        if (! std::exchange (headed, true))
            scopeRows.push_back (Row::heading ("Get more"));

        // Its download size, or how far the download is.
        const auto status = installer->getStatus (s.pack.id);
        const auto active = status.has_value() && status->isActive();
        add (s.pack.name, libraryPrefix + s.pack.id, 0);
        auto& row = scopeRows.back();
        row.detail = active ? juce::String (juce::roundToInt (overallProgress (*status) * 100.0)) + "%" : packs::formatSize (s.missing->downloadSize());
        row.download = true;
        row.available = active;
        row.tooltip = "Not installed. Comes with " + countOf (s.numPresets, "preset") + ".";
    }

    if (! importer::strokeRecipes().empty())
    {
        scopeRows.push_back (Row::heading ("Expansions"));
        auto kitsOn = 0;

        for (const auto& r : importer::strokeRecipes())
            if (const auto* kit = installedKit (r.kitId); kit != nullptr && importer::strokeState (kit->folder, r) != importer::StrokeState::none)
                ++kitsOn;

        add ("Extended Articulations", strokesScope, kitsOn);
        scopeRows.back().tooltip = "Rimshots, sidesticks and more for kits recorded without them. Added to " + countOf (kitsOn, "kit") + ".";
    }

    scopeRows.push_back (Row::heading ("Your presets"));
    add ("Yours", "yours", count ("yours"));
    add ("Favorites", "favorites", count ("favorites"));

    for (const auto& c : collections.list)
    {
        add (c.name, collectionPrefix + c.name, count (collectionPrefix + c.name));
        scopeRows.back().tooltip = juce::String (c.pinned ? "Pinned. " : "") + "Right-click to pin, rename or delete this collection.";
    }

    auto newRow = Row::item ("+ New collection", {}, false);
    newRow.scope = "new";
    scopeRows.push_back (std::move (newRow));

    scopeRows.push_back (Row::heading ("By style"));

    for (const auto& s : library.styles)
        add (s, stylePrefix + s, count (stylePrefix + s));

    scopeList.refresh (false);
}

juce::File LibraryPage::shownPreset() const
{
    return pendingPreset != juce::File() ? pendingPreset : processor.getPresetFile();
}

void LibraryPage::rebuildList (bool scrollToCurrent)
{
    rows.clear();
    listed.clear();
    numListed = 0;

    juce::StringArray words;
    words.addTokens (search.getText(), " ", "\"");
    words.removeEmptyStrings();
    const auto searching = ! words.isEmpty();       // a search looks at everything, whatever is chosen on the left
    const auto inLibrary = ! searching && scope.startsWith (libraryPrefix);

    if (! searching && showingStrokes())
        return listStrokes();

    const auto shelfOf = [this] (const LibraryIndex::Preset& p) { return p.shelf >= 0 ? &library.shelves[(size_t) p.shelf] : nullptr; };
    const auto matches = [&words] (const juce::String& text)
    {
        return std::all_of (words.begin(), words.end(), [&] (const auto& w) { return text.containsIgnoreCase (w); });
    };

    std::vector<const LibraryIndex::Preset*> found;

    for (const auto& p : library.presets)
    {
        const auto* shelf = shelfOf (p);

        if (searching ? matches (p.entry.name + " " + p.entry.group + " " + p.details.tags.joinIntoString (" ") + " "
                                 + p.kitName + " " + (shelf != nullptr ? shelf->pack.name : juce::String()))
                      : inScope (p))
            found.push_back (&p);
    }

    // The tags they have, the commonest first. Lit ones that none of them has are let go of, or they'd hide everything.
    std::map<juce::String, int> counts;

    for (const auto* p : found)
        for (const auto& t : p->details.tags)
        {
            const auto known = std::find_if (counts.begin(), counts.end(), [&] (const auto& c) { return c.first.equalsIgnoreCase (t); });
            ++(known != counts.end() ? known->second : counts[t]);
        }

    std::vector<std::pair<juce::String, int>> byCount (counts.begin(), counts.end());
    std::stable_sort (byCount.begin(), byCount.end(), [] (const auto& a, const auto& b) { return a.second > b.second; });
    juce::StringArray allTags;

    for (const auto& [tag, n] : byCount)
        allTags.add (tag);

    for (int i = tags.size(); --i >= 0;)
        if (! allTags.contains (tags[i], true))
            tags.remove (i);

    tagChips.set (allTags, tags);
    std::erase_if (found, [this] (const auto* p) { return ! std::all_of (tags.begin(), tags.end(), [&] (const auto& t) { return p->hasTag (t); }); });

    // In a library, by style; anywhere else, by library, with the ones that can be played first.
    if (! inLibrary)
        std::stable_sort (found.begin(), found.end(), [] (const auto* a, const auto* b)
        {
            const auto rank = [] (int shelf) { return shelf < 0 ? std::numeric_limits<int>::max() : shelf; };
            return rank (a->shelf) < rank (b->shelf);
        });

    const auto current = shownPreset();
    const auto modified = pendingPreset == juce::File() && processor.isPresetModified();
    juce::String group;

    for (const auto* p : found)
    {
        const auto* shelf = shelfOf (*p);
        const auto itsGroup = inLibrary ? (p->entry.factory ? p->entry.group : juce::String ("Yours"))
                                        : shelf == nullptr ? juce::String ("Kit not found")
                                                           : shelf->pack.name + (shelf->missing != nullptr ? " (not installed)" : "");

        if (itsGroup != group)
            rows.push_back (Row::subheading (group = itsGroup));

        const auto isCurrent = p->entry.file == current;
        auto row = Row::preset (*p, isCurrent, modified, collections.isFavorite (p->key));
        row.download = ! p->available && ! inLibrary;

        if (p->available)
            listed.push_back (p->entry.file);

        rows.push_back (std::move (row));
        ++numListed;
    }

    // The kits themselves, to start from without a preset.
    const auto noPreset = processor.getPresetFile() == juce::File();
    const auto loadedKit = processor.getKitFolder();
    auto headed = false;

    if ((inLibrary || searching) && tags.isEmpty())
        for (const auto& s : library.shelves)
        {
            if (inLibrary && s.pack.id != shelfId)
                continue;

            for (const auto& k : s.kits)
            {
                const auto& c = k.summary.credits;

                if (searching && ! matches (k.name() + " " + s.pack.name + " " + c.author + " " + k.summary.tags.joinIntoString (" ")))
                    continue;

                if (! std::exchange (headed, true))
                    rows.push_back (Row::heading ("Plain kits"));

                auto row = Row::item (k.name(), k.folder, noPreset && k.folder != juce::File() && k.folder == loadedKit, {}, s.missing == nullptr);
                row.kitName = k.name();
                row.download = s.missing != nullptr && searching;
                row.tooltip = s.missing != nullptr ? "Not installed: part of " + s.pack.name + "."
                              : k.summary.isPreset ? "A kit preset of " + c.basedOn + ": its recordings with other pieces, tunings or mics."
                                                   : juce::String ("The kit with its own settings, without a preset.");
                rows.push_back (std::move (row));
            }
        }

    if (numListed == 0)
    {
        const auto note = searching || ! tags.isEmpty() ? "Nothing matches."
                          : scope == "yours"     ? "None yet: save one from the menu at the top."
                          : scope == "favorites" ? "Click a preset's star to add it here."
                          : inLibrary            ? "No presets for this kit yet."
                                                 : "Right-click a preset to add it here.";

        if (! searching || rows.empty())
            rows.insert (rows.begin(), Row::note (note));
    }

    resized();     // the chips may need another row

    // A plain kit is at the end of the list: scrolling to it would hide the presets.
    list.refresh (scrollToCurrent && ! noPreset);
    repaint (listCard);
}

void LibraryPage::updateMiddle()
{
    details->setVisible (! showingStrokes());
    strokesPanel->setVisible (showingStrokes());

    if (showingStrokes())
        return updateStrokes();

    const auto* shelf = shownShelf();
    const auto* kit = shownKit();
    Details::Content content;
    content.shelf = shelf;
    content.kit = kit;

    if (shelf != nullptr && kit != nullptr)
    {
        const auto info = processor.getKitInfo();
        const auto installed = shelf->missing == nullptr;
        const auto isKit = installed && kit->folder == processor.getKitFolder();
        content.loading = isKit && processor.isKitLoading();
        content.loaded = isKit && ! content.loading && info != nullptr && info->folder == kit->folder;
        content.firstKit = ! installed && ! library.anyInstalled() && shelf->pack.id == LibraryIndex::recommendedPack;
        content.wanted = wanted;

        if (const auto* recipe = installed ? recipeFor (*kit) : nullptr)
            content.strokes = viewOf (*recipe, installedKit (recipe->kitId), *strokeMaker);

        content.status = installed ? std::nullopt : installer->getStatus (shelf->pack.id);

        if (content.loaded)
        {
            picture.show (KitPicture::lookOf (*info), info);
        }
        else if (! installed)
        {
            picture.show (KitPicture::lookOf (*shelf->missing), nullptr);
        }
        else
        {
            // A kit preset's own list of pieces isn't known until it's loaded: its base kit's stands in.
            const auto* base = kit->summary.pieces.empty() ? shelf->findKit (kit->summary.credits.basedOn) : nullptr;
            picture.show (KitPicture::lookOf ((base != nullptr ? base : kit)->summary, kit->finish), nullptr);
        }

        picture.setTooltip (! installed || content.loaded ? juce::String() : "Click a drum to load " + kit->name() + " and hear it");
    }

    picture.setVisible (kit != nullptr);
    details->show (std::move (content));
}

//==============================================================================
bool LibraryPage::showingStrokes() const    { return scope == strokesScope; }

const LibraryIndex::Kit* LibraryPage::installedKit (const juce::String& kitId) const
{
    for (const auto& s : library.shelves)
        for (const auto& k : s.kits)
            if (k.folder != juce::File() && k.summary.id == kitId)
                return &k;

    return nullptr;
}

/** The right column, for the expansion: every stroke it has, by kit. */
void LibraryPage::listStrokes()
{
    for (const auto& r : importer::strokeRecipes())
    {
        rows.push_back (Row::subheading (r.kitName));
        const auto* kit = installedKit (r.kitId);
        const auto made = kit != nullptr && importer::strokeState (kit->folder, r) != importer::StrokeState::none;

        for (const auto& s : r.strokes)
        {
            auto row = Row::item (s.pieceName + ": " + s.name.toLowerCase(), made ? kit->folder : juce::File(), false, {}, made);
            row.scope = strokePrefix + s.pieceId + ":" + s.id;
            row.tooltip = made ? "Click to hear it" : kit != nullptr ? "Add " + r.kitName + "'s articulations to hear it" : r.kitName + " isn't installed";
            rows.push_back (std::move (row));
            ++numListed;
        }
    }

    tags.clear();
    tagChips.set ({}, {});
    resized();
    list.refresh (false);
    repaint (listCard);
}

/** The middle, for the expansion. The picture is of the first kit it's for
    that's installed, with only the drums that get strokes. */
void LibraryPage::updateStrokes()
{
    std::vector<StrokesView> views;
    const LibraryIndex::Kit* pictured = nullptr;
    const importer::StrokeRecipe* picturedRecipe = nullptr;

    for (const auto& r : importer::strokeRecipes())
    {
        const auto* kit = installedKit (r.kitId);
        views.push_back (viewOf (r, kit, *strokeMaker));

        if (pictured == nullptr && kit != nullptr)
        {
            pictured = kit;
            picturedRecipe = &r;
        }
    }

    KitSummary drums;

    if (pictured != nullptr)
    {
        drums = pictured->summary;
        std::erase_if (drums.pieces, [&] (const auto& p)
        {
            return std::none_of (picturedRecipe->strokes.begin(), picturedRecipe->strokes.end(), [&] (const auto& s) { return s.pieceId == p.id; });
        });
    }
    else
    {
        drums.pieces.push_back ({ "snare", "Snare", PieceRole::snare, {} });
    }

    picture.show (KitPicture::lookOf (drums, pictured != nullptr ? pictured->finish : importer::strokeRecipes().front().kitId), nullptr);
    picture.setTooltip ({});
    picture.setVisible (true);
    strokesPanel->show (std::move (views));
}

void LibraryPage::setStrokes (const juce::String& kitId, bool on)
{
    const auto* kit = installedKit (kitId);

    if (kit == nullptr)
        return;

    const auto status = strokeMaker->getStatus (kitId);

    if (on)
        strokeMaker->make (kitId, kit->folder);
    else if (status.has_value() && status->active)
        strokeMaker->cancel (kitId);
    else if (! strokeMaker->remove (kitId, kit->folder))
        report ("Couldn't remove the articulations", "Some files couldn't be deleted: " + modeledStrokesFile (kit->folder).getParentDirectory().getFullPathName());
}

void LibraryPage::setAllStrokes (bool on)
{
    if (! on)
        return askRemoveStrokes();

    for (const auto& r : importer::strokeRecipes())
        if (const auto* kit = installedKit (r.kitId); kit != nullptr && importer::strokeState (kit->folder, r) != importer::StrokeState::made)
            setStrokes (r.kitId, true);
}

void LibraryPage::askRemoveStrokes()
{
    if (! onPrompt)
        return;

    PromptPanel::Request request;
    request.title = "Remove extended articulations";
    request.message = "Remove the extended articulations from all your kits? The kits stay as they were recorded, and you can add the articulations again at any time.";
    request.okText = "Remove";
    request.destructive = true;
    request.onOk = [safe = juce::Component::SafePointer (this)] (const juce::String&)
    {
        if (safe != nullptr)
            for (const auto& r : importer::strokeRecipes())
                if (const auto* kit = safe->installedKit (r.kitId); kit != nullptr && importer::strokeState (kit->folder, r) != importer::StrokeState::none)
                    safe->setStrokes (r.kitId, false);
    };

    onPrompt (request);
}

//==============================================================================
void LibraryPage::chooseRow (const Row& r)
{
    if (r.scope.startsWith (strokePrefix))
    {
        const auto stroke = r.scope.substring (strokePrefix.length());

        if (r.available)
            processor.previewPiece (r.file, stroke.upToFirstOccurrenceOf (":", false, false), stroke.fromFirstOccurrenceOf (":", false, false));

        return;
    }

    const auto shelf = library.findShelfWithKit (r.kitName);
    wanted = {};

    if (shelf >= 0)
        lookAt (shelf, r.kitName);

    if (! r.available)
    {
        // Its library, with the Download button, comes up in the middle.
        if (r.canStar)
            wanted = r.text;

        return updateMiddle();
    }

    if (r.canStar)
        return loadPreset (r.file);

    if (const auto* kit = shownKit())
        loadKit (*kit);
}

void LibraryPage::loadPreset (const juce::File& file)
{
    auditionTimer.stopTimer();
    pendingPreset = juce::File();
    pendingStrike.reset();

    if (const auto r = processor.loadPreset (file); r.failed())
        report ("Couldn't load \"" + presets::nameOf (file) + "\"", r.getErrorMessage());

    for (const auto& p : library.presets)
        if (p.entry.file == file && p.shelf >= 0)
            lookAt (p.shelf, p.kitName);

    rebuildList();
    updateMiddle();
}

void LibraryPage::loadKit (const LibraryIndex::Kit& kit)
{
    // Choosing a kit starts it with neutral settings and no preset.
    pendingStrike.reset();
    processor.loadKit (kit.folder, true);
    rebuildList();
    updateMiddle();
}

void LibraryPage::strike (const KitPicture::Target& target, int velocity)
{
    const auto* shelf = shownShelf();
    const auto* kit = shownKit();

    if (shelf == nullptr || kit == nullptr || shelf->missing != nullptr || showingStrokes())
        return;

    const auto info = processor.getKitInfo();

    if (info != nullptr && info->folder == kit->folder && kit->folder == processor.getKitFolder())
    {
        if (const auto [piece, articulation] = target.in (*info); piece >= 0)
        {
            processor.getSelection().select (piece);
            processor.audition (piece, velocity, articulation);
        }

        return;
    }

    // Not loaded yet: load it, and play the drum as soon as it's ready.
    const auto folder = kit->folder;
    loadKit (*kit);
    pendingStrike = PendingStrike { folder, target, velocity };
}

void LibraryPage::mainAction()
{
    const auto* shelf = shownShelf();
    const auto* kit = shownKit();

    if (shelf == nullptr || kit == nullptr)
        return;

    if (shelf->missing == nullptr)
        return loadKit (*kit);

    if (const auto status = installer->getStatus (shelf->pack.id); status.has_value() && status->isActive())
        installer->cancel (shelf->pack.id);
    else
        installer->install (shelf->pack.id, processor.getKitsFolder(), Settings::getGroovesFolder());

    startTimerHz (8);
    updateInstall();
}

void LibraryPage::removeShown()
{
    const auto* shelf = shownShelf();
    const auto* kit = shownKit();

    if (! onPrompt || shelf == nullptr || kit == nullptr || shelf->missing != nullptr)
        return;

    // A kit in a pack goes with its whole pack (they share one license and one download).
    const auto isPack = shelf->pack.id.isNotEmpty();
    const auto folder = isPack ? shelf->pack.folder : kit->folder;
    const auto name = isPack ? shelf->pack.name : kit->name();

    if (folder == juce::File() || ! folder.isAChildOf (processor.getKitsFolder()))
        return;

    const auto loaded = processor.getKitFolder();

    if (loaded == folder || loaded.isAChildOf (folder))
        return report ("Can't remove " + name, "The loaded kit is part of " + name + ". Load another kit first, then remove it.");

    PromptPanel::Request request;
    request.title = isPack ? "Remove library" : "Remove kit";
    request.message = "Remove \"" + name + "\"" + (isPack ? " (" + countOf ((int) shelf->kits.size(), "kit") + ")" : juce::String())
                      + " from your kits folder? This deletes its files and can't be undone.";
    request.okText = "Remove";
    request.destructive = true;
    request.onOk = [safe = juce::Component::SafePointer (this), folder] (const juce::String&)
    {
        if (safe == nullptr)
            return;

        // A pack's modeled strokes are in its folder; a loose kit's are beside it.
        const auto deleted = importer::removeStrokes (folder) && folder.deleteRecursively();
        safe->refresh();

        if (! deleted)
            safe->report ("Couldn't remove it", "Some files couldn't be deleted: " + folder.getFullPathName());
    };

    onPrompt (request);
}

//==============================================================================
bool LibraryPage::keyPressed (const juce::KeyPress& key, juce::Component*)
{
    if (key == juce::KeyPress::upKey)      { step (-1); return true; }
    if (key == juce::KeyPress::downKey)    { step (1);  return true; }

    return false;
}

void LibraryPage::step (int delta)
{
    if (listed.empty())
        return;

    const auto at = std::find (listed.begin(), listed.end(), shownPreset());
    const auto last = (int) listed.size() - 1;
    const auto next = at == listed.end() ? (delta > 0 ? 0 : last)
                                         : juce::jlimit (0, last, (int) (at - listed.begin()) + delta);

    if (at != listed.end() && listed[(size_t) next] == *at)
        return;

    pendingPreset = listed[(size_t) next];
    rebuildList (true);
    auditionTimer.startTimer (auditionDelayMs);
}

//==============================================================================
void LibraryPage::changeCollections (const std::function<void (presets::Collections&)>& change)
{
    if (const auto r = presets::editCollections (change); r.failed())
        report ("Couldn't update the collections", r.getErrorMessage());

    collections = presets::loadCollections();
    rebuildScopes();
    rebuildList();
}

void LibraryPage::showPresetMenu (const juce::File& file)
{
    const auto key = presets::keyFor (file);
    const auto isFavorite = collections.isFavorite (key);
    juce::PopupMenu menu, addTo;

    menu.addItem ("Favorite", true, isFavorite, [this, key, isFavorite]
    {
        changeCollections ([&] (auto& all) { all.setFavorite (key, ! isFavorite); });
    });

    for (const auto& c : collections.list)
    {
        const auto isIn = c.keys.contains (key);
        addTo.addItem (c.name, true, isIn, [this, name = c.name, key, isIn]
        {
            changeCollections ([&] (auto& all) { all.setMember (name, key, ! isIn); });
        });
    }

    if (! collections.list.empty())
        addTo.addSeparator();

    addTo.addItem ("New collection...", [this, key] { askNewCollection (key); });
    menu.addSubMenu ("Add to collection", addTo);

    if (! presets::isFactory (file))
    {
        menu.addSeparator();
        menu.addItem ("Tags...", [this, file] { editTags (file); });
        menu.addItem ("Rename...", [this, file] { renamePreset (file); });
        menu.addItem ("Delete...", [this, file] { deletePreset (file); });
    }

    menu.showMenuAsync (juce::PopupMenu::Options().withMousePosition().withDeletionCheck (*this));
}

void LibraryPage::askNewCollection (const juce::String& presetKey)
{
    if (! onPrompt)
        return;

    PromptPanel::Request request;
    request.title = "New collection";
    request.message = "The collection's name:";
    request.okText = "Create";
    request.withTextField = true;
    request.onOk = [safe = juce::Component::SafePointer (this), presetKey] (const juce::String& name)
    {
        if (safe == nullptr)
            return;

        auto added = false;
        safe->changeCollections ([&] (auto& all)
        {
            added = all.add (name);

            if (added && presetKey.isNotEmpty())
                all.setMember (name, presetKey, true);
        });

        if (! added)
            safe->report ("Couldn't make the collection", "It needs a name that isn't taken yet.");
    };

    onPrompt (request);
}

void LibraryPage::showCollectionMenu (const juce::String& name)
{
    const auto* c = collections.find (name);

    if (c == nullptr)
        return;

    juce::PopupMenu menu;
    menu.addItem ("Pin to the top", true, c->pinned, [this, name, pin = ! c->pinned]
    {
        changeCollections ([&] (auto& all) { all.setPinned (name, pin); });
    });
    menu.addItem ("Rename...", [this, name] { renameCollection (name); });
    menu.addItem ("Delete (keeps the presets)", [this, name]
    {
        if (scope == collectionPrefix + name)
            scope = "favorites";

        changeCollections ([&] (auto& all) { all.remove (name); });
    });
    menu.showMenuAsync (juce::PopupMenu::Options().withMousePosition().withDeletionCheck (*this));
}

void LibraryPage::renameCollection (const juce::String& name)
{
    if (! onPrompt)
        return;

    PromptPanel::Request request;
    request.title = "Rename collection";
    request.message = "The collection's new name:";
    request.okText = "Rename";
    request.withTextField = true;
    request.text = name;
    request.onOk = [safe = juce::Component::SafePointer (this), name] (const juce::String& text)
    {
        if (safe == nullptr || text == name)
            return;

        // The page stays on it, under its new name.
        auto renamed = false;
        const auto wasShown = safe->scope == collectionPrefix + name;
        safe->changeCollections ([&] (auto& all)
        {
            renamed = all.rename (name, text);

            if (renamed && wasShown)
                safe->scope = collectionPrefix + text;
        });

        if (! renamed)
            safe->report ("Couldn't rename the collection", "It needs a name that isn't taken yet.");
    };

    onPrompt (request);
}

void LibraryPage::editTags (const juce::File& file)
{
    if (! onPrompt)
        return;

    PromptPanel::Request request;
    request.title = "Tags";
    request.message = "How \"" + presets::nameOf (file) + "\" sounds, with commas between (Dry, Punchy):";
    request.withTextField = true;
    request.text = presets::readDetails (file).tags.joinIntoString (", ");
    request.onOk = [safe = juce::Component::SafePointer (this), file] (const juce::String& text)
    {
        if (safe == nullptr)
            return;

        const auto r = presets::writeTags (file, presets::parseTags (text));
        safe->refresh();

        if (r.failed())
            safe->report ("Couldn't change the tags", r.getErrorMessage());
    };

    onPrompt (request);
}

void LibraryPage::renamePreset (const juce::File& file)
{
    if (! onPrompt || ! file.existsAsFile())
        return;

    PromptPanel::Request request;
    request.title = "Rename preset";
    request.message = "The preset's new name:";
    request.okText = "Rename";
    request.withTextField = true;
    request.text = presets::nameOf (file);
    request.onOk = [safe = juce::Component::SafePointer (this), file] (const juce::String& name)
    {
        if (safe == nullptr)
            return;

        const auto target = presets::userFileFor (name);

        if (target == juce::File() || target == file)
            return;

        if (target.exists())
            return safe->report ("Couldn't rename the preset", "There's already a preset called \"" + presets::nameOf (target) + "\".");

        if (! file.moveFileTo (target))
            return safe->report ("Couldn't rename the preset", "The file couldn't be renamed: " + file.getFullPathName());

        // Its favorite star and collections follow it.
        const auto oldKey = presets::keyFor (file), newKey = presets::keyFor (target);
        safe->changeCollections ([&] (auto& c) { c.replaceKey (oldKey, newKey); });

        if (safe->processor.getPresetFile() == file)
            safe->processor.setPresetFile (target);

        safe->refresh();
    };

    onPrompt (request);
}

void LibraryPage::deletePreset (const juce::File& file)
{
    if (! onPrompt || ! file.existsAsFile())
        return;

    PromptPanel::Request request;
    request.title = "Delete preset";
    request.message = "Delete \"" + presets::nameOf (file) + "\"? It goes to the trash, so you can still get it back from there. "
                      "What's playing now stays as it is.";
    request.okText = "Delete";
    request.destructive = true;
    request.onOk = [safe = juce::Component::SafePointer (this), file] (const juce::String&)
    {
        if (safe == nullptr)
            return;

        if (! file.moveToTrash() && ! file.deleteFile())
            return safe->report ("Couldn't delete the preset", "The file couldn't be removed: " + file.getFullPathName());

        const auto key = presets::keyFor (file);
        safe->changeCollections ([&] (auto& c) { c.replaceKey (key, {}); });

        if (safe->processor.getPresetFile() == file)
            safe->processor.setPresetFile ({});

        safe->refresh();
    };

    onPrompt (request);
}

void LibraryPage::report (const juce::String& title, const juce::String& message)
{
    if (! onPrompt)
        return;

    PromptPanel::Request request;
    request.title = title;
    request.message = message;
    request.cancellable = false;
    onPrompt (request);
}

//==============================================================================
void LibraryPage::changeListenerCallback (juce::ChangeBroadcaster* source)
{
    // A drum clicked on a kit that had to load first: play it, even if the page has been left.
    if (source == &processor && pendingStrike.has_value() && ! processor.isKitLoading())
    {
        const auto waiting = *std::exchange (pendingStrike, std::nullopt);
        const auto info = processor.getKitInfo();

        if (info != nullptr && info->folder == waiting.kit)
            if (const auto [piece, articulation] = waiting.target.in (*info); piece >= 0)
                processor.audition (piece, waiting.velocity, articulation);
    }

    if (! isVisible())
        return;

    if (source == &installer.get())
    {
        // A library that has just been installed moves to "Kits".
        const auto finished = std::any_of (library.shelves.begin(), library.shelves.end(), [this] (const auto& s)
        {
            const auto status = s.missing != nullptr ? installer->getStatus (s.pack.id) : std::nullopt;
            return status.has_value() && status->phase == Installer::Phase::done;
        });

        if (finished)
            refresh();
        else
            updateInstall();

        if (installer->isBusy())
            startTimerHz (8);

        return;
    }

    // A kit's strokes were asked for, came or went. Its list of strokes changes with them.
    if (source == &strokeMaker.get())
        return refresh();

    // A preset has just been saved, from the header: read it in.
    if (const auto preset = processor.getPresetFile(); preset.existsAsFile() && ! presets::isFactory (preset)
        && std::none_of (library.presets.begin(), library.presets.end(), [&] (const auto& p) { return p.entry.file == preset; }))
        return refresh();

    // A kit or preset has loaded, from here, the header or the host.
    rebuildList();
    updateMiddle();
}

void LibraryPage::updateInstall()
{
    rebuildScopes();
    updateMiddle();
}

void LibraryPage::timerCallback()
{
    // Progress is polled while something installs; phases arrive as change messages.
    if (isVisible())
        updateInstall();

    if (! isVisible() || (! installer->isBusy() && ! strokeMaker->isBusy()))
        stopTimer();
}

//==============================================================================
void LibraryPage::paint (juce::Graphics& g)
{
    using namespace theme;

    for (const auto& card : { scopeCard, middleCard, listCard })
        drawCard (g, card);

    auto heading = listCard.reduced (space::md, 0).withTrimmedTop (space::sm).withHeight (headingHeight).toFloat();
    g.setColour (colours::textMuted);
    drawTrackedText (g, showingStrokes() && search.isEmpty() ? "WHAT IT ADDS" : "PRESETS", label (12.5f, Weight::bold), 0.1f, heading, juce::Justification::centredLeft);
    g.setFont (mono (12.0f));
    g.drawText (juce::String (numListed), heading, juce::Justification::centredRight, false);
}

void LibraryPage::resized()
{
    using namespace theme;

    auto area = getLocalBounds().reduced (space::page);
    scopeCard = area.removeFromLeft (scopeWidth);
    backButton.setBounds (scopeCard.removeFromTop (size::button).withWidth (backButton.getIdealWidth()));
    scopeCard.removeFromTop (space::sm);
    area.removeFromLeft (space::md);
    listCard = area.removeFromRight (listWidth);
    area.removeFromRight (space::md);
    middleCard = area;

    scopeList.setBounds (scopeCard.reduced (space::xs, space::sm));

    details->setBounds (area.removeFromBottom (detailsHeight));
    strokesPanel->setBounds (details->getBounds());
    picture.setBounds (area.reduced (1).withTrimmedBottom (-1));

    auto right = listCard.reduced (space::sm, space::sm);
    right.removeFromTop (headingHeight + space::xs);
    search.setBounds (right.removeFromTop (size::button));
    right.removeFromTop (space::sm);
    tagChips.setBounds (right.removeFromTop (tagChips.layOut (right.getWidth())));
    list.setBounds (right);
}

} // namespace lithium
