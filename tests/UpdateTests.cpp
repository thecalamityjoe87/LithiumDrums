#include "UpdateChecker.h"
#include "UpdateInstaller.h"

namespace lithium
{

class UpdateTests final : public juce::UnitTest
{
public:
    UpdateTests() : juce::UnitTest ("Updates", "Lithium") {}

    void runTest() override
    {
        beginTest ("Versions compare number by number");
        expect (updates::isNewer ("1.1.3", "1.1.2"));
        expect (updates::isNewer ("1.10.0", "1.9.9"));
        expect (updates::isNewer ("2.0", "1.9.9"));
        expect (! updates::isNewer ("1.1.2", "1.1.2"));
        expect (! updates::isNewer ("1.2", "1.2.0"));
        expect (! updates::isNewer ("1.1.1", "1.1.2"));

        beginTest ("Anything but a plain version is never newer");
        for (const auto* bad : { "", "2.0.0-beta", "latest", "2..0", "99999999999.0.0" })
            expect (! updates::isNewer (bad, "1.0.0"), bad);

        beginTest ("The version comes from the release's tag");
        expectEquals (updates::parseLatestVersion (R"({ "tag_name": "v1.2.0", "name": "x" })"), juce::String ("1.2.0"));
        expectEquals (updates::parseLatestVersion (R"({ "tag_name": "1.2.0" })"), juce::String ("1.2.0"));

        beginTest ("Answers that aren't a release are ignored");
        for (const auto* bad : { "", "<html>", "[]", R"({ "message": "Not Found" })", R"({ "tag_name": "nightly" })" })
            expect (updates::parseLatestVersion (bad).isEmpty(), bad);

        using Kind = updates::InstallKind;
        const juce::String digest = "sha256:" + juce::String::repeatedString ("0a", 32);
        const juce::String ours = "https://github.com/thecalamityjoe87/LithiumDrums/releases/download/v1.2.0/";

        // One file of a release, as GitHub describes it.
        const auto asset = [] (const juce::String& file, const juce::String& sha, const juce::String& folder)
        {
            return R"({ "name": ")" + file + R"(", "size": 1000, "digest": )" + (sha.isEmpty() ? "null" : sha.quoted())
                   + R"(, "browser_download_url": ")" + folder + file + R"(" })";
        };
        const auto release = [] (const juce::StringArray& assets) { return R"({ "tag_name": "v1.2.0", "assets": [)" + assets.joinIntoString (",") + "] }"; };
        const auto nameFor = [] (const juce::String& json, Kind kind, const juce::String& architecture = "x86_64")
        {
            const auto file = updates::findFile (json, kind, architecture);
            return file.has_value() ? file->name : juce::String();
        };

        const juce::String linux_ = "Lithium_Drums-1.2.0-linux-x86_64.tar.gz", windows = "Lithium_Drums-1.2.0-windows-x86_64-setup.exe",
                           mac = "Lithium_Drums-1.2.0-macos-universal.pkg";
        const auto all = release ({ asset (linux_, digest, ours), asset ("Lithium_Drums-1.2.0-macos-universal.zip", digest, ours), asset (mac, digest, ours),
                                    asset (windows, digest, ours), asset ("Lithium_Drums-1.2.0-windows-x86_64.zip", digest, ours) });

        beginTest ("Each kind of install gets its own file");
        expectEquals (nameFor (all, Kind::linuxInstaller), linux_);
        expectEquals (nameFor (all, Kind::windowsSetup), windows);
        expectEquals (nameFor (all, Kind::macPackage), mac);
        expect (nameFor (all, Kind::unknown).isEmpty());
        expect (nameFor (all, Kind::linuxInstaller, "aarch64").isEmpty());
        expectEquals (updates::findFile (all, Kind::linuxInstaller, "x86_64")->sha256, juce::String::repeatedString ("0a", 32));

        beginTest ("Only this project's own files, with a SHA-256, are used");
        expect (nameFor (release ({ asset (linux_, {}, ours) }), Kind::linuxInstaller).isEmpty());
        expect (nameFor (release ({ asset (linux_, "sha256:123", ours) }), Kind::linuxInstaller).isEmpty());
        expect (nameFor (release ({ asset (linux_, digest, "https://example.com/") }), Kind::linuxInstaller).isEmpty());
        expect (nameFor (release ({ asset ("../" + linux_, digest, ours) }), Kind::linuxInstaller).isEmpty());

        beginTest ("A program that wasn't installed isn't updated");
        expect (! UpdateInstaller::isSupported());
    }
};

static UpdateTests updateTests;

} // namespace lithium
