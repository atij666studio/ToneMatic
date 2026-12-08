#include "StartupProfile.h"
#include "MediaBrowser.h"
#include "LoopSync.h"
#include "AudioAnalysis.h"
#include "pt/PTColours.h"

namespace
{
    constexpr const char* folderKey     = "mediaBrowserFolder";
    constexpr const char* favouritesKey = "mediaBrowserFavourites";
    constexpr const char* autoKey       = "mediaBrowserAutoPreview";
    constexpr const char* syncKey       = "mediaBrowserSyncPreview";
    constexpr const char* volumeKey     = "mediaBrowserVolumeDb";

    //==============================================================================
    // Plays MIDI files for preview with a plain sine synth -- enough to hear
    // the notes and rhythm without loading an instrument.
    struct SineSound : juce::SynthesiserSound
    {
        bool appliesToNote (int) override    { return true; }
        bool appliesToChannel (int) override { return true; }
    };

    struct SineVoice : juce::SynthesiserVoice
    {
        bool canPlaySound (juce::SynthesiserSound* s) override { return dynamic_cast<SineSound*> (s) != nullptr; }

        void startNote (int note, float velocity, juce::SynthesiserSound*, int) override
        {
            phase = 0.0;
            delta = juce::MathConstants<double>::twoPi * juce::MidiMessage::getMidiNoteInHertz (note) / getSampleRate();
            level = 0.25f * velocity;
            env.setSampleRate (getSampleRate());
            env.setParameters ({ 0.005f, 0.1f, 0.7f, 0.15f });
            env.noteOn();
        }

        void stopNote (float, bool allowTailOff) override
        {
            if (allowTailOff) env.noteOff();
            else              { env.reset(); clearCurrentNote(); }
        }

        void pitchWheelMoved (int) override {}
        void controllerMoved (int, int) override {}

        void renderNextBlock (juce::AudioBuffer<float>& out, int start, int num) override
        {
            if (! isVoiceActive())
                return;

            for (int i = start; i < start + num; ++i)
            {
                auto s = (float) std::sin (phase) * level * env.getNextSample();
                phase += delta;

                for (int ch = 0; ch < out.getNumChannels(); ++ch)
                    out.addSample (ch, i, s);

                if (! env.isActive())
                {
                    clearCurrentNote();
                    break;
                }
            }
        }

        double phase = 0.0, delta = 0.0;
        float level = 0.0f;
        juce::ADSR env;
    };

    struct MidiPreviewSource : juce::AudioSource
    {
        MidiPreviewSource()
        {
            for (int i = 0; i < 16; ++i)
                synth.addVoice (new SineVoice());

            synth.addSound (new SineSound());
        }

        void prepareToPlay (int, double newSampleRate) override
        {
            const juce::ScopedLock sl (lock);
            sampleRate = newSampleRate;
            synth.setCurrentPlaybackSampleRate (newSampleRate);
        }

        void releaseResources() override {}

        void getNextAudioBlock (const juce::AudioSourceChannelInfo& info) override
        {
            info.clearActiveBufferRegion();
            const juce::ScopedLock sl (lock);

            if (! playing)
                return;

            juce::MidiBuffer events;
            auto end = position + info.numSamples;

            for (; nextEvent < sequence.getNumEvents(); ++nextEvent)
            {
                auto& m = sequence.getEventPointer (nextEvent)->message;
                auto at = (juce::int64) (m.getTimeStamp() * sampleRate);

                if (at >= end)
                    break;

                events.addEvent (m, (int) juce::jmax ((juce::int64) 0, at - position));
            }

            synth.renderNextBlock (*info.buffer, events, info.startSample, info.numSamples);
            info.buffer->applyGain (info.startSample, info.numSamples, gain);
            position = end;

            // Done once every event has played and the last notes have faded.
            if (nextEvent >= sequence.getNumEvents() && position > lengthSamples + (juce::int64) sampleRate / 2)
                playing = false;
        }

        void start (const juce::MidiMessageSequence& s, double lengthSeconds)
        {
            const juce::ScopedLock sl (lock);
            sequence = s;
            position = 0;
            nextEvent = 0;
            lengthSamples = (juce::int64) (lengthSeconds * sampleRate);
            synth.allNotesOff (0, false);
            playing = true;
        }

        void stop()
        {
            const juce::ScopedLock sl (lock);
            playing = false;
            synth.allNotesOff (0, false);
        }

