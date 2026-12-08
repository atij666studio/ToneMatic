#pragma once

#include <JuceHeader.h>

namespace te = tracktion;

// PT's Workspace browser, docked beside the Edit window so finding and
// auditioning sounds never means leaving the session:
//  - pick a location (the session's Audio Files, Desktop, Music, drives,
//    or any folder added as a favourite) and browse its folders as a tree;
//    only audio and MIDI files are listed
//  - hold Space with a file selected to preview it, release to stop
//    (Space only means play/stop for the session when the browser doesn't
//    have keyboard focus); the Preview button and double-click do the
//    same, and "Auto" previews each file as you arrow through the list
//  - drag files onto a track lane (or below the last track) to import
//    them there, exactly like dropping them from Explorer/Finder
//  - type in the search box to find files by name anywhere under the
//    current folder (searched in the background); results preview and
//    drag the same way. Esc or clearing the box goes back to the tree.
// Preview plays straight to the audio device, beside the session's own
// output (it doesn't go through any track or the master fader), so it
// works while the session is stopped or playing.
class MediaBrowser : public juce::Component,
                     private juce::FileBrowserListener,
                     private juce::Timer
{
public:
    MediaBrowser (te::Engine&, juce::PropertiesFile& settings, const juce::String& mediaWildcard);
    ~MediaBrowser() override;

    // Call when the session changes, so "Session Audio Files" points at it.
    void setSessionAudioFolder (const juce::File&);

    // The session's tempo and where the song is, for the Sync preview
    // (LoopSync.h). MainComponent sets it.
    struct SessionTempo { double bpm = 0.0, beat = 0.0; bool playing = false; };
    std::function<SessionTempo()> getSessionTempo;

    // Test hook (--batch loop-sync): the synced render of a file and what it found.
    juce::String testLoopSync (const juce::File&, double sessionBpm);

    // Gives the file list keyboard focus (so Space previews).
    void focusFileList()   { tree.grabKeyboardFocus(); }

    void paint (juce::Graphics&) override;
    void lookAndFeelChanged() override;   // a theme change: colours again
    void visibilityChanged() override;
    void resized() override;
    bool keyPressed (const juce::KeyPress&) override;
    bool keyStateChanged (bool isKeyDown) override;

    // The drag description the file tree uses; TrackListPanel accepts
    // internal drags carrying it and reads the files with getDraggedFiles().
    static constexpr const char* dragDescription = "TonematicMediaFiles";
    static juce::StringArray getDraggedFiles (const juce::DragAndDropTarget::SourceDetails&);

private:
    class Preview;
    class ResultsList;

    te::Engine& engine;
    juce::PropertiesFile& settings;
    std::unique_ptr<Preview> preview;

    juce::TimeSliceThread scanThread { "Media browser scan" };
    juce::WildcardFileFilter filter;
    juce::DirectoryContentsList contents { &filter, scanThread };
    juce::FileTreeComponent tree { contents };

    juce::ComboBox locationBox;
    juce::TextEditor searchBox;
    std::unique_ptr<ResultsList> results;
    juce::ThreadPool searchPool { 1 };
    std::shared_ptr<std::atomic<int>> searchGeneration = std::make_shared<std::atomic<int>> (0);
    juce::uint32 searchDueAt = 0;
    juce::String mediaWildcard;
    juce::TextButton upButton { "Up" };
    juce::TextButton previewButton { "Preview" };
    juce::ToggleButton autoButton { "Auto" };
    juce::ToggleButton syncButton { "Sync" };

    // The last synced render, kept so previewing the same loop again is instant.
    juce::File syncedFile;
    double syncedRatio = 0.0, syncedRate = 0.0, syncedBpm = 0.0;
    juce::AudioBuffer<float> syncedAudio;
    bool startSyncedPreview (const juce::File&);
    juce::Slider volumeSlider;
    juce::Label infoLabel;

    juce::File sessionAudioFolder;
    juce::Array<juce::File> locations; // parallel to locationBox's items (id = index + 1)
    juce::StringArray favourites;
    std::shared_ptr<juce::FileChooser> folderChooser;
    bool spaceHeld = false;
    juce::Rectangle<int> meterBounds;
    float meterLevel = 0.0f;

    void rebuildLocations();
    void showFolder (const juce::File&);
    void locationChosen();
    void addFavouriteFolder();
    void startSearch();
    void showSearchResults (const juce::Array<juce::File>&, bool truncated);
    void endSearch();
    bool isShowingResults() const;

    juce::File getSelectedMediaFile() const;
    void startPreview();
    void stopPreview();
    void updateInfo();
    // The sample's key (AudioAnalysis), worked out in the background and kept per file.
    std::map<juce::String, juce::String> keys;
    void findKey (const juce::File&, const juce::String& infoSoFar);
    void updatePreviewButton();

    // FileBrowserListener
    void selectionChanged() override;
    void fileClicked (const juce::File&, const juce::MouseEvent&) override {}
    void fileDoubleClicked (const juce::File&) override;
    void browserRootChanged (const juce::File&) override {}

    void timerCallback() override; // keeps the Preview button in step when a preview ends by itself

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MediaBrowser)
};
