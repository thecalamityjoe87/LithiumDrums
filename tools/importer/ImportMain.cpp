// LithiumImport: converts a downloaded drum library into a Lithium Drums
// content pack, or a groove library into a groove pack.
//
//   LithiumImport <folder, drumkit.xml or .sfz> [options]
//   LithiumImport --install <pack id | all> [--kits-folder <dir>] [--grooves-folder <dir>]
//   LithiumImport --list-packs
//   LithiumImport --model-strokes <kit folder>
//   LithiumImport --remove-strokes <kit folder>
//   LithiumImport --midi-folder <dir> [--map <map id>] [--name <pack name>] [--grooves-folder <dir>]
//
//   --kits-folder <dir>   where to put the pack (default: the plugin's kits folder)
//   --grooves-folder <dir> where to put a groove pack (default: the plugin's grooves folder)
//   --phrase-bars <n>     grooves: bars per phrase on the Grooves page (default 4)
//   --mapping <file>      a mapping file (default: built in for known kits, else automatic)
//   --zones <n>           DrumGizmo: velocity zones per articulation, at most (default 8)
//   --min-rr <n>          DrumGizmo: round-robins per zone, at least (default 3)
//   --overwrite           replace kits that are already there
//   --copy                copy the audio even where a hard link would do
//
// DrumGizmo kits and SFZ instruments are recognised by their files. A folder
// imports everything the mapping (or, without one, the folder) holds: DRSKit
// becomes one kit and four kit presets, the AVL Drumkits the five Basalt Kits. See
// docs/kit-format.md for what the conversion does. The Groove MIDI Dataset is
// recognised by its info.csv and becomes a groove pack (docs/grooves.md).
//
// --install downloads a pack from the built-in catalog, unpacks and imports
// it, as the plugin's Download buttons do (docs/packs.md); --list-packs shows
// the catalog and what's installed.
//
// --model-strokes makes a kit's strokes of the Extended Articulations expansion, as
// the Library page's switch does, and --remove-strokes deletes them again
// (docs/packs.md).
//
// --midi-folder makes a groove pack from any folder of MIDI files (your own,
// or a pack from elsewhere), read through a built-in MIDI map (general-midi
// by default; --map with no id lists them), as the Grooves page's Import
// button does (docs/grooves.md).

#include "Settings.h"
#include "engine/KitManifest.h"
#include "grooves/GrooveImporter.h"
#include "importer/Importer.h"
#include "importer/ModeledStrokes.h"
#include "packs/PackInstaller.h"

#include <LithiumAssets.h>

#include <iostream>

namespace
{
    int usage()
    {
        std::cerr << "usage: LithiumImport <folder, drumkit.xml or .sfz> [--kits-folder <dir>] [--mapping <file>]\n"
                     "                     [--zones <n>] [--min-rr <n>] [--overwrite] [--copy]\n"
                     "       LithiumImport <Groove MIDI Dataset folder> [--grooves-folder <dir>] [--phrase-bars <n>] [--overwrite]\n"
                     "       LithiumImport --install <pack id | all> [--kits-folder <dir>] [--grooves-folder <dir>]\n"
                     "       LithiumImport --list-packs\n"
                     "       LithiumImport --model-strokes | --remove-strokes <kit folder>\n"
                     "       LithiumImport --midi-folder <dir> [--map <map id>] [--name <pack name>] [--grooves-folder <dir>]\n"
                     "                     [--phrase-bars <n>] [--overwrite]\n";
        return 2;
    }

    // The built-in MIDI maps' ids and names, from the plugin's own map files
    // (the ones MidiMap::factoryMaps reads, less Kit default). Named one by
    // one: going through LithiumAssets' resource list would link every
    // embedded asset (renders, IRs) into this tool.
    std::vector<std::pair<juce::String, juce::String>> builtInMaps()
    {
        const std::pair<const char*, int> files[] {
            { LithiumAssets::lithiumstandard_json, LithiumAssets::lithiumstandard_jsonSize },
            { LithiumAssets::generalmidi_json, LithiumAssets::generalmidi_jsonSize },
            { LithiumAssets::rolandvdrums_json, LithiumAssets::rolandvdrums_jsonSize },
            { LithiumAssets::alesis_json, LithiumAssets::alesis_jsonSize },
            { LithiumAssets::drumitfive_json, LithiumAssets::drumitfive_jsonSize },
            { LithiumAssets::efnote_json, LithiumAssets::efnote_jsonSize },
            { LithiumAssets::hxmm019_json, LithiumAssets::hxmm019_jsonSize },
            { LithiumAssets::lemont950_json, LithiumAssets::lemont950_jsonSize },
            { LithiumAssets::milleniummps1000_json, LithiumAssets::milleniummps1000_jsonSize },
            { LithiumAssets::yamahadtx402_json, LithiumAssets::yamahadtx402_jsonSize },
        };

        std::vector<std::pair<juce::String, juce::String>> maps;

        for (const auto& [data, size] : files)
            if (const auto json = juce::JSON::parse (juce::String::fromUTF8 (data, size)); json["format"].toString() == "lithium-midi-map")
                maps.emplace_back (json["id"].toString(), json["name"].toString());

        return maps;
    }

