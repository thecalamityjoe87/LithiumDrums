// Piece swapping (mic mapping, loading a swapped piece) and presets.

#include "PresetCollections.h"
#include "Presets.h"
#include "AllocationCounter.h"
#include "PluginProcessor.h"
#include "engine/KitLoader.h"
#include "engine/PiecePreview.h"
#include "engine/PieceSwap.h"
#include "engine/StreamCache.h"
#include "ui/KitArt.h"
#include "ui/ModelPicker.h"
#include "ui/HeaderBar.h"
#include "ui/LibraryPage.h"
#include "ui/MainView.h"
#include "ui/PieceBrowser.h"
#include "ui/PieceGear.h"
#include "ui/PresetPanel.h"
#include "ui/SlotGrid.h"

#include <set>

namespace lithium
{
namespace
{
    const juce::File testKitFolder { LITHIUM_TEST_KIT_DIR };

    struct MicSpec
    {
        const char* id;
        const char* role;
        int channels;
    };

    struct PieceSpec
    {
        const char* id;
        const char* role;
    };

    /** A kit.json with these mics and pieces: one articulation per piece,
        one hit, recorded on every mic. Enough to parse, not to load. */
    juce::String kitJson (const juce::String& id, std::initializer_list<MicSpec> mics, std::initializer_list<PieceSpec> pieces)
    {
        juce::String micList, channelMap;
        int channel = 1;

        for (const auto& m : mics)
        {
            micList << (micList.isEmpty() ? "" : ", ") << "{ \"id\": \"" << m.id << "\", \"name\": \"" << m.id << "\", \"channels\": "
                    << m.channels << ", \"role\": \"" << m.role << "\" }";
            channelMap << (channelMap.isEmpty() ? "" : ", ") << "\"" << m.id << "\": "
                       << (m.channels == 2 ? "[" + juce::String (channel) + ", " + juce::String (channel + 1) + "]" : juce::String (channel));
            channel += m.channels;
        }

        juce::String pieceList;

        for (const auto& p : pieces)
            pieceList << (pieceList.isEmpty() ? "" : ", ") << "{ \"id\": \"" << p.id << "\", \"name\": \"" << p.id << "\", \"role\": \""
                      << p.role << "\", \"articulations\": [ { \"id\": \"hit\", \"name\": \"Hit\", \"channelMap\": { " << channelMap
                      << " }, \"zones\": [ { \"velocity\": [1, 127], \"roundRobins\": [ \"a.wav\" ] } ] } ] }";

        return "{ \"formatVersion\": 2, \"id\": \"" + id + "\", \"name\": \"" + id + "\", \"sampleRate\": 44100, \"mics\": [ " + micList
               + " ], \"pieces\": [ " + pieceList + " ] }";
    }

    KitManifest parseKit (const juce::String& json)
    {
        KitManifest m;
        const auto r = KitManifest::parse (json, juce::File::getSpecialLocation (juce::File::tempDirectory), m);
        jassert (r.wasOk());
        juce::ignoreUnused (r);
        return m;
    }

    /** The target mic (by id) a source mic (by id) maps onto, or "" if it's dropped. */
    juce::String mappedTo (const std::vector<int>& map, const KitManifest& source, const KitManifest& target, const juce::String& micId)
    {
        const auto t = map[(size_t) source.findMic (micId)];
        return t < 0 ? juce::String() : target.mics[(size_t) t].id;
    }

    /** A copy of the synthetic test kit under another id, with some mics renamed. */
    juce::File copyTestKit (const juce::File& parent, const juce::String& id, const juce::StringPairArray& renameMics)
    {
        const auto folder = parent.getChildFile (id);
        folder.deleteRecursively();
        testKitFolder.copyDirectoryTo (folder);

        auto json = folder.getChildFile ("kit.json").loadFileAsString();

        for (const auto& from : renameMics.getAllKeys())
            json = json.replace ("\"" + from + "\"", "\"" + renameMics[from] + "\"");

        json = json.replaceFirstOccurrenceOf ("{", "{ \"id\": \"" + id + "\",");
        json = json.replace ("Lithium Test Kit", "Kit " + id);
        folder.getChildFile ("kit.json").replaceWithText (json);
        return folder;
    }
}

//==============================================================================
class MicMappingTests final : public juce::UnitTest
{
public:
    MicMappingTests() : juce::UnitTest ("Piece swap mic mapping", "Lithium") {}