        juce::CriticalSection lock;
        juce::Synthesiser synth;
        juce::MidiMessageSequence sequence;
        double sampleRate = 44100.0;
        juce::int64 position = 0, lengthSamples = 0;
        int nextEvent = 0;
        float gain = 1.0f;
        std::atomic<bool> playing { false };
    };

    // Passes audio through and remembers the loudest sample since the UI
    // last asked -- the preview meter.
    struct MeteringSource : juce::AudioSource
    {
        explicit MeteringSource (juce::AudioSource& s) : source (s) {}

        void prepareToPlay (int block, double rate) override  { source.prepareToPlay (block, rate); }
        void releaseResources() override                     { source.releaseResources(); }

        void getNextAudioBlock (const juce::AudioSourceChannelInfo& info) override
        {
            source.getNextAudioBlock (info);
            auto mag = info.buffer->getMagnitude (info.startSample, info.numSamples);

            if (mag > peak.load())
                peak = mag;
        }

        float takePeak()   { return peak.exchange (0.0f); }

        juce::AudioSource& source;
        std::atomic<float> peak { 0.0f };
    };

    // A MIDI file's notes, every track merged, timestamped in seconds.
    bool readMidiFile (const juce::File& file, juce::MidiMessageSequence& result, double& lengthSeconds)
    {
        juce::FileInputStream in (file);
        juce::MidiFile mf;

        if (! in.openedOk() || ! mf.readFrom (in))
            return false;

        mf.convertTimestampTicksToSeconds();
        result.clear();

        for (int i = 0; i < mf.getNumTracks(); ++i)
            result.addSequence (*mf.getTrack (i), 0.0);

        result.updateMatchedPairs();
        lengthSeconds = result.getEndTime();
        return true;
    }
}

//==============================================================================
class MediaBrowser::Preview
{
public:
    explicit Preview (te::Engine& e)
        : engine (e), deviceManager (e.getDeviceManager().deviceManager)
    {
        readAheadThread.startThread();
        mixer.addInputSource (&transport, false);
        mixer.addInputSource (&midi, false);
        player.setSource (&meter);

        // The device manager sums every callback's output, so preview
        // plays beside the engine without touching the session.
        deviceManager.addAudioCallback (&player);
    }

    ~Preview()
    {
        deviceManager.removeAudioCallback (&player);
        player.setSource (nullptr);
        transport.setSource (nullptr);
        mixer.removeAllInputs();
    }

    // Starts playing the file from the top; false if it can't be read.
    bool play (const juce::File& file)
    {
        stop();

        if (file.hasFileExtension (".mid;.midi"))
        {
            juce::MidiMessageSequence seq;
            double length = 0.0;

            if (! readMidiFile (file, seq, length))
                return false;

            midi.start (seq, length);
            return true;
        }

        auto* reader = engine.getAudioFileFormatManager().readFormatManager.createReaderFor (file);

        if (reader == nullptr)
            return false;

        auto sourceRate = reader->sampleRate;
        auto channels = (int) reader->numChannels;
        auto newSource = std::make_unique<juce::AudioFormatReaderSource> (reader, true);
        transport.setSource (newSource.get(), 32768, &readAheadThread, sourceRate, channels);
        readerSource = std::move (newSource);
        transport.setPosition (0.0);
        transport.start();
        return true;
    }

    // Plays audio already in memory, looping, from `startSeconds` (the
    // Sync preview's tempo-matched loop).
    void playLooped (const juce::AudioBuffer<float>& audio, double sampleRate, double startSeconds)
    {
        stop();
        memorySource = std::make_unique<juce::MemoryAudioSource> (const_cast<juce::AudioBuffer<float>&> (audio), true, true);
        transport.setSource (memorySource.get(), 0, nullptr, sampleRate, audio.getNumChannels());
        transport.setPosition (startSeconds);
        transport.start();
    }

    void stop()
    {
        transport.stop();
        transport.setSource (nullptr);
        readerSource.reset();
        memorySource.reset();
        midi.stop();
    }

    bool isPlaying() const   { return transport.isPlaying() || midi.playing; }
    float takePeak()         { return meter.takePeak(); }

    void setGainDb (float db)
    {
        auto g = juce::Decibels::decibelsToGain (db);
        transport.setGain (g);
        midi.gain = g;
    }

private:
    te::Engine& engine;
    juce::AudioDeviceManager& deviceManager;
    juce::TimeSliceThread readAheadThread { "Media preview" };
    juce::AudioSourcePlayer player;
    juce::MixerAudioSource mixer;
    juce::AudioTransportSource transport;
    std::unique_ptr<juce::AudioFormatReaderSource> readerSource;
    std::unique_ptr<juce::MemoryAudioSource> memorySource;
    MidiPreviewSource midi;
    MeteringSource meter { mixer };
};

