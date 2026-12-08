#pragma once

#include <JuceHeader.h>

// A DAW-neutral description of a project, which every importer (Reaper,
// Pro Tools, AAF/Logic, energyXT...) fills in from its own format and
// ProjectBuilder turns into a ToneMatic session. Only what ToneMatic can
// reproduce lives here; anything an importer has to leave behind (plugin
// settings, stretched clips, sends...) goes in `notes`, which is shown to
// the user after the import so nothing is lost silently.
namespace Import
{
    struct MidiNote
    {
        int pitch = 60;
        double startBeats = 0.0;   // from the clip's start
        double lengthBeats = 0.25;
        int velocity = 100;
    };

    struct Clip
    {
        juce::String name;
        double startSeconds = 0.0;     // on the timeline
        double lengthSeconds = 0.0;
        double sourceOffsetSeconds = 0.0;

        // Audio clips: the source file (resolved to an absolute path where
        // possible; a missing file still imports, as an offline clip).
        juce::File audioFile;
        float gainDb = 0.0f;
        double fadeInSeconds = 0.0, fadeOutSeconds = 0.0;
        bool muted = false;

        // MIDI clips (isMidi): notes relative to the clip's start.
        bool isMidi = false;
        std::vector<MidiNote> notes;
    };

    // A send into a track from another one (Reaper's receive).
    struct Send
    {
        int sourceTrack = -1;          // index into Project::tracks
        float levelDb = 0.0f;
        bool preFader = false;
    };

    // One sample of a sampler instrument (an Ableton Drum Rack pad, say),
    // played at its own pitch on `note`.
    struct SamplerSound
    {
        juce::File file;
        int note = 60;
        double startSeconds = 0.0, lengthSeconds = 0.0; // the part of the file played (0 length: all of it)
        float gainDb = 0.0f;
        bool oneShot = false;          // plays out in full instead of stopping at note-off
    };

    // One breakpoint of a track's volume or pan automation.
    struct AutomationPoint
    {
        double seconds = 0.0;
        float value = 0.0f;            // volume: dB; pan: -1 (left) .. 1 (right)
        bool hold = false;             // stays at this value until the next point (a step), instead of gliding
    };

    struct Track
    {
        juce::String name;
        std::vector<AutomationPoint> volumeAutomation, panAutomation;   // in time order
        std::vector<SamplerSound> samplerSounds; // non-empty: the track gets ToneMatic's sampler with these
        float volumeDb = 0.0f;
        float pan = 0.0f;              // -1 (left) .. 1 (right)
        bool muted = false, solo = false;
        std::vector<Clip> clips;
        juce::StringArray pluginNames; // what was on the track, for the report
        juce::String instrument;       // what played its MIDI in the original, if known (picks a stand-in sound)

        // Folders (Reaper's): +1 makes this track a folder whose children
        // follow it (it becomes a Track Stack); -n means this track is the
        // last child of n folders. 0 for an ordinary track.
        int folderDepth = 0;
        bool toMaster = true;          // false: its main output goes nowhere
        int outputTo = -1;             // index into Project::tracks: its main output feeds that track (a bus) instead
        std::vector<Send> receives;
    };

    struct TempoChange
    {
        double seconds = 0.0;
        double bpm = 120.0;
        bool rampToNext = false;       // glide to the next change instead of jumping
        double quarterNotes = -1.0;    // where it is in quarter notes, when the file says (BeatTempoMap); -1: only `seconds` is known
    };

    struct Marker
    {
        juce::String name;
        double seconds = 0.0;
    };

    struct Project
    {
        juce::String name;             // used as the new session's name
        juce::String sourceFormat;     // e.g. "Reaper"
        double bpm = 120.0;
        int timeSigNumerator = 4, timeSigDenominator = 4;
        std::vector<TempoChange> tempoChanges; // after the start (bpm is the starting tempo)
        std::vector<Track> tracks;
        std::vector<Marker> markers;
        juce::StringArray notes;       // things that didn't (fully) come across
    };

    // For formats that keep times in beats (quarter notes): a tempo map that
    // converts them to seconds with Tracktion's own tempo maths, so clips land
    // exactly where the rebuilt tempo map puts their bars -- ramps included.
    class BeatTempoMap
    {
    public:
        struct Point { double beat = 0.0, bpm = 120.0; bool rampToNext = false; };

        // Points in any order; none at beat 0 means `startBpm` until the first.
        BeatTempoMap (double startBpm, std::vector<Point> points);

        double toSeconds (double beats) const;
        double toBeats (double seconds) const;
        double secondsBetween (double fromBeat, double toBeat) const   { return toSeconds (toBeat) - toSeconds (fromBeat); }

        // Fills the project's starting tempo and its changes (in seconds).
        void fillProject (Project&) const;

    private:
        std::vector<Point> points;
        std::unique_ptr<tracktion::tempo::Sequence> sequence;
    };

    // Each importer: returns an error message on failure, empty on success.
    using Importer = std::function<juce::String (const juce::File&, Project&)>;
}
