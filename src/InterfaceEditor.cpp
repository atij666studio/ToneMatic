#include "InterfaceEditor.h"
#include "pt/PTColours.h"

#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
 #include <shellapi.h>
 #pragma comment (lib, "shell32.lib")
 #pragma comment (lib, "gdi32.lib")
 #pragma comment (lib, "user32.lib")
#endif

namespace InterfaceEditor
{
juce::File getAppsFolder()
{
    return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("ToneMatic").getChildFile ("Interface Apps");
}

namespace
{
    // The user's picks, device name -> app, as JSON beside the settings.
    juce::File choicesFile()
    {
        return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("ToneMatic").getChildFile ("InterfaceApps.json");
    }
}

juce::File getChosenApp (const juce::String& deviceName)
{
    auto json = juce::JSON::parse (choicesFile());
    auto path = json.getProperty (juce::Identifier (deviceName.isEmpty() ? juce::String ("_") : deviceName), {}).toString();
    return path.isNotEmpty() ? juce::File (path) : juce::File();
}

void setChosenApp (const juce::String& deviceName, const juce::File& app)
{
    auto json = juce::JSON::parse (choicesFile());
    auto* obj = json.getDynamicObject();
    juce::DynamicObject::Ptr fresh;

    if (obj == nullptr)
    {
        fresh = new juce::DynamicObject();
        obj = fresh.get();
        json = juce::var (fresh.get());
    }

    if (app == juce::File())
        obj->removeProperty (juce::Identifier (deviceName));
    else
        obj->setProperty (juce::Identifier (deviceName), app.getFullPathName());

    choicesFile().getParentDirectory().createDirectory();
    choicesFile().replaceWithText (juce::JSON::toString (json));
}

namespace
{
    // Where a maker's software lives: a folder (under Program Files, or
    // Program Files (x86) with an "x86:" prefix, the user's own programs --
    // %LOCALAPPDATA%/Programs -- with "local:") and the file to look for in
    // it (a wildcard, searched a few levels down).
    struct Place { const char* folder; const char* file; };

    struct Maker
    {
        std::initializer_list<const char*> deviceWords;   // any of these in the device's name
        const char* shortName;
        const char* fullName;
        std::initializer_list<Place> places;              // first found wins
    };

