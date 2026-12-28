#pragma once

#include <juce_events/juce_events.h>

#include <atomic>
#include <map>
#include <mutex>
#include <optional>
#include <vector>

namespace lithium::packs
{

/** Makes the Extended Articulations expansion's strokes for one kit after another, on
    a thread of its own (see importer/ModeledStrokes.h). One per process, like
    the Installer: get it through juce::SharedResourcePointer<StrokeMaker>, so
    every plugin instance sees the same progress and hears when a kit's strokes
    have come or gone.

    Everything public is for the message thread. Listeners hear when
    something is queued, done, failed or removed; while it's busy, the UI
    polls getStatus() for the progress. */
class StrokeMaker final : public juce::ChangeBroadcaster, private juce::Thread
{
public:
    StrokeMaker();
    ~StrokeMaker() override;

    struct Status
    {
        bool active = false;             // queued, or being made
        double progress = 0.0;           // 0..1
        juce::String error;              // why the last try failed
    };

    /** Queues a kit. Does nothing if there's no recipe for it, or it's queued already. */
    void make (const juce::String& kitId, const juce::File& kitFolder);

    void cancel (const juce::String& kitId);

    /** Deletes a kit's strokes. False if some files couldn't be deleted. */
    bool remove (const juce::String& kitId, const juce::File& kitFolder);

    /** Nothing if the kit hasn't been asked for since the plugin started. */
    std::optional<Status> getStatus (const juce::String& kitId) const;

    bool isBusy() const;

    /** Goes up each time a kit's strokes have come or gone, so whoever plays the kit knows to load it again. */
    int getRevision (const juce::String& kitId) const;

private:
    struct Job
    {
        juce::String kitId;
        juce::File folder;
    };

    void run() override;

    mutable std::mutex lock;             // guards everything below
    std::vector<Job> queue;
    std::map<juce::String, Status> statuses;
    std::map<juce::String, int> revisions;
    juce::String current;                // the kit being made
    std::atomic<bool> stopCurrent { false };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (StrokeMaker)
};

} // namespace lithium::packs
