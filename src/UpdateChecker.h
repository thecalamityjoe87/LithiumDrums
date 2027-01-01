#pragma once

#include "Settings.h"

#include <juce_core/juce_core.h>
#include <juce_events/juce_events.h>

// Tells the user when a newer Lithium Drums is out. GitHub publishes each
// repository's latest release at a public address; this reads the version from
// there, and the header's menu offers the download page. Nothing is downloaded
// or installed from here.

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
class UpdateChecker final : public juce::ChangeBroadcaster,
                            private juce::Thread,
                            private juce::AsyncUpdater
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

    bool isEnabled() const;
    void setEnabled (bool);

    /** Opens the latest release's page in the web browser. */
    static void openDownloadPage();

private:
    void run() override;
    void handleAsyncUpdate() override;

    juce::SharedResourcePointer<Settings> settings;
    const juce::String testValue;                      // LITHIUM_UPDATE_CHECK

    juce::CriticalSection lock;                        // guards the two below
    std::unique_ptr<juce::WebInputStream> stream;      // while connecting or reading, so the destructor can cancel it
    juce::String found;                                // from the thread, for the message thread to save
};

} // namespace lithium