//==============================================================================
// Search results: file name, and the folder it's in relative to where the
// search started. Drags carry the same description as the tree.
class MediaBrowser::ResultsList : public juce::ListBox,
                                  private juce::ListBoxModel
{
public:
    explicit ResultsList (MediaBrowser& o) : juce::ListBox ("Search results", nullptr), owner (o)
    {
        setModel (this);
        setMultipleSelectionEnabled (true);
        setRowHeight (20);
        setColour (juce::ListBox::backgroundColourId, PT::recessedBg);
    }

    void lookAndFeelChanged() override
    {
        setColour (juce::ListBox::backgroundColourId, PT::recessedBg);
        juce::ListBox::lookAndFeelChanged();
    }

    void setFiles (const juce::Array<juce::File>& newFiles, const juce::File& searchRoot)
    {
        files = newFiles;
        root = searchRoot;
        deselectAllRows();
        updateContent();
        repaint();
    }

    juce::File getSelectedFile() const
    {
        auto row = getSelectedRow();
        return juce::isPositiveAndBelow (row, files.size()) ? files[row] : juce::File();
    }

    juce::StringArray getSelectedPaths() const
    {
        juce::StringArray paths;

        for (int i = 0; i < getNumSelectedRows(); ++i)
            if (auto row = getSelectedRow (i); juce::isPositiveAndBelow (row, files.size()))
                paths.add (files[row].getFullPathName());

        return paths;
    }

    int getNumRows() override   { return files.size(); }

    void paintListBoxItem (int row, juce::Graphics& g, int width, int height, bool isRowSelected) override
    {
        if (! juce::isPositiveAndBelow (row, files.size()))
            return;

        if (isRowSelected)
            g.fillAll (PT::toolSelected);

        auto& f = files.getReference (row);
        auto area = juce::Rectangle<int> (0, 0, width, height).reduced (6, 0);

        g.setColour (PT::textPrimary);
        g.setFont (juce::Font (juce::FontOptions (13.0f)));
        auto nameWidth = juce::jmin (area.getWidth() * 2 / 3, juce::GlyphArrangement::getStringWidthInt (g.getCurrentFont(), f.getFileName()) + 12);
        g.drawText (f.getFileName(), area.removeFromLeft (nameWidth), juce::Justification::centredLeft, true);

        g.setColour (isRowSelected ? PT::textPrimary.withAlpha (0.8f) : PT::textDimmed);
        g.setFont (juce::Font (juce::FontOptions (11.0f)));
        g.drawText (f.getParentDirectory().getRelativePathFrom (root), area, juce::Justification::centredRight, true);
    }

    void selectedRowsChanged (int) override                           { owner.selectionChanged(); }
    void listBoxItemDoubleClicked (int, const juce::MouseEvent&) override { owner.fileDoubleClicked (getSelectedFile()); }
    juce::var getDragSourceDescription (const juce::SparseSet<int>&) override { return dragDescription; }

private:
    MediaBrowser& owner;
    juce::Array<juce::File> files;
    juce::File root;
};

//==============================================================================
// The palette's colours for the parts that don't draw themselves (the theme can change).
void MediaBrowser::lookAndFeelChanged()
{
    tree.setColour (juce::TreeView::backgroundColourId, PT::recessedBg);
    tree.setColour (juce::FileTreeComponent::textColourId, PT::textPrimary);
    tree.setColour (juce::TreeView::selectedItemBackgroundColourId, PT::toolSelected);
    searchBox.setTextToShowWhenEmpty ("Search this folder...", PT::textDimmed);
    searchBox.setTitle ("Search this folder");
    searchBox.setColour (juce::TextEditor::backgroundColourId, PT::recessedBg);
    searchBox.setColour (juce::TextEditor::textColourId, PT::textPrimary);
    searchBox.setColour (juce::TextEditor::outlineColourId, PT::windowBg);
    searchBox.applyColourToAllText (PT::textPrimary);
    infoLabel.setColour (juce::Label::textColourId, PT::textSecondary);
    repaint();
}

