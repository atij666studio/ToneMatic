#include "CrashLog.h"
#include <JuceHeader.h>
#include "MainComponent.h"
#include "StartupProfile.h"
#include "StartWindow.h"
#include "UpdateCheck.h"
#include "Accessibility.h"
#include "Language.h"
#include "Translations.h"
#include "MainMenuBar.h"
#include "pt/PTLookAndFeel.h"
#include "Themes.h"
#include "Branding.h"

class TonematicApplication : public juce::JUCEApplication
{
public:
    TonematicApplication() = default;

    const juce::String getApplicationName() override    { return AppInfo::name; }
    const juce::String getApplicationVersion() override  { return "0.1.1"; }
    bool moreThanOneInstanceAllowed() override            { return true; }

    void initialise (const juce::String& commandLine) override
    {
        CrashLog::install();   // (first: a crash anywhere after this leaves a log)
        StartupProfile::mark ("initialise");
        Themes::loadSaved(); // the colour theme, before anything is drawn
        Language::loadSaved(); // the language (Options > Language), before any text is made
        lookAndFeel.refreshColours();
        juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
        carryOverPreviousSettings(); // before the engine (in MainWindow) reads them

        // ToneMatic --convert <project from another DAW> <out.tracktionedit>:
        // converts without opening a window, writes <out>.log with the
        // report, and quits (exit code 0 on success).
        auto args = juce::StringArray::fromTokens (commandLine, true);

        if (args.size() >= 3 && args[0] == "--convert")
        {
            juce::File source (args[1].unquoted()), out (args[2].unquoted());
            juce::String report;
            bool ok = false;

            {
                MainComponent converter (true);
                juce::File bounceTo;

                if (auto i = args.indexOf ("--bounce"); i > 0 && i + 1 < args.size())
                    bounceTo = juce::File (args[i + 1].unquoted());

                ok = converter.convertForeignProject (source, out, report, bounceTo);
            }

            out.withFileExtension (out.getFileExtension() + ".log").replaceWithText (report);
            setApplicationReturnValue (ok ? 0 : 1);
            quit();
            return;
        }

        // ToneMatic --bounce <session.tracktionedit> <out.wav>: renders the
        // session like Bounce to Disk, writes <out>.log, and quits.
        if (args.size() >= 3 && args[0] == "--bounce")
        {
            juce::File session (args[1].unquoted()), out (args[2].unquoted());
            juce::String report;
            bool ok = false;

            {
                MainComponent renderer (true);
                ok = renderer.bounceSession (session, out, report);
            }

            out.withFileExtension (out.getFileExtension() + ".log").replaceWithText (report);
            setApplicationReturnValue (ok ? 0 : 1);
            quit();
            return;
        }

        // ToneMatic --ui-shot <session> <out.png> [theme|-] [mix] [do:<action>...]: the
        // main window drawn off-screen with that session (and theme, not saved) to a
        // PNG, after running any named actions in order (as their menu items would).
        // --make-test-session <folder>: writes Test.tracktionedit and its audio there.
        // ToneMatic --write-translation-template <file> [session]: every menu
        // text (and the other translated ones), as a translation file to fill in
        // and put in %APPDATA%/Tonematic/Languages (see Language.h).
        if (args.size() >= 2 && args[0] == "--write-translation-template")
        {
            Language::apply ("English");
            juce::StringArray texts;

            {
                MainComponent owner (true);

                if (args.size() >= 3)
                    owner.openSessionFile (juce::File (args[2].unquoted()));

                MainMenuBar bar (owner);
                auto names = bar.getMenuBarNames();
                texts.addArray (names);

                for (int i = 0; i < names.size(); ++i)
                    Language::collectTexts (bar.getMenuForIndex (i, names[i]), texts);
            }

            for (auto* t : Translations::otherTexts)
                texts.addIfNotAlreadyThere (t);

            juce::String file;
            file << "language: (the language's own name, e.g. Deutsch)" << juce::newLine
                 << "countries: (two-letter codes, e.g. de at ch)" << juce::newLine << juce::newLine;

            for (auto& t : texts)
                file << "\"" << t.replace ("\"", "\\\"") << "\" = \"\"" << juce::newLine;

            juce::File (args[1].unquoted()).replaceWithText (file);
            quit();
            return;
        }

        if (args.size() >= 2 && args[0] == "--make-test-session")
        {
            juce::File folder (args[1].unquoted());
            juce::String report;
            bool ok = false;

            {
                MainComponent maker (true);
                ok = maker.makeTestSession (folder, report);
            }

            folder.getChildFile ("make-test-session.log").replaceWithText (report);
            setApplicationReturnValue (ok ? 0 : 1);
            quit();
            return;
        }

        if (args.size() >= 3 && args[0] == "--ui-shot")
        {
            juce::File session (args[1].unquoted()), out (args[2].unquoted());

            if (args.size() > 3 && args[3].unquoted() != "-")
            {
                Themes::apply (args[3].unquoted());
                lookAndFeel.refreshColours();
            }

            headless = std::make_unique<MainComponent> (true);
            headless->setSize (1920, 1010);   // a maximised 1080p window

            for (auto& a : args)   // size:<w>x<h> -- another screen (a laptop's 1366x768...)
                if (a.startsWith ("size:"))
                    headless->setSize (juce::jmax (640, a.substring (5).upToFirstOccurrenceOf ("x", false, false).getIntValue()),
                                       juce::jmax (400, a.fromFirstOccurrenceOf ("x", false, false).getIntValue()));
            headless->openSessionFile (session);

            if (args.contains ("mix"))
                headless->showMixView();

            for (auto& a : args)
            {
                if (a.startsWith ("do:"))
                    headless->getActions().run (a.substring (3));

                if (a.startsWith ("rulerdbl:"))
                    headless->testRulerDoubleClick (a.substring (9).getIntValue());

                // Session tabs: opentab:<session>, newtab, tab:<n>, closetab:<n>.
                if (a.unquoted().startsWith ("opentab:"))  headless->openSessionInNewTab (juce::File (a.unquoted().substring (8)));
                if (a == "newtab")                         headless->openSessionInNewTab ({});
                if (a.startsWith ("tab:"))                 headless->switchToTab (a.substring (4).getIntValue());
                if (a.startsWith ("closetab:"))            headless->closeTab (a.substring (9).getIntValue());

                if (a.unquoted().startsWith ("rename:"))   // rename:<text> -- the first track's name being typed
                    headless->testRenameFirstTrack (a.unquoted().substring (7));

                if (a.startsWith ("mousedrag:") || a.startsWith ("mousehold:"))   // mousedrag:<x1>,<y1>-<x2>,<y2> (window pixels); mousehold: not released
                {
                    auto from = a.substring (10).upToFirstOccurrenceOf ("-", false, false), to = a.fromFirstOccurrenceOf ("-", false, false);
                    headless->testMouseDrag (from.getIntValue(), from.fromFirstOccurrenceOf (",", false, false).getIntValue(),
                                             to.getIntValue(), to.fromFirstOccurrenceOf (",", false, false).getIntValue(), a.startsWith ("mousedrag:"));
                }

                if (a == "alert" || a == "alert-warning")   // a message box (as "Save changes?" and warnings show), for the shot
                {
                    static std::unique_ptr<juce::AlertWindow> box;
                    const bool warning = a == "alert-warning";
                    box = std::make_unique<juce::AlertWindow> (warning ? "Couldn't open the session" : "Unsaved changes",
                                                               warning ? "The file is missing or damaged." : "Save changes to \"Untitled\" first?",
                                                               warning ? juce::MessageBoxIconType::WarningIcon : juce::MessageBoxIconType::QuestionIcon);
                    box->addButton (warning ? "OK" : "Save", 1);

                    if (! warning)
                    {
                        box->addButton ("Don't Save", 2);
                        box->addButton ("Cancel", 0);
                    }

                    box->setLookAndFeel (&headless->getLookAndFeel());
                    box->addToDesktop (juce::ComponentPeer::windowIsTemporary);
                    box->setVisible (true);
                }

                if (a.startsWith ("dblclick:"))   // dblclick:<x>,<y> (window pixels) -- a clip's, to open its editor
                {
                    const auto x = a.substring (9).getIntValue(), y = a.fromFirstOccurrenceOf (",", false, false).getIntValue();
                    headless->testMouseDrag (x, y, x, y, true, true);
                }

                if (a.startsWith ("rulerdrag:"))   // rulerdrag:<x1>-<x2> (pixels in the ruler)
                    headless->testRulerDrag (a.substring (10).upToFirstOccurrenceOf ("-", false, false).getIntValue(),
                                             a.fromFirstOccurrenceOf ("-", false, false).getIntValue());

                if (a.unquoted().startsWith ("drop:"))   // (Windows keeps the quotes round an argument with spaces)
                    headless->testDropFile (juce::File (a.unquoted().substring (5)));

                if (a.startsWith ("pick:"))   // pick:<track numbers> -- picked as by Ctrl+clicking their names
                {
                    juce::Array<int> numbers;

                    for (auto& n : juce::StringArray::fromTokens (a.substring (5), ",", {}))
                        numbers.add (n.getIntValue());

                    headless->setTestPicks (numbers);
                }

                if (a.startsWith ("sel:"))   // sel:<start>-<end>:<track numbers>
                {
                    auto parts = juce::StringArray::fromTokens (a.substring (4), ":", {});
                    juce::Array<int> numbers;

                    for (auto& n : juce::StringArray::fromTokens (parts[1], ",", {}))
                        numbers.add (n.getIntValue());

                    headless->setTestSelection (parts[0].upToFirstOccurrenceOf ("-", false, false).getDoubleValue(),
                                                parts[0].fromFirstOccurrenceOf ("-", false, false).getDoubleValue(), numbers);
                }
            }

            // plugin:<type> -- also open that plugin's window (a real one, on screen),
            // and wait longer so it can be looked at.
            int wait = 2000;

            // recording -- record on the first track (its default input; the env
            // TONEMATIC_TEST_INPUT: "midi" for the first MIDI input, with notes
            // played into it, or part of an audio input's name) about 1.5 s,
            // shot while recording; the take is thrown away. recorded -- the
            // same, stopped (keeping the take) and shot a second later.
            const bool keepTake = args.contains ("recorded");

            // remote -- the phone remote served on this computer (port 18090) for 20 s.
            if (args.contains ("remote"))
            {
                headless->getActions();   // (built)
                testRemote = std::make_unique<RemoteControl::Server> ([this] { return headless != nullptr ? headless->getEdit() : nullptr; },
                                                                      [] (const juce::String&) {});
                testRemote->start (18090, true);
                wait = 20000;
            }

            if (args.contains ("recording") || keepTake)
            {
                headless->testPrepareInputs();

                juce::Timer::callAfterDelay (1500, [this, out]   // (once the engine has listed the device's inputs)
                {
                    if (headless != nullptr)
                        out.withFileExtension ("log").replaceWithText ("recording from: " + headless->testStartRecording() + juce::newLine);
                });

                wait = 3200;   // (about 1.5 s into the take)

                if (keepTake)
                {
                    juce::Timer::callAfterDelay (3200, [this] { if (headless != nullptr) headless->testStopRecording (true); });
                    wait = 4600;
                }
            }

            for (auto& a : args)
                if (a.startsWith ("plugin:"))
                    if (auto* e = headless->getEdit())
                        for (auto* p : te::getAllPlugins (*e, false))
                            if (p->getPluginType() == a.substring (7))
                            {
                                p->showWindowExplicitly();
                                wait = 8000;
                                break;
                            }

            const bool audit = args.contains ("a11y");   // a11y -- also <shot>.a11y.txt: controls a screen reader can't name

            juce::Timer::callAfterDelay (wait, [this, out, audit]
            {
                if (headless != nullptr)
                {
                    if (audit)
                    {
                        juce::String text;
                        int total = 0, unnamedTotal = 0;
                        auto add = [&] (juce::Component& c, const juce::String& what)
                        {
                            int unnamed = 0, controls = 0;
                            auto lines = Accessibility::audit (c, unnamed, controls);
                            text << what << ": " << unnamed << " of " << controls << " controls unnamed" << juce::newLine << lines;
                            total += controls;
                            unnamedTotal += unnamed;
                        };

                        // (Screen readers only see what's in a window: this one, off screen, for the audit.)
                        const auto shotBounds = headless->getBounds();
                        headless->addToDesktop (juce::ComponentPeer::windowIsTemporary);
                        headless->setTopLeftPosition (-10000, -10000);
                        headless->setVisible (true);
                        add (*headless, "main window");
                        headless->removeFromDesktop();
                        headless->setBounds (shotBounds);

                        for (int i = 0; i < juce::TopLevelWindow::getNumTopLevelWindows(); ++i)
                            if (auto* w = juce::TopLevelWindow::getTopLevelWindow (i); w != nullptr && w->isVisible())
                                add (*w, "window \"" + w->getName() + "\"");

                        out.withFileExtension ("a11y.txt").replaceWithText ("unnamed: " + juce::String (unnamedTotal) + " of " + juce::String (total) + juce::newLine + text);
                    }

                    out.deleteFile();
                    juce::FileOutputStream stream (out);
                    juce::PNGImageFormat().writeImageToStream (headless->createComponentSnapshot (headless->getLocalBounds()), stream);

                    // Any other window open (a dialog, a plugin's, a panel's): each its own
                    // PNG beside the shot, <shot>-win<n>.png, named in the log.
                    for (int i = 0, n = 0; i < juce::TopLevelWindow::getNumTopLevelWindows(); ++i)
                    {
                        auto* w = juce::TopLevelWindow::getTopLevelWindow (i);

                        if (w == nullptr || ! w->isVisible() || w->getWidth() <= 0 || w->getHeight() <= 0)
                            continue;

                        auto file = out.getSiblingFile (out.getFileNameWithoutExtension() + "-win" + juce::String (++n) + ".png");
                        file.deleteFile();
                        juce::FileOutputStream ws (file);
                        juce::PNGImageFormat().writeImageToStream (w->createComponentSnapshot (w->getLocalBounds()), ws);
                        out.withFileExtension ("log").appendText ("window " + juce::String (n) + ": " + w->getName() + " ("
                                                                  + juce::String (w->getWidth()) + "x" + juce::String (w->getHeight()) + ")" + juce::newLine);
                    }

                    if (headless->getNumTabs() > 1)
                        out.withFileExtension ("log").appendText ("tabs: " + headless->describeTabs() + juce::newLine);
                    if (auto* e = headless->getEdit())
                        out.withFileExtension ("log").appendText ("at the shot: " + juce::String (e->getTransport().isRecording() ? "recording" : "not recording")
                                                                  + ", position " + juce::String (e->getTransport().getPosition().inSeconds(), 2) + " s" + juce::newLine);

                    if (auto* e = headless->getEdit())
                    {
                        const auto loop = e->getTransport().getLoopRange();
                        for (auto* input : e->getAllInputDevices())
                            if (input->isRecording (te::getAudioTracks (*e).getFirst()->itemID))
                                out.withFileExtension ("log").appendText ("recording input " + input->owner.getName() + ", started at "
                                                                          + juce::String (e->getTransport().getTimeWhenStarted().inSeconds(), 3) + " s, file "
                                                                          + input->getRecordingFile (te::getAudioTracks (*e).getFirst()->itemID).getFileName() + juce::newLine);

                        out.withFileExtension ("log").appendText ("loop range " + juce::String (loop.getStart().inSeconds(), 3) + " - "
                                                                  + juce::String (loop.getEnd().inSeconds(), 3) + " s, "
                                                                  + juce::String (te::getAudioTracks (*e).getFirst()->getClips().size()) + " clips on track 1"
                                                                  + juce::newLine);
                    }

                    headless->testStopRecording (false);
                }

                testRemote.reset();
                headless.reset();
                quit();
            });
            return;
        }

        if (args.size() >= 5 && args[0] == "--play-test")
        {
            juce::File out (args[2].unquoted());

            // The test switches the engine to a hosted audio device, which the
            // engine saves as the app's device: put the user's settings back after.
            auto settingsFile = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
                                    .getChildFile (AppInfo::name).getChildFile ("Settings.xml");
            auto savedSettings = std::make_shared<juce::MemoryBlock>();
            settingsFile.loadFileAsData (*savedSettings);

            headless = std::make_unique<MainComponent> (true);
            headless->startPlayTest (juce::File (args[1].unquoted()), out, args[3].getDoubleValue(), args[4].getIntValue() != 0,
                                     args.size() > 5 ? args[5].getDoubleValue() : 4.0,
                                     [this, out, settingsFile, savedSettings] (bool ok, juce::String report)
            {
                out.withFileExtension (out.getFileExtension() + ".log").replaceWithText (report);
                headless.reset();

                if (savedSettings->getSize() > 0)
                    settingsFile.replaceWithData (savedSettings->getData(), savedSettings->getSize());

                setApplicationReturnValue (ok ? 0 : 1);
                quit();
            });
            return;
        }

        if (args.size() >= 4 && args[0] == "--pitch-test")
        {
            juce::File out (args[2].unquoted());
            juce::String report;
            bool ok = false;

            {
                MainComponent renderer (true);
                ok = renderer.pitchTestSession (juce::File (args[1].unquoted()), out, juce::File (args[3].unquoted()), report);
            }

            out.withFileExtension (out.getFileExtension() + ".log").replaceWithText (report);
            setApplicationReturnValue (ok ? 0 : 1);
            quit();
            return;
        }

        if (args.size() >= 4 && args[0] == "--snapshot")
        {
            juce::File out (args[3].unquoted());
            juce::String report;
            bool ok = false;

            {
                MainComponent renderer (true);
                ok = renderer.snapshotPluginWindow (juce::File (args[1].unquoted()), args[2].unquoted(), out, report);
            }

            out.withFileExtension (out.getFileExtension() + ".log").replaceWithText (report);
            setApplicationReturnValue (ok ? 0 : 1);
            quit();
            return;
        }

        // --smoke-actions <session> <log>: runs (nearly) every action, one every
        // 150 ms, on the session in a headless window, logging each before it
        // runs -- a crash leaves its name last in the log.
        if (args.size() >= 3 && args[0] == "--smoke-actions")
        {
            juce::File session (args[1].unquoted()), log (args[2].unquoted());
            log.replaceWithText ({});
            headless = std::make_unique<MainComponent> (true);
            headless->setSize (1920, 1010);
            headless->openSessionFile (session);

            static const juce::StringArray skip { "record", "showSessionFolder", "quit", "settingsFolder", "tone3000", "newSession", "openSession",
                                                  "openForeign", "closeSession", "save", "saveAs", "import", "bounce", "export", "audioSettings",
                                                  "pluginManager", "importVideo", "importVideoAudio", "controlSurface", "batchRenameTracks",
                                                  "videoWindow", "saveCopyIn", "relinkAudio", "importSessionData", "openInNewTab", "userGuide", "phoneRemote", "insertSubproject", "atmos" };   // (opens a file picker when the session has no video)
            auto ids = std::make_shared<juce::StringArray>();

            for (auto& action : headless->getActions().getAll())
                if (! skip.contains (action.id) && ! action.id.startsWith ("layoutSave") && ! action.id.startsWith ("theme"))
                    ids->add (action.id);

            // TONEMATIC_SMOKE_RANGE=from-to (indices) narrows it down.
            if (auto range = juce::SystemStats::getEnvironmentVariable ("TONEMATIC_SMOKE_RANGE", {}); range.isNotEmpty())
            {
                const int from = range.upToFirstOccurrenceOf ("-", false, false).getIntValue();
                const int to = range.fromFirstOccurrenceOf ("-", false, false).getIntValue();
                ids->removeRange (to + 1, ids->size());
                ids->removeRange (0, from);
            }

            auto step = std::make_shared<std::function<void (int)>>();
            *step = [this, ids, log, step] (int i)
            {
                if (i >= ids->size() || headless == nullptr)
                {
                    log.appendText ("done " + juce::String (ids->size()) + " actions" + juce::newLine);
                    *step = nullptr;
                    headless.reset();
                    setApplicationReturnValue (0);
                    quit();
                    return;
                }

                log.appendText ("run " + (*ids)[i] + juce::newLine);
                headless->getActions().run ((*ids)[i]);
                juce::Timer::callAfterDelay (150, [step, i] { if (*step) (*step) (i + 1); });
            };

            juce::Timer::callAfterDelay (1500, [step] { if (*step) (*step) (0); });
            return;
        }

        // --midi-monitor <seconds> <log>: logs every message from every MIDI input
        // (device, then the message) for that long -- for checking a controller.
        if (args.size() >= 3 && args[0] == "--midi-monitor")
        {
            struct Monitor : juce::MidiInputCallback
            {
                juce::CriticalSection lock;
                juce::StringArray lines;
                double start = juce::Time::getMillisecondCounterHiRes();

                void handleIncomingMidiMessage (juce::MidiInput* source, const juce::MidiMessage& m) override
                {
                    const juce::ScopedLock sl (lock);
                    lines.add (juce::String ((juce::Time::getMillisecondCounterHiRes() - start) / 1000.0, 2) + "s  " + source->getName()
                               + "  [" + juce::String::toHexString (m.getRawData(), juce::jmin (m.getRawDataSize(), 12)) + "]  " + m.getDescription());
                }
            };

            auto monitor = std::make_shared<Monitor>();
            auto inputs = std::make_shared<std::vector<std::unique_ptr<juce::MidiInput>>>();
            juce::StringArray opened;

            for (auto& d : juce::MidiInput::getAvailableDevices())
                if (auto in = juce::MidiInput::openDevice (d.identifier, monitor.get()))
                {
                    in->start();
                    opened.add (d.name);
                    inputs->push_back (std::move (in));
                }
                else
                {
                    opened.add (d.name + " (couldn't open)");
                }

            juce::File log (args[2].unquoted());
            log.replaceWithText ("Inputs: " + opened.joinIntoString (", ") + juce::newLine);

            juce::Timer::callAfterDelay ((int) (args[1].getDoubleValue() * 1000), [this, monitor, inputs, log]
            {
                inputs->clear();
                const juce::ScopedLock sl (monitor->lock);
                log.appendText (monitor->lines.joinIntoString (juce::newLine) + juce::newLine + juce::String (monitor->lines.size()) + " messages" + juce::newLine);
                quit();
            });
            return;
        }

        // --batch warp runs with the message loop going (the warped audio renders in the background).
        if (args.size() >= 4 && args[0] == "--batch" && (args[1] == "warp" || args[1] == "clip-process" || args[1] == "osc"))
        {
            juce::File session (args[2].unquoted()), out (args[3].unquoted());
            headless = std::make_unique<MainComponent> (true);
            auto run = args[1] == "warp" ? &MainComponent::runWarpTest : args[1] == "osc" ? &MainComponent::runOscTest : &MainComponent::runClipProcessTest;
            (headless.get()->*run) (session, out, [this, out] (juce::String report, bool ok)
            {
                out.withFileExtension (out.getFileExtension() + ".log").replaceWithText (report);
                setApplicationReturnValue (ok ? 0 : 1);
                juce::MessageManager::callAsync ([this] { headless.reset(); quit(); });
            });
            return;
        }

        if (args.size() >= 4 && args[0] == "--batch")
        {
            juce::File session (args[2].unquoted()), out (args[3].unquoted());
            juce::String report;
            bool ok = false;

            {
                MainComponent processor (true);
                te::TimeRange range;

                if (args.size() >= 6) // fades: <from seconds> <to seconds>
                    range = { te::TimePosition::fromSeconds (args[4].getDoubleValue()),
                              te::TimePosition::fromSeconds (args[5].getDoubleValue()) };

                ok = processor.batchProcessSession (args[1], session, out, report, range);
            }

            out.withFileExtension (out.getFileExtension() + ".log").replaceWithText (report);
            setApplicationReturnValue (ok ? 0 : 1);
            quit();
            return;
        }

        // ToneMatic --write-icon <png>: writes the app icon (1024 px) and quits.
        if (args.size() >= 2 && args[0] == "--write-icon")
        {
            setApplicationReturnValue (Branding::writeIcon (juce::File (args[1].unquoted())) ? 0 : 1);
            quit();
            return;
        }

        // ToneMatic --write-splash <png>: the splash at four moments of startup, one under another.
        if (args.size() >= 2 && args[0] == "--write-splash")
        {
            const std::tuple<float, double, const char*> moments[] =
            {
                { 0.003f, 0.4, "Starting the audio engine..." }, { 0.35f, 0.9, "Loading built-in plugins..." },
                { 0.7f, 1.6, "Building the workspace..." },      { 1.0f, 2.4, "Ready" },
            };

            juce::Image strip (juce::Image::ARGB, Branding::splashWidth, Branding::splashHeight * 4, true, juce::SoftwareImageType());
            {
                juce::Graphics g (strip);
                g.fillAll (juce::Colour (0xff3a3d42));
                int y = 0;

                for (auto& [progress, seconds, status] : moments)
                {
                    g.drawImageAt (Branding::Splash::renderFrame (progress, seconds, status), 0, y);
                    y += Branding::splashHeight;
                }
            }

            juce::File png (args[1].unquoted());
            png.deleteFile();
            juce::FileOutputStream out (png);
            setApplicationReturnValue (out.openedOk() && juce::PNGImageFormat().writeImageToStream (strip, out) ? 0 : 1);

            // And the About window beside it ("<name>-about.png").
            auto aboutPng = png.getSiblingFile (png.getFileNameWithoutExtension() + "-about.png");
            aboutPng.deleteFile();
            juce::FileOutputStream aboutOut (aboutPng);
            juce::PNGImageFormat().writeImageToStream (Branding::renderAbout ("%APPDATA%\\Tonematic"), aboutOut);
            quit();
            return;
        }

        splash = std::make_unique<Branding::Splash>();
        StartupProfile::listener() = [this] (const char* what)
        {
            const std::pair<const char*, const char*> steps[] =
            {
                { "main window: creating MainComponent", "Starting the audio engine..." },
                { "engine and members constructed",      "Setting up shortcuts..." },
                { "actions registered",                  "Loading built-in plugins..." },
                { "built-in plugin types",               "Scanning plugins..." },
                { "bundled plugins registered",          "Building the workspace..." },
                { "workspace browser",                   "Opening the session..." },
            };

            if (splash != nullptr)
                for (auto& [mark, text] : steps)
                    if (juce::String (what) == mark)
                        splash->step (text);
        };

        mainWindow = std::make_unique<MainWindow> (getApplicationName());

        // Launched with a session file (double-clicked, or dropped on the
        // app icon): open it instead of the blank Untitled session.
        auto arg = commandLine.trim().unquoted().trim();

        if (auto* content = dynamic_cast<MainComponent*> (mainWindow->getContentComponent()))
        {
            juce::Component::SafePointer<MainComponent> sp (content);

            if (arg.endsWithIgnoreCase (".tracktionedit"))
                content->openSessionFile (juce::File (arg));
            else if (arg.isNotEmpty() && juce::File (arg).existsAsFile())
                content->openForeignProjectFile (juce::File (arg)); // another DAW's project
            else if (! content->isOfferingRecovery())
            {
                // Nothing to open: the Start window, the last session or a new one (File > Start Window).
                juce::Timer::callAfterDelay (400, [sp] { if (sp != nullptr) StartWindow::atStartup (*sp); });
            }

            // A newer version? (Once a day, a few seconds in; quiet unless there is one.)
            juce::Timer::callAfterDelay (5000, [sp] { if (sp != nullptr) UpdateCheck::atStartup (sp->getSettings()); });
        }

        // Now that the window is on screen, keyboard shortcuts can work
        // straight away (focus can't be taken before it's showing).
        if (auto* content = mainWindow->getContentComponent())
            content->grabKeyboardFocus();

        StartupProfile::mark ("window shown");
        StartupProfile::listener() = nullptr;

        // The splash runs its signal to the end and fades (on its own thread); gone well after that.
        if (splash != nullptr)
            splash->finish();

        juce::Timer::callAfterDelay (2000, [this] { splash = nullptr; });

        // The audio device after the window: a second or more of probing
        // drivers shouldn't keep the window from appearing.
        // (A short delay, so the window has drawn itself completely first;
        // the title says what's happening meanwhile.)

        mainWindow->setName (mainWindow->getName() + "  (starting audio...)");

        juce::Timer::callAfterDelay (150, [this]
        {
            StartupProfile::mark ("opening audio after first paint");

            if (mainWindow != nullptr)
            {
                if (auto* content = dynamic_cast<MainComponent*> (mainWindow->getContentComponent()))
                    content->openAudioDevices();

                if (mainWindow->getName().endsWith ("  (starting audio...)"))
                    mainWindow->setName (mainWindow->getName().dropLastCharacters (21));
            }
        });
    }

