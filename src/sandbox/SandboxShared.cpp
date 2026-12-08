#include "SandboxShared.h"

#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #define WIN32_LEAN_AND_MEAN
 #include <windows.h>

struct Sandbox::Channel::Impl
{
    HANDLE mapping = nullptr, request = nullptr, done = nullptr;
    void* view = nullptr;

    ~Impl()
    {
        if (view != nullptr)     UnmapViewOfFile (view);
        if (mapping != nullptr)  CloseHandle (mapping);
        if (request != nullptr)  CloseHandle (request);
        if (done != nullptr)     CloseHandle (done);
    }

    static std::wstring nameFor (const juce::String& base, const char* suffix)
    {
        return ("Local\\TonematicSB_" + base + suffix).toWideCharPointer();
    }

    bool setUp (const juce::String& base, bool create)
    {
        const auto size = (DWORD) sizeof (Layout);

        mapping = create ? CreateFileMappingW (INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, size, nameFor (base, "_mem").c_str())
                         : OpenFileMappingW (FILE_MAP_ALL_ACCESS, FALSE, nameFor (base, "_mem").c_str());

        if (mapping == nullptr)
            return false;

        view = MapViewOfFile (mapping, FILE_MAP_ALL_ACCESS, 0, 0, size);
        request = create ? CreateEventW (nullptr, FALSE, FALSE, nameFor (base, "_req").c_str())
                         : OpenEventW (EVENT_ALL_ACCESS, FALSE, nameFor (base, "_req").c_str());
        done = create ? CreateEventW (nullptr, FALSE, FALSE, nameFor (base, "_done").c_str())
                      : OpenEventW (EVENT_ALL_ACCESS, FALSE, nameFor (base, "_done").c_str());

        return view != nullptr && request != nullptr && done != nullptr;
    }
};

Sandbox::Channel::Channel() : impl (std::make_unique<Impl>()) {}
Sandbox::Channel::~Channel() = default;

bool Sandbox::Channel::create (const juce::String& name)
{
    if (! impl->setUp (name, true))
        return false;

    layout = (Layout*) impl->view;
    std::memset ((void*) layout, 0, sizeof (Layout));
    return true;
}

bool Sandbox::Channel::open (const juce::String& name)
{
    if (! impl->setUp (name, false))
        return false;

    layout = (Layout*) impl->view;
    return true;
}

void Sandbox::Channel::signalRequest()          { SetEvent (impl->request); }
bool Sandbox::Channel::waitRequest (int ms)     { return WaitForSingleObject (impl->request, (DWORD) ms) == WAIT_OBJECT_0; }
void Sandbox::Channel::signalDone()             { SetEvent (impl->done); }
bool Sandbox::Channel::waitDone (int ms)        { return WaitForSingleObject (impl->done, (DWORD) ms) == WAIT_OBJECT_0; }

#else
// Safe Mode is Windows-only for now: these fail, so plugins load normally.
struct Sandbox::Channel::Impl {};
Sandbox::Channel::Channel() : impl (std::make_unique<Impl>()) {}
Sandbox::Channel::~Channel() = default;
bool Sandbox::Channel::create (const juce::String&)   { return false; }
bool Sandbox::Channel::open (const juce::String&)     { return false; }
void Sandbox::Channel::signalRequest() {}
bool Sandbox::Channel::waitRequest (int)              { return false; }
void Sandbox::Channel::signalDone() {}
bool Sandbox::Channel::waitDone (int)                 { return false; }
#endif