    void runTest() override
    {
        // Shaped like DRSKit: two kick mics, snare top and bottom, tom mics
        // numbered across the rack and floor toms, overheads and room.
        const auto drs = parseKit (kitJson ("drs", { { "kick_back", "close", 1 }, { "kick_front", "close", 1 }, { "snare_top", "close", 1 },
                                                      { "snare_bottom", "close", 1 }, { "hihat", "close", 1 }, { "tom1", "close", 1 },
                                                      { "tom2", "close", 1 }, { "tom3", "close", 1 }, { "overheads", "overheads", 2 },
                                                      { "room", "room", 2 } },
                                            { { "kick", "kick" }, { "snare", "snare" }, { "hihat", "hihat" }, { "tom1", "tom" },
                                              { "floor1", "floor_tom" }, { "floor2", "floor_tom" }, { "ride", "ride" } }));

        // Shaped like Naked Drums: two snare tops, a kick sub, five toms, no room of that id.
        const auto naked = parseKit (kitJson ("naked", { { "kick_in", "close", 1 }, { "kick_sub", "close", 1 }, { "snare_top1", "close", 1 },
                                                          { "snare_top2", "close", 1 }, { "snare_bottom", "close", 1 }, { "tom1", "close", 1 },
                                                          { "tom2", "close", 1 }, { "tom3", "close", 1 }, { "tom4", "close", 1 },
                                                          { "tom5", "close", 1 }, { "overheads", "overheads", 2 },
                                                          { "close_room", "room", 1 }, { "far_rooms", "room", 2 } },
                                                { { "kick", "kick" }, { "snare", "snare" }, { "tom1", "tom" }, { "tom2", "tom" },
                                                  { "tom3", "tom" }, { "floor1", "floor_tom" }, { "floor2", "floor_tom" } }));

        // One close mic per piece, named after it, like the Basalt kits; no overheads.
        const auto basalt = parseKit (kitJson ("basalt", { { "kick", "close", 1 }, { "snare", "close", 1 }, { "tom", "close", 1 } },
                                               { { "kick", "kick" }, { "snare", "snare" }, { "tom", "tom" } }));

        beginTest ("A piece's own mics are found by name, and tom mics pair up with toms in order");
        {
            auto ids = [] (const KitManifest& k, std::vector<int> mics)
            {
                juce::StringArray result;

                for (const auto m : mics)
                    result.add (k.mics[(size_t) m].id);

                return result.joinIntoString (",");
            };

            expectEquals (ids (drs, swaps::ownMics (drs, drs.findPiece ("snare"))), juce::String ("snare_top,snare_bottom"));
            expectEquals (ids (drs, swaps::ownMics (drs, drs.findPiece ("kick"))), juce::String ("kick_back,kick_front"));
            expectEquals (ids (drs, swaps::ownMics (drs, drs.findPiece ("tom1"))), juce::String ("tom1"));
            expectEquals (ids (drs, swaps::ownMics (drs, drs.findPiece ("floor1"))), juce::String ("tom2"));
            expectEquals (ids (drs, swaps::ownMics (drs, drs.findPiece ("floor2"))), juce::String ("tom3"));
            expectEquals (ids (naked, swaps::ownMics (naked, naked.findPiece ("floor2"))), juce::String ("tom5"));
            expectEquals (ids (basalt, swaps::ownMics (basalt, basalt.findPiece ("snare"))), juce::String ("snare"));
            expect (swaps::ownMics (drs, drs.findPiece ("ride")).empty());
        }

        beginTest ("Close mics map by placement, overheads and room by role");
        {
            const auto map = swaps::mapMics (naked, naked.findPiece ("snare"), drs, drs.findPiece ("snare"), true);
            expectEquals (mappedTo (map, naked, drs, "snare_top1"), juce::String ("snare_top"));
            expectEquals (mappedTo (map, naked, drs, "snare_bottom"), juce::String ("snare_bottom"));
            expectEquals (mappedTo (map, naked, drs, "snare_top2"), juce::String(), "a second top mic doesn't take the bottom one");
            expectEquals (mappedTo (map, naked, drs, "overheads"), juce::String ("overheads"));
            expectEquals (mappedTo (map, naked, drs, "far_rooms"), juce::String ("room"), "the stereo room goes to the stereo room");
            expectEquals (mappedTo (map, naked, drs, "close_room"), juce::String(), "one room mic, so the second is dropped");
            expectEquals (mappedTo (map, naked, drs, "kick_in"), juce::String ("kick_back"));

            // Each target mic receives at most one source mic.
            std::set<int> used;

            for (const auto t : map)
                expect (t < 0 || used.insert (t).second);
        }

        beginTest ("With ambience off, only the close mics come along");
        {
            const auto map = swaps::mapMics (naked, naked.findPiece ("snare"), drs, drs.findPiece ("snare"), false);
            expectEquals (mappedTo (map, naked, drs, "overheads"), juce::String());
            expectEquals (mappedTo (map, naked, drs, "far_rooms"), juce::String());
            expectEquals (mappedTo (map, naked, drs, "snare_top1"), juce::String ("snare_top"));
        }

        beginTest ("A tom goes to the target tom's own mic, whatever the mics are numbered");
        {
            const auto map = swaps::mapMics (naked, naked.findPiece ("tom2"), drs, drs.findPiece ("floor1"), true);
            expectEquals (mappedTo (map, naked, drs, "tom2"), juce::String ("tom2"), "DRSKit's floor tom 1 is on its tom2 mic");
        }

        beginTest ("A one-mic-per-piece kit swaps both ways");
        {
            auto map = swaps::mapMics (basalt, basalt.findPiece ("snare"), drs, drs.findPiece ("snare"), true);
            expectEquals (mappedTo (map, basalt, drs, "snare"), juce::String ("snare_top"));

            map = swaps::mapMics (drs, drs.findPiece ("snare"), basalt, basalt.findPiece ("snare"), true);
            expectEquals (mappedTo (map, drs, basalt, "snare_top"), juce::String ("snare"));
            expectEquals (mappedTo (map, drs, basalt, "snare_bottom"), juce::String(), "the kit has one snare mic");
            expectEquals (mappedTo (map, drs, basalt, "overheads"), juce::String(), "the kit has no overheads");
        }

        beginTest ("A piece with only its own mic is heard in a slot with none, whatever other mics match");
        {
            // Like the Basalt kits: a mic per piece, and the foot stomp is
            // only on its own. The cowbell mic's name matches one in the
            // target, but there's no stomp on it to carry.
            auto source = parseKit (kitJson ("stomps", { { "cowbell", "close", 1 }, { "stomp", "close", 1 } },
                                             { { "cowbell", "other" }, { "stomp", "other" } }));
            const auto stomp = source.findPiece ("stomp");
            const auto stompMic = [&] { for (size_t m = 0; m < source.mics.size(); ++m) if (source.mics[m].id == "stomp") return (int) m; return -1; }();

            for (auto& a : source.pieces[(size_t) stomp].articulations)
                for (auto& zone : a.zones)
                    for (auto& hit : zone.roundRobins)
                        hit.sources.erase (std::remove_if (hit.sources.begin(), hit.sources.end(),
                                                           [&] (const MicSource& s) { return s.mic != stompMic; }), hit.sources.end());

            auto target = parseKit (kitJson ("host", { { "kick", "close", 1 }, { "snare", "close", 1 }, { "cowbell", "close", 1 } },
                                             { { "kick", "kick" }, { "snare", "snare" }, { "cowbell", "other" }, { "shaker", "other" } }));
            target.mics[0].pan = 0.4f;     // the snare is the central one
            target.mics[1].pan = 0.0f;
            target.mics[2].pan = -0.3f;

            const auto map = swaps::mapMics (source, stomp, target, target.findPiece ("shaker"), true);
            expectEquals (map[(size_t) stompMic], 1);
            expectEquals (map[(size_t) (1 - stompMic)], -1);
        }

        beginTest ("Which roles can stand in for which");
        {
            expect (swaps::canReplace (PieceRole::tom, PieceRole::floorTom));
            expect (swaps::canReplace (PieceRole::snare, PieceRole::snare));
            expect (! swaps::canReplace (PieceRole::crash, PieceRole::ride));
            expect (! swaps::canReplace (PieceRole::kick, PieceRole::snare));
        }

        beginTest ("Swaps survive a trip through a ValueTree");
        {
            PieceSwaps list;
            swaps::set (list, { "snare", "muldjordkit", "snare", true });
            swaps::set (list, { "kick", "crocellkit-full", "kick_left", false });
            swaps::set (list, { "snare", "naked-drums", "snare", true });   // replaces the first
            expectEquals ((int) list.size(), 2);
            expect (swaps::fromValueTree (swaps::toValueTree (list)) == list);

            swaps::set (list, { "kick", {}, {}, true });   // back to the kit's own
            expectEquals ((int) list.size(), 1);
        }
    }
};

//==============================================================================
class SwapLoadTests final : public juce::UnitTest
{
public:
    SwapLoadTests() : juce::UnitTest ("Piece swap loading", "Lithium") {}

