#include "StartWindow.h"
#include "MainComponent.h"
#include "Templates.h"
#include "pt/PTColours.h"

namespace StartWindow
{
namespace
{
    const juce::StringArray settingValues { "ask", "last", "new" };

    class Content : public juce::Component, private juce::ListBoxModel
    {
    public:
        explicit Content (MainComponent& m) : mc (m)
        {
            for (auto* c : std::initializer_list<juce::Component*> { &title, &recentLabel, &recent, &openSelected, &newEmpty, &templates,
                                                                      &openOther, &openForeign, &onStartupLabel, &onStartup })
                addAndMakeVisible (c);

            title.setText ("ToneMatic", juce::dontSendNotification);
            title.setFont (juce::FontOptions (26.0f, juce::Font::bold));
            recentLabel.setText (TRANS ("RECENT SESSIONS"), juce::dontSendNotification);
            recentLabel.setFont (juce::FontOptions (12.0f, juce::Font::bold));
            onStartupLabel.setText (TRANS ("When ToneMatic starts:"), juce::dontSendNotification);

            for (auto& f : mc.getRecentSessions())
                if (juce::File (f).existsAsFile())
                    files.add (juce::File (f));

            recent.setModel (this);
            recent.setRowHeight (38);
            recent.setTitle ("Recent sessions");
            recent.setDescription ("Double-click or press Enter to open a session.");

            if (! files.isEmpty())
                recent.selectRow (0);

            openSelected.onClick = [this] { openRow (recent.getSelectedRow()); };
            openSelected.setEnabled (! files.isEmpty());

            newEmpty.onClick = [this] { done ([] (MainComponent&) {}); };   // the Untitled session is already open

            const auto templateFiles = Templates::list (false);
            templates.setTextWhenNothingSelected (templateFiles.isEmpty() ? TRANS ("New from Template (none yet)") : TRANS ("New from Template..."));
            templates.setTextWhenNoChoicesAvailable ("Save one with File > Save Session as Template...");
            templates.setTitle ("New session from a template");

            for (int i = 0; i < templateFiles.size(); ++i)
                templates.addItem (templateFiles[i].getFileNameWithoutExtension(), i + 1);

            templates.onChange = [this]
            {
                if (const int index = templates.getSelectedId() - 1; index >= 0)
                    done ([index] (MainComponent& m) { m.newSessionFromTemplate (index); });
            };

            openOther.onClick = [this] { done ([] (MainComponent& m) { m.openSession(); }); };
            openForeign.onClick = [this] { done ([] (MainComponent& m) { m.openForeignProject(); }); };

            onStartup.addItemList ({ TRANS ("Show this Start window"), TRANS ("Open the last session"), TRANS ("Start a new empty session") }, 1);
            onStartup.setSelectedItemIndex ((int) getOnStartup (mc.getSettings()), juce::dontSendNotification);
            onStartup.onChange = [this] { setOnStartup (mc.getSettings(), (OnStartup) onStartup.getSelectedItemIndex()); };
            onStartup.setTitle ("When ToneMatic starts");

            setSize (720, 460);
        }

        void paint (juce::Graphics& g) override
        {
            g.fillAll (PT::panelBg);
            g.setColour (PT::recessedBg);
            g.fillRect (recent.getBounds().expanded (1));
            g.setColour (PT::textDimmed);
            g.setFont (juce::FontOptions (13.0f));
            g.drawText (TRANS ("Pick up where you left off, or start something new."), subtitleArea, juce::Justification::centredLeft);

            if (files.isEmpty())
                g.drawFittedText (TRANS ("No sessions yet. Start a new one -- its first Save asks where it goes."),
                                  recent.getBounds().reduced (24), juce::Justification::centred, 3);
        }

        void resized() override
        {
            auto r = getLocalBounds().reduced (20);
            title.setBounds (r.removeFromTop (34));
            subtitleArea = r.removeFromTop (22);
            r.removeFromTop (12);

            auto bottom = r.removeFromBottom (28);
            onStartupLabel.setBounds (bottom.removeFromLeft (160));
            onStartup.setBounds (bottom.removeFromLeft (230));
            r.removeFromBottom (14);

            auto side = r.removeFromRight (220);
            r.removeFromRight (16);

            for (auto* b : std::initializer_list<juce::Component*> { &newEmpty, &templates, &openOther, &openForeign })
            {
                b->setBounds (side.removeFromTop (34));
                side.removeFromTop (10);
            }

            recentLabel.setBounds (r.removeFromTop (20));
            openSelected.setBounds (r.removeFromBottom (30).removeFromRight (140));
            r.removeFromBottom (8);
            recent.setBounds (r);
        }

