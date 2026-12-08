#pragma once

#include <JuceHeader.h>

// The audio interface's own software, one click away -- as Pro Tools 10 has
// its Eleven Rack editor button. From the current audio device's name it
// finds the maker's editor / control panel installed on this machine (UA
// Volt's driver control panel, UA Console, Focusrite Control, TotalMix,
// dspMixFx, Universal Control, SSL 360, the Eleven Rack editor...), falling
// back to the ASIO driver's own control panel. The button sits left of the
// edit modes, with the app's icon and a short name; it hides when there's
// nothing to open. Software without an installer is found in ToneMatic's
// Interface Apps folder, on the Desktop or in Downloads, and any app can be
// picked for a device by hand (right-click).
namespace InterfaceEditor
{
    struct App
    {
        juce::String shortName;     // on the button: "VOLT", "FOCUSRITE"
        juce::String fullName;      // in the tooltip and menu
        juce::File executable;      // empty: the ASIO driver's control panel
    };

    // What to open for this device (nothing found: shortName is empty).
    App findFor (juce::AudioIODevice*);
    App findFor (const juce::String& deviceName, bool hasControlPanel);   // (and for tests, without the hardware)

    // Every app found for the device (the Eleven Rack has Avid's editor, Eleven
    // Edit and the driver's panel), the default first.
    juce::Array<App> findAllFor (const juce::String& deviceName);

    // Where to put interface software that has no installer (just an .exe):
    // %APPDATA%/Tonematic/Interface Apps. Known apps are also found on the
    // Desktop and in Downloads.
    juce::File getAppsFolder();

    // The app the user picked for a device (right-click > Choose App...),
    // kept in %APPDATA%/Tonematic/InterfaceApps.json; empty to forget it.
    juce::File getChosenApp (const juce::String& deviceName);
    void setChosenApp (const juce::String& deviceName, const juce::File& app);

    // The app's icon (Windows); empty if it has none.
    juce::Image iconFor (const juce::File& executable, int size);

    class Button : public juce::Component,
                   public juce::SettableTooltipClient,
                   private juce::Timer
    {
    public:
        // Asked every couple of seconds: the device in use now.
        std::function<juce::AudioIODevice*()> currentDevice;
        std::function<void()> onAudioSettings;   // right-click menu
        std::function<void()> onAvailabilityChanged;   // the toolbar relays out

        Button();
        bool isAvailable() const   { return app.shortName.isNotEmpty(); }

        void paint (juce::Graphics&) override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseUp (const juce::MouseEvent&) override;
        void mouseEnter (const juce::MouseEvent&) override   { repaint(); }
        void mouseExit (const juce::MouseEvent&) override    { repaint(); }

        void open();

    private:
        App app;
        juce::Image icon;
        juce::String lastDeviceName;
        bool pressed = false;

        std::shared_ptr<juce::FileChooser> chooser;

        void chooseApp (const juce::String& deviceName);
        void timerCallback() override;
        void refresh (bool force);
    };
}