    // First launch after the rename from "Atij DAW": copy the old settings
    // folder (recent sessions, window position, plugin list, the Untitled
    // session) to the new name. The old folder is left alone.
    static void carryOverPreviousSettings()
    {
        auto appData = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory);
        auto current = appData.getChildFile (AppInfo::name);
        auto previous = appData.getChildFile (AppInfo::previousName);

        if (! current.exists() && previous.isDirectory())
            previous.copyDirectoryTo (current);
    }

    void shutdown() override
    {
        StartupProfile::listener() = nullptr;
        splash = nullptr;
        headless = nullptr;
        mainWindow = nullptr;
        juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
    }

    void systemRequestedQuit() override
    {
        auto* content = mainWindow != nullptr ? dynamic_cast<MainComponent*> (mainWindow->getContentComponent())
                                              : nullptr;

        if (content != nullptr)
            content->confirmOtherTabsThen ([content] { content->runAfterConfirmingUnsavedChanges ([] { juce::JUCEApplication::quit(); }); });
        else
            quit();
    }

    class MainWindow : public juce::DocumentWindow
    {
    public:
        explicit MainWindow (const juce::String& name)
            : DocumentWindow (name,
                               juce::Desktop::getInstance().getDefaultLookAndFeel()
                                   .findColour (juce::ResizableWindow::backgroundColourId),
                               DocumentWindow::allButtons)
        {
            setUsingNativeTitleBar (true);

            StartupProfile::mark ("main window: creating MainComponent");
            AtijEngineBehaviour::deferAudioDeviceOpen = true; // opened once the window is up
            auto* content = new MainComponent();
            setContentOwned (content, true);

            menuBarModel = std::make_unique<MainMenuBar> (*content);

           #if JUCE_MAC
            juce::MenuBarModel::setMacMainMenu (menuBarModel.get());
           #else
            setMenuBar (menuBarModel.get());
           #endif

           #if JUCE_IOS || JUCE_ANDROID
            setFullScreen (true);
           #else
            setResizable (true, true);

            // View > Interface Size: the whole UI bigger or smaller (4K screens, laptops).
            if (const auto scale = content->getSettings().getDoubleValue ("interfaceScale", 1.0); std::abs (scale - 1.0) > 0.01)
                juce::Desktop::getInstance().setGlobalScaleFactor ((float) juce::jlimit (0.5, 2.5, scale));

            centreWithSize (getWidth(), getHeight());

            // Reopen where (and as big as) it was last time.
            auto saved = content->getSettings().getValue ("mainWindowState");

            if (saved.isNotEmpty())
                restoreWindowStateFromString (saved);
           #endif

            setVisible (true);
        }

        ~MainWindow() override
        {
            if (auto* content = dynamic_cast<MainComponent*> (getContentComponent()))
            {
                content->getSettings().setValue ("mainWindowState", getWindowStateAsString());
                content->getSettings().saveIfNeeded();
            }

           #if JUCE_MAC
            juce::MenuBarModel::setMacMainMenu (nullptr);
           #else
            setMenuBar (nullptr);
           #endif
        }

        void closeButtonPressed() override
        {
            juce::JUCEApplication::getInstance()->systemRequestedQuit();
        }

    private:
        std::unique_ptr<MainMenuBar> menuBarModel;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MainWindow)
    };

private:
    PTLookAndFeel lookAndFeel;
    std::unique_ptr<MainWindow> mainWindow;
    std::unique_ptr<Branding::Splash> splash;
    std::unique_ptr<MainComponent> headless;   // --play-test, which runs off timers
    std::unique_ptr<RemoteControl::Server> testRemote;   // (--ui-shot ... remote)
};

START_JUCE_APPLICATION (TonematicApplication)