MediaBrowser::MediaBrowser (te::Engine& e, juce::PropertiesFile& s, const juce::String& wildcard)
    : engine (e), settings (s),
      filter (wildcard, "*", "Audio and MIDI files"),
      mediaWildcard (wildcard)
{
    preview = std::make_unique<Preview> (engine);
    scanThread.startThread();

    favourites = juce::StringArray::fromLines (settings.getValue (favouritesKey));
    favourites.removeEmptyStrings();

    tree.addListener (this);
    tree.setDragAndDropDescription (dragDescription);
    tree.setMultiSelectEnabled (true);
    tree.setDefaultOpenness (false);
    addAndMakeVisible (tree);

    addAndMakeVisible (locationBox);
    locationBox.onChange = [this] { locationChosen(); };

    addAndMakeVisible (searchBox);
    searchBox.onTextChange = [this]
    {
        // Wait for a pause in typing before searching.
        searchDueAt = juce::Time::getMillisecondCounter() + 300;
    };
    searchBox.onEscapeKey = [this] { searchBox.clear(); endSearch(); };
    searchBox.onReturnKey = [this] { searchDueAt = 0; startSearch(); };

    results = std::make_unique<ResultsList> (*this);
    addChildComponent (*results);

    addAndMakeVisible (upButton);
    upButton.setTooltip ("Go up one folder");
    upButton.onClick = [this] { showFolder (contents.getDirectory().getParentDirectory()); };

    addAndMakeVisible (previewButton);
    previewButton.setTooltip ("Preview the selected file (or hold Space in the list)");
    previewButton.onClick = [this] { preview->isPlaying() ? stopPreview() : startPreview(); };

    addAndMakeVisible (autoButton);
    autoButton.setTooltip ("Auto-preview: play each file as it's selected");
    autoButton.setToggleState (settings.getBoolValue (autoKey, false), juce::dontSendNotification);
    autoButton.onClick = [this] { settings.setValue (autoKey, autoButton.getToggleState()); };

    addAndMakeVisible (syncButton);
    syncButton.setTooltip ("Sync: hear loops at the session's tempo (pitch kept), in time with the song while it plays");
    syncButton.setToggleState (settings.getBoolValue (syncKey, true), juce::dontSendNotification);
    syncButton.onClick = [this] { settings.setValue (syncKey, syncButton.getToggleState()); };

    addAndMakeVisible (volumeSlider);
    volumeSlider.setSliderStyle (juce::Slider::LinearHorizontal);
    volumeSlider.setTextBoxStyle (juce::Slider::TextBoxRight, false, 52, 18);
    volumeSlider.setRange (-40.0, 6.0, 0.5);
    volumeSlider.setTextValueSuffix (" dB");
    volumeSlider.setScrollWheelEnabled (false);
    volumeSlider.setTooltip ("Preview volume");
    volumeSlider.setValue (settings.getDoubleValue (volumeKey, -6.0), juce::dontSendNotification);
    volumeSlider.onValueChange = [this]
    {
        preview->setGainDb ((float) volumeSlider.getValue());
        settings.setValue (volumeKey, volumeSlider.getValue());
    };
    preview->setGainDb ((float) volumeSlider.getValue());

    addAndMakeVisible (infoLabel);
    infoLabel.setFont (juce::Font (juce::FontOptions (12.0f)));
    infoLabel.setJustificationType (juce::Justification::centredLeft);
    infoLabel.setMinimumHorizontalScale (0.7f);

    lookAndFeelChanged();   // the palette's colours

    auto startFolder = juce::File (settings.getValue (folderKey));

    if (! startFolder.isDirectory())
        startFolder = juce::File::getSpecialLocation (juce::File::userMusicDirectory);

    rebuildLocations();
    showFolder (startFolder);
    updateInfo();
    // (The timer starts when the panel is shown -- see visibilityChanged.)
}

MediaBrowser::~MediaBrowser()
{
    ++*searchGeneration; // abandon any search still running
    searchPool.removeAllJobs (true, 2000);
    tree.removeListener (this);
    preview.reset();
    scanThread.stopThread (2000);
}

void MediaBrowser::setSessionAudioFolder (const juce::File& folder)
{
    sessionAudioFolder = folder;
    rebuildLocations();
}

