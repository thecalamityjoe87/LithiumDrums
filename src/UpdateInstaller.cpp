#include "UpdateInstaller.h"
#include "UpdateChecker.h"

#include <juce_events/juce_events.h>

#include <Sha256.h>   // the LZMA SDK's

#if JUCE_LINUX
 #include <unistd.h>   // getpid
#endif

namespace lithium
{

using updates::InstallKind;

namespace
{
    const char* const latestReleaseApi  = "https://api.github.com/repos/" LITHIUM_REPOSITORY_STRING "/releases/latest";
    const char* const releaseFiles      = "https://github.com/" LITHIUM_REPOSITORY_STRING "/releases/download/";
    const char* const latestReleasePage = "https://github.com/" LITHIUM_REPOSITORY_STRING "/releases/latest";

    constexpr int timeoutMs = 10'000;
    constexpr int maxAnswerBytes = 1 << 20;

    const char* const noConnection = "Couldn't download the update. Check your internet connection and try again.";

    /** The standalone app, rather than a plugin in someone's DAW. */
    bool isStandalone()    { return juce::JUCEApplicationBase::isStandaloneApp(); }

    juce::String sha256Of (const juce::File& file)
    {
        juce::FileInputStream in (file);
        juce::HeapBlock<char> buffer (1 << 16);
        CSha256 sha;
        Sha256_Init (&sha);

        for (int n; (n = in.read (buffer, 1 << 16)) > 0;)
            Sha256_Update (&sha, reinterpret_cast<const Byte*> (buffer.get()), (size_t) n);

        Byte digest[SHA256_DIGEST_SIZE];
        Sha256_Final (&sha, digest);
        return juce::String::toHexString (digest, SHA256_DIGEST_SIZE, 0);
    }

    juce::String getArchitecture()
    {
       #if JUCE_ARM
        return "aarch64";
       #else
        return "x86_64";
       #endif
    }

   #if JUCE_LINUX
    juce::File homeFolder()    { return juce::File::getSpecialLocation (juce::File::userHomeDirectory); }

    // What our Linux installer wrote (see tools/installer/Installation.h).
    juce::var readManifest()
    {
        return juce::JSON::parse (homeFolder().getChildFile (".local/lib/lithium-drums/install.json"));
    }

    /** The parts that are installed now, for the installer: "standalone,vst3". */
    juce::String getInstalledParts()
    {
        const auto manifest = readManifest();
        juce::StringArray parts;

        if (const auto* list = manifest.getProperty ("components", {}).getArray())
            for (const auto& c : *list)
                parts.add (c.toString());

        return parts.joinIntoString (",");
    }

    // Text as one word of a shell command, whatever is in it.
    juce::String shellQuoted (const juce::String& s)    { return "'" + s.replace ("'", "'\\''") + "'"; }
   #endif

    // Where downloads go: private to the user (not /tmp, which others can write to).
    juce::File getDownloadsFolder()
    {
       #if JUCE_LINUX
        const auto xdg = juce::SystemStats::getEnvironmentVariable ("XDG_CACHE_HOME", {});
        const auto cache = juce::File::isAbsolutePath (xdg) ? juce::File (xdg) : homeFolder().getChildFile (".cache");
        return cache.getChildFile ("lithium-drums/Updates");
       #else
        return juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("Lithium Drums Updates");
       #endif
    }

