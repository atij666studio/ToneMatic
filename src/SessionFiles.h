#pragma once

#include <JuceHeader.h>

namespace te = tracktion;

// Where a session's audio lives on disk, PT-style: every session file has
// an "Audio Files" folder next to it, and that's where recordings land and
// where Save As gathers any audio the session uses from elsewhere.
namespace SessionFiles
{
    inline juce::File getAudioFolder (const juce::File& sessionFile)
    {
        return sessionFile.getParentDirectory().getChildFile ("Audio Files");
    }

    // Moves a session to newSessionFile: copies every clip source file
    // that isn't already inside the new session's folder into its "Audio
    // Files" folder, calls switchEditFile (which must make the Edit's
    // editFileRetriever return newSessionFile), then repoints every clip.
    // That order matters: clip paths are stored *relative to the session
    // file*, so they have to be resolved to real files before the switch
    // and re-stored after it -- even for clips that didn't need copying,
    // whose relative paths would otherwise silently point somewhere new.
    // The result is a self-contained session rather than one quietly
    // depending on the temporary "Untitled" folder or anywhere else.
    // Returns an error message (with nothing switched), or {} on success.
    juce::String moveSessionTo (te::Edit&, const juce::File& newSessionFile,
                                const std::function<void()>& switchEditFile);

    // PT's Save Copy In: a self-contained copy -- the session and every file
    // it uses, in dest's folder ("Audio Files") -- while the open session
    // stays as it is. For taking a session to another studio. Returns an
    // error, or {}.
    juce::String saveCopyIn (te::Edit&, const juce::File& currentSessionFile, const juce::File& dest);

    // PT's Relink: the audio files the session can't find (clips, takes,
    // playlists, warp originals), by name...
    juce::StringArray findMissing (te::Edit&);

    // ...and looked for in `folder` and below, by file name; every match is
    // repointed (one undo step). Returns how many were found.
    int relink (te::Edit&, const juce::File& sessionFile, const juce::File& folder);

    // Also imports Standard MIDI Files (.mid) as MIDI clips.
    // PT's "Import Audio" with the Copy option: copies the file into the
    // session's "Audio Files" folder (unless it's already inside the
    // session folder) and places it on the track as a clip starting at
    // startSeconds. Returns an error message, or {} on success.
    juce::String importAudio (te::AudioTrack&, const juce::File&, double startSeconds);

    // Rewrites relative clip paths with forward slashes. Windows stores
    // "Audio Files\x.wav", which macOS reads as one odd file name -- every
    // clip of a Windows-made session would be offline on a Mac. Forward
    // slashes work on both, so sessions are normalised on save and load.
    void normaliseSourcePaths (te::Edit&);

    // "*.wav;*.aif;..." for every format the engine can read.
    juce::String getImportWildcard (te::Engine&);

    // PT's "Session File Backups": writes a timestamped copy of the session
    // to "<session folder>/Session File Backups/" and deletes all but the
    // newest maxBackups. Doesn't touch the real session file or the
    // Edit's saved/unsaved state. Returns the file written, or {} on failure.
    juce::File writeBackup (te::Edit&, const juce::File& sessionFile, int maxBackups = 10, juce::File folder = {});

    // The newest backup of this session (in `folder`, or its own "Session
    // File Backups"), or none.
    juce::File findNewestBackup (const juce::File& sessionFile, juce::File folder = {});
}

// Engine-wide behaviour overrides. Only what this app needs to differ from
// Tracktion's defaults lives here.
class AtijEngineBehaviour : public te::EngineBehaviour
{
public:
    // "<session folder>/Audio Files/<track name>_01.wav", counting up to
    // the first unused number -- PT's own naming, instead of Tracktion's
    // default of dropping takes loose next to the session file.
    juce::File getFileForNewAudioRecording (te::Track&, const juce::String& fileExtension) override;

    // Opening the audio device is most of startup (3.4 s of 4.1 s measured,
    // most of it probing every driver type). With a window, the app opens
    // it once the window is up instead (MainComponent::openAudioDevices);
    // command-line renders keep the engine's own up-front open.
    static inline bool deferAudioDeviceOpen = false;
    bool autoInitialiseDeviceManager() override   { return ! deferAudioDeviceOpen; }

    // MIDI clips' playback: the default, plus each note's chance mark and
    // articulation switch (NoteExtras.h).
    juce::MidiMessageSequence createPlaybackMidiSequence (const te::MidiList&, te::MidiClip&, te::MidiList::TimeBase, bool generateMPE) override;

    // Plugins: as many as you like, as in Reaper (Tracktion stops a track at 16 -- 14 inserts once
    // its fader and meter are counted -- a clip at 5 and the master at 4).
    te::EditLimits getEditLimits() override
    {
        te::EditLimits limits;
        limits.maxPluginsOnTrack = 1000;
        limits.maxPluginsOnClip = 1000;
        limits.maxNumMasterPlugins = 1000;
        return limits;
    }

    // Control surfaces: only Mackie Control (and its XT extenders) -- the
    // protocol most fader controllers offer (ControlSurfaces.h).
    ControlSurfaces getDesiredControlSurfaces() override
    {
        ControlSurfaces c;
        c.mackieC4 = c.iconProG2 = c.tranzport = c.alphaTrack = c.remoteSL = c.remoteSLCompact = c.automap = false;
        c.mackieMCU = true;
        return c;
    }
};