void MediaBrowser::rebuildLocations()
{
    locationBox.clear (juce::dontSendNotification);
    locations.clear();

    auto add = [this] (const juce::String& name, const juce::File& f)
    {
        locations.add (f);
        locationBox.addItem (name, locations.size());
    };

    if (sessionAudioFolder != juce::File())
        add ("Session Audio Files", sessionAudioFolder);

    add ("Desktop",   juce::File::getSpecialLocation (juce::File::userDesktopDirectory));
    add ("Music",     juce::File::getSpecialLocation (juce::File::userMusicDirectory));
    add ("Documents", juce::File::getSpecialLocation (juce::File::userDocumentsDirectory));
    add ("Home",      juce::File::getSpecialLocation (juce::File::userHomeDirectory));

    juce::Array<juce::File> roots;
    juce::File::findFileSystemRoots (roots);

    for (auto& r : roots)
        add (r.getFullPathName(), r);

    if (! favourites.isEmpty())
    {
        locationBox.addSeparator();

        for (auto& f : favourites)
            add (juce::File (f).getFileName(), juce::File (f));
    }

    locationBox.addSeparator();
    locationBox.addItem ("Add Favourite Folder...", 10000);

    if (! favourites.isEmpty())
        locationBox.addItem ("Remove Current Favourite", 10001);

    // Show where we are, even if it isn't one of the listed places.
    auto current = contents.getDirectory();
    locationBox.setText (current.getFileName().isNotEmpty() ? current.getFileName() : current.getFullPathName(),
                         juce::dontSendNotification);

    for (int i = 0; i < locations.size(); ++i)
        if (locations[i] == current)
            locationBox.setSelectedId (i + 1, juce::dontSendNotification);
}

void MediaBrowser::showFolder (const juce::File& folder)
{
    if (! folder.isDirectory())
        return;

    // Changing folder clears a search (it was for the old folder).
    if (! searchBox.isEmpty())
    {
        searchBox.clear();
        endSearch();
    }

    contents.setDirectory (folder, true, true);
    tree.refresh();
    settings.setValue (folderKey, folder.getFullPathName());
    upButton.setEnabled (folder.getParentDirectory() != folder);
    rebuildLocations();
}

void MediaBrowser::locationChosen()
{
    auto id = locationBox.getSelectedId();

    if (id == 10000)
    {
        addFavouriteFolder();
        return;
    }

    if (id == 10001)
    {
        favourites.removeString (contents.getDirectory().getFullPathName());
        settings.setValue (favouritesKey, favourites.joinIntoString ("\n"));
        rebuildLocations();
        return;
    }

    if (juce::isPositiveAndBelow (id - 1, locations.size()))
        showFolder (locations[id - 1]);
}

void MediaBrowser::addFavouriteFolder()
{
    folderChooser = std::make_shared<juce::FileChooser> ("Add a favourite folder", contents.getDirectory());
    folderChooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
                                [this] (const juce::FileChooser& fc)
                                {
                                    auto folder = fc.getResult();

                                    if (folder.isDirectory())
                                    {
                                        favourites.addIfNotAlreadyThere (folder.getFullPathName());
                                        settings.setValue (favouritesKey, favourites.joinIntoString ("\n"));
                                        showFolder (folder);
                                    }
                                    else
                                    {
                                        rebuildLocations(); // undo the "Add..." selection
                                    }
                                });
}

//==============================================================================
bool MediaBrowser::isShowingResults() const
{
    return results != nullptr && results->isVisible();
}

void MediaBrowser::startSearch()
{
    auto term = searchBox.getText().trim();

    if (term.isEmpty())
    {
        endSearch();
        return;
    }

    auto root = contents.getDirectory();
    auto generation = ++*searchGeneration;
    auto patterns = juce::StringArray::fromTokens (mediaWildcard, ";", {});
    patterns.trim();
    patterns.removeEmptyStrings();

    infoLabel.setText ("Searching " + root.getFileName() + "...", juce::dontSendNotification);
    results->setFiles ({}, root);
    results->setVisible (true);
    tree.setVisible (false);

    // Walks the folder tree on a background thread; a newer search (or the
    // browser closing) bumps the generation and this one gives up.
    juce::Component::SafePointer<MediaBrowser> sp (this);
    auto counter = searchGeneration;

    searchPool.addJob ([sp, counter, generation, root, term, patterns]
    {
        constexpr int maxResults = 1000;
        juce::Array<juce::File> found;
        bool truncated = false;

        for (const auto& entry : juce::RangedDirectoryIterator (root, true, "*", juce::File::findFiles))
        {
            if (counter->load() != generation)
                return;

            auto file = entry.getFile();
            auto name = file.getFileName();

            if (! name.containsIgnoreCase (term))
                continue;

            for (auto& p : patterns)
            {
                if (name.matchesWildcard (p, true))
                {
                    found.add (file);
                    break;
                }
            }

            if (found.size() >= maxResults)
            {
                truncated = true;
                break;
            }
        }

        juce::MessageManager::callAsync ([sp, counter, generation, found, truncated]
        {
            if (sp != nullptr && counter->load() == generation)
                sp->showSearchResults (found, truncated);
        });
    });
}