        std::function<void()> onFinished;

    private:
        MainComponent& mc;
        juce::Array<juce::File> files;
        juce::Rectangle<int> subtitleArea;
        juce::Label title, recentLabel, onStartupLabel;
        juce::ListBox recent;
        juce::TextButton openSelected { TRANS ("Open") }, newEmpty { TRANS ("New Empty Session") },
                         openOther { TRANS ("Open Session...") }, openForeign { TRANS ("Open Another DAW's Project...") };
        juce::ComboBox templates, onStartup;

        // Closes the window, then does it (with the main window in front).
        void done (std::function<void (MainComponent&)> action)
        {
            juce::Component::SafePointer<MainComponent> target (&mc);
            auto finished = onFinished;

            juce::MessageManager::callAsync ([target, action]
            {
                if (target != nullptr)
                    action (*target);
            });

            if (finished)
                finished();
        }

        void openRow (int row)
        {
            if (juce::isPositiveAndBelow (row, files.size()))
                done ([f = files[row]] (MainComponent& m) { m.openSessionFile (f); });
        }

        int getNumRows() override   { return files.size(); }

        void paintListBoxItem (int row, juce::Graphics& g, int width, int height, bool selected) override
        {
            if (! juce::isPositiveAndBelow (row, files.size()))
                return;

            if (selected)
                g.fillAll (PT::selectionFill);

            const auto& f = files[row];
            g.setColour (PT::textPrimary);
            g.setFont (juce::FontOptions (14.0f, juce::Font::bold));
            g.drawText (f.getFileNameWithoutExtension(), 10, 3, width - 180, height / 2, juce::Justification::bottomLeft, true);
            g.setColour (PT::textSecondary);
            g.setFont (juce::FontOptions (11.5f));
            g.drawText (f.getParentDirectory().getFullPathName(), 10, height / 2 + 1, width - 20, height / 2 - 4, juce::Justification::topLeft, true);
            g.drawText (f.getLastModificationTime().toString (true, true, false), width - 170, 3, 160, height / 2,
                        juce::Justification::bottomRight, true);
        }

        void listBoxItemDoubleClicked (int row, const juce::MouseEvent&) override   { openRow (row); }
        void returnKeyPressed (int row) override                                    { openRow (row); }

        juce::String getNameForRow (int row) override
        {
            return juce::isPositiveAndBelow (row, files.size())
                     ? files[row].getFileNameWithoutExtension() + ", in " + files[row].getParentDirectory().getFileName()
                         + ", last saved " + files[row].getLastModificationTime().toString (true, true, false)
                     : juce::String();
        }
    };

    class Window : public juce::DocumentWindow
    {
    public:
        explicit Window (MainComponent& mc) : DocumentWindow (TRANS ("Start"), PT::panelBg, closeButton)
        {
            auto* content = new Content (mc);
            content->onFinished = [] { juce::MessageManager::callAsync ([] { close(); }); };
            setContentOwned (content, true);
            setUsingNativeTitleBar (true);
            setAlwaysOnTop (true);
            centreAroundComponent (&mc, getWidth(), getHeight());
            setVisible (true);
        }

        void closeButtonPressed() override   { juce::MessageManager::callAsync ([] { close(); }); }
    };

    std::unique_ptr<Window> window;
}

OnStartup getOnStartup (juce::PropertiesFile& settings)
{
    return (OnStartup) juce::jmax (0, settingValues.indexOf (settings.getValue ("startupAction", settingValues[0])));
}

void setOnStartup (juce::PropertiesFile& settings, OnStartup choice)
{
    settings.setValue ("startupAction", settingValues[(int) choice]);
    settings.saveIfNeeded();
}

void atStartup (MainComponent& mc)
{
    switch (getOnStartup (mc.getSettings()))
    {
        case OnStartup::newSession:
            return;

        case OnStartup::openLastSession:
            if (const juce::File last (mc.getRecentSessions()[0]); last.existsAsFile())
            {
                mc.openSessionFile (last);
                return;
            }
            break;   // (gone: the Start window instead)

        case OnStartup::showStartWindow:
            break;
    }

    show (mc);
}

void show (MainComponent& mc)
{
    if (window == nullptr)
        window = std::make_unique<Window> (mc);

    window->toFront (true);
}

void close()
{
    window = nullptr;
}
}
