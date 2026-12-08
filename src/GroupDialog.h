#pragma once

#include <JuceHeader.h>
#include "TrackGroups.h"
#include "pt/PTColours.h"

// PT's "Create Group" dialog: a name, what the group links (volume, mute,
// solo) and a checklist of tracks. Also edits an existing group.
class GroupDialog : public juce::Component
{
public:
    // `group` invalid = a new group, with `preselected` ticked.
    static void show (te::Edit& edit, juce::ValueTree group, const juce::Array<te::Track*>& preselected,
                      std::function<void()> onDone = {})
    {
        juce::DialogWindow::LaunchOptions o;
        o.content.setOwned (new GroupDialog (edit, group, preselected, std::move (onDone)));
        o.dialogTitle = group.isValid() ? "Edit Group" : "New Group";
        o.dialogBackgroundColour = PT::panelBg;
        o.escapeKeyTriggersCloseButton = true;
        o.useNativeTitleBar = true;
        o.resizable = false;
        o.launchAsync();
    }

    GroupDialog (te::Edit& e, juce::ValueTree g, const juce::Array<te::Track*>& preselected, std::function<void()> done)
        : edit (e), group (g), onDone (std::move (done))
    {
        addAndMakeVisible (nameLabel);
        addAndMakeVisible (nameEditor);
        nameEditor.setTitle ("Group name");
        nameEditor.setText (group.isValid() ? group[TrackGroups::nameProp].toString() : TrackGroups::nextGroupName (edit));
        nameEditor.selectAll();

        for (auto* b : { &linkVolume, &linkMute, &linkSolo, &linkEdit })
        {
            addAndMakeVisible (b);
            b->setToggleState (true, juce::dontSendNotification);
        }

        if (group.isValid())
        {
            linkVolume.setToggleState ((bool) group[TrackGroups::volumeProp], juce::dontSendNotification);
            linkMute.setToggleState ((bool) group[TrackGroups::muteProp], juce::dontSendNotification);
            linkSolo.setToggleState ((bool) group[TrackGroups::soloProp], juce::dontSendNotification);
            linkEdit.setToggleState ((bool) group.getProperty (TrackGroups::editProp, true), juce::dontSendNotification);
        }

        linkEdit.setTooltip ("Edit group: clip edits on one track (delete, separate, move, trim, fades...) apply to all");

        addAndMakeVisible (tracksLabel);
        addAndMakeVisible (viewport);
        viewport.setViewedComponent (&trackList, false);
        viewport.setScrollBarsShown (true, false);

        for (auto* t : TrackStacks::getMixerTracks (edit))
        {
            auto* b = trackToggles.add (new juce::ToggleButton (t->getName()));
            b->setToggleState (group.isValid() ? TrackGroups::contains (group, *t) : preselected.contains (t),
                               juce::dontSendNotification);
            trackList.addAndMakeVisible (b);
            tracks.add (t);
        }

        addAndMakeVisible (okButton);
        addAndMakeVisible (cancelButton);
        okButton.onClick = [this] { apply(); close(); };
        cancelButton.onClick = [this] { close(); };

        setSize (320, 380);
        juce::MessageManager::callAsync ([sp = juce::Component::SafePointer<juce::TextEditor> (&nameEditor)]
        {
            if (sp != nullptr) sp->grabKeyboardFocus();
        });
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (12);
        auto nameRow = r.removeFromTop (24);
        nameLabel.setBounds (nameRow.removeFromLeft (50));
        nameEditor.setBounds (nameRow);
        r.removeFromTop (8);

        auto links = r.removeFromTop (24);
        auto w = links.getWidth() / 4;
        linkVolume.setBounds (links.removeFromLeft (w));
        linkMute.setBounds (links.removeFromLeft (w));
        linkSolo.setBounds (links.removeFromLeft (w));
        linkEdit.setBounds (links);
        r.removeFromTop (8);

        tracksLabel.setBounds (r.removeFromTop (20));
        auto buttons = r.removeFromBottom (28);
        r.removeFromBottom (8);
        viewport.setBounds (r);

        trackList.setSize (r.getWidth() - 12, juce::jmax (1, trackToggles.size() * 24));

        for (int i = 0; i < trackToggles.size(); ++i)
            trackToggles[i]->setBounds (0, i * 24, trackList.getWidth(), 24);

        cancelButton.setBounds (buttons.removeFromRight (80));
        buttons.removeFromRight (8);
        okButton.setBounds (buttons.removeFromRight (80));
    }

private:
    te::Edit& edit;
    juce::ValueTree group;
    std::function<void()> onDone;
    juce::Array<te::Track*> tracks;

    juce::Label nameLabel { {}, "Name" }, tracksLabel { {}, "Tracks in the group:" };
    juce::TextEditor nameEditor;
    juce::ToggleButton linkVolume { "Volume" }, linkMute { "Mute" }, linkSolo { "Solo" }, linkEdit { "Edit" };
    juce::Viewport viewport;
    juce::Component trackList;
    juce::OwnedArray<juce::ToggleButton> trackToggles;
    juce::TextButton okButton { "OK" }, cancelButton { "Cancel" };

    void apply()
    {
        juce::Array<te::Track*> chosen;

        for (int i = 0; i < trackToggles.size(); ++i)
            if (trackToggles[i]->getToggleState())
                chosen.add (tracks[i]);

        auto name = nameEditor.getText().trim();

        if (name.isEmpty())
            name = TrackGroups::nextGroupName (edit);

        edit.getUndoManager().beginNewTransaction (group.isValid() ? "Edit Group" : "New Group");

        if (! group.isValid())
        {
            TrackGroups::createGroup (edit, name, chosen, linkVolume.getToggleState(),
                                      linkMute.getToggleState(), linkSolo.getToggleState(), linkEdit.getToggleState());
        }
        else
        {
            auto* um = &edit.getUndoManager();
            group.setProperty (TrackGroups::nameProp, name, um);
            group.setProperty (TrackGroups::volumeProp, linkVolume.getToggleState(), um);
            group.setProperty (TrackGroups::muteProp, linkMute.getToggleState(), um);
            group.setProperty (TrackGroups::soloProp, linkSolo.getToggleState(), um);
            group.setProperty (TrackGroups::editProp, linkEdit.getToggleState(), um);

            for (int i = 0; i < tracks.size(); ++i)
            {
                if (trackToggles[i]->getToggleState()) TrackGroups::addTrack (group, *tracks[i]);
                else                                   TrackGroups::removeTrack (group, *tracks[i]);
            }
        }

        if (onDone) onDone();
    }

    void close()
    {
        if (auto* w = findParentComponentOfClass<juce::DialogWindow>())
            w->exitModalState (0);
    }

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (GroupDialog)
};
