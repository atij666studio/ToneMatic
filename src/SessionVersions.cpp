#include "SessionVersions.h"

namespace SessionVersions
{
// The session's own name, without any version label it already has.
static juce::String baseName (const juce::File& sessionFile)
{
    return sessionFile.getFileNameWithoutExtension().upToFirstOccurrenceOf (" - ", false, false);
}

juce::File fileFor (const juce::File& sessionFile, const juce::String& label)
{
    return sessionFile.getParentDirectory().getNonexistentChildFile (juce::File::createLegalFileName (baseName (sessionFile) + " - " + label),
                                                                     sessionFile.getFileExtension(), false);
}

bool save (te::Edit& edit, const juce::File& sessionFile, const juce::String& label, juce::File* written)
{
    if (! sessionFile.existsAsFile() || label.trim().isEmpty())
        return false;

    const auto file = fileFor (sessionFile, label.trim());
    const bool ok = te::EditFileOperations (edit).writeToFile (file, false);

    if (written != nullptr)
        *written = file;

    return ok && file.existsAsFile();
}

juce::Array<juce::File> list (const juce::File& sessionFile)
{
    juce::Array<juce::File> versions;
    const auto base = baseName (sessionFile);

    for (auto& f : sessionFile.getParentDirectory().findChildFiles (juce::File::findFiles, false, "*" + sessionFile.getFileExtension()))
        if (f != sessionFile && (f.getFileNameWithoutExtension() == base || f.getFileNameWithoutExtension().startsWith (base + " - ")))
            versions.add (f);

    std::sort (versions.begin(), versions.end(), [] (const juce::File& a, const juce::File& b)
               { return a.getLastModificationTime() > b.getLastModificationTime(); });
    return versions;
}

void askAndSave (te::Edit& edit, const juce::File& sessionFile, std::function<void (const juce::String&)> status)
{
    if (! sessionFile.existsAsFile())
    {
        status ("Save the session first -- a version is kept beside it");
        return;
    }

    auto* w = new juce::AlertWindow ("Save Version", "Keeps the session as it is now under a name, beside it -- you stay in this one.",
                                     juce::MessageBoxIconType::NoIcon);
    w->addTextEditor ("label", "v" + juce::String (list (sessionFile).size() + 2) + " " + juce::Time::getCurrentTime().formatted ("%d %b %H.%M"), "Name");
    w->addButton ("Save", 1, juce::KeyPress (juce::KeyPress::returnKey));
    w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
    auto* e = &edit;

    w->enterModalState (true, juce::ModalCallbackFunction::create ([w, e, sessionFile, status] (int r)
    {
        if (r == 0)
            return;

        juce::File written;

        if (save (*e, sessionFile, w->getTextEditorContents ("label"), &written))
            status ("Version saved: " + written.getFileName());
        else
            status ("Couldn't save the version");
    }), true);
}
}
