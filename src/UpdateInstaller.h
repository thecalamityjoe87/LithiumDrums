#pragma once

#include "LooseThread.h"

#include <juce_core/juce_core.h>

#include <atomic>
#include <memory>
#include <optional>

namespace lithium
{

namespace updates
{
    /** How this copy of the app was installed, which decides how it updates. */
    enum class InstallKind
    {
        unknown,          // a zip, a build of your own...: only the download page
        linuxInstaller,   // our installer, in the home folder
        windowsSetup,
        macPackage
    };

    /** A file of a GitHub release. */
    struct ReleaseFile
    {
        juce::String name, url, sha256;
        juce::int64 size = 0;
    };

    /** The file for an install kind in GitHub's answer about a release. None if
        it isn't there, GitHub gives no SHA-256 for it, or it isn't one of this
        project's own release files. `architecture`: "x86_64" or "aarch64". */
    std::optional<ReleaseFile> findFile (const juce::String& json, InstallKind, const juce::String& architecture);
}

/** Updates Lithium Drums in place: downloads the latest release's file for the
    way this copy was installed, checks it against the SHA-256 GitHub gives for
    it, and hands over to the installer, which updates the standalone app and
    the plugins together. One per process: juce::SharedResourcePointer.

      Linux      runs the new installer's --install. The standalone app quits
                 for it and opens again. In a DAW it's installed at once: the
                 DAW keeps the plugin it has loaded, until it's restarted
      Windows    runs the setup without its pages, which opens the app again.
                 In a DAW, which has the plugin's file open, it opens the setup
                 as usual instead, to finish after closing the DAW
      macOS      opens the package in Apple's installer

    Until then nothing that's installed is touched. Everything public is for
    the message thread, which asks for the state when it needs it (see
    HeaderBar). */
class UpdateInstaller
{
public:
    UpdateInstaller() = default;
    ~UpdateInstaller();

    /** How this copy was installed. */
    static updates::InstallKind getInstallKind();

    /** Whether this copy can update itself. If not, offer the download page. */
    static bool isSupported()     { return getInstallKind() != updates::InstallKind::unknown; }

    enum class State { idle, downloading, ready, installed, failed };   // installed: in a DAW on Linux

    /** Starts downloading the latest version. */
    void start();
    void cancel();

    State getState() const;
    float getProgress() const;          // 0 to 1, while downloading
    juce::String getVersion() const;    // once ready or installed
    juce::String getError() const;      // once failed: a sentence for the user

    /** Starts installing, once ready. The standalone app must quit straight
        afterwards: the installer waits for that. False if it couldn't be
        started. */
    bool launch();

private:
    // One download. Its thread shares it, so it can outlive this object.
    struct Job;
    std::shared_ptr<Job> job;
    LooseThread thread;

    static void run (Job&);
    static juce::String download (Job&);   // returns an error, or empty

    JUCE_DECLARE_NON_COPYABLE (UpdateInstaller)
};

} // namespace lithium