    void runTest() override
    {
        const auto kits = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("lithium-swap-test-kits");
        kits.deleteRecursively();
        kits.createDirectory();

        // The host is the test kit; the source is a copy with other mic names
        // (and, as in a real kit, its snare bottom mic in reverse polarity).
        const auto host = copyTestKit (kits, "swap-host", {});
        juce::StringPairArray renames;
        renames.set ("snareTop", "snare_top");
        renames.set ("snareBottom", "snare_bottom");
        const auto source = copyTestKit (kits, "swap-source", renames);

        {
            auto json = source.getChildFile ("kit.json").loadFileAsString();
            json = json.replace ("\"id\": \"snare_bottom\"", "\"id\": \"snare_bottom\", \"invertPolarity\": true");
            source.getChildFile ("kit.json").replaceWithText (json);
        }

        beginTest ("A swapped piece plays the other kit's audio through this kit's mics");
        {
            KitLoader::Options options;
            options.swaps = { { "snare", "swap-source", "snare", true } };
            KitInfo info;
            juce::String error;
            std::shared_ptr<const LoadPlan> plan;
            const auto kit = KitLoader::loadKit (host, MidiMap::lithiumStandard(), info, error, options, &plan);

            expect (kit != nullptr, error);

            if (kit != nullptr)
            {
                const auto snare = [&] { for (size_t i = 0; i < info.pieces.size(); ++i) if (info.pieces[i].id == "snare") return (int) i; return -1; }();
                expect (snare >= 0);
                expectEquals (info.pieces[(size_t) snare].swappedFrom, juce::String ("Kit swap-source"));
                expect (info.pieces[(size_t) snare].swapNotes.isEmpty(), info.pieces[(size_t) snare].swapNotes.joinIntoString ("; "));
                expectEquals ((int) plan->folders.size(), 2);
                expect (plan->folders[1] == source);

                // Its hits read files from the source folder, on the host's snare mics.
                const auto snareTop = [&] { for (size_t m = 0; m < info.mics.size(); ++m) if (info.mics[m].id == "snareTop") return (int) m; return -1; }();
                const auto snareBottom = [&] { for (size_t m = 0; m < info.mics.size(); ++m) if (info.mics[m].id == "snareBottom") return (int) m; return -1; }();
                const auto& firstHit = kit->zones[(size_t) kit->articulations[(size_t) kit->pieces[(size_t) snare].firstArticulation].firstZone].firstHit;
                expect (kit->getSample (firstHit, snareTop) != invalidSampleId);
                expect (std::any_of (plan->files.begin(), plan->files.end(), [] (const auto& f) { return f.source == 1; }));

                // The source's reversed bottom mic stays reversed on the host's (normal) one.
                expect (kit->pieces[(size_t) snare].micGain[(size_t) snareBottom] < 0.0f);
                expectWithinAbsoluteError (kit->pieces[(size_t) snare].micGain[(size_t) snareTop], 1.0f, 0.001f);
                expectWithinAbsoluteError ((float) kit->pieces[(size_t) snare].sampleRate, 44100.0f, 0.5f);
            }
        }

        beginTest ("A mono room mic swapped onto a stereo one plays in the middle (it used to crash the load)");
        {
            // A kit whose room mic is mono, a channel of the same multichannel
            // files as its other mics, as in the DrumGizmo kits.
            const auto monoRoom = copyTestKit (kits, "swap-mono-room", {});
            auto json = juce::JSON::parse (monoRoom.getChildFile ("kit.json"));

            for (auto& mic : *json["mics"].getArray())
                if (mic["id"].toString() == "room")
                    mic.getDynamicObject()->setProperty ("channels", 1);

            for (auto& piece : *json["pieces"].getArray())
                for (auto& art : *piece["articulations"].getArray())
                    if (auto* map = art["channelMap"].getDynamicObject(); map != nullptr && map->hasProperty ("room"))
                    {
                        const juce::var left = map->getProperty ("room")[0];   // a copy: the array is about to be replaced
                        map->setProperty ("room", left);
                    }

            monoRoom.getChildFile ("kit.json").replaceWithText (juce::JSON::toString (json));

            KitLoader::Options options;
            options.swaps = { { "snare", "swap-mono-room", "snare", true } };
            KitInfo info;
            juce::String error;
            std::shared_ptr<const LoadPlan> plan;
            const auto kit = KitLoader::loadKit (host, MidiMap::lithiumStandard(), info, error, options, &plan);
            expect (kit != nullptr, error);

            if (kit != nullptr)
            {
                const auto room = [&] { for (size_t m = 0; m < info.mics.size(); ++m) if (info.mics[m].id == "room") return (int) m; return -1; }();
                int checked = 0;

                for (const auto& f : plan->files)
                {
                    for (const auto& t : f.targets)
                    {
                        expect (t.fileChannels[0] >= 0 && t.fileChannels[1] >= 0 && t.fileChannels[1] < f.numChannels, f.path);

                        if (f.source == 1 && t.mic == room)
                        {
                            expectEquals (t.fileChannels[1], t.fileChannels[0], "the same channel on both sides");
                            ++checked;
                        }
                    }
                }

                expect (checked > 0, "the swapped snare reaches the room mic");
            }
        }

        beginTest ("A kit is described before it loads just as it turns out, swapped pieces too");
        {
            // The stage draws the description until the kit is here, so a difference would show as a jump.
            for (const auto& wanted : { PieceSwaps {}, PieceSwaps { { "snare", "swap-source", "snare", true } } })
            {
                KitInfo loaded;
                juce::String problem;
                KitLoader::Options plain;
                plain.swaps = wanted;
                expect (KitLoader::loadKit (host, MidiMap::lithiumStandard(), loaded, problem, plain) != nullptr, problem);

                const auto described = KitLoader::describeKit (host, wanted);
                expect (described != nullptr);

                if (described == nullptr)
                    continue;

                expect (described->id == loaded.id && described->folder == loaded.folder);
                expect (described->slotPiece == loaded.slotPiece);
                expectEquals (described->pieces.size(), loaded.pieces.size());

                for (size_t i = 0; i < std::min (described->pieces.size(), loaded.pieces.size()); ++i)
                {
                    const auto& d = described->pieces[i];
                    const auto& l = loaded.pieces[i];
                    expect (d.id == l.id && d.role == l.role && d.slot == l.slot && d.recordedIn == l.recordedIn
                                && d.swappedFrom == l.swappedFrom, l.id);
                }
            }

            expect (KitLoader::describeKit (host.getChildFile ("nothing here"), {}) == nullptr);
        }

        beginTest ("A swap from a kit that isn't installed leaves the piece as it was, and says so");
        {
            KitLoader::Options options;
            options.swaps = { { "snare", "not-installed", "snare", true } };
            KitInfo info;
            juce::String error;
            const auto kit = KitLoader::loadKit (host, MidiMap::lithiumStandard(), info, error, options);
            expect (kit != nullptr, error);

            for (const auto& p : info.pieces)
            {
                if (p.id == "snare")
                {
                    expect (p.swappedFrom.isEmpty());
                    expect (p.swapNotes.joinIntoString ("").contains ("isn't installed"));
                }
            }
        }

        beginTest ("A streaming kit streams a swapped piece from its own cache pack");
        {
            const auto cache = kits.getSiblingFile ("lithium-swap-test-cache");
            cache.deleteRecursively();

            KitLoader::Options options;
            options.swaps = { { "snare", "swap-source", "snare", true } };
            options.streaming.mode = StreamingMode::always;
            options.streaming.cacheFolder = cache;
            options.streaming.preloadFrames = 8192;
            options.streamStats = std::make_shared<StreamStats>();
            KitInfo info;
            juce::String error;
            std::shared_ptr<const LoadPlan> plan;
            auto kit = KitLoader::loadKit (host, MidiMap::lithiumStandard(), info, error, options, &plan);

            expect (kit != nullptr, error);

            if (kit != nullptr)
            {
                expect (kit->samples->isStreaming());
                expectEquals ((int) plan->stream->dataFiles.size(), 2);
                expect (plan->stream->dataFiles[0] != plan->stream->dataFiles[1]);
                expect (plan->stream->dataFiles[1].getParentDirectory() == streamcache::Pack::folderFor (cache, source));
            }

            kit = nullptr;   // closes the cache files before they're deleted

            // The source kit has modeled strokes, but this piece doesn't use any:
            // their folder is never cached, and the kit loads without its file.
            const auto strokes = modeledStrokesFile (source);
            strokes.getParentDirectory().createDirectory();
            strokes.replaceWithText (R"({ "formatVersion": 1, "kit": "swap-source", "pieces": [] })");
            kit = KitLoader::loadKit (host, MidiMap::lithiumStandard(), info, error, options, &plan);
            expect (kit != nullptr, error);

            if (kit != nullptr)
            {
                expectEquals ((int) plan->stream->dataFiles.size(), 3);
                expect (! plan->stream->dataFiles[2].exists());
            }

            kit = nullptr;
            cache.deleteRecursively();
        }

        kits.deleteRecursively();
    }
};

//==============================================================================
class UserPresetTests final : public juce::UnitTest
{
public:
    UserPresetTests() : juce::UnitTest ("Presets and swaps in the processor", "Lithium") {}

    static constexpr double sampleRate = 44100.0;

    bool waitForKit (LithiumDrumsProcessor& p)
    {
        juce::AudioBuffer<float> buffer (p.getTotalNumOutputChannels(), 512);

        for (int i = 0; i < 300; ++i)
        {
            p.applyPendingKitLoad();
            p.prepareToPlay (sampleRate, 512);
            juce::MidiBuffer midi;
            p.processBlock (buffer, midi);

            if (! p.isKitLoading() && p.getKitInfo() != nullptr && ! p.isPresetLoading())
                return true;

            juce::Thread::sleep (20);
        }

        return false;
    }

    static void setParam (LithiumDrumsProcessor& p, const juce::String& id, float value)
    {
        auto* param = p.getParameters().getParameter (id);
        param->setValueNotifyingHost (param->convertTo0to1 (value));
    }

    static float getParam (LithiumDrumsProcessor& p, const juce::String& id)
    {
        auto* param = p.getParameters().getParameter (id);
        return param->convertFrom0to1 (param->getValue());
    }

    /** The button with this name in a component, or null. */
    static juce::Button* findNamed (juce::Component& c, const juce::String& name)
    {
        if (auto* b = dynamic_cast<juce::Button*> (&c); b != nullptr && b->getName() == name)
            return b;

        for (auto* child : c.getChildren())
            if (auto* found = findNamed (*child, name))
                return found;

        return nullptr;
    }

    static int pieceIndex (const KitInfo& info, const juce::String& id)
    {
        for (size_t i = 0; i < info.pieces.size(); ++i)
            if (info.pieces[i].id == id)
                return (int) i;

        return -1;
    }

    // The first component of type T inside c, however deep.
    template <typename T>
    static T* findChild (juce::Component& c)
    {
        if (auto* found = dynamic_cast<T*> (&c))
            return found;

        for (auto* child : c.getChildren())
            if (auto* found = findChild<T> (*child))
                return found;

        return nullptr;
    }

