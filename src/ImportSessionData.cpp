#include "ImportSessionData.h"
#include "pt/PTColours.h"

namespace ImportSessionData
{
namespace
{
    // Every file the track points at (clips, samplers, convolution IRs...) as
    // an absolute path: a relative one is relative to the source session.
    void resolveSources (juce::ValueTree v, const juce::File& sourceFolder, const juce::File& copyTo,
                         std::map<juce::String, juce::String>& copied, int& missing)
    {
        if (v.hasProperty (te::IDs::source))
        {
            const auto path = v[te::IDs::source].toString();

            if (path.isNotEmpty())
            {
                juce::File file = juce::File::isAbsolutePath (path) ? juce::File (path) : sourceFolder.getChildFile (path);

                if (file.existsAsFile())
                {
                    if (copyTo != juce::File() && ! file.isAChildOf (copyTo))
                    {
                        auto& dest = copied[file.getFullPathName()];

                        if (dest.isEmpty())
                        {
                            copyTo.createDirectory();
                            auto target = copyTo.getChildFile (file.getFileName());

                            if (target.existsAsFile() && target.getSize() != file.getSize())
                                target = target.getNonexistentSibling();

                            if (target.existsAsFile() || file.copyFileTo (target))
                                dest = target.getFullPathName();
                        }

                        if (dest.isNotEmpty())
                            file = juce::File (dest);
                    }

                    v.setProperty (te::IDs::source, file.getFullPathName(), nullptr);
                }
                else if (! juce::File::isAbsolutePath (path) && path.containsChar ('.'))
                {
                    ++missing;
                    v.setProperty (te::IDs::source, file.getFullPathName(), nullptr);   // (relinkable later)
                }
            }
        }

        for (auto child : v)
            resolveSources (child, sourceFolder, copyTo, copied, missing);
    }
}

Source read (const juce::File& sessionFile)
{
    Source s;
    s.file = sessionFile;
    s.edit = te::loadValueTree (sessionFile, te::IDs::EDIT);

    std::function<void (const juce::ValueTree&)> collect = [&] (const juce::ValueTree& v)
    {
        for (auto child : v)
        {
            if (child.hasType (te::IDs::TRACK))
                s.tracks.add (child);
            else if (child.hasType (te::IDs::FOLDERTRACK))
                collect (child);
        }
    };

    collect (s.edit);
    return s;
}

namespace
{
    int countClips (const juce::ValueTree& track)
    {
        int n = 0;

        for (auto c : track)
            if (c.getType().toString().endsWith ("CLIP"))
                ++n;

        return n;
    }
}

juce::String importTracks (te::Edit& target, const Source& source, const juce::Array<int>& trackIndexes, const juce::File& copyAudioTo)
{
    const auto& sourceTracks = source.tracks;
    const auto sourceFile = source.file;
    std::map<juce::String, juce::String> copied;
    int missing = 0, added = 0, clips = 0;

    target.getUndoManager().beginNewTransaction ("Import Session Data");

    for (auto index : trackIndexes)
    {
        if (! juce::isPositiveAndBelow (index, sourceTracks.size()))
            continue;

        auto tree = sourceTracks.getReference (index).createCopy();
        resolveSources (tree, sourceFile.getParentDirectory(), copyAudioTo, copied, missing);
        te::EditItemID::remapIDs (tree, nullptr, target);

        const auto after = te::getAudioTracks (target);

        if (auto newTrack = target.insertTrack (te::TrackInsertPoint (nullptr, after.isEmpty() ? nullptr : after.getLast()), tree, nullptr))
        {
            ++added;

            if (auto* at = dynamic_cast<te::AudioTrack*> (newTrack.get()))
                clips += at->getClips().size();
        }
    }

    juce::String report;
    report << added << (added == 1 ? " track" : " tracks") << " (" << clips << " clips) imported";

    if (! copied.empty())
        report << ", " << (int) copied.size() << " audio files copied in";

    if (missing > 0)
        report << "; " << missing << " files not found (relink them with File > Relink Missing Audio)";

    return report;
}

//==============================================================================
namespace
{
    class Chooser : public juce::Component
    {
    public:
        Chooser (te::Edit& t, Source s, const juce::String& name, const juce::File& folder,
                 std::function<void (const juce::String&)> d)
            : target (t), source (std::move (s)), audioFolder (folder), done (std::move (d))
        {
            heading.setText ("Tracks in " + name + " -- ticked ones come into this session with their clips, inserts, "
                             "sends, fades and automation:", juce::dontSendNotification);
            heading.setColour (juce::Label::textColourId, PT::textPrimary);
            heading.setFont (juce::FontOptions (13.0f));
            addAndMakeVisible (heading);

            for (auto& t : source.tracks)
            {
                auto* b = boxes.add (new juce::ToggleButton (t[te::IDs::name].toString() + "   (" + juce::String (countClips (t)) + " clips)"));
                b->setToggleState (true, juce::dontSendNotification);
                list.addAndMakeVisible (b);
            }

            viewport.setViewedComponent (&list, false);
            viewport.setScrollBarsShown (true, false);
            addAndMakeVisible (viewport);

            copyBox.setToggleState (audioFolder != juce::File(), juce::dontSendNotification);
            copyBox.setEnabled (audioFolder != juce::File());
            copyBox.setTooltip (audioFolder != juce::File() ? "Copies the tracks' audio into this session's Audio Files folder"
                                                            : "Save this session first to copy audio into it");
            addAndMakeVisible (copyBox);

            for (auto* b : { &allButton, &noneButton, &importButton, &cancelButton })
                addAndMakeVisible (b);

            allButton.onClick = [this] { for (auto* b : boxes) b->setToggleState (true, juce::dontSendNotification); };
            noneButton.onClick = [this] { for (auto* b : boxes) b->setToggleState (false, juce::dontSendNotification); };
            cancelButton.onClick = [this] { close(); };
            importButton.onClick = [this]
            {
                juce::Array<int> chosen;

                for (int i = 0; i < boxes.size(); ++i)
                    if (boxes[i]->getToggleState())
                        chosen.add (i);

                auto report = importTracks (target, source, chosen, copyBox.getToggleState() ? audioFolder : juce::File());

                if (done)
                    done (report);

                close();
            };

            setSize (520, 460);
        }

