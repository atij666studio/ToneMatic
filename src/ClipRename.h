#pragma once

#include <JuceHeader.h>
#include "SessionFiles.h"
#include "WarpMarkers.h"

namespace te = tracktion;

// Edit > Rename Clips (batch) -- PT's Batch Clip Rename and (2026.4) Batch
// File Rename: a new name with # for a number, and/or find and replace, on
// the clips of the picked tracks (or every clip); optionally the audio files
// too, so the session folder reads like the session. A file is renamed only
// if it's in the session's Audio Files folder and nothing else uses it; file
// renames can't be undone (the clip names can).
namespace ClipRename
{
    struct Result { int clips = 0, files = 0; juce::StringArray skipped; };

    inline Result rename (const juce::Array<te::Clip*>& clips, const juce::String& pattern, int number,
                          const juce::String& find, const juce::String& replace, bool renameFiles, const juce::File& sessionFile)
    {
        Result result;

        if (clips.isEmpty())
            return result;

        auto& edit = clips.getFirst()->edit;
        auto* um = &edit.getUndoManager();
        um->beginNewTransaction ("Rename Clips");

        // How many times each file is mentioned in the session (clips, takes, playlists...).
        auto uses = [&edit] (const juce::File& f)
        {
            int count = 0;
            const auto name = f.getFileName().toLowerCase();

            std::function<void (const juce::ValueTree&)> walk = [&] (const juce::ValueTree& v)
            {
                for (int i = 0; i < v.getNumProperties(); ++i)
                    if (auto& value = v[v.getPropertyName (i)]; value.isString() && value.toString().toLowerCase().contains (name))
                        ++count;

                for (auto child : v)
                    walk (child);
            };

            walk (edit.state);
            return count;
        };

        const auto folder = sessionFile.existsAsFile() ? SessionFiles::getAudioFolder (sessionFile) : juce::File();

        for (auto* clip : clips)
        {
            auto name = pattern.isEmpty() ? clip->getName() : pattern.replace ("#", juce::String (number++).paddedLeft ('0', 2));

            if (find.isNotEmpty())
                name = name.replace (find, replace);

            if (name.isEmpty())
                continue;

            if (name != clip->getName())
            {
                clip->setName (name);
                ++result.clips;
            }

            auto* ac = dynamic_cast<te::AudioClipBase*> (clip);

            if (! renameFiles || ac == nullptr)
                continue;

            const auto file = ac->getSourceFileReference().getFile();
            const auto legal = juce::File::createLegalFileName (name);

            if (file.getFileNameWithoutExtension() == legal)
                continue;

            if (WarpMarkers::isOn (*ac) || ! folder.isDirectory() || ! file.isAChildOf (folder) || uses (file) > 1)
            {
                result.skipped.add (file.getFileName());
                continue;
            }

            const auto dest = file.getParentDirectory().getNonexistentChildFile (legal, file.getFileExtension(), false);

            if (file.moveFileTo (dest))
            {
                // Not undoable (the file's new name stays), so the clip's path isn't either:
                // undoing the names mustn't point the clip back at a file that's gone.
                ac->state.setProperty (te::IDs::source, dest.getRelativePathFrom (sessionFile.getParentDirectory()).replaceCharacter ('\\', '/'), nullptr);
                ++result.files;
            }
            else
            {
                result.skipped.add (file.getFileName());
            }
        }

        return result;
    }
}
