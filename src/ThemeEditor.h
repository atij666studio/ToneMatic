#pragma once

#include <JuceHeader.h>

class MainComponent;

// View > Theme > Theme Editor...: make and change themes (Themes.h), as in
// Reaper's theme tweaker -- the colours, how the elements are drawn and the
// layout, each change shown on the whole app at once. Built-in themes are
// kept as they are: changing one makes a copy to save as your own. Themes
// are .tonematic-theme files, to import, export and share.
namespace ThemeEditor
{
    void show (MainComponent&);
    void close();
}
