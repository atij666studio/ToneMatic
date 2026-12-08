// TonematicSetup: ToneMatic's Windows installer and uninstaller, in one exe.
//
// tools/package-windows.ps1 appends the app (a zip of the package folder) to
// this exe, then a trailer: the zip's length (8 bytes) and "TMSETUP1". Run
// with that payload it installs: unpacks the app into a folder (per user by
// default, %LOCALAPPDATA%\Programs\Tonematic -- no admin rights needed),
// writes "Uninstall Tonematic.exe" there (itself, without the payload),
// makes Start Menu and desktop shortcuts, registers ToneMatic in Settings >
// Apps, and can open .tracktionedit sessions with it. Run without a payload
// (or with --uninstall) it uninstalls: the folder, the shortcuts and the
// registry entries; your settings and downloaded sounds only if asked.

#include <JuceHeader.h>

#ifndef NOMINMAX
 #define NOMINMAX
#endif
#include <windows.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <tlhelp32.h>
#pragma comment (lib, "ole32.lib")
#pragma comment (lib, "shell32.lib")
#pragma comment (lib, "uuid.lib")

namespace
{
    const char* const magic = "TMSETUP1";
    const juce::String uninstallKey = "HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\Tonematic\\";
    const juce::Colour bg (0xff1e1f22), panel (0xff2a2c30), ink (0xffe8e6df), dim (0xff9da0a6), accent (0xffffb02e);

    juce::File self()   { return juce::File::getSpecialLocation (juce::File::currentExecutableFile); }

    // The appended app: where the zip starts and how long it is (0 when there's none).
    std::pair<juce::int64, juce::int64> findPayload()
    {
        juce::FileInputStream in (self());

        if (! in.openedOk() || in.getTotalLength() < 32)
            return { 0, 0 };

        in.setPosition (in.getTotalLength() - 16);
        const auto length = in.readInt64();
        char tag[8];
        in.read (tag, 8);

        if (std::memcmp (tag, magic, 8) != 0 || length <= 0 || length > in.getTotalLength())
            return { 0, 0 };

        return { in.getTotalLength() - 16 - length, length };
    }

    juce::File defaultFolder()
    {
        const auto previous = juce::WindowsRegistry::getValue (uninstallKey + "InstallLocation");

        if (previous.isNotEmpty())
            return juce::File (previous);

        return juce::File::getSpecialLocation (juce::File::windowsLocalAppData).getChildFile ("Programs").getChildFile ("ToneMatic");
    }

    juce::File startMenuFolder()
    {
        return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
                   .getChildFile ("Microsoft\\Windows\\Start Menu\\Programs\\Tonematic");
    }

    juce::File desktopShortcut()   { return juce::File::getSpecialLocation (juce::File::userDesktopDirectory).getChildFile ("ToneMatic.lnk"); }

    bool makeShortcut (const juce::File& target, const juce::File& link, const juce::String& description, const juce::String& arguments = {})
    {
        link.getParentDirectory().createDirectory();
        CoInitializeEx (nullptr, COINIT_APARTMENTTHREADED);
        IShellLinkW* shellLink = nullptr;
        bool ok = false;

        if (SUCCEEDED (CoCreateInstance (CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW, (void**) &shellLink)))
        {
            shellLink->SetPath (target.getFullPathName().toWideCharPointer());
            shellLink->SetWorkingDirectory (target.getParentDirectory().getFullPathName().toWideCharPointer());
            shellLink->SetDescription (description.toWideCharPointer());
            shellLink->SetArguments (arguments.toWideCharPointer());
            shellLink->SetIconLocation (target.getFullPathName().toWideCharPointer(), 0);
            IPersistFile* file = nullptr;

            if (SUCCEEDED (shellLink->QueryInterface (IID_IPersistFile, (void**) &file)))
            {
                ok = SUCCEEDED (file->Save (link.getFullPathName().toWideCharPointer(), TRUE));
                file->Release();
            }

            shellLink->Release();
        }

        return ok;
    }

