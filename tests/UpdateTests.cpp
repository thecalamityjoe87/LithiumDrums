#include "UpdateChecker.h"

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
    }
};

static UpdateTests updateTests;

} // namespace lithium
