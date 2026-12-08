#include "CrashLog.h"
#include "AppInfo.h"

#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
#endif

namespace CrashLog
{
    juce::File getFile()
    {
        return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
                   .getChildFile (AppInfo::name).getChildFile ("crash.log");
    }

   #if JUCE_WINDOWS
    // "Tonematic.exe+0x1234" -- the module an address is in, and how far into it.
    static juce::String describe (const void* address)
    {
        HMODULE module = nullptr;

        if (! GetModuleHandleExW (GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                  (LPCWSTR) address, &module) || module == nullptr)
            return "0x" + juce::String::toHexString ((juce::pointer_sized_int) address);

        wchar_t path[MAX_PATH] = {};
        GetModuleFileNameW (module, path, MAX_PATH);
        const auto offset = (juce::pointer_sized_int) address - (juce::pointer_sized_int) module;
        return juce::File (juce::String (path)).getFileName() + "+0x" + juce::String::toHexString (offset);
    }
   #endif

    static void handler (void* info)
    {
        juce::String r;
        r << juce::newLine << "==== " << AppInfo::name << " crashed, " << juce::Time::getCurrentTime().toString (true, true, true, true) << juce::newLine;

       #if JUCE_WINDOWS
        // Which build: the exe's link timestamp, also at the top of its linker map
        // ("Timestamp is ..."), so tools/crashmap.py can find the matching map.
        if (auto* exe = reinterpret_cast<const unsigned char*> (GetModuleHandleW (nullptr)))
        {
            auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*> (exe);
            auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*> (exe + dos->e_lfanew);
            r << "build " << juce::String::toHexString ((juce::int64) nt->FileHeader.TimeDateStamp).paddedLeft ('0', 8) << juce::newLine;
        }

        if (auto* ep = static_cast<EXCEPTION_POINTERS*> (info); ep != nullptr && ep->ExceptionRecord != nullptr)
            r << "exception 0x" << juce::String::toHexString ((juce::int64) ep->ExceptionRecord->ExceptionCode)
              << " at " << describe (ep->ExceptionRecord->ExceptionAddress) << juce::newLine;

        void* frames[96] = {};
        const auto n = CaptureStackBackTrace (0, 96, frames, nullptr);

        for (USHORT i = 0; i < n; ++i)
            r << "  " << (int) i << ": " << describe (frames[i]) << juce::newLine;
       #else
        juce::ignoreUnused (info);
        r << juce::SystemStats::getStackBacktrace();
       #endif

        std::fputs (r.toRawUTF8(), stderr);
        std::fflush (stderr);
        getFile().getParentDirectory().createDirectory();
        getFile().appendText (r);
    }

    void install()
    {
        juce::SystemStats::setApplicationCrashHandler (handler);
    }
}
