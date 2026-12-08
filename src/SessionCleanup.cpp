#include "SessionCleanup.h"
#include "SessionFiles.h"

namespace SessionCleanup
{
// Every string in a tree (property values, raw -- not XML-escaped), lower case.
static void collectText (const juce::ValueTree& v, juce::String& text)
{
    for (int i = 0; i < v.getNumProperties(); ++i)
        if (auto& value = v[v.getPropertyName (i)]; value.isString())
            text << value.toString().toLowerCase() << "\n";

    for (auto child : v)
        collectText (child, text);
}

static void collectText (const juce::XmlElement& e, juce::String& text)
{
    for (int i = 0; i < e.getNumAttributes(); ++i)
        text << e.getAttributeValue (i).toLowerCase() << "\n";

    for (auto* child : e.getChildIterator())
        collectText (*child, text);
}

Unused findUnused (te::Edit& edit, const juce::File& sessionFile)
{
    Unused result;
    const auto folder = SessionFiles::getAudioFolder (sessionFile);

    if (! folder.isDirectory())
        return result;

    // Everything this session (as it is now, saved or not) and the other sessions beside it mention.
    juce::String text;
    collectText (edit.state, text);

    for (auto& other : sessionFile.getParentDirectory().findChildFiles (juce::File::findFiles, false, "*.tracktionedit"))
        if (other != sessionFile)
            if (auto xml = juce::parseXML (other))
                collectText (*xml, text);

    for (auto& f : folder.findChildFiles (juce::File::findFiles, true))
    {
        if (f.isHidden() || f.getFileName().startsWithChar ('.'))
            continue;

        ++result.filesInFolder;

        if (! text.contains (f.getFileName().toLowerCase()))
        {
            result.files.add (f);
            result.bytes += f.getSize();
        }
    }

    return result;
}

int remove (const juce::Array<juce::File>& files, bool toTrash)
{
    int removed = 0;

    for (auto& f : files)
        if (toTrash ? f.moveToTrash() : f.deleteFile())
            ++removed;

    return removed;
}

void showDialog (te::Edit& edit, const juce::File& sessionFile, std::function<void (const juce::String&)> showStatus)
{
    if (! sessionFile.existsAsFile())
    {
        showStatus ("Save the session first -- Clean Up looks in its Audio Files folder");
        return;
    }

    auto unused = findUnused (edit, sessionFile);

    if (unused.files.isEmpty())
    {
        showStatus ("Nothing to clean up: all " + juce::String (unused.filesInFolder) + " files in Audio Files are used");
        return;
    }

    juce::String list;

    for (int i = 0; i < unused.files.size(); ++i)
    {
        if (i == 14)
        {
            list << "... and " << (unused.files.size() - i) << " more\n";
            break;
        }

        list << unused.files[i].getFileName() << "   (" << juce::File::descriptionOfSizeInBytes (unused.files[i].getSize()) << ")\n";
    }

    auto files = unused.files;
    const auto summary = juce::String (unused.files.size()) + " of " + juce::String (unused.filesInFolder) + " files in Audio Files aren't used by this session "
                         "(or any other session in its folder) -- " + juce::File::descriptionOfSizeInBytes (unused.bytes) + ":\n\n" + list
                         + "\nMove them to the Recycle Bin? (Undoing back past this point may bring back clips that played them; "
                           "restore the files from the Recycle Bin if so.)";

    juce::AlertWindow::showOkCancelBox (juce::MessageBoxIconType::QuestionIcon, "Clean Up Session", summary,
                                        "Move to Recycle Bin", "Cancel", nullptr,
                                        juce::ModalCallbackFunction::create ([files, showStatus] (int ok)
    {
        if (ok == 0)
            return;

        juce::int64 bytes = 0;

        for (auto& f : files)
            bytes += f.getSize();

        const auto removed = remove (files, true);
        showStatus ("Clean Up: " + juce::String (removed) + " unused file(s) moved to the Recycle Bin ("
                    + juce::File::descriptionOfSizeInBytes (bytes) + ")"
                    + (removed < files.size() ? " -- " + juce::String (files.size() - removed) + " couldn't be moved (in use?)" : juce::String()));
    }));
}

//==============================================================================
juce::String test (te::Edit& edit, const juce::File& sessionFile)
{
    juce::String r;
    const auto folder = SessionFiles::getAudioFolder (sessionFile);
    auto used = findUnused (edit, sessionFile);
    r << "before: " << used.filesInFolder << " files, " << used.files.size() << " unused" << juce::newLine;

    // An old take nothing plays; a file only another session in the folder uses;
    // a used file with "&" in its name (escaped in the saved XML).
    auto source = folder.findChildFiles (juce::File::findFiles, false, "*.wav")[0];
    auto oldTake = folder.getChildFile ("Old Take 3.wav");
    auto otherSessions = folder.getChildFile ("Other Session Take.wav");
    auto ampersand = folder.getChildFile ("R&B Kick.wav");
    source.copyFileTo (oldTake);
    source.copyFileTo (otherSessions);
    source.copyFileTo (ampersand);

    sessionFile.getSiblingFile ("Other Version.tracktionedit")
        .replaceWithText ("<EDIT><TRACK><AUDIOCLIP source=\"Audio Files/Other Session Take.wav\"/></TRACK></EDIT>");

    for (auto* t : te::getAudioTracks (edit))
        if (t->getName() == "Kick")
            t->insertWaveClip ("R&B Kick", ampersand, { { te::TimePosition::fromSeconds (30.0), te::TimeDuration::fromSeconds (1.0) } }, false);

    auto unused = findUnused (edit, sessionFile);
    juce::StringArray names;

    for (auto& f : unused.files)
        names.add (f.getFileName());

    r << "after adding 3: " << unused.filesInFolder << " files, unused: " << names.joinIntoString (", ")
      << " (" << juce::File::descriptionOfSizeInBytes (unused.bytes) << ")" << juce::newLine;

    r << "removed " << remove (unused.files, false) << "; old take still there: " << (oldTake.existsAsFile() ? "yes" : "no")
      << "; R&B Kick: " << (ampersand.existsAsFile() ? "kept" : "GONE") << "; other session's take: " << (otherSessions.existsAsFile() ? "kept" : "GONE") << juce::newLine;

    r << "afterwards: " << findUnused (edit, sessionFile).files.size() << " unused" << juce::newLine;
    return r;
}
}