        void paint (juce::Graphics& g) override   { g.fillAll (PT::panelBg); }

        void resized() override
        {
            auto r = getLocalBounds().reduced (12);
            heading.setBounds (r.removeFromTop (36));
            auto buttons = r.removeFromBottom (30);
            importButton.setBounds (buttons.removeFromRight (90).reduced (2));
            cancelButton.setBounds (buttons.removeFromRight (80).reduced (2));
            allButton.setBounds (buttons.removeFromLeft (60).reduced (2));
            noneButton.setBounds (buttons.removeFromLeft (60).reduced (2));
            r.removeFromBottom (6);
            copyBox.setBounds (r.removeFromBottom (24));
            r.removeFromBottom (6);
            viewport.setBounds (r);
            list.setSize (r.getWidth() - 14, juce::jmax (r.getHeight(), boxes.size() * 24));

            for (int i = 0; i < boxes.size(); ++i)
                boxes[i]->setBounds (4, i * 24, list.getWidth() - 8, 24);
        }

    private:
        te::Edit& target;
        Source source;
        juce::File audioFolder;
        std::function<void (const juce::String&)> done;
        juce::Label heading;
        juce::Component list;
        juce::Viewport viewport;
        juce::OwnedArray<juce::ToggleButton> boxes;
        juce::ToggleButton copyBox { "Copy audio files into this session" };
        juce::TextButton allButton { "All" }, noneButton { "None" }, importButton { "Import" }, cancelButton { "Cancel" };

        void close()
        {
            if (auto* w = findParentComponentOfClass<juce::DialogWindow>())
                w->exitModalState (0);
        }
    };
}

void showDialog (te::Edit& target, Source source, const juce::String& sourceName,
                 const juce::File& audioFolder, std::function<void (const juce::String&)> done)
{
    juce::DialogWindow::LaunchOptions o;
    o.dialogTitle = "Import Session Data";
    o.content.setOwned (new Chooser (target, std::move (source), sourceName, audioFolder, std::move (done)));
    o.dialogBackgroundColour = PT::panelBg;
    o.useNativeTitleBar = true;
    o.resizable = false;
    o.launchAsync();
}
}
