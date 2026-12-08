#pragma once

// The product name in one place: the window title, the engine (whose
// settings live in <user app data>/<name>/) and the application itself.
namespace AppInfo
{
    inline constexpr const char* name = "ToneMatic";

    // The app's settings folder under its earlier name -- copied over once
    // so recent sessions, window position and plugin lists survive the rename.
    inline constexpr const char* previousName = "Atij DAW";
}