    // Any Tonematic.exe running (it has to be closed to be replaced).
    bool tonematicIsRunning()
    {
        bool found = false;
        auto snapshot = CreateToolhelp32Snapshot (TH32CS_SNAPPROCESS, 0);

        if (snapshot == INVALID_HANDLE_VALUE)
            return false;

        PROCESSENTRY32W entry {};
        entry.dwSize = sizeof (entry);

        for (auto more = Process32FirstW (snapshot, &entry); more; more = Process32NextW (snapshot, &entry))
            if (juce::String (entry.szExeFile).equalsIgnoreCase ("Tonematic.exe"))
                found = true;

        CloseHandle (snapshot);
        return found;
    }

    void notifyShell()   { SHChangeNotify (SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr); }

    //==============================================================================
    // The installing itself, on its own thread.
    class Installer : public juce::Thread
    {
    public:
        Installer (juce::File folder, bool desktop, bool associate, std::function<void (juce::String)> finished)
            : Thread ("Install"), dest (std::move (folder)), wantDesktop (desktop), wantAssociation (associate), done (std::move (finished)) {}

        ~Installer() override   { stopThread (10000); }

        std::atomic<float> progress { 0.0f };
        juce::String version { "0.1.1" };
        std::atomic<bool> finishedOk { false };

        void run() override
        {
            const auto error = install();
            finishedOk = error.isEmpty();
            if (done)   // (none in silent mode: nothing to tell)
                juce::MessageManager::callAsync ([this, error] { done (error); });
        }

    private:
        juce::File dest;
        bool wantDesktop, wantAssociation;
        std::function<void (juce::String)> done;

        juce::String install()
        {
            const auto [start, length] = findPayload();

            if (length <= 0)
                return "This Setup has no ToneMatic inside it (it's the uninstaller).";

            if (! dest.createDirectory())
                return "Couldn't make " + dest.getFullPathName() + ". Pick a folder you can write to (or run Setup as administrator).";

            juce::ZipFile zip (std::make_unique<juce::SubregionStream> (new juce::FileInputStream (self()), start, length, true));

            if (zip.getNumEntries() == 0)
                return "The package inside Setup is damaged.";

            // The package's top folder ("Tonematic-0.1.0-win64/") names the version; it isn't kept.
            // (Windows' own zipping writes backslashes.)
            const auto top = zip.getEntry (0)->filename.replaceCharacter ('\\', '/').upToFirstOccurrenceOf ("/", false, false);
            if (top.startsWith ("Tonematic-"))
                version = top.fromFirstOccurrenceOf ("Tonematic-", false, false).upToLastOccurrenceOf ("-win", false, false);

            juce::int64 total = 0, written = 0;

            for (int i = 0; i < zip.getNumEntries(); ++i)
                total += zip.getEntry (i)->uncompressedSize;

            for (int i = 0; i < zip.getNumEntries() && ! threadShouldExit(); ++i)
            {
                const auto* entry = zip.getEntry (i);
                auto relative = entry->filename.replaceCharacter ('\\', '/');

                if (relative.startsWith (top + "/"))
                    relative = relative.substring (top.length() + 1);

                if (relative.isEmpty() || relative.endsWithChar ('/'))
                    continue;

                auto target = dest.getChildFile (relative);
                target.getParentDirectory().createDirectory();
                std::unique_ptr<juce::InputStream> in (zip.createStreamForEntry (i));

                if (in == nullptr)
                    return "Couldn't unpack " + relative;

                target.deleteFile();
                juce::FileOutputStream out (target);

                if (! out.openedOk())
                    return "Couldn't write " + target.getFullPathName() + (relative == "Tonematic.exe" ? " -- is ToneMatic still open?" : "");

                out.writeFromInputStream (*in, -1);
                out.flush();
                written += entry->uncompressedSize;
                progress = total > 0 ? (float) ((double) written / (double) total) * 0.95f : 0.5f;
            }

            if (threadShouldExit())
                return "Cancelled.";

            // The uninstaller: this exe without the app inside it.
            {
                juce::FileInputStream in (self());
                const auto uninstaller = dest.getChildFile ("Uninstall Tonematic.exe");
                uninstaller.deleteFile();
                juce::FileOutputStream out (uninstaller);
                out.writeFromInputStream (in, start);
            }

            const auto exe = dest.getChildFile ("Tonematic.exe");
            makeShortcut (exe, startMenuFolder().getChildFile ("ToneMatic.lnk"), "ToneMatic -- record, edit, mix");
            makeShortcut (dest.getChildFile ("Uninstall Tonematic.exe"), startMenuFolder().getChildFile ("Uninstall ToneMatic.lnk"), "Remove ToneMatic");

            if (dest.getChildFile ("User Guide.html").existsAsFile())
                makeShortcut (dest.getChildFile ("User Guide.html"), startMenuFolder().getChildFile ("ToneMatic User Guide.lnk"), "ToneMatic User Guide");

            if (wantDesktop)
                makeShortcut (exe, desktopShortcut(), "ToneMatic -- record, edit, mix");
            else
                desktopShortcut().deleteFile();

            // Settings > Apps.
            juce::WindowsRegistry::setValue (uninstallKey + "DisplayName", "ToneMatic");
            juce::WindowsRegistry::setValue (uninstallKey + "DisplayVersion", version);
            juce::WindowsRegistry::setValue (uninstallKey + "Publisher", "ATIJ 666 Studio");
            juce::WindowsRegistry::setValue (uninstallKey + "DisplayIcon", exe.getFullPathName() + ",0");
            juce::WindowsRegistry::setValue (uninstallKey + "InstallLocation", dest.getFullPathName());
            juce::WindowsRegistry::setValue (uninstallKey + "UninstallString", "\"" + dest.getChildFile ("Uninstall Tonematic.exe").getFullPathName() + "\" --uninstall");
            juce::WindowsRegistry::setValue (uninstallKey + "EstimatedSize", (juce::uint32) (total / 1024));
            juce::WindowsRegistry::setValue (uninstallKey + "NoModify", (juce::uint32) 1);
            juce::WindowsRegistry::setValue (uninstallKey + "NoRepair", (juce::uint32) 1);

            // Double-clicking a session opens it in ToneMatic.
            if (wantAssociation)
            {
                juce::WindowsRegistry::setValue ("HKEY_CURRENT_USER\\Software\\Classes\\.tracktionedit\\", "Tonematic.Session");
                juce::WindowsRegistry::setValue ("HKEY_CURRENT_USER\\Software\\Classes\\Tonematic.Session\\", "ToneMatic Session");
                juce::WindowsRegistry::setValue ("HKEY_CURRENT_USER\\Software\\Classes\\Tonematic.Session\\DefaultIcon\\", exe.getFullPathName() + ",0");
                juce::WindowsRegistry::setValue ("HKEY_CURRENT_USER\\Software\\Classes\\Tonematic.Session\\shell\\open\\command\\",
                                                 "\"" + exe.getFullPathName() + "\" \"%1\"");
                notifyShell();
            }

            progress = 1.0f;
            return {};
        }
    };