    // What an earlier update left behind (on Windows and macOS the installer
    // is still running from there when the app quits, so it can't tidy up).
    void deleteOldDownloads()
    {
        const auto yesterday = juce::Time::getCurrentTime() - juce::RelativeTime::days (1);

        for (const auto& f : getDownloadsFolder().findChildFiles (juce::File::findDirectories, false))
            if (f.getLastModificationTime() < yesterday)
                f.deleteRecursively();
    }
}

//==============================================================================
std::optional<updates::ReleaseFile> updates::findFile (const juce::String& json, InstallKind kind, const juce::String& architecture)
{
    const auto release = juce::JSON::parse (json);
    const auto* files = release.getProperty ("assets", {}).getArray();

    if (files == nullptr)
        return {};

    // By the kind of file rather than an exact name, which has varied a little between releases.
    auto matches = [&] (const juce::String& name)
    {
        switch (kind)
        {
            case InstallKind::linuxInstaller:   return name.endsWithIgnoreCase (".tar.gz") && name.containsIgnoreCase ("linux") && name.containsIgnoreCase (architecture);
            case InstallKind::windowsSetup:     return name.endsWithIgnoreCase ("setup.exe");
            case InstallKind::macPackage:       return name.endsWithIgnoreCase (".pkg");
            case InstallKind::unknown:          break;
        }

        return false;
    };

    for (const auto& f : *files)
    {
        ReleaseFile file { f.getProperty ("name", {}).toString(), f.getProperty ("browser_download_url", {}).toString(),
                           f.getProperty ("digest", {}).toString(), (juce::int64) f.getProperty ("size", 0) };

        if (! matches (file.name))
            continue;

        // The name becomes a file's name here, so it has to be just that.
        const bool plainName = file.name == juce::File::createLegalFileName (file.name);
        const bool hasDigest = file.sha256.startsWith ("sha256:");
        file.sha256 = file.sha256.fromFirstOccurrenceOf ("sha256:", false, false).toLowerCase();

        if (plainName && hasDigest && file.sha256.length() == 64 && file.sha256.containsOnly ("0123456789abcdef")
             && file.size > 0 && file.url.startsWith (releaseFiles))
            return file;
    }

    return {};
}

//==============================================================================
struct UpdateInstaller::Job
{
    InstallKind kind = InstallKind::unknown;
    juce::File folder;                              // this download's own
    std::atomic<float> progress { 0.0f };
    std::atomic<State> state { State::downloading };
    std::atomic<bool> canceled { false };

    // Set by the thread before the state changes from downloading, and read after.
    juce::String version, error;
    juce::File file;                                // what launch() uses: the installer, setup or package

    juce::CriticalSection lock;                     // guards the stream
    std::unique_ptr<juce::WebInputStream> stream;   // while connecting or reading, so it can be canceled

