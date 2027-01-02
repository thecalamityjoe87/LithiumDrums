#pragma once

#include "LooseThread.h"
#include "Settings.h"

#include <juce_core/juce_core.h>
#include <juce_events/juce_events.h>

// Tells the user when a newer Lithium Drums is out. GitHub publishes each
// repository's latest release at a public address; this reads the version from
// there, and the header's menu offers it. UpdateInstaller downloads and
// installs it.

namespace lithium
{

namespace updates
{
    /** The version in GitHub's answer ("1.2.0", from the tag "v1.2.0"), or
        empty if the answer isn't a release with a plain version number. */
    juce::String parseLatestVersion (const juce::String& json);

    /** Whether a version is higher than another, number by number (1.10.0 is
        newer than 1.9.0). False if either isn't a plain version number. */
    bool isNewer (const juce::String& version, const juce::String& than);
}

/** Looks for a new version, at most once a day, on a thread of its own.
    One per process: get it through juce::SharedResourcePointer<UpdateChecker>,
    so every plugin instance shares it.

    Everything public is for the message thread. Listeners hear when what
    getAvailableVersion() returns may have changed.

    The LITHIUM_UPDATE_CHECK environment variable is for the tests: "off" never
    looks, and a version number is taken as the latest without looking. */
class UpdateChecker final : public juce::ChangeBroadcaster
{
public:
    UpdateChecker();
    ~UpdateChecker() override;

    /** Looks, unless it's turned off or has looked in the last day. Returns at
        once. If it can't connect, it says nothing and tries again another day. */
    void checkIfDue();

    /** The new version to offer, or empty: none, skipped, or turned off. */
    juce::String getAvailableVersion() const;

    /** Doesn't offer this version again, only later ones. */
    void skip (const juce::String& version);

    /** Remembers that a version is about to be installed, just before the
        standalone app quits for it. */
    void setInstalling (const juce::String& version);

    /** When the standalone app opens: the version that was being installed when
        it last quit, if it isn't the one running now: it didn't work. Only says
        so once. Empty otherwise. */
    juce::String takeFailedInstall();

    bool isEnabled() const;
    void setEnabled (bool);

    /** Opens the latest release's page in the web browser. */
    static void openDownloadPage();

private:
    // One check. Its thread shares it, so it can outlive the checker.
    struct Check;

    static void run (std::shared_ptr<Check>);
    void finished (const juce::String& version);

    juce::SharedResourcePointer<Settings> settings;
    const juce::String testValue;                      // LITHIUM_UPDATE_CHECK

    std::shared_ptr<Check> check;                      // while one is running
    LooseThread thread;
};

} // namespace lithium
