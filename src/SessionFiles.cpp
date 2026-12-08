#include "SessionFiles.h"
#include "TakeFolders.h"
#include "NoteExtras.h"

juce::String SessionFiles::moveSessionTo (te::Edit& edit, const juce::File& newSessionFile,
                                         const std::function<void()>& switchEditFile)
{
    auto sessionFolder = newSessionFile.getParentDirectory();
    auto audioFolder = getAudioFolder (newSessionFile);

    // Each entry is a tree holding a "source" path: a clip, or one of the
    // TAKE entries loop recording leaves under it (the other takes' files).
    struct Source { juce::ValueTree node; juce::File original, dest; juce::Identifier prop = te::IDs::source; };
    juce::Array<Source> sources;

    // Resolve against the *current* session location, before anything moves.
    for (auto* track : te::getAudioTracks (edit))
        for (auto* clip : track->getClips())
            if (auto* audioClip = dynamic_cast<te::AudioClipBase*> (clip))
            {
                sources.add ({ clip->state, audioClip->getSourceFileReference().getFile(), {} });

                for (auto take : clip->state.getChildWithName (te::IDs::TAKES))
                    if (take.hasProperty (te::IDs::source))
                        sources.add ({ take, te::SourceFileReference (edit, take, te::IDs::source).getFile(), {} });
            }

    // Take folders' takes (see TakeFolders.h) -- including takes the comp
    // doesn't currently use.
    for (auto* track : te::getAudioTracks (edit))
        for (auto folder : TakeFolders::getFolders (track->state))
            for (auto take : folder)
                if (take.hasType (TakeFolders::takeType) && take.hasProperty (te::IDs::source))
                    sources.add ({ take, te::SourceFileReference (edit, take, te::IDs::source).getFile(), {} });

    // Playlists' stored clips (Playlists.h) and warped clips' original audio
    // (WarpMarkers.h: the WARP child's "original").
    for (auto* track : te::getAudioTracks (edit))
    {
        for (auto list : track->state.getChildWithName ("PLAYLISTS"))
            for (auto clip : list)
                if (clip.hasProperty (te::IDs::source))
                    sources.add ({ clip, te::SourceFileReference (edit, clip, te::IDs::source).getFile(), {} });

        for (auto* clip : track->getClips())
            if (auto warp = clip->state.getChildWithName ("WARP"); warp.hasProperty ("original"))
                sources.add ({ warp, te::SourceFileReference (edit, warp, "original").getFile(), {}, "original" });
    }

    // Copy first, repoint after, so a failed copy leaves the session
    // untouched instead of half-moved.
    for (int i = 0; i < sources.size(); ++i)
    {
        auto& s = sources.getReference (i);
        s.dest = s.original;

        if (! s.original.existsAsFile() || s.original.isAChildOf (sessionFolder))
            continue;

        // Two clips (or a clip and its takes) can share one source file --
        // copy it once and point both at the same copy. Only entries
        // already handled have a destination yet.
        for (int j = 0; j < i; ++j)
            if (sources[j].original == s.original)
                s.dest = sources[j].dest;

        if (s.dest != s.original)
            continue;

        if (! audioFolder.createDirectory())
            return "Couldn't create the folder " + audioFolder.getFullPathName();

        s.dest = audioFolder.getNonexistentChildFile (s.original.getFileNameWithoutExtension(),
                                                      s.original.getFileExtension(), false);

        if (! s.original.copyFileTo (s.dest))
            return "Couldn't copy " + s.original.getFullPathName() + " to " + s.dest.getFullPathName();
    }

    switchEditFile();

    // Re-store every path: relative to the session *folder* for files
    // inside it, absolute otherwise. Written directly rather than through
    // SourceFileReference::setToFile, because that encodes relative paths
    // from the session *file* ("..\Audio Files\x.wav") while the Edit's
    // resolver reads them as siblings of the file ("Audio Files\x.wav") --
    // a round trip through setToFile silently points one folder too high.
    // Not undoable: undoing would point clips back at the old location.
    for (auto& s : sources)
        if (s.dest != juce::File()) // never blank out a path we couldn't resolve
            s.node.setProperty (s.prop,
                                s.dest.isAChildOf (sessionFolder)
                                    ? s.dest.getRelativePathFrom (sessionFolder).replaceCharacter ('\\', '/')
                                    : s.dest.getFullPathName(),
                                nullptr);

    return {};
}

