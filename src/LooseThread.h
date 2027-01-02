#pragma once

#include <juce_core/juce_core.h>

#include <functional>
#include <memory>
#include <thread>

namespace lithium
{

/** A thread for network work, which can take a long time to notice that it's
    been canceled: on Linux, until its current wait for the network ends.

    The destructor gives it a moment to finish, then leaves it to end by
    itself, so closing the app or removing the plugin never waits for the
    network. The host may unload the plugin next, with the thread still
    running its code, so in that case it's kept loaded.

    What the function uses must belong to it (a std::shared_ptr), not to the
    object that has the LooseThread. */
class LooseThread
{
public:
    LooseThread() = default;
    ~LooseThread();

    void start (std::function<void()>);

private:
    void finish();

    std::thread thread;
    std::shared_ptr<juce::WaitableEvent> done;

    JUCE_DECLARE_NON_COPYABLE (LooseThread)
};

} // namespace lithium