    //==============================================================================
    void uninstall (const juce::File& folder, bool removeUserData)
    {
        for (int attempt = 0; attempt < 20 && folder.isDirectory(); ++attempt)
        {
            folder.deleteRecursively();

            if (folder.isDirectory())
                juce::Thread::sleep (250);
        }

        startMenuFolder().deleteRecursively();
        desktopShortcut().deleteFile();
        juce::WindowsRegistry::deleteKey (uninstallKey.dropLastCharacters (1));

        if (juce::WindowsRegistry::getValue ("HKEY_CURRENT_USER\\Software\\Classes\\.tracktionedit\\") == "Tonematic.Session")
        {
            juce::WindowsRegistry::deleteKey ("HKEY_CURRENT_USER\\Software\\Classes\\.tracktionedit");
            juce::WindowsRegistry::deleteKey ("HKEY_CURRENT_USER\\Software\\Classes\\Tonematic.Session");
            notifyShell();
        }

        if (removeUserData)
            juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("ToneMatic").deleteRecursively();
    }

    //==============================================================================
    class SetupComponent : public juce::Component, private juce::Timer
    {
    public:
        explicit SetupComponent (bool uninstallMode, juce::File uninstallFolder)
            : uninstalling (uninstallMode), folder (uninstallMode ? uninstallFolder : defaultFolder())
        {
            if (auto icon = juce::ImageCache::getFromMemory (BinaryData::tonematic_icon_png, BinaryData::tonematic_icon_pngSize); icon.isValid())
                logo = icon;

            for (auto* b : { &primary, &secondary, &browse })
            {
                b->setColour (juce::TextButton::buttonColourId, panel);
                b->setColour (juce::TextButton::textColourOffId, ink);
                addAndMakeVisible (b);
            }

            primary.setColour (juce::TextButton::buttonColourId, accent.darker (0.2f));
            primary.setColour (juce::TextButton::textColourOffId, juce::Colours::black);

            for (auto* t : { &desktop, &associate, &removeData })
            {
                t->setColour (juce::ToggleButton::textColourId, ink);
                t->setColour (juce::ToggleButton::tickColourId, accent);
                t->setColour (juce::ToggleButton::tickDisabledColourId, dim);
            }

            folderLabel.setColour (juce::Label::textColourId, ink);
            folderLabel.setColour (juce::Label::backgroundColourId, panel);
            folderLabel.setColour (juce::Label::outlineColourId, juce::Colours::white.withAlpha (0.12f));
            folderLabel.setText (folder.getFullPathName(), juce::dontSendNotification);
            folderLabel.setMinimumHorizontalScale (0.6f);

            if (uninstalling)
            {
                primary.setButtonText ("Uninstall");
                secondary.setButtonText ("Cancel");
                addAndMakeVisible (removeData);
                primary.onClick = [this] { runUninstall(); };
            }
            else
            {
                primary.setButtonText ("Install");
                secondary.setButtonText ("Cancel");
                desktop.setToggleState (true, juce::dontSendNotification);
                associate.setToggleState (true, juce::dontSendNotification);
                addAndMakeVisible (folderLabel);
                addAndMakeVisible (desktop);
                addAndMakeVisible (associate);
                browse.onClick = [this] { chooseFolder(); };
                primary.onClick = [this] { runInstall(); };
            }

            browse.setVisible (! uninstalling);
            secondary.onClick = [] { juce::JUCEApplication::getInstance()->systemRequestedQuit(); };
            setSize (640, 430);
        }