void MediaBrowser::showSearchResults (const juce::Array<juce::File>& found, bool truncated)
{
    auto sorted = found;
    std::sort (sorted.begin(), sorted.end(), [] (const juce::File& a, const juce::File& b)
               { return a.getFileName().compareNatural (b.getFileName()) < 0; });

    results->setFiles (sorted, contents.getDirectory());
    infoLabel.setText (found.isEmpty() ? "No matching audio or MIDI files"
                                       : juce::String (found.size()) + (truncated ? "+" : "") + " found -- hold Space to preview",
                       juce::dontSendNotification);
}

void MediaBrowser::endSearch()
{
    ++*searchGeneration;
    searchDueAt = 0;
    results->setVisible (false);
    tree.setVisible (true);
    updateInfo();
}

juce::File MediaBrowser::getSelectedMediaFile() const
{
    if (isShowingResults())
        return results->getSelectedFile();

    auto f = tree.getSelectedFile();
    return f.existsAsFile() ? f : juce::File();
}

void MediaBrowser::startPreview()
{
    auto file = getSelectedMediaFile();

    if (file == juce::File())
        return;

    if (syncButton.getToggleState() && startSyncedPreview (file))
    {
        updatePreviewButton();
        return;
    }

    if (! preview->play (file))
        infoLabel.setText ("Can't play " + file.getFileName(), juce::dontSendNotification);

    updatePreviewButton();
}

// Sync: the loop stretched to the session's tempo and, while the song plays,
// started at the point in the loop that the song is at. False when it isn't
// a loop (MIDI, too long, no tempo found) -- then it previews as it is.
bool MediaBrowser::startSyncedPreview (const juce::File& file)
{
    if (getSessionTempo == nullptr || file.hasFileExtension (".mid;.midi"))
        return false;

    auto session = getSessionTempo();

    if (session.bpm <= 0.0)
        return false;

    if (file != syncedFile)
    {
        syncedFile = file;
        syncedBpm = LoopSync::findBpm (engine, file);
        syncedRatio = 0.0;
    }

    if (syncedBpm <= 0.0)
        return false;

    const double ratio = syncedBpm / session.bpm;

    if (std::abs (ratio - syncedRatio) > 1.0e-6)
    {
        if (! LoopSync::render (engine, file, ratio, syncedAudio, syncedRate))
            return false;

        syncedRatio = ratio;
    }

    // The loop's length in beats, and where in it the song is now.
    const double seconds = syncedAudio.getNumSamples() / syncedRate;
    const double loopBeats = std::round (seconds * session.bpm / 60.0);
    double start = 0.0;

    if (session.playing && loopBeats >= 1.0 && loopBeats <= 64.0)
        start = std::fmod (session.beat, loopBeats) * 60.0 / session.bpm;

    preview->playLooped (syncedAudio, syncedRate, start);
    infoLabel.setText ("Synced: " + juce::String (syncedBpm, 1) + " > " + juce::String (session.bpm, 1) + " BPM",
                       juce::dontSendNotification);
    return true;
}

juce::String MediaBrowser::testLoopSync (const juce::File& file, double sessionBpm)
{
    getSessionTempo = [sessionBpm] { return SessionTempo { sessionBpm, 0.0, false }; };
    juce::String r;

    if (! startSyncedPreview (file))
        return "Not synced (no tempo found, or not a loop)";

    preview->stop();
    r << "Found " << juce::String (syncedBpm, 2) << " BPM; stretched to " << sessionBpm << " BPM" << juce::newLine
      << "Length " << juce::String (syncedAudio.getNumSamples() / syncedRate, 3) << " s ("
      << juce::String (syncedAudio.getNumSamples() / syncedRate * sessionBpm / 60.0, 2) << " beats at the session tempo)" << juce::newLine;

    // Where the clicks landed (each onset after a quiet gap).
    r << "Onsets (s):";
    int quiet = 1 << 30;

    for (int i = 0; i < syncedAudio.getNumSamples(); ++i)
    {
        if (std::abs (syncedAudio.getSample (0, i)) > 0.2f)
        {
            if (quiet > (int) (syncedRate * 0.1))
                r << " " << juce::String (i / syncedRate, 3);

            quiet = 0;
        }
        else
        {
            ++quiet;
        }
    }

    return r << juce::newLine;
}