    // A function of its own, with no templated lambda: inside runTest(), this
    // test crashed MSVC 14.52 with an internal compiler error (C1001).
    void testBackButtonAndEscape()
    {
        beginTest ("The back button and Escape leave the Library and Pieces");

        LithiumDrumsProcessor own;
        own.kitSlotsView = false;
        const std::unique_ptr<juce::AudioProcessorEditor> editor (own.createEditor());
        const juce::KeyPress escape (juce::KeyPress::escapeKey);

        auto* header = findChild<HeaderBar> (*editor);
        auto* libraryPage = findChild<LibraryPage> (*editor);
        auto* kitPage = findChild<KitPage> (*editor);
        auto* mixerPage = findChild<MixerPage> (*editor);
        expect (header != nullptr && libraryPage != nullptr && kitPage != nullptr && mixerPage != nullptr);

        auto button = [] (juce::Component& page, const juce::String& wanted) -> juce::Button*
        {
            for (auto* child : page.getChildren())
                if (auto* b = dynamic_cast<juce::Button*> (child); b != nullptr && b->getName() == wanted)
                    return b;

            return nullptr;
        };

        auto* libraryBack = button (*libraryPage, "Back");
        auto* slotsBack = button (*kitPage, "Back");
        auto* slots = button (*kitPage, "Pieces");
        expect (libraryBack != nullptr && slotsBack != nullptr && slots != nullptr);

        // From the Library, to whichever page it was opened from.
        header->setTab (Tab::mixer);
        expect (! editor->keyPressed (escape), "nothing to go back from: Escape is the host's");
        expect (mixerPage->isVisible());

        header->setTab (Tab::library);
        expect (libraryPage->isVisible());
        expectEquals (libraryBack->getButtonText(), juce::String ("Back to Mixer"));
        libraryBack->onClick();
        expect (mixerPage->isVisible() && ! libraryPage->isVisible());

        header->setTab (Tab::kit);
        header->setTab (Tab::library);
        expectEquals (libraryBack->getButtonText(), juce::String ("Back to Kit"));
        expect (editor->keyPressed (escape));
        expect (kitPage->isVisible() && ! libraryPage->isVisible());

        // From Pieces, to the stage.
        expect (! slotsBack->isVisible(), "the stage has nothing to go back from");

        for (const auto byKey : { false, true })
        {
            slots->onClick();
            expect (own.kitSlotsView && slotsBack->isVisible() && ! slots->isVisible());
            expectEquals (slotsBack->getButtonText(), juce::String ("Back to Kit"));

            if (byKey)
                expect (editor->keyPressed (escape));
            else
                slotsBack->onClick();

            expect (! own.kitSlotsView && ! slotsBack->isVisible());
            expect (slots->isVisible(), "the way back in");
        }

        // The Library opened from Pieces goes back to Pieces.
        slots->onClick();
        header->setTab (Tab::library);
        expectEquals (libraryBack->getButtonText(), juce::String ("Back to Pieces"));
        expect (editor->keyPressed (escape));
        expect (kitPage->isVisible() && own.kitSlotsView);

        // From another tab, Kit keeps its view; a click on the open Kit tab is the stage.
        auto* kitTab = button (*header, "Kit");
        auto* mixerTab = button (*header, "Mixer");
        expect (kitTab != nullptr && mixerTab != nullptr);
        mixerTab->setToggleState (true, juce::sendNotificationSync);
        expect (mixerPage->isVisible());
        kitTab->setToggleState (true, juce::sendNotificationSync);
        expect (kitPage->isVisible() && own.kitSlotsView, "Pieces is still open");
        kitTab->onClick();
        expect (kitPage->isVisible() && ! own.kitSlotsView);
        kitTab->onClick();
        expect (kitPage->isVisible() && ! own.kitSlotsView, "the stage stays");

        // From the Library to another tab than the one before it: only that one is lit.
        header->setTab (Tab::library);
        mixerTab->setToggleState (true, juce::sendNotificationSync);
        expect (mixerPage->isVisible() && ! libraryPage->isVisible() && ! kitPage->isVisible());
        expect (mixerTab->getToggleState() && ! kitTab->getToggleState(), "one tab is lit");
        header->setTab (Tab::kit);

        // Closing and opening the window keeps the view too.
        slots->onClick();
        std::unique_ptr<juce::AudioProcessorEditor> another;
        another.reset (own.createEditor());
        expect (own.kitSlotsView);
        another.reset();

        // A panel on top closes first.
        expect (header->openMenuItem ("Settings"));
        expect (! editor->keyPressed (escape));
        expect (own.kitSlotsView);
    }