namespace
{
    // Every tree in the session holding a file path, and the property it's in.
    void forEachFileReference (te::Edit& edit, const std::function<void (juce::ValueTree, juce::Identifier)>& f)
    {
        for (auto* track : te::getAudioTracks (edit))
        {
            for (auto* clip : track->getClips())
            {
                if (dynamic_cast<te::AudioClipBase*> (clip) != nullptr)
                    f (clip->state, te::IDs::source);

                for (auto take : clip->state.getChildWithName (te::IDs::TAKES))
                    if (take.hasProperty (te::IDs::source))
                        f (take, te::IDs::source);

                if (auto warp = clip->state.getChildWithName ("WARP"); warp.hasProperty ("original"))
                    f (warp, "original");
            }

            for (auto folder : TakeFolders::getFolders (track->state))
                for (auto take : folder)
                    if (take.hasType (TakeFolders::takeType) && take.hasProperty (te::IDs::source))
                        f (take, te::IDs::source);

            for (auto list : track->state.getChildWithName ("PLAYLISTS"))
                for (auto clip : list)
                    if (clip.hasProperty (te::IDs::source))
                        f (clip, te::IDs::source);
        }
    }
}

juce::StringArray SessionFiles::findMissing (te::Edit& edit)
{
    juce::StringArray missing;

    forEachFileReference (edit, [&] (juce::ValueTree v, juce::Identifier prop)
    {
        auto file = te::SourceFileReference (edit, v, prop).getFile();

        if (v[prop].toString().isNotEmpty() && ! v[prop].toString().startsWithChar ('{') && ! file.existsAsFile())
            missing.addIfNotAlreadyThere (file.getFileName());
    });

    return missing;
}

int SessionFiles::relink (te::Edit& edit, const juce::File& sessionFile, const juce::File& folder)
{
    // Every file under the folder, by lower-case name (the first one wins).
    std::map<juce::String, juce::File> byName;

    for (auto& f : folder.findChildFiles (juce::File::findFiles, true))
        byName.emplace (f.getFileName().toLowerCase(), f);

    const auto sessionFolder = sessionFile.getParentDirectory();
    auto* um = &edit.getUndoManager();
    um->beginNewTransaction ("Relink Audio");
    int found = 0;

    forEachFileReference (edit, [&] (juce::ValueTree v, juce::Identifier prop)
    {
        const auto path = v[prop].toString();
        auto file = te::SourceFileReference (edit, v, prop).getFile();

        if (path.isEmpty() || path.startsWithChar ('{') || file.existsAsFile())
            return;

        if (auto it = byName.find (file.getFileName().toLowerCase()); it != byName.end())
        {
            v.setProperty (prop, it->second.isAChildOf (sessionFolder) ? it->second.getRelativePathFrom (sessionFolder).replaceCharacter ('\\', '/')
                                                                        : it->second.getFullPathName(), um);
            ++found;
        }
    });

    return found;
}

juce::String SessionFiles::saveCopyIn (te::Edit& edit, const juce::File& currentSessionFile, const juce::File& dest)
{
    // The session as it is now, written beside itself (so its relative paths
    // still resolve), opened as a second Edit, moved to dest and saved there.
    auto temp = currentSessionFile.getSiblingFile (".copy-" + juce::String::toHexString (juce::Random::getSystemRandom().nextInt64())
                                                    + ".tracktionedit");

    if (! te::EditFileOperations (edit).writeToFile (temp, false))
        return "Couldn't write the session.";

    auto copy = te::loadEditFromFile (edit.engine, temp);
    temp.deleteFile();

    if (copy == nullptr)
        return "Couldn't make the copy.";

    if (! dest.getParentDirectory().createDirectory())
        return "Couldn't create " + dest.getParentDirectory().getFullPathName();

    auto* raw = copy.get();
    auto error = moveSessionTo (*copy, dest, [raw, dest] { raw->editFileRetriever = [dest] { return dest; }; });

    if (error.isEmpty() && ! te::EditFileOperations (*copy).writeToFile (dest, false))
        error = "Couldn't write " + dest.getFullPathName();

    return error;
}

