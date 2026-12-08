#pragma once

#include <JuceHeader.h>
#include "AppInfo.h"
#include "TakeFolders.h"

namespace te = tracktion;

// Session templates (PT / Logic) and track templates (Reaper / Logic
// channel-strip settings). A template is the session or track as it is --
// tracks, inserts and their settings, sends and outputs, groups, stacks,
// tempo and meter, markers -- minus the recorded content (every clip and
// take folder). Kept in <user app data>/Tonematic/Templates/.
namespace Templates
{
    inline juce::File getFolder (bool tracks)
    {
        auto root = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
                      .getChildFile (AppInfo::name).getChildFile ("Templates");
        return tracks ? root.getChildFile ("Tracks") : root;
    }

    inline juce::String extension (bool tracks)   { return tracks ? ".tonetrack" : ".tonetemplate"; }

    inline juce::Array<juce::File> list (bool tracks)
    {
        auto files = getFolder (tracks).findChildFiles (juce::File::findFiles, false, "*" + extension (tracks));
        files.sort();
        return files;
    }

    // Removes the recordings: clips of every kind (markers stay -- they're
    // the song's structure) and take folders.
    inline void stripContent (juce::ValueTree tree)
    {
        for (int i = tree.getNumChildren(); --i >= 0;)
        {
            auto child = tree.getChild (i);
            auto type = child.getType().toString();

            if ((type.endsWith ("CLIP") && type != "MARKERCLIP") || child.hasType (TakeFolders::folderType))
                tree.removeChild (i, nullptr);
            else
                stripContent (child);
        }
    }

    inline juce::Result write (const juce::ValueTree& tree, bool tracks, const juce::String& name)
    {
        auto folder = getFolder (tracks);

        if (! folder.createDirectory())
            return juce::Result::fail ("Couldn't create " + folder.getFullPathName());

        auto file = folder.getChildFile (juce::File::createLegalFileName (name) + extension (tracks));

        if (auto xml = tree.createXml(); xml != nullptr && xml->writeTo (file))
            return juce::Result::ok();

        return juce::Result::fail ("Couldn't write " + file.getFullPathName());
    }

    inline juce::Result saveSession (te::Edit& edit, const juce::String& name)
    {
        edit.flushState();
        auto copy = edit.state.createCopy();
        stripContent (copy);
        return write (copy, false, name);
    }

    inline juce::Result saveTrack (te::Track& track, const juce::String& name)
    {
        track.edit.flushState();
        auto copy = track.state.createCopy();
        stripContent (copy);
        return write (copy, true, name);
    }

    // Writes a new session file from the template, under a fresh session
    // identity (so it doesn't share temp/freeze files with other sessions).
    inline juce::Result createSession (const juce::File& templateFile, const juce::File& sessionFile)
    {
        auto xml = juce::parseXML (templateFile);

        if (xml == nullptr || ! xml->hasTagName ("EDIT"))
            return juce::Result::fail ("Not a session template: " + templateFile.getFileName());

        xml->setAttribute ("projectID", te::ProjectItemID::createNewID (te::ProjectID (0)).toString());
        xml->setAttribute ("creationTime", juce::String (juce::Time::currentTimeMillis()));
        sessionFile.getParentDirectory().createDirectory();

        return xml->writeTo (sessionFile) ? juce::Result::ok()
                                          : juce::Result::fail ("Couldn't write " + sessionFile.getFullPathName());
    }

    // Adds the template's track after `preceding` (or at the end), with
    // fresh IDs throughout so it's independent of where it came from.
    inline te::Track::Ptr insertTrack (te::Edit& edit, const juce::File& templateFile, te::Track* preceding)
    {
        auto xml = juce::parseXML (templateFile);

        if (xml == nullptr)
            return {};

        auto tree = juce::ValueTree::fromXml (*xml);
        te::EditItemID::remapIDs (tree, nullptr, edit);
        tree.setProperty (te::IDs::name, templateFile.getFileNameWithoutExtension(), nullptr);

        auto point = preceding != nullptr ? te::TrackInsertPoint (preceding->getParentTrack(), preceding)
                                          : te::TrackInsertPoint::getEndOfTracks (edit);
        return edit.insertTrack (point, tree, nullptr);
    }
}