    void runTest() override
    {
        // A kits folder of its own: the test kit and a copy to swap pieces from.
        const auto root = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("lithium-preset-test");
        root.deleteRecursively();
        const auto kits = root.getChildFile ("Kits");
        kits.createDirectory();
        const auto host = copyTestKit (kits, "preset-host", {});
        const auto other = copyTestKit (kits, "preset-other", {});

        const auto oldKits = juce::SystemStats::getEnvironmentVariable ("LITHIUM_KITS_FOLDER", {});
        const auto oldPresets = juce::SystemStats::getEnvironmentVariable ("LITHIUM_PRESETS_FOLDER", {});
        test::setEnvironment ("LITHIUM_KITS_FOLDER", kits.getFullPathName());
        test::setEnvironment ("LITHIUM_PRESETS_FOLDER", root.getChildFile ("Presets").getFullPathName());

        {
            beginTest ("The test kit loads from a kits folder of its own");
            LithiumDrumsProcessor processor;
            processor.loadKit (host, true);
            expect (waitForKit (processor));

            beginTest ("Swapping a piece reloads the kit with it, keeping the settings");
            {
                const auto snare = pieceIndex (*processor.getKitInfo(), "snare");
                setParam (processor, params::pieceParamId (snare, "tune"), 3.0f);
                processor.setPieceSwap ({ "snare", "preset-other", "snare", true });
                expect (waitForKit (processor));

                const auto info = processor.getKitInfo();
                expectEquals (info->pieces[(size_t) snare].swappedFrom, juce::String ("Kit preset-other"));
                expectWithinAbsoluteError (getParam (processor, params::pieceParamId (snare, "tune")), 3.0f, 0.01f);
            }

            beginTest ("The model picker draws a swapped piece");
            {
                // Painting the list looks up the current swap for every row;
                // it once kept a pointer into a copy of the swaps that had
                // already gone (a crash in the standalone).
                ModelPicker picker (processor, processor.getKitInfo()->pieces[(size_t) pieceIndex (*processor.getKitInfo(), "snare")].slot);
                const auto image = picker.createComponentSnapshot (picker.getLocalBounds());
                expect (image.isValid());
            }

            beginTest ("The piece browser lists a slot's pieces, and OK swaps in the chosen one");
            {
                const auto snare = pieceIndex (*processor.getKitInfo(), "snare");
                const auto snareSlot = processor.getKitInfo()->pieces[(size_t) snare].slot;
                PieceBrowser browser (processor);
                browser.setSize (1280, 800);
                auto closed = 0;
                browser.onClose = [&] { ++closed; };

                // The snare in the slot now was swapped in by the test before.
                browser.open (snareSlot);
                expect (findNamed (browser, "Kit preset-host Lithium Brass Snare 14x6.5") != nullptr);
                expect (findNamed (browser, "Kit preset-other Lithium Brass Snare 14x6.5") != nullptr);
                expect (findNamed (browser, "Kit preset-other Lithium Synth Kick 22x18") == nullptr);

                // Every hit of the chosen piece has a button.
                KitManifest kit;
                expect (KitManifest::parse (other, kit).wasOk());

                for (const auto& a : kit.pieces[(size_t) kit.findPiece ("snare")].articulations)
                    expect (findNamed (browser, a.name) != nullptr, a.name);

                expect (browser.createComponentSnapshot (browser.getLocalBounds()).isValid());

                // Choosing plays it, and changes nothing until OK.
                const auto before = processor.getPieceSwaps();
                findNamed (browser, "Kit preset-host Lithium Brass Snare 14x6.5")->onClick();
                expect (processor.getPieceSwaps() == before);
                browser.keyPressed (juce::KeyPress (juce::KeyPress::escapeKey));
                expect (processor.getPieceSwaps() == before);
                expectEquals (closed, 1);

                // The kit's own piece takes the swap away again.
                findNamed (browser, "OK")->onClick();
                expectEquals (closed, 2);
                expect (processor.getPieceSwaps().empty());
                expect (waitForKit (processor));
                expect (processor.getKitInfo()->pieces[(size_t) snare].swappedFrom.isEmpty());

                // And back, for the tests after this one.
                browser.open (snareSlot);
                findNamed (browser, "Kit preset-other Lithium Brass Snare 14x6.5")->onClick();
                browser.keyPressed (juce::KeyPress (juce::KeyPress::returnKey));
                expect (processor.getPieceSwaps() == before);
                expect (waitForKit (processor));
            }

            beginTest ("The piece browser's search and arrow keys find pieces, and change nothing");
            {
                const auto snare = pieceIndex (*processor.getKitInfo(), "snare");
                const auto before = processor.getPieceSwaps();
                const juce::String hostSnare ("Kit preset-host Lithium Brass Snare 14x6.5"), otherSnare ("Kit preset-other Lithium Brass Snare 14x6.5");
                PieceBrowser browser (processor);
                browser.setSize (1280, 800);
                browser.open (processor.getKitInfo()->pieces[(size_t) snare].slot);

                juce::TextEditor* search = nullptr;

                for (auto* child : browser.getChildren())
                    if (auto* editor = dynamic_cast<juce::TextEditor*> (child))
                        search = editor;

                expect (search != nullptr);
                search->setText ("BRASS preset-host", false);
                search->onTextChange();
                expect (findNamed (browser, hostSnare) != nullptr);
                expect (findNamed (browser, otherSnare) == nullptr);

                search->setText ("no such piece", false);
                search->onTextChange();
                expect (findNamed (browser, hostSnare) == nullptr);

                // With nothing listed the arrow keys have nowhere to go.
                for (const auto code : { juce::KeyPress::leftKey, juce::KeyPress::rightKey, juce::KeyPress::upKey, juce::KeyPress::downKey })
                    expect (browser.keyPressed (juce::KeyPress (code)));

                expect (browser.createComponentSnapshot (browser.getLocalBounds()).isValid());
                search->onEscapeKey();          // clears it
                expect (findNamed (browser, hostSnare) != nullptr && findNamed (browser, otherSnare) != nullptr);

                // Off every end, and still nothing is swapped.
                for (const auto code : { juce::KeyPress::rightKey, juce::KeyPress::downKey, juce::KeyPress::leftKey, juce::KeyPress::upKey })
                    for (int i = 0; i < 10; ++i)
                        expect (browser.keyPressed (juce::KeyPress (code)));

                expect (processor.getPieceSwaps() == before);
            }

            beginTest ("A piece preview plays the hit it's asked for");
            {
                KitManifest kit;
                expect (KitManifest::parse (other, kit).wasOk());

                for (const auto& p : kit.pieces)
                {
                    juce::AudioBuffer<float> first, named;
                    expect (PiecePreview::render (kit, p.id, 90, 0, kit.sampleRate, first).wasOk(), p.id);

                    for (const auto& a : p.articulations)
                        expect (PiecePreview::render (kit, p.id, 90, 0, kit.sampleRate, named, a.id).wasOk(), p.id + " " + a.id);

                    expect (PiecePreview::render (kit, p.id, 90, 0, kit.sampleRate, named, p.articulations.front().id).wasOk());
                    expectEquals (named.getNumSamples(), first.getNumSamples());
                    expect (PiecePreview::render (kit, p.id, 90, 0, kit.sampleRate, named, "nothing").failed());
                }
            }

            beginTest ("Every room in kit-finishes.json has its picture");
            {
                const auto studio = kitart::roomPicture ("no such kit");
                expect (studio.isValid());

                for (const auto* id : { "big-rusty", "virtuosity", "virtuosity-snares-off", "muldjordkit", "salamander" })
                {
                    const auto room = kitart::roomPicture (id);
                    expect (room.isValid() && room != studio, id);
                    expect (room.getBounds() == studio.getBounds(), id);
                }
            }

            beginTest ("Real makes, models and sizes are shown where they're known");
            {
                expectEquals (gear::modelOf ("sm-drums", "kick"), juce::String ("Ludwig 22x14, 1968"));
                expectEquals (gear::modelOf ("basalt-amber-rods", "snare"), gear::modelOf ("basalt-amber", "snare"));   // the same drums
                expect (gear::modelOf ("basalt-amber-rods", "snare").isNotEmpty());
                expect (gear::modelOf ("sm-drums", "no such piece").isEmpty());
                expect (gear::modelOf ("no such kit", "kick").isEmpty());

                // By the piece that was recorded, not the slot it plays in now.
                KitPieceInfo piece;
                piece.id = "tom1";
                piece.name = "Tom 1";
                piece.recordedIn = "sm-drums";
                piece.recordedAs = "tom3";
                expectEquals (gear::modelOf (piece), juce::String ("Ludwig 13x9, 1969"));
                piece.recordedIn = "no such kit";
                expect (gear::modelOf (piece).isEmpty());
            }

            beginTest ("A piece preview is as loud as the piece plays in its own kit");
            {
                LithiumDrumsProcessor own;
                own.loadKit (other, true);
                expect (waitForKit (own));
                KitManifest kit;
                expect (KitManifest::parse (other, kit).wasOk());
                own.prepareToPlay (kit.sampleRate, 512);
                own.audition (pieceIndex (*own.getKitInfo(), "snare"), PiecePreview::velocity);
                juce::AudioBuffer<float> played (own.getTotalNumOutputChannels(), 512), preview;
                juce::MidiBuffer midi;
                auto peak = 0.0f;

                for (int i = 0; i < 40; ++i)
                {
                    own.processBlock (played, midi);
                    peak = std::max (peak, played.getMagnitude (0, 0, 512));
                }

                expect (PiecePreview::render (kit, "snare", PiecePreview::velocity, 0, kit.sampleRate, preview).wasOk());
                expectWithinAbsoluteError (juce::Decibels::gainToDecibels (preview.getMagnitude (0, 0, preview.getNumSamples()) / peak), 0.0f, 1.5f);
            }

            beginTest ("A piece preview mixes one hit at the host's rate");
            {
                KitManifest kit;
                expect (KitManifest::parse (other, kit).wasOk());
                juce::AudioBuffer<float> atKitRate, atDouble, louder;
                expect (PiecePreview::render (kit, "snare", 90, 0, kit.sampleRate, atKitRate).wasOk());
                expect (PiecePreview::render (kit, "snare", 90, 0, kit.sampleRate * 2.0, atDouble).wasOk());
                expectEquals (atKitRate.getNumChannels(), 2);
                expect (atKitRate.getMagnitude (0, atKitRate.getNumSamples()) > 0.001f);
                expectWithinAbsoluteError (atDouble.getNumSamples(), atKitRate.getNumSamples() * 2, 2);

                kit.pieces[(size_t) kit.findPiece ("snare")].volumeDb += 6.0f;
                expect (PiecePreview::render (kit, "snare", 90, 0, kit.sampleRate, louder).wasOk());
                expectWithinAbsoluteError (louder.getMagnitude (0, louder.getNumSamples()) / atKitRate.getMagnitude (0, atKitRate.getNumSamples()), 1.995f, 0.01f);
                expect (PiecePreview::render (kit, "nothing", 90, 0, kit.sampleRate, louder).failed());
            }

            beginTest ("Playing a piece preview: heard without the kit, and no allocations on the audio thread");
            {
                PiecePreview preview;
                preview.prepare (48000.0);
                std::array<float, 480> left {}, right {};
                float loudest = 0.0f;
                int allocations = 0;

                for (int round = 0; round < 3; ++round)
                {
                    preview.play (other, round == 1 ? "kick" : "snare");
                    auto heardNow = 0.0f;

                    for (int block = 0; block < 400 && (heardNow < 0.001f || block % 20 != 0); ++block)
                    {
                        left.fill (0.0f);
                        right.fill (0.0f);
                        {
                            const test::ScopedAllocationCounter counter;
                            preview.process (left.data(), right.data(), 480, 1.0f);
                            allocations += counter.count();
                        }

                        for (auto s : left)
                            heardNow = std::max (heardNow, std::abs (s));

                        juce::Thread::sleep (2);
                    }

                    expect (heardNow > 0.001f);
                    loudest = std::max (loudest, heardNow);
                }

                expect (loudest < 2.0f);
                expectEquals (allocations, 0);
            }

            beginTest ("A big kit's pieces go to their slots, the rest to the extras in order");
            {
                using R = PieceRole;
                const auto slots = kitslots::assign ({ { R::kick, false }, { R::snare, false }, { R::hihat, false }, { R::tom, false },
                                                       { R::floorTom, false }, { R::crash, false }, { R::ride, false }, { R::china, false },
                                                       { R::kick, false }, { R::snare, false }, { R::crash, false }, { R::crash, false },
                                                       { R::crash, true }, { R::ride, false }, { R::china, false }, { R::other, false } });
                const std::vector<juce::String> expected { "kick", "snare", "hihat", "tom1", "floor1", "crash1", "ride", "china",
                                                           "extra1", "snare2", "crash2", "crash3", "splash", "extra2", "extra3", "extra4" };

                for (size_t i = 0; i < expected.size(); ++i)
                    expectEquals (slots[i], kitslots::find (expected[i]), expected[i]);
            }

            beginTest ("Every piece has a slot, and the kit's own are remembered");
            {
                const auto info = processor.getKitInfo();

                for (const auto& p : info->pieces)
                    expect (p.slot >= 0, p.id);

                expectEquals (info->slotOwners[(size_t) kitslots::find ("tom2")].id, juce::String ("tom2"));
                expect (info->slotOwners[(size_t) kitslots::find ("tom3")].id.isEmpty());
            }

            const auto tom3 = kitslots::find ("tom3");

            beginTest ("Filling an empty slot adds the piece in the Kit tab's order, at its defaults");
            {
                const auto before = (int) processor.getKitInfo()->pieces.size();
                const auto tom2 = pieceIndex (*processor.getKitInfo(), "tom2"), floor = pieceIndex (*processor.getKitInfo(), "floor");
                setParam (processor, params::pieceParamId (floor, "volume"), -5.0f);
                processor.setPieceSwap ({ kitslots::addedPieceId (tom3), "preset-other", "floor", true });
                expect (waitForKit (processor));

                const auto info = processor.getKitInfo();
                expectEquals ((int) info->pieces.size(), before + 1);
                const auto addedIndex = pieceIndex (*info, kitslots::addedPieceId (tom3));
                expectEquals (addedIndex, tom2 + 1, "Tom 3 comes after Tom 2, before the floor tom");
                const auto& added = info->pieces[(size_t) addedIndex];
                expectEquals (added.slot, tom3);
                expectEquals (added.name, juce::String ("Tom 3"));
                expect (added.role == PieceRole::tom, "a floor tom in a rack tom's slot plays as a rack tom");
                expectEquals (added.swappedFrom, juce::String ("Kit preset-other"));
                expectEquals (added.recordedAs, juce::String ("floor"));   // not the slot's id
                expectWithinAbsoluteError (getParam (processor, params::pieceParamId (addedIndex, "volume")), 0.0f, 0.01f,
                                           "the new piece starts at its defaults, not the floor tom's settings");
                expectEquals (pieceIndex (*info, "floor"), floor + 1);
                expectWithinAbsoluteError (getParam (processor, params::pieceParamId (floor + 1, "volume")), -5.0f, 0.01f,
                                           "the floor tom's settings moved with it");
                expectEquals (info->pieces[(size_t) floor + 1].legacyIndex, floor, "before 1.0 the floor tom stayed put");
                setParam (processor, params::pieceParamId (floor + 1, "volume"), 0.0f);
            }

            beginTest ("A kit's own piece can fill another of its slots");
            {
                const auto crash3 = kitslots::find ("crash3");
                const auto info = processor.getKitInfo();
                const auto crash = std::find_if (info->pieces.begin(), info->pieces.end(), [] (const auto& p) { return p.role == PieceRole::crash; });
                expect (crash != info->pieces.end());
                processor.setPieceSwap ({ kitslots::addedPieceId (crash3), info->id, crash->id });
                expect (waitForKit (processor));
                const auto added = pieceIndex (*processor.getKitInfo(), kitslots::addedPieceId (crash3));
                expect (added >= 0);
                expectEquals (processor.getKitInfo()->pieces[(size_t) std::max (0, added)].slot, crash3);
                processor.setPieceSwap ({ kitslots::addedPieceId (crash3), {}, {} });
                expect (waitForKit (processor));
            }

            beginTest ("Emptying a slot removes the piece; the others keep their settings");
            {
                const auto info = processor.getKitInfo();
                const auto china = pieceIndex (*info, "china");
                setParam (processor, params::pieceParamId (china, "volume"), -7.0f);
                processor.setPieceSwap ({ "kick", {}, {}, true, true });
                expect (waitForKit (processor));

                const auto after = processor.getKitInfo();
                expectEquals (pieceIndex (*after, "kick"), -1);
                expectEquals (after->slotOwners[(size_t) kitslots::find ("kick")].id, juce::String ("kick"), "the slot still knows its own kick");
                expectEquals (pieceIndex (*after, "china"), china - 1);
                expectWithinAbsoluteError (getParam (processor, params::pieceParamId (china - 1, "volume")), -7.0f, 0.01f);
                expectWithinAbsoluteError (getParam (processor, params::pieceParamId (pieceIndex (*after, "snare"), "tune")), 3.0f, 0.01f,
                                           "the swapped snare's tuning moved with it");

                const auto saved = swaps::toValueTree (processor.getPieceSwaps());
                expect (swaps::fromValueTree (saved) == processor.getPieceSwaps(), "emptied and filled slots save and load");

                // And back: the kit's own kick in its own place, the extra tom gone.
                processor.setPieceSwap ({ "kick", {}, {}, true });
                expect (waitForKit (processor));
                expectEquals (pieceIndex (*processor.getKitInfo(), "kick"), 0);
                processor.setPieceSwap ({ kitslots::addedPieceId (tom3), {}, {}, true });
                expect (waitForKit (processor));
                expectEquals ((int) processor.getPieceSwaps().size(), 1);
            }

            beginTest ("Saving a preset, changing things, and loading it back");
            {
                const auto file = presets::userFileFor ("Test Sound");
                expect (processor.savePreset (file).wasOk());
                expect (file.existsAsFile());
                expect (! processor.isPresetModified());

                const auto kick = pieceIndex (*processor.getKitInfo(), "kick");
                setParam (processor, params::pieceParamId (kick, "volume"), -12.0f);
                expect (processor.isPresetModified(), "changing a parameter marks the preset modified");

                processor.setPieceSwap ({ "snare", {}, {}, true });
                expect (waitForKit (processor));
                expect (processor.getPieceSwaps().empty());

                expect (processor.loadPreset (file).wasOk());
                expect (waitForKit (processor));
                expectWithinAbsoluteError (getParam (processor, params::pieceParamId (kick, "volume")), 0.0f, 0.01f);
                expectEquals ((int) processor.getPieceSwaps().size(), 1, "the swap comes back with the preset");
                expectEquals (processor.getKitInfo()->pieces[(size_t) pieceIndex (*processor.getKitInfo(), "snare")].swappedFrom,
                              juce::String ("Kit preset-other"));
                expect (! processor.isPresetModified());
            }

            beginTest ("What a save from an earlier version doesn't have goes to its default, and counts as a change");
            {
                const auto file = presets::userFileFor ("Older Sound");
                expect (processor.savePreset (file).wasOk());

                // The parameters added since, taken out of its state.
                auto makeOlder = [] (juce::XmlElement& parameters)
                {
                    for (const auto* id : { params::heatAirOn, params::heatAmount, params::airAmount })
                        parameters.removeChildElement (parameters.getChildByAttribute ("id", id), true);
                };

                auto xml = juce::XmlDocument::parse (file);
                auto* saved = xml->getChildByAttribute ("id", params::heatAirOn);

                for (auto* child : xml->getChildIterator())
                    if (child->getChildByAttribute ("id", params::heatAirOn) != nullptr)
                        saved = child;

                expect (saved != nullptr);
                makeOlder (*saved);
                expect (xml->writeTo (file));

                setParam (processor, params::heatAirOn, 1.0f);
                setParam (processor, params::airAmount, 77.0f);
                expect (processor.loadPreset (file).wasOk());
                expect (waitForKit (processor));
                expectEquals (getParam (processor, params::heatAirOn), 0.0f, "not left on from the sound before");
                expect (! juce::approximatelyEqual (getParam (processor, params::airAmount), 77.0f));
                expect (! processor.isPresetModified());

                for (const auto on : { 1.0f, 0.0f })
                {
                    setParam (processor, params::heatAirOn, on);
                    expect (processor.isPresetModified() == (on > 0.5f), "switching it on is a change, and off again isn't");
                }

                // A project from then, restored over another sound.
                juce::MemoryBlock state;
                processor.getStateInformation (state);
                auto project = juce::AudioProcessor::getXmlFromBinary (state.getData(), (int) state.getSize());
                expect (project != nullptr);

                if (project != nullptr)
                {
                    makeOlder (*project);
                    juce::AudioProcessor::copyXmlToBinary (*project, state);
                    setParam (processor, params::heatAirOn, 1.0f);
                    processor.setStateInformation (state.getData(), (int) state.getSize());
                    expect (waitForKit (processor));
                    expectEquals (getParam (processor, params::heatAirOn), 0.0f, "nor by a project");
                    expect (! processor.isPresetModified());
                }

                file.deleteFile();
                expect (processor.loadPreset (presets::userFileFor ("Test Sound")).wasOk());
                expect (waitForKit (processor));
            }

            beginTest ("Tags are saved in the preset, and survive saving over it");
            {
                const auto file = presets::userFileFor ("Test Sound");
                expect (presets::writeTags (file, presets::parseTags (" Dry, punchy ,,dry")).wasOk());
                expectEquals (presets::readDetails (file).tags.joinIntoString ("|"), juce::String ("Dry|punchy"), "trimmed, without repeats");

                expect (processor.savePreset (file).wasOk());
                expectEquals (presets::readDetails (file).tags.size(), 2);

                const auto copy = presets::userFileFor ("Test Copy");
                expect (processor.savePreset (copy).wasOk());
                expectEquals (presets::readDetails (copy).tags.size(), 2, "a preset saved from another starts with its tags");

                presets::Contents contents;
                expect (presets::writeTags (copy, {}).wasOk());
                expect (presets::read (copy, contents).wasOk() && contents.tags.isEmpty() && contents.parameters.isValid());
                copy.deleteFile();
                processor.setPresetFile (file);
            }

            beginTest ("Favorites and collections");
            {
                const auto key = presets::keyFor (presets::userFileFor ("Test Sound"));
                expectEquals (key, juce::String ("user/Test Sound"));

                expect (presets::editCollections ([&] (auto& c)
                {
                    c.setFavorite (key, true);
                    expect (c.add ("Zebra") && c.add ("album"));
                    expect (! c.add ("ALBUM") && ! c.add ("  "), "taken and empty names are refused");
                    c.setMember ("Album", key, true);
                    c.setPinned ("Zebra", true);
                }).wasOk());

                auto c = presets::loadCollections();
                expect (c.isFavorite (key));
                expectEquals ((int) c.list.size(), 2);
                expectEquals (c.list[0].name, juce::String ("Zebra"), "pinned ones come first");
                expect (c.list[1].keys.contains (key));
                expect (! c.rename ("album", "zebra") && c.rename ("album", "Album"));

                c.replaceKey (key, "user/Renamed");
                expect (c.isFavorite ("user/Renamed") && c.list[1].keys.contains ("user/Renamed") && ! c.isFavorite (key));
                c.replaceKey ("user/Renamed", {});
                expect (c.favorites.isEmpty() && c.list[1].keys.isEmpty());

                // A damaged file is set aside, not lost.
                const auto file = Settings::getPresetsFolder().getChildFile ("Collections.json");
                file.replaceWithText ("{ not json");
                expect (presets::loadCollections().list.empty());
                expect (presets::editCollections ([] (auto& all) { all.add ("New"); }).wasOk());
                expectEquals (file.getSiblingFile ("Collections.json.damaged").loadFileAsString(), juce::String ("{ not json"));
                expectEquals ((int) presets::loadCollections().list.size(), 1);
            }

            beginTest ("Arrow keys load presets in the preset menu and the Library, with its tags, and the header's random button loads one");
            {
                const auto original = presets::userFileFor ("Test Sound");
                const auto a = presets::userFileFor ("Audition A"), b = presets::userFileFor ("Audition B");
                expect (processor.savePreset (a).wasOk() && processor.savePreset (b).wasOk());
                expect (presets::writeTags (a, { "Dry" }).wasOk() && presets::writeTags (b, { "Dry" }).wasOk() && presets::writeTags (original, {}).wasOk());
                processor.setPresetFile (a);

                // Nothing dispatches messages here, so the timers are run by hand.
                const auto wait = [] (int ms) { juce::Thread::sleep (ms); juce::Timer::callPendingTimersSynchronously(); };

                // A busy computer can run them late, so what should happen is waited for, not timed.
                const auto waitUntil = [&] (auto&& happened)
                {
                    for (int i = 0; i < 50 && ! happened(); ++i)
                        wait (100);
                };
                const juce::KeyPress up (juce::KeyPress::upKey), down (juce::KeyPress::downKey);

                {
                    std::vector<juce::File> loaded;
                    PresetPanel::Callbacks callbacks;
                    callbacks.loadPreset = [&] (const juce::File& f) { loaded.push_back (f); expect (processor.loadPreset (f).wasOk()); };
                    PresetPanel panel (processor, callbacks);
                    juce::Component& keys = panel;

                    expect (keys.keyPressed (down));
                    expect (loaded.empty(), "it waits, so holding the key doesn't load every preset passed");
                    waitUntil ([&] { return loaded.size() == 1; });
                    expect (loaded == std::vector<juce::File> { b }, "it opens on the loaded kit, with its presets listed");
                    keys.keyPressed (up);
                    waitUntil ([&] { return loaded.size() == 2; });
                    expect (loaded == std::vector<juce::File> { b, a });
                }

                {
                    LibraryPage page (processor);
                    juce::Component& keys = page;
                    page.refresh();
                    page.showScope ("yours");

                    for (auto* child : page.getChildren())
                        if (auto* chips = dynamic_cast<TagChips*> (child))
                            chips->onToggle ("Dry");

                    keys.keyPressed (down);
                    waitUntil ([&] { return processor.getPresetFile() == b; });
                    expect (processor.getPresetFile() == b);

                    // Past the end of the presets with the tag, it stays there.
                    keys.keyPressed (down);
                    wait (400);
                    expect (processor.getPresetFile() == b);
                }

                {
                    HeaderBar header (processor);
                    header.onPrompt = [this] (const PromptPanel::Request& r) { expect (false, r.title + ": " + r.message); };
                    int numRandom = 0;

                    for (auto* child : header.getChildren())
                        if (auto* random = dynamic_cast<RandomButton*> (child))
                        {
                            ++numRandom;

                            for (int i = 0; i < 10; ++i)
                            {
                                const auto before = processor.getPresetFile();
                                random->onClick();
                                expect (processor.getPresetFile().existsAsFile() && processor.getPresetFile() != before,
                                        "it always picks another preset that can load");
                            }
                        }

                    expectEquals (numRandom, 1);
                }

                a.deleteFile();
                b.deleteFile();
                expect (waitForKit (processor));
                expect (processor.loadPreset (original).wasOk());
                expect (waitForKit (processor));
            }

            testBackButtonAndEscape();

            beginTest ("A preset's \"?\" says what it sounds like, on a button of its own");
            {
                LibraryIndex::Preset p;
                p.entry.name = "Low Test";
                p.entry.group = "Djent";
                p.entry.factory = true;
                p.details.description = "A deep kick.";
                p.details.tags = { "Dark", "Big" };
                p.kitName = "Some Kit";

                std::vector<RowList::Row> rows { RowList::Row::preset (p, true, true, false), RowList::Row::note ("Nothing else") };
                expectEquals (rows[0].text, juce::String ("Low Test *"));
                expectEquals (rows[0].aboutHeading, juce::String ("Low Test"));
                expect (rows[0].about == juce::StringArray { "A deep kick.", "Style: Djent\nSound: Dark, Big\nKit: Some Kit (not installed)" });
                expect (rows[0].tooltip.isEmpty());

                // One with nothing written about it still says which kit it plays.
                p.entry.factory = false;
                p.available = true;
                p.details = {};
                expect (RowList::Row::preset (p, false, false, false).about == juce::StringArray { "Kit: Some Kit" });

                RowList list (rows, [] (const RowList::Row&) {});
                list.setSize (300, 200);
                list.setVisible (true);
                list.refresh();

                std::vector<HelpButton*> marks;
                const std::function<void (juce::Component&)> find = [&] (juce::Component& c)
                {
                    if (auto* mark = dynamic_cast<HelpButton*> (&c))
                        marks.push_back (mark);

                    for (auto* child : c.getChildren())
                        find (*child);
                };
                find (list);
                expectEquals ((int) marks.size(), 1, "only the preset has one");

                if (! marks.empty())
                {
                    const auto area = list.getLocalArea (marks[0], marks[0]->getLocalBounds());
                    expect (list.getComponentAt (area.getCentre()) == marks[0], "a click on it is its own, not the row's");
                    expect (list.getComponentAt (area.getCentre().translated (24, 0)) != marks[0], "the star beside it stays the row's");
                }
            }

            beginTest ("A preset for another kit loads that kit, then its settings");
            {
                processor.loadKit (other, true);
                expect (waitForKit (processor));
                expect (processor.getPresetFile() == juce::File(), "choosing a kit lets go of the preset");

                expect (processor.loadPreset (presets::userFileFor ("Test Sound")).wasOk());
                expect (waitForKit (processor));
                expect (processor.getKitInfo()->folder == host);
                expect (! processor.isPresetModified());
            }

            beginTest ("A preset whose kit isn't installed says so");
            {
                presets::Contents contents;
                expect (presets::read (presets::userFileFor ("Test Sound"), contents).wasOk());
                contents.kitId = "nowhere";
                contents.kitPath = "/nowhere/kit";
                contents.kitName = "Nowhere Kit";
                const auto file = presets::userFileFor ("Missing Kit");
                expect (presets::write (file, contents).wasOk());
                const auto r = processor.loadPreset (file);
                expect (r.failed() && r.getErrorMessage().contains ("Nowhere Kit"));
            }

            beginTest ("Swaps are saved with the project");
            {
                juce::MemoryBlock state;
                processor.getStateInformation (state);

                LithiumDrumsProcessor restored;
                restored.setStateInformation (state.getData(), (int) state.getSize());
                expect (waitForKit (restored));
                expect (restored.getPieceSwaps() == processor.getPieceSwaps());
                expectEquals (restored.getKitInfo()->pieces[(size_t) pieceIndex (*restored.getKitInfo(), "snare")].swappedFrom,
                              juce::String ("Kit preset-other"));
            }

            beginTest ("Playing a swapped kit doesn't allocate");
            {
                juce::AudioBuffer<float> buffer (processor.getTotalNumOutputChannels(), 256);
                juce::MidiBuffer midi;
                midi.addEvent (juce::MidiMessage::noteOn (10, 38, (juce::uint8) 110), 0);
                processor.processBlock (buffer, midi);   // warm up

                const test::ScopedAllocationCounter counter;
                midi.clear();
                midi.addEvent (juce::MidiMessage::noteOn (10, 38, (juce::uint8) 110), 10);
                midi.addEvent (juce::MidiMessage::noteOn (10, 36, (juce::uint8) 90), 100);

                for (int i = 0; i < 20; ++i)
                    processor.processBlock (buffer, midi);

                expectEquals (counter.count(), 0);
            }
        }

        {
            beginTest ("Factory presets are grouped by their subfolder");
            const auto oldFactory = juce::SystemStats::getEnvironmentVariable ("LITHIUM_FACTORY_PRESETS_FOLDER", {});
            const auto factoryRoot = root.getChildFile ("Factory");
            test::setEnvironment ("LITHIUM_FACTORY_PRESETS_FOLDER", factoryRoot.getFullPathName());

            const auto touch = [] (const juce::File& f) { f.getParentDirectory().createDirectory(); f.replaceWithText ("x"); };
            touch (factoryRoot.getChildFile ("Rock").getChildFile ("Beta.lithiumpreset"));
            touch (factoryRoot.getChildFile ("Rock").getChildFile ("Alpha.lithiumpreset"));
            touch (factoryRoot.getChildFile ("Jazz").getChildFile ("Gamma.lithiumpreset"));
            touch (factoryRoot.getChildFile ("Loose.lithiumpreset"));

            std::vector<presets::Entry> factory;

            for (const auto& e : presets::scan())
                if (e.factory)
                    factory.push_back (e);

            expectEquals ((int) factory.size(), 4);

            if (factory.size() == 4)
            {
                // Ungrouped first, then each group by name, presets by name within it.
                expectEquals (factory[0].name, juce::String ("Loose"));
                expectEquals (factory[0].group, juce::String());
                expectEquals (factory[1].name, juce::String ("Gamma"));
                expectEquals (factory[1].group, juce::String ("Jazz"));
                expectEquals (factory[2].name, juce::String ("Alpha"));
                expectEquals (factory[2].group, juce::String ("Rock"));
                expectEquals (factory[3].name, juce::String ("Beta"));
                expectEquals (factory[3].group, juce::String ("Rock"));
                expect (presets::isFactory (factory[2].file), "a preset in a group folder is still a factory one");
            }

            test::setEnvironment ("LITHIUM_FACTORY_PRESETS_FOLDER", oldFactory);
        }

        test::setEnvironment ("LITHIUM_KITS_FOLDER", oldKits);
        test::setEnvironment ("LITHIUM_PRESETS_FOLDER", oldPresets);
        root.deleteRecursively();
    }
};

/** The pictures on the Kit tab's cards. */
class SlotPictureTests final : public juce::UnitTest
{
public:
    SlotPictureTests() : juce::UnitTest ("Slot pictures", "Lithium") {}

