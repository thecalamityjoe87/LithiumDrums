#include "UpdateChecker.h"

namespace lithium
{

namespace
{
    constexpr int timeoutMs = 10'000;
    constexpr int maxAnswerBytes = 1 << 20;     // a real answer is a few dozen KB

    /** "1.2.0" as { 1, 2, 0 }, or empty if it's anything else ("1.2.0-beta"). */
    std::vector<int> parseVersion (const juce::String& version)
    {
        std::vector<int> numbers;

        for (const auto& part : juce::StringArray::fromTokens (version, ".", {}))
        {
            if (part.isEmpty() || part.length() > 6 || ! part.containsOnly ("0123456789"))
                return {};

            numbers.push_back (part.getIntValue());
        }

        numbers.resize (numbers.empty() ? 0 : std::max<size_t> (numbers.size(), 3));   // 1.2 is 1.2.0
        return numbers;
    }
}

juce::String updates::parseLatestVersion (const juce::String& json)
{
    const auto tag = juce::JSON::parse (json).getProperty ("tag_name", {}).toString();
    const auto version = tag.startsWithIgnoreCase ("v") ? tag.substring (1) : tag;
    return parseVersion (version).empty() ? juce::String() : version;
}

bool updates::isNewer (const juce::String& version, const juce::String& than)
{
    const auto a = parseVersion (version), b = parseVersion (than);
    return ! a.empty() && ! b.empty() && a > b;     // vectors compare element by element
}

//==============================================================================
struct UpdateChecker::Check
{
    UpdateChecker* owner = nullptr;                    // message thread only; null once canceled
    juce::CriticalSection lock;                        // guards the two below
    std::unique_ptr<juce::WebInputStream> stream;      // while connecting or reading, so it can be canceled
    bool canceled = false;
};

UpdateChecker::UpdateChecker()
    : testValue (juce::SystemStats::getEnvironmentVariable ("LITHIUM_UPDATE_CHECK", {}))
{
}

UpdateChecker::~UpdateChecker()
{
    if (check == nullptr)
        return;

    check->owner = nullptr;

    {
        const juce::ScopedLock sl (check->lock);
        check->canceled = true;
    }

    // Ends a connection in progress. Canceling can itself wait for the network
    // (on Linux, for the server's name to be looked up), so it has a thread too.
    LooseThread canceler;
    canceler.start ([c = check]
    {
        const juce::ScopedLock sl (c->lock);

        if (c->stream != nullptr)
            c->stream->cancel();
    });
}

void UpdateChecker::checkIfDue()
{
    if (! isEnabled() || check != nullptr || (testValue.isNotEmpty() && testValue != "on"))
        return;

    const auto now = juce::Time::getCurrentTime();
    const auto last = settings->getLastUpdateCheck();

    // A last check in the future means the clock has been changed: look again.
    if (last <= now && now - last < juce::RelativeTime::days (1))
        return;

    // Saved before looking, so other instances and hosts don't look as well.
    settings->setLastUpdateCheck (now);

    check = std::make_shared<Check>();
    check->owner = this;
    thread.start ([c = check] { run (c); });
}

juce::String UpdateChecker::getAvailableVersion() const
{
    if (testValue == "off" || ! isEnabled())
        return {};

    const auto latest = testValue.isNotEmpty() && testValue != "on" ? testValue : settings->getLatestVersion();
    const auto skipped = settings->getSkippedVersion();

    if (! updates::isNewer (latest, LITHIUM_VERSION_STRING) || (skipped.isNotEmpty() && ! updates::isNewer (latest, skipped)))
        return {};

    return latest;
}

void UpdateChecker::skip (const juce::String& version)
{
    settings->setSkippedVersion (version);
    sendChangeMessage();
}

void UpdateChecker::setInstalling (const juce::String& version)
{
    settings->setInstallingVersion (version);
}

juce::String UpdateChecker::takeFailedInstall()
{
    const auto version = settings->getInstallingVersion();

    if (version.isNotEmpty())
        settings->setInstallingVersion ({});

    return updates::isNewer (version, LITHIUM_VERSION_STRING) ? version : juce::String();
}

bool UpdateChecker::isEnabled() const
{
    return settings->getCheckForUpdates();
}

void UpdateChecker::setEnabled (bool enabled)
{
    settings->setCheckForUpdates (enabled);
    checkIfDue();
    sendChangeMessage();
}

void UpdateChecker::openDownloadPage()
{
    juce::URL ("https://github.com/" LITHIUM_REPOSITORY_STRING "/releases/latest").launchInDefaultBrowser();
}

//==============================================================================
void UpdateChecker::run (std::shared_ptr<Check> c)
{
    {
        const juce::ScopedLock sl (c->lock);

        if (c->canceled)
            return;

        c->stream = std::make_unique<juce::WebInputStream> (juce::URL ("https://api.github.com/repos/" LITHIUM_REPOSITORY_STRING "/releases/latest"), false);
        c->stream->withConnectionTimeout (timeoutMs);

        // GitHub turns down requests that don't name a program.
        c->stream->withExtraHeaders ("User-Agent: LithiumDrums\r\nAccept: application/vnd.github+json");
    }

    // Outside the lock, so it can be canceled. Only this thread replaces the
    // stream, so it stays valid here.
    juce::String version;

    if (c->stream->connect (nullptr) && c->stream->getStatusCode() == 200)
    {
        juce::MemoryOutputStream answer;
        answer.writeFromInputStream (*c->stream, maxAnswerBytes);
        version = updates::parseLatestVersion (answer.toUTF8());
    }

    const juce::ScopedLock sl (c->lock);
    c->stream = nullptr;

    // On the message thread, where the checker may have gone in the meantime.
    if (! c->canceled)
        juce::MessageManager::callAsync ([c, version]
        {
            if (c->owner != nullptr)
                c->owner->finished (version);
        });
}

void UpdateChecker::finished (const juce::String& version)
{
    check = nullptr;

    if (version.isEmpty())
        return;

    settings->setLatestVersion (version);
    sendChangeMessage();
}

} // namespace lithium