void MediaBrowser::stopPreview()
{
    preview->stop();
    updatePreviewButton();
}

void MediaBrowser::updatePreviewButton()
{
    auto playing = preview->isPlaying();
    previewButton.setButtonText (playing ? "Stop" : "Preview");
    previewButton.setColour (juce::TextButton::buttonColourId, playing ? PT::monitorDim : PT::buttonFace);
}

void MediaBrowser::updateInfo()
{
    auto file = getSelectedMediaFile();

    if (file == juce::File())
    {
        if (! isShowingResults())
            infoLabel.setText (tree.getNumSelectedFiles() > 0 ? juce::String() : "Hold Space to preview a file; drag files onto a track",
                               juce::dontSendNotification);
        return;
    }

    auto formatTime = [] (double seconds)
    {
        auto total = juce::roundToInt (seconds * 10.0);
        return juce::String (total / 600) + ":" + juce::String ((total / 10) % 60).paddedLeft ('0', 2)
               + "." + juce::String (total % 10);
    };

    juce::String text;

    if (file.hasFileExtension (".mid;.midi"))
    {
        juce::MidiMessageSequence seq;
        double length = 0.0;

        if (readMidiFile (file, seq, length))
        {
            int notes = 0;

            for (auto* ev : seq)
                if (ev->message.isNoteOn())
                    ++notes;

            text << "MIDI  " << formatTime (length) << "  " << notes << " notes";
        }
    }
    else if (std::unique_ptr<juce::AudioFormatReader> reader { engine.getAudioFileFormatManager().readFormatManager.createReaderFor (file) })
    {
        text << formatTime ((double) reader->lengthInSamples / reader->sampleRate) << "  "
             << juce::String (reader->sampleRate / 1000.0, 1) << " kHz  "
             << (int) reader->bitsPerSample << "-bit  "
             << (reader->numChannels == 1 ? "mono" : reader->numChannels == 2 ? "stereo" : juce::String ((int) reader->numChannels) + " ch");

        if (auto known = keys.find (file.getFullPathName()); known != keys.end())
            text << "  Key: " << known->second;
        else if ((double) reader->lengthInSamples / reader->sampleRate <= 600.0)
            findKey (file, text);
    }

    infoLabel.setText (text.isNotEmpty() ? text : file.getFileName(), juce::dontSendNotification);
}

void MediaBrowser::findKey (const juce::File& file, const juce::String& infoSoFar)
{
    keys[file.getFullPathName()] = "...";   // (one search per file, however often it's selected)
    juce::Component::SafePointer<MediaBrowser> self (this);
    auto* e = &engine;

    juce::Thread::launch ([self, e, file, infoSoFar]
    {
        const auto result = AudioAnalysis::keyOfFile (*e, file, 120.0);
        const auto name = result.key.isSet() && result.confidence > 0.55 ? result.key.getName() : juce::String ("none clear");

        juce::MessageManager::callAsync ([self, file, infoSoFar, name]
        {
            if (self == nullptr)
                return;

            self->keys[file.getFullPathName()] = name;

            if (self->getSelectedMediaFile() == file)
                self->infoLabel.setText (infoSoFar + "  Key: " + name, juce::dontSendNotification);
        });
    });
}

void MediaBrowser::selectionChanged()
{
    updateInfo();

    if (autoButton.getToggleState() && getSelectedMediaFile() != juce::File())
        startPreview();
    else if (preview->isPlaying() && ! spaceHeld)
        stopPreview(); // moving to another file stops the old one
}

void MediaBrowser::fileDoubleClicked (const juce::File& file)
{
    if (file.isDirectory())
        showFolder (file);
    else
        preview->isPlaying() ? stopPreview() : startPreview();
}

bool MediaBrowser::keyPressed (const juce::KeyPress& key)
{
    // Hold Space to preview. Key repeat keeps calling this while it's
    // held, so only the first press starts playback.
    if (key == juce::KeyPress::spaceKey)
    {
        if (! spaceHeld)
        {
            spaceHeld = true;
            startPreview();
        }
        return true; // never let it reach the transport while browsing
    }

    if (key == juce::KeyPress::escapeKey && preview->isPlaying())
    {
        stopPreview();
        return true;
    }

    return false;
}