    const Maker makers[] =
    {
        { { "Volt" }, "VOLT", "UA Volt Driver Control Panel",
          { { "Universal Audio/Volt Driver", "UniversalAudioUsbAudioCpl.exe" } } },
        { { "Apollo", "Arrow", "Universal Audio", "UAD" }, "UA", "UA Console",
          { { "Universal Audio", "UA Connect.exe" }, { "x86:Universal Audio/Powered Plugins", "Console.exe" },
            { "Universal Audio", "Console.exe" }, { "x86:Universal Audio/Powered Plugins", "UADPerfMon.exe" } } },
        { { "Focusrite", "Scarlett", "Clarett", "Vocaster", "Saffire" }, "FOCUSRITE", "Focusrite Control",
          { { "Focusrite/Focusrite Control 2", "Focusrite Control 2.exe" }, { "Focusrite/Focusrite Control", "Focusrite Control.exe" },
            { "Focusrite", "Vocaster Hub.exe" }, { "Focusrite", "*Control*.exe" } } },
        { { "Blackstar" }, "POLAR", "Blackstar Polar Control",
          { { "user:", "Polar*.exe" }, { "Blackstar Amplification", "Polar*.exe" } } },
        { { "Blackstar" }, "ARCHITECT", "Blackstar Architect",
          { { "user:", "*Architect*.exe" }, { "Blackstar Amplification", "*Architect*.exe" }, { "x86:Blackstar Amplification", "*Architect*.exe" } } },
        { { "Blackstar" }, "BLACKSTAR", "Blackstar USB Audio Control Panel",
          { { "Blackstar Amplification", "*UsbAudioCpl.exe" } } },
        { { "TONEX", "IK Multimedia", "AXE I/O", "iRig", "IK " }, "IK", "IK Multimedia USB Audio Control Panel",
          { { "IK Multimedia", "*UsbAudio*Cpl.exe" } } },
        { { "RME", "Fireface", "Babyface", "UFX", "Digiface", "MADIface", "UCX" }, "TOTALMIX", "RME TotalMix FX",
          { { "RME", "TotalMixFX.exe" }, { "x86:RME", "TotalMixFX.exe" } } },
        { { "MOTU" }, "MOTU", "MOTU Pro Audio Control",
          { { "MOTU", "*Control*.exe" }, { "x86:MOTU", "*Control*.exe" } } },
        { { "Steinberg", "Yamaha", "UR22", "UR44", "UR-RT", "UR816" }, "dspMixFx", "Steinberg dspMixFx",
          { { "Steinberg", "dspMixFx*.exe" }, { "x86:Steinberg", "dspMixFx*.exe" }, { "Yamaha", "dspMixFx*.exe" } } },
        { { "PreSonus", "Studio 24", "Studio 26", "Studio 68", "Quantum" }, "PRESONUS", "PreSonus Universal Control",
          { { "PreSonus/Universal Control", "Universal Control.exe" }, { "PreSonus", "Universal Control*.exe" } } },
        { { "Audient", "iD4", "iD14", "iD22", "iD44", "EVO" }, "AUDIENT", "Audient iD",
          { { "Audient", "iD.exe" }, { "Audient", "EVO.exe" }, { "Audient", "*.exe" } } },
        { { "SSL", "Solid State Logic" }, "SSL 360", "SSL 360",
          { { "Solid State Logic", "SSL 360*.exe" }, { "SSL", "SSL 360*.exe" } } },
        { { "Antelope" }, "ANTELOPE", "Antelope Launcher",
          { { "Antelope Audio", "*Launcher*.exe" }, { "x86:Antelope Audio", "*Launcher*.exe" } } },
        { { "Apogee" }, "APOGEE", "Apogee Control",
          { { "Apogee", "*Control*.exe" } } },
        { { "AudioFuse", "Arturia" }, "AUDIOFUSE", "AudioFuse Control Center",
          { { "Arturia", "AudioFuse Control Center*.exe" } } },
        // Avid's Eleven Rack Editor, Eleven Edit (a third-party editor, in the
        // user's own programs) and the driver's own Control Panel (Avid's
        // driver installs only Panel.exe) -- the first found is the button's.
        { { "Eleven Rack" }, "ELEVEN", "Eleven Rack Editor",
          { { "Avid/Eleven Rack Editor", "ElevenRackEditor.exe" }, { "x86:Avid/Eleven Rack Editor", "ElevenRackEditor.exe" },
            { "x86:Avid", "Eleven*Rack*Editor*.exe" }, { "Avid", "Eleven*Rack*Editor*.exe" } } },
        { { "Eleven Rack" }, "ELEVEN", "Eleven Edit",
          { { "local:Eleven Edit", "Eleven Edit.exe" }, { "Eleven Edit", "Eleven Edit.exe" } } },
        { { "Eleven Rack" }, "ELEVEN", "Eleven Rack Control Panel",
          { { "x86:Avid/Eleven Rack", "Panel.exe" }, { "Avid/Eleven Rack", "Panel.exe" } } },
        { { "Komplete Audio", "Native Instruments", "Traktor Audio" }, "NI", "Native Instruments Control Panel",
          { { "Native Instruments", "*Control Panel*.exe" } } },
        { { "Behringer", "UMC", "UPHORIA" }, "BEHRINGER", "Behringer USB Audio Control Panel",
          { { "Behringer", "*Cpl.exe" }, { "BEHRINGER", "*Cpl.exe" } } },
        { { "Zoom" }, "ZOOM", "ZOOM Control Panel",
          { { "ZOOM", "*Control*.exe" } } },
        { { "Line 6", "POD", "Helix", "HX Stomp" }, "LINE 6", "Line 6 Audio-MIDI Devices",
          { { "Line6", "*Audio-MIDI*.exe" }, { "x86:Line6", "*Audio-MIDI*.exe" } } },
    };

    juce::File programFiles (bool x86)
    {
        return juce::File::getSpecialLocation (x86 ? juce::File::globalApplicationsDirectoryX86
                                                   : juce::File::globalApplicationsDirectory);
    }

    // The first file matching the pattern up to four folders down.
    juce::File findIn (const juce::File& folder, const juce::String& pattern, int depth = 4)
    {
        if (! folder.isDirectory())
            return {};

        for (auto& f : folder.findChildFiles (juce::File::findFiles, false, pattern))
            if (! f.getFileName().containsIgnoreCase ("unins") && ! f.getFileName().containsIgnoreCase ("setup"))
                return f;

        if (depth > 0)
            for (auto& sub : folder.findChildFiles (juce::File::findDirectories, false))
                if (auto f = findIn (sub, pattern, depth - 1); f.existsAsFile())
                    return f;

        return {};
    }