    void runTest() override
    {
        struct Case
        {
            const char* id;
            const char* name;
            PieceRole role;
            const char* picture;
        };

        // The pieces as the installed kits name them. Cobblestone plays hand
        // percussion from drum slots, so a role alone would show a kick for a cajon.
        const Case cases[] {
            { "cajon", "Cajon", PieceRole::kick, "slot-cajon.webp" },
            { "cajon_slap", "Cajon Slap", PieceRole::snare, "slot-cajon.webp" },
            { "conga_small", "Small Conga", PieceRole::tom, "slot-conga-small.webp" },
            { "conga_large", "Large Conga", PieceRole::floorTom, "slot-conga-large.webp" },
            { "tambourine", "Tambourine", PieceRole::hihat, "slot-tambourine.webp" },
            { "tambourine", "Tambourine", PieceRole::other, "slot-tambourine.webp" },
            { "bell_tree", "Bell Tree", PieceRole::other, "slot-belltree.webp" },
            { "bellchime", "Bell Chime", PieceRole::other, "slot-chimes.webp" },
            { "bucket", "Bucket", PieceRole::other, "slot-bucket.webp" },
            { "clap", "Hand Clap", PieceRole::other, "slot-clap.webp" },
            { "claps", "Hand Claps", PieceRole::other, "slot-clap.webp" },
            { "claves", "Claves", PieceRole::other, "slot-claves.webp" },
            { "cowbell", "Cowbell", PieceRole::other, "slot-cowbell.webp" },
            { "gong", "Gong", PieceRole::other, "slot-gong.webp" },
            { "maraca", "Maraca", PieceRole::other, "slot-maraca.webp" },
            { "shaker", "Shaker", PieceRole::other, "slot-shaker.webp" },
            { "shakers", "Shakers", PieceRole::other, "slot-shaker.webp" },
            { "snaps", "Finger Snaps", PieceRole::other, "slot-snap.webp" },
            { "stack", "Stack", PieceRole::other, "slot-stack.webp" },
            { "stick", "Stick Click", PieceRole::other, "slot-stickclick.webp" },
            { "stomp", "Foot Stomp", PieceRole::other, "slot-stomp.webp" },
        };

        const auto pictureOf = [] (const char* pieceId, const char* pieceName, PieceRole role)
        {
            KitInfo info;
            auto& piece = info.pieces.emplace_back();
            piece.id = pieceId;
            piece.name = pieceName;
            piece.role = role;
            return SlotGrid::pictureFor (info, 0);
        };

        beginTest ("Percussion finds its picture by what it is, whatever slot it plays from");

        for (const auto& c : cases)
        {
            const auto expected = kitart::load (c.picture);
            expect (expected.isValid(), juce::String (c.picture) + " is embedded");
            expect (pictureOf (c.id, c.name, c.role) == expected, juce::String (c.name) + " shows " + c.picture);
        }

        beginTest ("Plain drums keep their own pictures, and unknown percussion has none");

        expect (pictureOf ("kick", "Kick", PieceRole::kick) == kitart::load ("slot-kick.webp"));
        expect (pictureOf ("snare", "Snare", PieceRole::snare) == kitart::load ("slot-snare.webp"));
        expect (! pictureOf ("triangle", "Triangle", PieceRole::other).isValid());
    }
};

static MicMappingTests micMappingTests;
static SwapLoadTests swapLoadTests;
static UserPresetTests userPresetTests;
static SlotPictureTests slotPictureTests;

} // namespace lithium