bool MediaBrowser::keyStateChanged (bool)
{
    if (spaceHeld && ! juce::KeyPress::isKeyCurrentlyDown (juce::KeyPress::spaceKey))
    {
        spaceHeld = false;
        stopPreview();
        return true;
    }

    return false;
}

void MediaBrowser::timerCallback()
{
    TONEMATIC_PROFILE_SCOPE ("MediaBrowser::timerCallback");
    if (searchDueAt != 0 && juce::Time::getMillisecondCounter() >= searchDueAt)
    {
        searchDueAt = 0;
        startSearch();
    }

    if (! isShowing())
        return;

    // Preview meter: jump up to new peaks, fall back gently.
    auto peak = preview->takePeak();
    auto level = juce::jmax (peak, meterLevel * 0.7f);

    if (level < 0.001f) // below -60 dB: the bottom of the meter
        level = 0.0f;

    if (level != meterLevel)
    {
        meterLevel = level;
        repaint (meterBounds);
    }

    // A preview that reached the end of its file stops by itself.
    auto playing = preview->isPlaying();

    if (playing != (previewButton.getButtonText() == "Stop"))
        updatePreviewButton();
}

juce::StringArray MediaBrowser::getDraggedFiles (const juce::DragAndDropTarget::SourceDetails& details)
{
    juce::StringArray files;

    if (details.description.toString() != dragDescription)
        return files;

    if (auto* source = dynamic_cast<juce::FileTreeComponent*> (details.sourceComponent.get()))
        for (int i = 0; i < source->getNumSelectedFiles(); ++i)
            if (auto f = source->getSelectedFile (i); f.existsAsFile())
                files.add (f.getFullPathName());

    if (auto* list = dynamic_cast<ResultsList*> (details.sourceComponent.get()))
        files.addArray (list->getSelectedPaths());

    return files;
}

void MediaBrowser::paint (juce::Graphics& g)
{
    TONEMATIC_PROFILE_SCOPE ("MediaBrowser::paint");
    g.fillAll (PT::panelBg);
    g.setColour (PT::textSecondary);
    g.setFont (juce::Font (juce::FontOptions (13.0f, juce::Font::bold)));
    g.drawText ("Workspace", getLocalBounds().removeFromTop (24).reduced (8, 0), juce::Justification::centredLeft);

    // Preview meter, in dB (-60..0).
    g.setColour (PT::recessedBg);
    g.fillRect (meterBounds);

    if (meterLevel > 0.0f)
    {
        auto db = juce::Decibels::gainToDecibels (meterLevel, -60.0f);
        auto w = juce::roundToInt (meterBounds.getWidth() * juce::jmap (db, -60.0f, 0.0f, 0.0f, 1.0f));
        g.setColour (db > -3.0f ? PT::recordLit : PT::monitorLit);
        g.fillRect (meterBounds.withWidth (w));
    }

    // A divider against the track list.
    g.setColour (PT::windowBg);
    g.fillRect (0, 0, 2, getHeight());
}

void MediaBrowser::resized()
{
    auto r = getLocalBounds().withTrimmedLeft (2).reduced (4, 0);
    r.removeFromTop (24); // title

    auto row = r.removeFromTop (26);
    upButton.setBounds (row.removeFromRight (40).reduced (1));
    locationBox.setBounds (row.reduced (1));
    searchBox.setBounds (r.removeFromTop (26).reduced (1, 2));

    auto bottom = r.removeFromBottom (56);
    meterBounds = bottom.removeFromTop (4).reduced (1, 0);
    infoLabel.setBounds (bottom.removeFromTop (20));
    auto controls = bottom.reduced (0, 2);
    previewButton.setBounds (controls.removeFromLeft (70).reduced (1));
    autoButton.setBounds (controls.removeFromLeft (52).reduced (1));
    syncButton.setBounds (controls.removeFromLeft (54).reduced (1));
    volumeSlider.setBounds (controls.reduced (1));

    tree.setBounds (r.reduced (0, 2));
    results->setBounds (tree.getBounds());
}

void MediaBrowser::visibilityChanged()
{
    // Only while on screen: hidden (Edit/Mix/Master switch), the timer
    // kept refreshing for nothing -- the Mix window alone was 2% of a core
    // at idle with 27 tracks.
    if (isVisible())
        startTimerHz (30);
    else
        stopTimer();
}