juce::String SessionFiles::importAudio (te::AudioTrack& track, const juce::File& file, double startSeconds)
{
    auto& edit = track.edit;

    // Standard MIDI files become MIDI clips (their notes live inside the
    // session, so there's no file to copy).
    if (file.hasFileExtension (".mid;.midi"))
    {
        auto clip = te::createClipFromFile (file, track, false);

        if (clip == nullptr)
            return file.getFileName() + " has no MIDI notes in it.";

        clip->setStart (te::TimePosition::fromSeconds (juce::jmax (0.0, startSeconds)), false, true);
        clip->setName (file.getFileNameWithoutExtension());
        return {};
    }

    if (! te::AudioFile (edit.engine, file).isValid())
        return file.getFileName() + " isn't an audio file this app can read.";

    auto sessionFile = edit.editFileRetriever ? edit.editFileRetriever() : juce::File();
    auto dest = file;

    if (sessionFile != juce::File() && ! file.isAChildOf (sessionFile.getParentDirectory()))
    {
        auto folder = getAudioFolder (sessionFile);

        if (! folder.createDirectory())
            return "Couldn't create the folder " + folder.getFullPathName();

        dest = folder.getNonexistentChildFile (file.getFileNameWithoutExtension(), file.getFileExtension(), false);

        if (! file.copyFileTo (dest))
            return "Couldn't copy " + file.getFullPathName() + " to " + dest.getFullPathName();
    }

    // Compressed files (MP3, M4A, WMA... -- what the engine can only play via a
    // decoded proxy) become WAV in the session, as Pro Tools converts on
    // import: the waveform shows at once, editing is quick, and every tool
    // (Split into Stems, Spectral Edit...) can read it.
    if (te::AudioFile (edit.engine, dest).getInfo().needsCachedProxy)
    {
        auto& formats = edit.engine.getAudioFileFormatManager().readFormatManager;
        std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (dest));

        if (reader == nullptr)
            return "Couldn't decode " + file.getFileName();

        auto folder = sessionFile != juce::File() ? getAudioFolder (sessionFile) : dest.getParentDirectory();
        folder.createDirectory();
        auto wav = folder.getNonexistentChildFile (file.getFileNameWithoutExtension(), ".wav", false);
        std::unique_ptr<juce::OutputStream> stream (wav.createOutputStream().release());
        auto options = juce::AudioFormatWriterOptions().withSampleRate (reader->sampleRate)
                                                       .withNumChannels ((int) juce::jmax (1u, reader->numChannels))
                                                       .withBitsPerSample (24);
        auto writer = stream != nullptr ? juce::WavAudioFormat().createWriterFor (stream, options) : nullptr;

        if (writer == nullptr || ! writer->writeFromAudioReader (*reader, 0, reader->lengthInSamples))
        {
            writer.reset();
            wav.deleteFile();
            return "Couldn't convert " + file.getFileName() + " to WAV";
        }

        writer.reset();
        reader.reset();

        if (dest != file)   // the compressed copy made above isn't needed now
            dest.deleteFile();

        dest = wav;
    }

    auto length = te::AudioFile (edit.engine, dest).getLength();

    if (length <= 0.0)
        return file.getFileName() + " has no audio in it.";

    auto start = te::TimePosition::fromSeconds (juce::jmax (0.0, startSeconds));
    te::ClipPosition position { { start, start + te::TimeDuration::fromSeconds (length) }, {} };

    auto clip = track.insertWaveClip (file.getFileNameWithoutExtension(), dest, position, false);

    if (clip == nullptr)
        return "Couldn't add " + file.getFileName() + " to the track.";

    // As in Pro Tools: a file comes in at its own speed, even one tagged as
    // a loop at another tempo (the engine would otherwise stretch it to the
    // session's tempo -- a 180 BPM drum loop played 1.5x long at 120).
    clip->setAutoTempo (false);
    clip->setAutoPitch (false);
    clip->setPosition (position);

    return {};
}

juce::File SessionFiles::findNewestBackup (const juce::File& sessionFile, juce::File folder)
{
    if (folder == juce::File())
        folder = sessionFile.getParentDirectory().getChildFile ("Session File Backups");

    auto backups = folder.findChildFiles (juce::File::findFiles, false, sessionFile.getFileNameWithoutExtension() + ".bak.*");
    std::sort (backups.begin(), backups.end(), [] (const juce::File& a, const juce::File& b) { return a.getFileName() > b.getFileName(); });
    return backups.isEmpty() ? juce::File() : backups.getFirst();
}

