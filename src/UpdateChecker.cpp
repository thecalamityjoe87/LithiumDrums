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
UpdateChecker::UpdateChecker()
    : juce::Thread ("Lithium update check"),
      testValue (juce::SystemStats::getEnvironmentVariable ("LITHIUM_UPDATE_CHECK", {}))
{
}

UpdateChecker::~UpdateChecker()
{
    signalThreadShouldExit();

    {
        // Ends a connection in progress, so closing the host doesn't wait for it.
        const juce::ScopedLock sl (lock);

        if (stream != nullptr)
            stream->cancel();
    }

    stopThread (timeoutMs * 2);
    cancelPendingUpdate();
}

void UpdateChecker::checkIfDue()
{
    if (! isEnabled() || isThreadRunning() || (testValue.isNotEmpty() && testValue != "on"))
        return;

    const auto now = juce::Time::getCurrentTime();
    const auto last = settings->getLastUpdateCheck();

    // A last check in the future means the clock has been changed: look again.
    if (last <= now && now - last < juce::RelativeTime::days (1))
        return;

    // Saved before looking, so other instances and hosts don't look as well.
    settings->setLastUpdateCheck (now);
    startThread (juce::Thread::Priority::background);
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
void UpdateChecker::run()
{
    {
        const juce::ScopedLock sl (lock);

        if (threadShouldExit())
            return;

        stream = std::make_unique<juce::WebInputStream> (juce::URL ("https://api.github.com/repos/" LITHIUM_REPOSITORY_STRING "/releases/latest"), false);
        stream->withConnectionTimeout (timeoutMs);

        // GitHub turns down requests that don't name a program.
        stream->withExtraHeaders ("User-Agent: LithiumDrums\r\nAccept: application/vnd.github+json");
    }

    // Outside the lock, so the destructor can cancel it. Only this thread
    // replaces the stream, so it stays valid here.
    juce::String version;

    if (stream->connect (nullptr) && stream->getStatusCode() == 200)
    {
        juce::MemoryOutputStream answer;
        answer.writeFromInputStream (*stream, maxAnswerBytes);
        version = updates::parseLatestVersion (answer.toUTF8());
    }

    const juce::ScopedLock sl (lock);
    stream = nullptr;

    if (version.isNotEmpty() && ! threadShouldExit())
    {
        found = version;
        triggerAsyncUpdate();
    }
}

void UpdateChecker::handleAsyncUpdate()
{
    {
        const juce::ScopedLock sl (lock);
        settings->setLatestVersion (found);
    }

    sendChangeMessage();
}

} // namespace lithium