    juce::String formatBytes (std::int64_t bytes)
    {
        const auto mb = (double) bytes / (1024.0 * 1024.0);
        return mb >= 1000.0 ? juce::String (mb / 1024.0, 2) + " GB" : juce::String (mb, 1) + " MB";
    }
}

int main (int argc, char* argv[])
{
    // Settings uses JUCE's file and message classes, which expect JUCE to be initialised.
    juce::ScopedJuceInitialiser_GUI juce;

    const auto cwd = juce::File::getCurrentWorkingDirectory();
    lithium::importer::Options options;
    options.kitsFolder = lithium::Settings().getKitsFolder();
    options.log = [] (const juce::String& s) { std::cout << s << std::endl; };

    lithium::grooves::ImportOptions grooveOptions;
    grooveOptions.groovesFolder = lithium::Settings::getGroovesFolder();
    grooveOptions.log = options.log;

    juce::String installId;
    juce::File modelFolder, unmodelFolder;
    auto listPacks = false;

    lithium::grooves::MidiFolderOptions midiOptions;
    auto listMaps = false;

    for (int i = 1; i < argc; ++i)
    {
        const juce::String arg (argv[i]);
        const auto hasValue = i + 1 < argc;

        if (arg == "--kits-folder" && hasValue)       options.kitsFolder = cwd.getChildFile (argv[++i]);
        else if (arg == "--grooves-folder" && hasValue) grooveOptions.groovesFolder = cwd.getChildFile (argv[++i]);
        else if (arg == "--phrase-bars" && hasValue)  grooveOptions.phraseBars = juce::jlimit (1, 64, juce::String (argv[++i]).getIntValue());
        else if (arg == "--mapping" && hasValue)      options.mappingFile = cwd.getChildFile (argv[++i]);
        else if (arg == "--zones" && hasValue)        options.maxZones = juce::jlimit (1, 127, juce::String (argv[++i]).getIntValue());
        else if (arg == "--min-rr" && hasValue)       options.minRoundRobins = juce::jlimit (1, 64, juce::String (argv[++i]).getIntValue());
        else if (arg == "--overwrite")                options.overwrite = true;
        else if (arg == "--install" && hasValue)      installId = argv[++i];
        else if (arg == "--model-strokes" && hasValue) modelFolder = cwd.getChildFile (argv[++i]);
        else if (arg == "--remove-strokes" && hasValue) unmodelFolder = cwd.getChildFile (argv[++i]);
        else if (arg == "--list-packs")               listPacks = true;
        else if (arg == "--midi-folder" && hasValue)  midiOptions.source = cwd.getChildFile (argv[++i]);
        else if (arg == "--name" && hasValue)         midiOptions.name = argv[++i];
        else if (arg == "--map" && hasValue)          midiOptions.noteMap = argv[++i];
        else if (arg == "--map")                      listMaps = true;
        else if (arg == "--copy")                     options.copyAudio = true;
        else if (! arg.startsWith ("--") && options.source == juce::File())
                                                      options.source = cwd.getChildFile (arg);
        else                                          return usage();
    }

    if (listPacks)
    {
        for (const auto& p : lithium::packs::catalog())
            std::cout << p.id.paddedRight (' ', 28) << p.name.paddedRight (' ', 22)
                      << lithium::packs::formatSize (p.downloadSize()).paddedLeft (' ', 8) << "  " << p.licenseName << std::endl;

        return 0;
    }

    if (modelFolder != juce::File())
    {
        const auto* recipe = lithium::importer::findStrokeRecipe (lithium::readKitId (modelFolder));

        if (recipe == nullptr)
        {
            std::cerr << "There are no strokes to model for " << modelFolder.getFullPathName() << std::endl;
            return 1;
        }

        std::cout << "Making " << recipe->summary() << " for " << recipe->kitName << std::endl;

        if (const auto r = lithium::importer::makeStrokes (modelFolder, *recipe); r.failed())
        {
            std::cerr << r.getErrorMessage() << std::endl;
            return 1;
        }

        std::cout << "  -> " << lithium::modeledStrokesFile (modelFolder).getParentDirectory().getFullPathName() << std::endl;
        return 0;
    }

    if (unmodelFolder != juce::File())
        return lithium::importer::removeStrokes (unmodelFolder) ? 0 : 1;

    if (listMaps)
    {
        for (const auto& [id, name] : builtInMaps())
            std::cout << id.paddedRight (' ', 22) << name << std::endl;

        return 0;
    }

    if (midiOptions.source != juce::File())
    {
        const auto maps = builtInMaps();

        if (std::none_of (maps.begin(), maps.end(), [&] (const auto& m) { return m.first == midiOptions.noteMap; }))
        {
            std::cerr << "No built-in MIDI map called " << midiOptions.noteMap << " (--map on its own lists them)" << std::endl;
            return 2;
        }

        midiOptions.groovesFolder = grooveOptions.groovesFolder;
        midiOptions.phraseBars = grooveOptions.phraseBars;
        midiOptions.overwrite = options.overwrite;
        midiOptions.log = options.log;
        std::cout << "Grooves folder: " << midiOptions.groovesFolder.getFullPathName() << std::endl;

        lithium::grooves::ImportedPack pack;
        const auto result = lithium::grooves::importMidiFolder (midiOptions, pack);

        for (const auto& w : pack.warnings)
            std::cout << "  warning: " << w << std::endl;

        if (result.failed())
        {
            std::cerr << "Import failed: " << result.getErrorMessage() << std::endl;
            return 1;
        }

        std::cout << "  " << pack.name << ": " << pack.numGrooves << " grooves (" << pack.numPhrases << " phrases of "
                  << midiOptions.phraseBars << " bars), " << pack.numFills << " fills\n    -> "
                  << pack.folder.getFullPathName() << std::endl;
        return 0;
    }

    if (installId.isNotEmpty())
    {
        auto failures = 0;

        for (const auto& p : lithium::packs::catalog())
        {
            if (installId != "all" && p.id != installId)
                continue;

            std::cout << "Installing " << p.name << " (" << lithium::packs::formatSize (p.downloadSize()) << ")" << std::endl;
            const auto result = lithium::packs::Installer::installNow (p, options.kitsFolder, grooveOptions.groovesFolder,
                                                                       [] (const juce::String& s) { std::cout << "  " << s << std::endl; });

            if (result.failed())
            {
                std::cerr << "  Failed: " << result.getErrorMessage() << std::endl;
                ++failures;
            }
        }

        if (installId != "all" && lithium::packs::findPack (installId) == nullptr)
        {
            std::cerr << "No pack called " << installId << " (see --list-packs)" << std::endl;
            return 2;
        }

        return failures == 0 ? 0 : 1;
    }

    if (options.source == juce::File())
        return usage();

    if (lithium::grooves::isGrooveMidiDataset (options.source))
    {
        grooveOptions.source = options.source;
        grooveOptions.overwrite = options.overwrite;
        std::cout << "Grooves folder: " << grooveOptions.groovesFolder.getFullPathName() << std::endl;

        lithium::grooves::ImportedPack pack;
        const auto result = lithium::grooves::importGrooveMidiDataset (grooveOptions, pack);

        for (const auto& w : pack.warnings)
            std::cout << "  warning: " << w << std::endl;

        if (result.failed())
        {
            std::cerr << "Import failed: " << result.getErrorMessage() << std::endl;
            return 1;
        }

        std::cout << "  " << pack.name << ": " << pack.numGrooves << " grooves (" << pack.numPhrases << " phrases of "
                  << grooveOptions.phraseBars << " bars), " << pack.numFills << " fills\n    -> "
                  << pack.folder.getFullPathName() << std::endl;
        return 0;
    }

    std::cout << "Kits folder: " << options.kitsFolder.getFullPathName() << std::endl;

    std::vector<lithium::importer::ImportedKit> kits;
    const auto result = lithium::importer::importKits (options, kits);

    for (const auto& k : kits)
    {
        std::cout << "  " << k.name << (k.isPreset ? " (preset)" : "") << ": " << k.numPieces << " pieces, "
                  << k.numMics << " mics, " << k.numHits << " hits, " << formatBytes (k.ramBytes) << " in RAM";

        if (! k.isPreset)
            std::cout << ", " << k.numFiles << " files (" << formatBytes (k.audioBytes)
                      << (k.linked ? " on disk, hard-linked where possible" : " on disk, copied") << ")";

        std::cout << "\n    -> " << k.folder.getFullPathName() << std::endl;
    }

    if (result.failed())
    {
        std::cerr << "Import failed: " << result.getErrorMessage() << std::endl;
        return 1;
    }

    return 0;
}