        void paint (juce::Graphics& g) override
        {
            g.fillAll (bg);
            auto r = getLocalBounds().reduced (28, 24);
            auto head = r.removeFromTop (72);

            if (logo.isValid())
                g.drawImage (logo, head.removeFromLeft (72).toFloat(), juce::RectanglePlacement::centred);

            head.removeFromLeft (16);
            g.setColour (ink);
            g.setFont (juce::Font (juce::FontOptions (30.0f, juce::Font::bold)).withExtraKerningFactor (0.06f));
            g.drawText ("TONEMATIC", head.removeFromTop (40), juce::Justification::bottomLeft);
            g.setColour (accent);
            g.setFont (juce::Font (juce::FontOptions (13.0f, juce::Font::bold)).withExtraKerningFactor (0.15f));
            g.drawText (uninstalling ? "UNINSTALL" : "SETUP  " + versionText(), head, juce::Justification::topLeft);

            r.removeFromTop (18);
            g.setColour (dim);
            g.setFont (juce::FontOptions (14.0f));
            g.drawFittedText (message, r.removeFromTop (60), juce::Justification::topLeft, 4);

            if (installer != nullptr || finished)
            {
                auto bar = progressArea.toFloat();
                g.setColour (panel);
                g.fillRoundedRectangle (bar, 4.0f);
                g.setColour (accent);
                g.fillRoundedRectangle (bar.withWidth (bar.getWidth() * shownProgress), 4.0f);
            }
        }

        void resized() override
        {
            auto r = getLocalBounds().reduced (28, 24);
            r.removeFromTop (72 + 18 + 64);

            if (! uninstalling)
            {
                auto row = r.removeFromTop (30);
                browse.setBounds (row.removeFromRight (100));
                row.removeFromRight (8);
                folderLabel.setBounds (row);
                r.removeFromTop (14);
                desktop.setBounds (r.removeFromTop (26));
                associate.setBounds (r.removeFromTop (26));
            }
            else
            {
                removeData.setBounds (r.removeFromTop (26));
            }

            r.removeFromTop (12);
            progressArea = r.removeFromTop (10);
            auto buttons = r.removeFromBottom (36);
            primary.setBounds (buttons.removeFromRight (150));
            buttons.removeFromRight (10);
            secondary.setBounds (buttons.removeFromRight (110));
        }