    /** Connects to an address. Null if that didn't work, or it's canceled. */
    juce::WebInputStream* connect (const juce::String& address)
    {
        {
            const juce::ScopedLock sl (lock);

            if (canceled)
                return nullptr;

            stream = std::make_unique<juce::WebInputStream> (juce::URL (address), false);
            stream->withConnectionTimeout (timeoutMs);
            stream->withExtraHeaders ("User-Agent: LithiumDrums");
        }

        // Outside the lock, so it can be canceled. Only this thread replaces the stream.
        return stream->connect (nullptr) && stream->getStatusCode() == 200 ? stream.get() : nullptr;
    }
};

UpdateInstaller::~UpdateInstaller()
{
    cancel();
}

InstallKind UpdateInstaller::getInstallKind()
{
    // The app, or in a DAW the plugin's own file, inside its bundle.
    const auto self = juce::File::getSpecialLocation (juce::File::currentExecutableFile);

   #if JUCE_LINUX
    const auto manifest = readManifest();

    if (const auto* paths = manifest.getProperty ("paths", {}).getArray())
        for (const auto& path : *paths)
            if (const juce::File installed (path.toString()); self == installed || self.isAChildOf (installed))
                return InstallKind::linuxInstaller;
   #elif JUCE_WINDOWS
    // The setup leaves its uninstaller next to the app; the zip has none. The
    // plugins go in Common Files, where the setup's own entry says it was it.
    const bool fromSetup = juce::WindowsRegistry::keyExists ("HKEY_LOCAL_MACHINE\\Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\"
                                                             "{502CFAB0-5F7A-4909-86CC-C1283A426179}_is1");

    if (fromSetup && (self.getSiblingFile ("unins000.exe").existsAsFile() || self.getFullPathName().contains ("\\Common Files\\")))
        return InstallKind::windowsSetup;
   #elif JUCE_MAC
    // Where the package installs them.
    if (self.isAChildOf (juce::File ("/Applications/Lithium Drums.app")) || self.isAChildOf (juce::File ("/Library/Audio/Plug-Ins")))
        return InstallKind::macPackage;
   #endif

    juce::ignoreUnused (self);
    return InstallKind::unknown;
}

void UpdateInstaller::start()
{
    cancel();
    deleteOldDownloads();

    job = std::make_shared<Job>();
    job->kind = getInstallKind();
    job->folder = getDownloadsFolder().getChildFile (juce::Uuid().toString());

    thread.start ([j = job] { run (*j); });
}

void UpdateInstaller::cancel()
{
    if (job == nullptr)
        return;

    job->canceled = true;

    if (job->state == State::downloading)
    {
        // On a thread of its own, because canceling can itself wait for the network (see ~UpdateChecker).
        LooseThread canceler;
        canceler.start ([j = job]
        {
            const juce::ScopedLock sl (j->lock);

            if (j->stream != nullptr)
                j->stream->cancel();
        });
    }
    else
    {
        job->folder.deleteRecursively();
    }

    job = nullptr;
}

UpdateInstaller::State UpdateInstaller::getState() const    { return job != nullptr ? job->state.load() : State::idle; }
float UpdateInstaller::getProgress() const                  { return job != nullptr ? job->progress.load() : 0.0f; }
juce::String UpdateInstaller::getVersion() const            { return getState() == State::ready || getState() == State::installed ? job->version : juce::String(); }
juce::String UpdateInstaller::getError() const              { return getState() == State::failed ? job->error : juce::String(); }

//==============================================================================
void UpdateInstaller::run (Job& job)
{
    job.error = download (job);
    bool installed = false;

   #if JUCE_LINUX
    if (job.error.isEmpty() && ! job.canceled && ! isStandalone())
    {
        // In a DAW there's nothing to wait for. The installer puts new files in
        // place of the old ones, so the DAW keeps the plugin it has loaded.
        juce::ChildProcess installer;
        installed = installer.start (juce::StringArray { job.file.getFullPathName(), "--install", getInstalledParts() }, 0)
                     && installer.waitForProcessToFinish (120'000) && installer.getExitCode() == 0;

        if (! installed)
            job.error = "The update couldn't be installed.";
    }
   #endif

    {
        const juce::ScopedLock sl (job.lock);
        job.stream = nullptr;
    }

    if (job.error.isNotEmpty() || job.canceled || installed)
        job.folder.deleteRecursively();

    job.state = job.error.isNotEmpty() ? State::failed : installed ? State::installed : State::ready;
}

juce::String UpdateInstaller::download (Job& job)
{
    // Asked again rather than kept from the daily check, so it's the latest now.
    juce::String answer;

    if (auto* in = job.connect (latestReleaseApi))
    {
        juce::MemoryOutputStream text;
        text.writeFromInputStream (*in, maxAnswerBytes);
        answer = text.toUTF8();
    }
    else
    {
        return noConnection;
    }

    job.version = updates::parseLatestVersion (answer);
    const auto release = updates::findFile (answer, job.kind, getArchitecture());

    if (! updates::isNewer (job.version, LITHIUM_VERSION_STRING) || ! release.has_value())
        return "This update can't be installed from here. You can get it from the download page.";

    if (! job.folder.createDirectory())
        return "Couldn't write to " + job.folder.getParentDirectory().getFullPathName() + ".";

    // Room for the download, its files unpacked, and the installed copy.
    if (job.folder.getBytesFreeOnVolume() < release->size * 8)
        return "There isn't enough free disk space for the update.";

    const auto file = job.folder.getChildFile (release->name);

    {
        auto* in = job.connect (release->url);

        if (in == nullptr)
            return noConnection;

        juce::FileOutputStream out (file);

        if (out.failedToOpen())
            return "Couldn't write to " + job.folder.getFullPathName() + ".";

        juce::HeapBlock<char> buffer (1 << 16);
        juce::int64 done = 0;

        while (! job.canceled && done <= release->size)
        {
            const int n = in->read (buffer, 1 << 16);

            if (n <= 0)
                break;

            if (! out.write (buffer, (size_t) n))
                return "Couldn't save the update. Is the disk full?";

            done += n;
            job.progress = (float) ((double) done / (double) release->size);
        }

        out.flush();

        if (job.canceled || done != release->size || out.getStatus().failed())
            return noConnection;
    }

    if (sha256Of (file) != release->sha256)
        return "The download was damaged. Please try again.";

    job.file = file;

   #if JUCE_LINUX
    if (job.kind == InstallKind::linuxInstaller)
    {
        const auto unpacked = job.folder.getChildFile ("unpacked");
        unpacked.createDirectory();

        juce::ChildProcess tar;

        if (! tar.start (juce::StringArray { "tar", "-xzf", file.getFullPathName(), "-C", unpacked.getFullPathName() }, 0)
             || ! tar.waitForProcessToFinish (120'000) || tar.getExitCode() != 0)
            return "Couldn't unpack the update.";

        const auto installers = unpacked.findChildFiles (juce::File::findFiles, true, "Install Lithium Drums");

        if (installers.size() != 1 || ! installers[0].getSiblingFile ("payload").isDirectory())
            return "Couldn't unpack the update.";

        job.file = installers[0];
    }
   #endif

    return {};
}

//==============================================================================
bool UpdateInstaller::launch()
{
    if (getState() != State::ready)
        return false;

   #if JUCE_LINUX
    // A small script waits for the app to quit, installs the update, and opens
    // the app again. It runs on its own, in a session of its own.
    juce::String script ("#!/bin/sh\n");
    script << "cd /\n"
           << "folder=" << shellQuoted (job->folder.getFullPathName()) << "\n"
           << "update=" << shellQuoted (job->file.getFullPathName()) << "\n"
           << "app=" << shellQuoted (juce::File::getSpecialLocation (juce::File::currentExecutableFile).getFullPathName()) << "\n"
           // Gives up after ten minutes, in case the app never quits.
           << "n=0\n"
           << "while kill -0 " << (int) ::getpid() << " 2>/dev/null; do\n"
           << "  n=$((n + 1)); [ $n -gt 3000 ] && { rm -rf \"$folder\"; exit 1; }\n"
           << "  sleep 0.2\n"
           << "done\n"
           << "\"$update\" --install " << shellQuoted (getInstalledParts()) << "\n"
           << "if [ -x \"$app\" ]; then \"$app\" & else xdg-open " << shellQuoted (latestReleasePage) << " & fi\n"
           << "rm -rf \"$folder\"\n";

    const auto scriptFile = job->folder.getChildFile ("update.sh");

    if (! scriptFile.replaceWithText (script, false, false, "\n")
         || ! juce::File ("/bin/sh").startAsProcess (shellQuoted (scriptFile.getFullPathName()) + " >/dev/null 2>&1 </dev/null"))
        return false;
   #elif JUCE_WINDOWS
    // /SILENT shows only the setup's progress. It finds what was chosen last
    // time by itself, and /RELAUNCH is ours (see packaging/windows). Without
    // /NOCLOSEAPPLICATIONS it would try to close a DAW that has the plugin open;
    // with it, it asks about the file instead. From a DAW, the usual pages.
    if (! job->file.startAsProcess (isStandalone() ? "/SILENT /NORESTART /NOCLOSEAPPLICATIONS /RELAUNCH=1" : ""))
        return false;
   #else
    juce::ignoreUnused (latestReleasePage);

    if (! job->file.startAsProcess())
        return false;
   #endif

    job = nullptr;   // without deleting its files: the installer is using them
    return true;
}

} // namespace lithium
