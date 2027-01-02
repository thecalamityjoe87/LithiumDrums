#include "LooseThread.h"

#if JUCE_WINDOWS
 #include <windows.h>
#else
 #include <dlfcn.h>
#endif

namespace lithium
{

namespace
{
    constexpr int patienceMs = 250;

    /** Keeps this plugin (or app) in memory until the process ends. */
    void keepLoaded()
    {
       #if JUCE_WINDOWS
        HMODULE module = nullptr;
        GetModuleHandleExW (GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                            reinterpret_cast<LPCWSTR> (&keepLoaded), &module);
       #else
        // Opening it again adds a reference that's never given back.
        if (Dl_info info; dladdr (reinterpret_cast<void*> (&keepLoaded), &info) != 0)
            dlopen (info.dli_fname, RTLD_LAZY | RTLD_NOLOAD | RTLD_NODELETE);
       #endif
    }
}

LooseThread::~LooseThread()
{
    finish();
}

void LooseThread::start (std::function<void()> work)
{
    finish();
    done = std::make_shared<juce::WaitableEvent> (true);
    thread = std::thread ([work = std::move (work), finished = done]
    {
        work();
        finished->signal();
    });
}

void LooseThread::finish()
{
    if (! thread.joinable())
        return;

    if (done->wait (patienceMs))
    {
        thread.join();
    }
    else
    {
        keepLoaded();
        thread.detach();
    }
}

} // namespace lithium
