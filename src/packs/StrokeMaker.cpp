#include "StrokeMaker.h"

#include "importer/ModeledStrokes.h"

#include <algorithm>

namespace lithium::packs
{

StrokeMaker::StrokeMaker() : juce::Thread ("Lithium stroke maker") {}

StrokeMaker::~StrokeMaker()
{
    // What's being made is discarded; the kit keeps what it had.
    stopThread (20000);
}

void StrokeMaker::make (const juce::String& kitId, const juce::File& kitFolder)
{
    if (importer::findStrokeRecipe (kitId) == nullptr)
        return;

    {
        const std::scoped_lock l (lock);

        if (statuses[kitId].active)
            return;

        statuses[kitId] = { true, 0.0, {} };
        queue.push_back ({ kitId, kitFolder });
    }

    // Started by the first use: most instances never need it.
    if (! isThreadRunning())
        startThread (juce::Thread::Priority::low);

    notify();
    sendChangeMessage();
}

void StrokeMaker::cancel (const juce::String& kitId)
{
    {
        const std::scoped_lock l (lock);

        if (current == kitId)
            stopCurrent = true;          // run() clears its status once it has stopped
        else if (std::erase_if (queue, [&] (const Job& j) { return j.kitId == kitId; }) > 0)
            statuses.erase (kitId);
    }

    sendChangeMessage();
}

bool StrokeMaker::remove (const juce::String& kitId, const juce::File& kitFolder)
{
    const auto removed = importer::removeStrokes (kitFolder);

    {
        const std::scoped_lock l (lock);
        ++revisions[kitId];
        statuses.erase (kitId);
    }

    sendChangeMessage();
    return removed;
}

std::optional<StrokeMaker::Status> StrokeMaker::getStatus (const juce::String& kitId) const
{
    const std::scoped_lock l (lock);

    if (const auto it = statuses.find (kitId); it != statuses.end())
        return it->second;

    return std::nullopt;
}

bool StrokeMaker::isBusy() const
{
    const std::scoped_lock l (lock);
    return std::any_of (statuses.begin(), statuses.end(), [] (const auto& s) { return s.second.active; });
}

int StrokeMaker::getRevision (const juce::String& kitId) const
{
    const std::scoped_lock l (lock);
    const auto it = revisions.find (kitId);
    return it != revisions.end() ? it->second : 0;
}

void StrokeMaker::run()
{
    while (! threadShouldExit())
    {
        Job job;

        {
            const std::scoped_lock l (lock);

            if (! queue.empty())
            {
                job = queue.front();
                queue.erase (queue.begin());
                current = job.kitId;
                stopCurrent = false;
            }
        }

        if (job.kitId.isEmpty())
        {
            wait (-1);
            continue;
        }

        const auto result = importer::makeStrokes (job.folder, *importer::findStrokeRecipe (job.kitId), [&] (double progress)
        {
            const std::scoped_lock l (lock);
            auto& s = statuses[job.kitId];
            s.progress = std::max (s.progress, progress);   // it comes from several threads, not quite in order
            return ! stopCurrent && ! threadShouldExit();
        });

        {
            const std::scoped_lock l (lock);
            current = {};

            if (result.wasOk())
                ++revisions[job.kitId];

            if (result.wasOk() || stopCurrent)
                statuses.erase (job.kitId);
            else
                statuses[job.kitId] = { false, 0.0, result.getErrorMessage() };
        }

        sendChangeMessage();
    }
}

} // namespace lithium::packs