    // Software that comes as a bare .exe (no installer) lives wherever the
    // user put it: ToneMatic's Interface Apps folder (searched two folders
    // down), or straight on the Desktop or in Downloads.
    juce::File findInUserFolders (const juce::String& pattern)
    {
        if (auto f = findIn (getAppsFolder(), pattern, 2); f.existsAsFile())
            return f;

        for (auto& folder : { juce::File::getSpecialLocation (juce::File::userDesktopDirectory),
                              juce::File::getSpecialLocation (juce::File::userHomeDirectory).getChildFile ("Downloads") })
            if (auto f = findIn (folder, pattern, 0); f.existsAsFile())
                return f;

        return {};
    }

    juce::File find (const Place& place)
    {
        juce::String folder (place.folder);

        if (folder == "user:")
            return findInUserFolders (place.file);

        if (folder.startsWith ("local:"))
            return findIn (juce::File::getSpecialLocation (juce::File::windowsLocalAppData).getChildFile ("Programs")
                               .getChildFile (folder.substring (6)), place.file, 1);

        const bool x86 = folder.startsWith ("x86:");
        return findIn (programFiles (x86).getChildFile (x86 ? folder.substring (4) : folder), place.file);
    }

    // A driver made with the common USB audio driver kit installs a
    // "<Maker>UsbAudioCpl.exe": look for one in a folder named after the
    // device's first word.
    juce::File findDriverPanel (const juce::String& deviceName)
    {
        const auto firstWord = deviceName.upToFirstOccurrenceOf (" ", false, false).trim();

        if (firstWord.length() < 3)
            return {};

        for (auto x86 : { false, true })
            for (auto& dir : programFiles (x86).findChildFiles (juce::File::findDirectories, false, firstWord + "*"))
                if (auto f = findIn (dir, "*Cpl.exe"); f.existsAsFile())
                    return f;

        return {};
    }
}

App findFor (juce::AudioIODevice* device)
{
    if (device == nullptr)
        return {};

    return findFor (device->getName(), device->hasControlPanel());
}

App findFor (const juce::String& name, bool hasControlPanel)
{
    // The user's own pick for this device comes first.
    if (auto chosen = getChosenApp (name); chosen.existsAsFile())
        return { chosen.getFileNameWithoutExtension().upToFirstOccurrenceOf (" ", false, false).toUpperCase(),
                 chosen.getFileNameWithoutExtension(), chosen };

    for (auto& maker : makers)
    {
        bool matches = false;

        for (auto* w : maker.deviceWords)
            matches = matches || name.containsIgnoreCase (w);

        if (! matches)
            continue;

        for (auto& place : maker.places)
            if (auto f = find (place); f.existsAsFile())
                return { maker.shortName, maker.fullName, f };
    }

    // Anything in the Interface Apps folder named after the device's maker.
    if (const auto maker = name.upToFirstOccurrenceOf (" ", false, false).trim(); maker.length() >= 3)
        if (auto f = findIn (getAppsFolder(), "*" + maker + "*.exe", 2); f.existsAsFile())
            return { maker.toUpperCase(), f.getFileNameWithoutExtension(), f };

    if (auto f = findDriverPanel (name); f.existsAsFile())
        return { name.upToFirstOccurrenceOf (" ", false, false).toUpperCase(), name + " Control Panel", f };

    if (hasControlPanel)
        return { "DRIVER", name + " driver settings", {} };

    return {};
}

juce::Array<App> findAllFor (const juce::String& name)
{
    juce::Array<App> apps;
    auto add = [&apps] (const App& app)
    {
        for (auto& a : apps)
            if (a.executable == app.executable)
                return;

        apps.add (app);
    };

    if (auto first = findFor (name, false); first.executable.existsAsFile())
        add (first);

    for (auto& maker : makers)
    {
        bool matches = false;

        for (auto* w : maker.deviceWords)
            matches = matches || name.containsIgnoreCase (w);

        if (matches)
            for (auto& place : maker.places)
                if (auto f = find (place); f.existsAsFile())
                {
                    add ({ maker.shortName, maker.fullName, f });
                    break;
                }
    }

    return apps;
}

juce::Image iconFor (const juce::File& executable, int size)
{
   #if JUCE_WINDOWS
    if (! executable.existsAsFile())
        return {};

    HICON icon = nullptr;

    if (ExtractIconExW (executable.getFullPathName().toWideCharPointer(), 0, &icon, nullptr, 1) == 0 || icon == nullptr)
        return {};

    juce::Image result;
    ICONINFO info {};

    if (GetIconInfo (icon, &info) && info.hbmColor != nullptr)
    {
        BITMAP bm {};
        GetObject (info.hbmColor, sizeof (bm), &bm);
        const int w = bm.bmWidth, h = bm.bmHeight;

        BITMAPINFO bi {};
        bi.bmiHeader.biSize = sizeof (BITMAPINFOHEADER);
        bi.bmiHeader.biWidth = w;
        bi.bmiHeader.biHeight = -h;   // top-down
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        bi.bmiHeader.biCompression = BI_RGB;

        std::vector<juce::uint32> pixels ((size_t) (w * h));
        std::vector<juce::uint32> mask ((size_t) (w * h));
        auto dc = GetDC (nullptr);
        GetDIBits (dc, info.hbmColor, 0, (UINT) h, pixels.data(), &bi, DIB_RGB_COLORS);

        if (info.hbmMask != nullptr)
            GetDIBits (dc, info.hbmMask, 0, (UINT) h, mask.data(), &bi, DIB_RGB_COLORS);

        ReleaseDC (nullptr, dc);

        // Old icons have no alpha channel: the mask says what's transparent.
        const bool hasAlpha = std::any_of (pixels.begin(), pixels.end(), [] (juce::uint32 p) { return (p >> 24) != 0; });
        result = juce::Image (juce::Image::ARGB, w, h, true);

        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
            {
                auto p = pixels[(size_t) (y * w + x)];

                if (! hasAlpha)
                    p = (mask[(size_t) (y * w + x)] & 0xffffff) != 0 ? 0u : (p | 0xff000000u);

                result.setPixelAt (x, y, juce::Colour (p));
            }
    }

    if (info.hbmColor != nullptr) DeleteObject (info.hbmColor);
    if (info.hbmMask != nullptr)  DeleteObject (info.hbmMask);
    DestroyIcon (icon);

    return result.isValid() ? result.rescaled (size, size, juce::Graphics::highResamplingQuality) : result;
   #else
    juce::ignoreUnused (executable, size);
    return {};
   #endif
}

//==============================================================================
Button::Button()
{
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
    startTimer (2000);
}

void Button::timerCallback()   { refresh (false); }

void Button::refresh (bool force)
{
    auto* device = currentDevice ? currentDevice() : nullptr;
    const auto name = device != nullptr ? device->getName() : juce::String();

    if (! force && name == lastDeviceName)
        return;

    lastDeviceName = name;
    const bool wasAvailable = isAvailable();
    app = findFor (device);
    icon = iconFor (app.executable, 64);

    setTooltip (! isAvailable() ? juce::String()
                : "Open " + app.fullName + " (" + name + ")" + juce::newLine + "Right-click for the driver's settings");

    if (wasAvailable != isAvailable() && onAvailabilityChanged)
        onAvailabilityChanged();

    repaint();
}

void Button::paint (juce::Graphics& g)
{
    if (! isAvailable())
        return;

    auto r = getLocalBounds().toFloat().reduced (1.0f);
    const bool over = isMouseOver();

    g.setColour (pressed ? PT::toolSelected.darker (0.3f) : over ? PT::buttonFace.brighter (0.15f) : PT::buttonFace);
    g.fillRoundedRectangle (r, 3.0f);
    g.setColour (juce::Colours::black.withAlpha (0.4f));
    g.drawRoundedRectangle (r.reduced (0.5f), 3.0f, 1.0f);

    auto text = r.removeFromBottom (13.0f);
    auto iconArea = r.reduced (2.0f, 2.0f);

    if (icon.isValid())
    {
        const auto side = juce::jmin (iconArea.getWidth(), iconArea.getHeight());
        g.drawImage (icon, iconArea.withSizeKeepingCentre (side, side), juce::RectanglePlacement::centred);
    }
    else
    {
        // No icon: a little interface -- a box with two knobs.
        auto box = iconArea.withSizeKeepingCentre (juce::jmin (26.0f, iconArea.getWidth()), juce::jmin (14.0f, iconArea.getHeight()));
        g.setColour (PT::textSecondary);
        g.drawRoundedRectangle (box, 2.0f, 1.2f);
        g.fillEllipse (juce::Rectangle<float> (5.0f, 5.0f).withCentre ({ box.getX() + box.getWidth() * 0.3f, box.getCentreY() }));
        g.fillEllipse (juce::Rectangle<float> (5.0f, 5.0f).withCentre ({ box.getX() + box.getWidth() * 0.7f, box.getCentreY() }));
    }

    g.setColour (over ? PT::textPrimary : PT::textSecondary);
    g.setFont (juce::Font (juce::FontOptions (10.0f, juce::Font::bold)));
    g.drawFittedText (app.shortName, text.toNearestInt(), juce::Justification::centred, 1, 0.6f);
}

void Button::mouseDown (const juce::MouseEvent& e)
{
    if (! isAvailable())
        return;

    if (e.mods.isPopupMenu())
    {
        auto* device = currentDevice ? currentDevice() : nullptr;
        juce::PopupMenu m;
        m.addSectionHeader (device != nullptr ? device->getName() : juce::String ("No audio device"));
        m.addItem (1, "Open " + app.fullName, app.executable.existsAsFile() || app.executable == juce::File());

        // More than one app for this interface: each one, and which the button opens.
        const auto all = device != nullptr ? findAllFor (device->getName()) : juce::Array<App>();
        juce::PopupMenu defaults;

        for (int i = 0; i < all.size(); ++i)
        {
            if (all[i].executable != app.executable)
                m.addItem (100 + i, "Open " + all[i].fullName);

            defaults.addItem (200 + i, all[i].fullName, true, all[i].executable == app.executable);
        }

        if (all.size() > 1)
            m.addSubMenu ("The Button Opens", defaults);

        if (device != nullptr && device->hasControlPanel() && app.executable != juce::File())
            m.addItem (2, "Driver Settings (ASIO control panel)...");

        m.addSeparator();
        m.addItem (5, "Choose App for This Interface...");

        if (device != nullptr && getChosenApp (device->getName()) != juce::File())
            m.addItem (6, "Find It Automatically Again");

        m.addItem (7, "Show Interface Apps Folder");
        m.addSeparator();
        m.addItem (3, "Audio Settings...");
        m.addItem (4, "Look Again (installed something new?)");

        juce::Component::SafePointer<Button> sp (this);
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this), [sp, all] (int r)
        {
            if (sp == nullptr)
                return;

            auto* d = sp->currentDevice ? sp->currentDevice() : nullptr;

            if (juce::isPositiveAndBelow (r - 100, all.size()))
            {
                if (! all[r - 100].executable.startAsProcess())
                    juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, all[r - 100].fullName,
                                                            "Couldn't start " + all[r - 100].executable.getFullPathName());
                return;
            }

            if (juce::isPositiveAndBelow (r - 200, all.size()) && d != nullptr)
            {
                setChosenApp (d->getName(), all[r - 200].executable);
                sp->refresh (true);
                return;
            }

            if (r == 1)                    sp->open();
            else if (r == 2 && d != nullptr) d->showControlPanel();
            else if (r == 3 && sp->onAudioSettings) sp->onAudioSettings();
            else if (r == 4)               sp->refresh (true);
            else if (r == 5 && d != nullptr) sp->chooseApp (d->getName());
            else if (r == 6 && d != nullptr) { setChosenApp (d->getName(), {}); sp->refresh (true); }
            else if (r == 7)               { getAppsFolder().createDirectory(); getAppsFolder().startAsProcess(); }
        });
        return;
    }

    pressed = true;
    repaint();
}

void Button::mouseUp (const juce::MouseEvent& e)
{
    if (! pressed)
        return;

    pressed = false;
    repaint();

    if (getLocalBounds().contains (e.getPosition()))
        open();
}

void Button::chooseApp (const juce::String& deviceName)
{
    chooser = std::make_shared<juce::FileChooser> ("The software for " + deviceName,
                                                   juce::File::getSpecialLocation (juce::File::userDesktopDirectory), "*.exe");
    juce::Component::SafePointer<Button> sp (this);

    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                          [sp, deviceName] (const juce::FileChooser& fc)
    {
        if (sp == nullptr || ! fc.getResult().existsAsFile())
            return;

        setChosenApp (deviceName, fc.getResult());
        sp->refresh (true);
    });
}

void Button::open()
{
    if (app.executable.existsAsFile())
    {
        if (! app.executable.startAsProcess())
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, app.fullName,
                                                    "Couldn't start " + app.executable.getFullPathName());
        return;
    }

    if (auto* device = currentDevice ? currentDevice() : nullptr)
        if (device->hasControlPanel())
            device->showControlPanel();
}
}