    private:
        bool uninstalling, finished = false;
        juce::File folder;
        juce::Image logo;
        juce::String message;
        juce::TextButton primary, secondary, browse { "Change..." };
        juce::Label folderLabel;
        juce::ToggleButton desktop { "A shortcut on the desktop" }, associate { "Open .tracktionedit sessions with ToneMatic (double-click)" },
                           removeData { "Also remove my settings, downloaded sounds and drum kits (%APPDATA%\\Tonematic)" };
        juce::Rectangle<int> progressArea;
        std::unique_ptr<Installer> installer;
        std::unique_ptr<juce::FileChooser> chooser;
        float shownProgress = 0.0f;

        // The version of the ToneMatic inside (its package folder's name).
        juce::String versionText() const
        {
            const auto [start, length] = findPayload();

            if (length > 0)
            {
                juce::ZipFile zip (std::make_unique<juce::SubregionStream> (new juce::FileInputStream (self()), start, length, true));

                if (zip.getNumEntries() > 0)
                {
                    const auto top = zip.getEntry (0)->filename.replaceCharacter ('\\', '/').upToFirstOccurrenceOf ("/", false, false);

                    if (top.startsWith ("Tonematic-"))
                        return top.fromFirstOccurrenceOf ("Tonematic-", false, false).upToLastOccurrenceOf ("-win", false, false);
                }
            }

            return {};
        }

        void visibilityChanged() override
        {
            if (message.isEmpty())
            {
                message = uninstalling ? "Removes ToneMatic from " + folder.getFullPathName() + ", its shortcuts and its entry in Settings > Apps. "
                                         "Your sessions are never touched."
                                       : "Installs ToneMatic for you (no administrator rights needed), with Start Menu and desktop shortcuts. "
                                         "Your sessions, settings and sound library stay where they are; installing again over it updates it.";
                repaint();
            }
        }

        void chooseFolder()
        {
            chooser = std::make_unique<juce::FileChooser> ("Install ToneMatic in", folder.getParentDirectory());
            chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories, [this] (const juce::FileChooser& fc)
            {
                if (fc.getResult() != juce::File())
                {
                    folder = fc.getResult().getFileName().equalsIgnoreCase ("ToneMatic") ? fc.getResult() : fc.getResult().getChildFile ("ToneMatic");
                    folderLabel.setText (folder.getFullPathName(), juce::dontSendNotification);
                }
            });
        }

        void runInstall()
        {
            if (finished)   // "Launch ToneMatic"
            {
                folder.getChildFile ("Tonematic.exe").startAsProcess();
                juce::JUCEApplication::getInstance()->systemRequestedQuit();
                return;
            }

            if (tonematicIsRunning())
            {
                message = "ToneMatic is open -- save your work and close it, then press Install again.";
                repaint();
                return;
            }

            primary.setEnabled (false);
            browse.setEnabled (false);
            desktop.setEnabled (false);
            associate.setEnabled (false);
            message = "Installing into " + folder.getFullPathName() + "...";
            installer = std::make_unique<Installer> (folder, desktop.getToggleState(), associate.getToggleState(), [this] (juce::String error)
            {
                finished = error.isEmpty();
                stopTimer();
                shownProgress = finished ? 1.0f : shownProgress;
                message = finished ? "ToneMatic " + installer->version + " is installed. It's in the Start Menu" + juce::String (desktop.getToggleState() ? " and on the desktop" : "")
                                     + ".\n\nFirst time on this computer: View > Audio Settings picks your interface; the Sound Library and recorded "
                                       "drum kits download from inside the app."
                                   : "Not installed: " + error;
                primary.setEnabled (true);
                primary.setButtonText (finished ? "Launch ToneMatic" : "Try Again");
                secondary.setButtonText ("Close");
                repaint();
            });
            installer->startThread();
            startTimerHz (20);
        }

        void runUninstall()
        {
            if (finished)
            {
                juce::JUCEApplication::getInstance()->systemRequestedQuit();
                return;
            }

            if (tonematicIsRunning())
            {
                message = "ToneMatic is open -- close it, then press Uninstall again.";
                repaint();
                return;
            }

            uninstall (folder, removeData.getToggleState());
            finished = true;
            message = folder.isDirectory() ? "Mostly removed -- some files in " + folder.getFullPathName() + " were in use; delete the folder after a restart."
                                           : "ToneMatic has been removed." + juce::String (removeData.getToggleState() ? "" : " Your settings and sounds are kept, for next time.");
            primary.setButtonText ("Close");
            removeData.setEnabled (false);
            secondary.setVisible (false);
            repaint();
        }

