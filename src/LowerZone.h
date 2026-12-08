#pragma once

#include <JuceHeader.h>

// The Edit window's lower zone (Logic's / Cubase's): one editor docked under the
// tracks -- the MIDI Editor, the Pitch Editor or Spectral Edit. A title strip
// over it: drag it to resize, Float moves the editor into its own window, x
// closes it. MainComponent places it (setHost) and is told when it opens,
// closes or is resized; editors show themselves in it (show) when docking is
// on and there's a host, and in their own windows otherwise.
namespace LowerZone
{
    struct Content
    {
        std::unique_ptr<juce::Component> view;
        juce::String title;
        std::function<void()> floatOut;        // Float: open the same thing in its own window
        std::function<bool()> stillValid;      // false once what it edits is gone (the zone closes)
        std::function<void()> afterShown;      // once it has its size (e.g. fit the view to the clip)
        const void* key = nullptr;             // what it edits, to find it again (isShowing)
    };

    // True when an editor should dock: docking on, and a window hosting the zone.
    bool canDock();
    void show (Content);
    void close();
    void floatOut();                  // the docked editor into its own window
    bool isOpen();
    bool isShowing (const void* key);
    void focus();                     // keyboard focus to the docked editor

    juce::Component& getComponent();
    void setHost (std::function<void()> layoutChanged);   // nullptr: the host's going (frees the zone)
    int getHeight();
    void setHeight (int);
    bool isDockingOn();               // View > Dock Editors
    void setDockingOn (bool);
}