juce::File SessionFiles::writeBackup (te::Edit& edit, const juce::File& sessionFile, int maxBackups, juce::File folder)
{
    if (folder == juce::File())
        folder = sessionFile.getParentDirectory().getChildFile ("Session File Backups");

    if (! folder.createDirectory())
        return {};

    auto stamp = juce::Time::getCurrentTime().formatted ("%Y-%m-%d_%H-%M-%S");
    auto backup = folder.getChildFile (sessionFile.getFileNameWithoutExtension() + ".bak." + stamp
                                        + sessionFile.getFileExtension());

    if (! te::EditFileOperations (edit).writeToFile (backup, false))
        return {};

    // Clip paths are stored relative to the session folder, but the backup
    // lives one folder down -- opened as-is, every clip would be offline.
    // Make them absolute in the backup so it opens with its audio intact.
    if (auto xml = juce::XmlDocument::parse (backup))
    {
        auto sessionFolder = sessionFile.getParentDirectory();
        bool changed = false;

        std::function<void (juce::XmlElement&)> absolutise = [&] (juce::XmlElement& e)
        {
            if (e.hasAttribute ("source"))
            {
                auto src = e.getStringAttribute ("source");

                if (src.isNotEmpty() && ! juce::File::isAbsolutePath (src) && ! src.startsWithChar ('{'))
                {
                    e.setAttribute ("source", sessionFolder.getChildFile (src).getFullPathName());
                    changed = true;
                }
            }

            for (auto* child : e.getChildIterator())
                absolutise (*child);
        };

        absolutise (*xml);

        if (changed)
            xml->writeTo (backup);
    }

    // Keep only the newest maxBackups for this session.
    auto backups = folder.findChildFiles (juce::File::findFiles, false,
                                          sessionFile.getFileNameWithoutExtension() + ".bak.*");

    std::sort (backups.begin(), backups.end(), [] (const juce::File& a, const juce::File& b)
               { return a.getFileName() > b.getFileName(); }); // timestamped names sort by age

    for (int i = maxBackups; i < backups.size(); ++i)
        backups.getReference (i).deleteFile();

    return backup;
}

void SessionFiles::normaliseSourcePaths (te::Edit& edit)
{
    auto normalise = [] (juce::ValueTree node)
    {
        auto src = node.getProperty (te::IDs::source).toString();

        if (src.containsChar ('\\') && ! juce::File::isAbsolutePath (src) && ! src.startsWithChar ('{'))
            node.setProperty (te::IDs::source, src.replaceCharacter ('\\', '/'), nullptr); // not an undoable edit
    };

    for (auto* track : te::getAudioTracks (edit))
    {
        for (auto* clip : track->getClips())
        {
            normalise (clip->state);

            for (auto take : clip->state.getChildWithName (te::IDs::TAKES))
                normalise (take);
        }

        for (auto folder : TakeFolders::getFolders (track->state))
            for (auto take : folder)
                if (take.hasType (TakeFolders::takeType))
                    normalise (take);
    }
}

juce::String SessionFiles::getImportWildcard (te::Engine& engine)
{
    return engine.getAudioFileFormatManager().readFormatManager.getWildcardForAllFormats() + ";*.mid;*.midi";
}

juce::MidiMessageSequence AtijEngineBehaviour::createPlaybackMidiSequence (const te::MidiList& list, te::MidiClip& clip,
                                                                          te::MidiList::TimeBase timeBase, bool generateMPE)
{
    return NoteExtras::decorate (list, clip, timeBase, generateMPE,
                                 te::MidiList::createDefaultPlaybackMidiSequence (list, clip, timeBase, generateMPE));
}

juce::File AtijEngineBehaviour::getFileForNewAudioRecording (te::Track& track, const juce::String& fileExtension)
{
    if (! track.edit.editFileRetriever)
        return {};

    auto sessionFile = track.edit.editFileRetriever();

    if (sessionFile == juce::File())
        return {};

    auto folder = SessionFiles::getAudioFolder (sessionFile);
    auto baseName = juce::File::createLegalFileName (track.getName());

    if (baseName.isEmpty())
        baseName = "Audio";

    for (int take = 1;; ++take)
    {
        auto f = folder.getChildFile (baseName + "_" + juce::String (take).paddedLeft ('0', 2) + fileExtension);

        if (! f.exists())
            return f;
    }
}