        void timerCallback() override
        {
            if (installer != nullptr)
                shownProgress = installer->progress.load();

            repaint (progressArea);
        }
    };

    class SetupWindow : public juce::DocumentWindow
    {
    public:
        SetupWindow (const juce::String& title, juce::Component* content)
            : DocumentWindow (title, bg, DocumentWindow::closeButton | DocumentWindow::minimiseButton)
        {
            setUsingNativeTitleBar (true);
            setContentOwned (content, true);
            centreWithSize (getWidth(), getHeight());
            setVisible (true);
        }

        void closeButtonPressed() override   { juce::JUCEApplication::getInstance()->systemRequestedQuit(); }
    };
}

//==============================================================================
class SetupApplication : public juce::JUCEApplication
{
public:
    const juce::String getApplicationName() override       { return "ToneMatic Setup"; }
    const juce::String getApplicationVersion() override    { return JUCE_APPLICATION_VERSION_STRING; }
    bool moreThanOneInstanceAllowed() override             { return true; }   // (the uninstaller relaunches itself from temp)

    void initialise (const juce::String& commandLine) override
    {
        const auto args = juce::StringArray::fromTokens (commandLine, true);
        const bool hasPayload = findPayload().second > 0;
        bool uninstallMode = args.contains ("--uninstall") || ! hasPayload;

        // The uninstaller can't delete itself while it runs from the folder:
        // it runs a copy of itself from the temp folder instead.
        juce::File folder = defaultFolder();

        if (args.contains ("--folder"))
            folder = juce::File (args[args.indexOf ("--folder") + 1].unquoted());

        if (uninstallMode && ! args.contains ("--from-temp") && self().isAChildOf (folder))
        {
            auto copy = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ToneMatic Uninstall.exe");
            copy.deleteFile();

            if (self().copyFileTo (copy))
            {
                MoveFileExW (copy.getFullPathName().toWideCharPointer(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);   // (gone after the next restart)
                juce::StringArray command { copy.getFullPathName(), "--uninstall", "--from-temp", "--folder", folder.getFullPathName(),
                                            "--parent", juce::String ((int) GetCurrentProcessId()) };

                for (auto* flag : { "--silent", "--remove-user-data" })
                    if (args.contains (flag))
                        command.add (flag);

                juce::ChildProcess child;

                if (child.start (command, 0))
                {
                    quit();   // (the copy waits for this one to close, then removes the folder; it logs the outcome)
                    return;
                }
            }
        }

        // --silent: no window (scripted installs, and testing): installs into
        // --folder (or the default) with the shortcuts and registration --
        // --no-desktop / --no-association leave those out -- or uninstalls
        // (--uninstall, --remove-user-data). The outcome goes to
        // %TEMP%	onematic-setup.log; the exit code is 0 on success.
        // Started by the uninstaller in the folder: wait for it to close first.
        if (args.contains ("--parent"))
            if (auto parent = OpenProcess (SYNCHRONIZE, FALSE, (DWORD) args[args.indexOf ("--parent") + 1].getIntValue()))
            {
                WaitForSingleObject (parent, 15000);
                CloseHandle (parent);
            }

        if (args.contains ("--silent"))
        {
            juce::String result;

            if (uninstallMode)
            {
                uninstall (folder, args.contains ("--remove-user-data"));
                result = folder.isDirectory() ? "uninstall: some files left in " + folder.getFullPathName() : "uninstalled";
            }
            else
            {
                Installer installer (folder, ! args.contains ("--no-desktop"), ! args.contains ("--no-association"), {});
                installer.startThread();
                installer.waitForThreadToExit (-1);
                result = installer.finishedOk ? "installed " + installer.version + " in " + folder.getFullPathName()
                                              : juce::String ("install FAILED");
            }

            juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("tonematic-setup.log").replaceWithText (result);
            setApplicationReturnValue (result.startsWith ("install") && ! result.contains ("FAILED") || result == "uninstalled" ? 0 : 1);
            quit();
            return;
        }

        window = std::make_unique<SetupWindow> (uninstallMode ? "Uninstall ToneMatic" : "ToneMatic Setup", new SetupComponent (uninstallMode, folder));
    }

    void shutdown() override   { window = nullptr; }

private:
    std::unique_ptr<SetupWindow> window;
};

START_JUCE_APPLICATION (SetupApplication)
