#include "AlbumAssembly.h"
#include "pt/PTColours.h"
#include "Ddp.h"

namespace AlbumAssembly
{
namespace
{
    constexpr double cdRate = 44100.0;
    constexpr juce::int64 maxFrames = (79 * 60 + 57) * 75;

    juce::AudioFormatManager& formats()
    {
        static juce::AudioFormatManager fm;

        if (fm.getNumKnownFormats() == 0)
            fm.registerBasicFormats();

        return fm;
    }

    // A song as the CD holds it: 44.1 kHz stereo.
    juce::String readForCd (const juce::File& file, juce::AudioBuffer<float>& out)
    {
        std::unique_ptr<juce::AudioFormatReader> reader (formats().createReaderFor (file));

        if (reader == nullptr || reader->lengthInSamples <= 0)
            return file.getFileName() + " can't be read";

        juce::AudioBuffer<float> raw (2, (int) reader->lengthInSamples);
        reader->read (&raw, 0, raw.getNumSamples(), 0, true, reader->numChannels > 1);

        if (reader->numChannels == 1)
            raw.copyFrom (1, 0, raw, 0, 0, raw.getNumSamples());

        if (std::abs (reader->sampleRate - cdRate) < 0.5)
        {
            out = std::move (raw);
            return {};
        }

        const double ratio = reader->sampleRate / cdRate;
        out.setSize (2, (int) std::floor (raw.getNumSamples() / ratio));

        for (int ch = 0; ch < 2; ++ch)
        {
            juce::WindowedSincInterpolator interp;
            interp.process (ratio, raw.getReadPointer (ch), out.getWritePointer (ch), out.getNumSamples(), raw.getNumSamples(), 0);
        }

        return {};
    }

    juce::int64 framesFor (juce::int64 samples)   { return (samples + samplesPerFrame - 1) / samplesPerFrame; }

    juce::String cueText (const juce::String& s)   { return "\"" + s.removeCharacters ("\"").substring (0, 80) + "\""; }

    juce::String songLength (const juce::File& f)
    {
        std::unique_ptr<juce::AudioFormatReader> r (formats().createReaderFor (f));
        return r != nullptr ? msf ((juce::int64) std::ceil ((double) r->lengthInSamples / r->sampleRate * 75.0)).substring (0, 5) : juce::String ("?");
    }
}

juce::String msf (juce::int64 frames)
{
    return juce::String (frames / (75 * 60)).paddedLeft ('0', 2) + ":" + juce::String ((frames / 75) % 60).paddedLeft ('0', 2) + ":"
           + juce::String (frames % 75).paddedLeft ('0', 2);
}

juce::String exportImage (const Album& album, const juce::File& folder, const juce::String& name, juce::StringArray* log)
{
    if (album.songs.empty())
        return "No songs in the album.";

    if (album.songs.size() > 99)
        return "A CD holds 99 tracks at most.";

    if (! folder.createDirectory())
        return "Couldn't make " + folder.getFullPathName();

    const auto binFile = folder.getChildFile (name + ".bin"), cueFile = folder.getChildFile (name + ".cue");
    binFile.deleteFile();
    juce::FileOutputStream bin (binFile);

    if (! bin.openedOk())
        return "Couldn't write " + binFile.getFullPathName();

    juce::String cue;
    cue << "REM COMMENT \"Tonematic\"" << juce::newLine;

    if (album.upc.containsOnly ("0123456789") && album.upc.length() >= 12)
        cue << "CATALOG " << album.upc.paddedLeft ('0', 13) << juce::newLine;

    if (album.artist.isNotEmpty()) cue << "PERFORMER " << cueText (album.artist) << juce::newLine;
    if (album.title.isNotEmpty())  cue << "TITLE " << cueText (album.title) << juce::newLine;
    cue << "FILE " << cueText (binFile.getFileName()) << " BINARY" << juce::newLine;

    juce::int64 frame = 0;   // where the BIN is up to
    Ddp::Disc disc;
    disc.upc = album.upc;
    disc.title = album.title;
    disc.performer = album.artist;
    juce::Random random (7);
    std::vector<juce::int16> pcm;

    auto writeSilence = [&] (juce::int64 frames)
    {
        std::vector<char> zero ((size_t) samplesPerFrame * 4, 0);

        for (juce::int64 i = 0; i < frames; ++i)
            bin.write (zero.data(), zero.size());

        frame += frames;
    };

    for (size_t i = 0; i < album.songs.size(); ++i)
    {
        const auto& song = album.songs[i];
        juce::AudioBuffer<float> audio;

        if (auto error = readForCd (song.file, audio); error.isNotEmpty())
            return error;

        const auto frames = framesFor (audio.getNumSamples());

        if (frames < 4 * 75)
            return song.file.getFileName() + " is shorter than 4 seconds, the shortest a CD track can be.";

        cue << "  TRACK " << juce::String ((int) i + 1).paddedLeft ('0', 2) << " AUDIO" << juce::newLine;

        if (song.title.isNotEmpty())  cue << "    TITLE " << cueText (song.title) << juce::newLine;
        cue << "    PERFORMER " << cueText (song.performer.isNotEmpty() ? song.performer : album.artist) << juce::newLine;

        if (const auto isrc = song.isrc.removeCharacters ("- ").toUpperCase(); isrc.length() == 12)
            cue << "    ISRC " << isrc << juce::newLine;

        // (The first track's 2 s pregap is the disc's own; later gaps are silence in the image, from INDEX 00.)
        if (i > 0 && song.gapBefore > 0.0)
        {
            cue << "    INDEX 00 " << msf (frame) << juce::newLine;
            disc.tracks.push_back ({});
            disc.tracks.back().index0 = frame;
            writeSilence (juce::roundToInt (song.gapBefore * 75.0));
        }

        cue << "    INDEX 01 " << msf (frame) << juce::newLine;

        if (disc.tracks.size() <= i)
            disc.tracks.push_back ({});

        auto& ddpTrack = disc.tracks.back();
        ddpTrack.index1 = frame;
        ddpTrack.isrc = song.isrc.removeCharacters ("- ").toUpperCase().length() == 12 ? song.isrc.removeCharacters ("- ").toUpperCase() : juce::String();
        ddpTrack.title = song.title;
        ddpTrack.performer = song.performer.isNotEmpty() ? song.performer : album.artist;

        if (log != nullptr)
            log->add (juce::String ((int) i + 1) + " " + song.file.getFileName() + " at " + msf (frame) + ", " + msf (frames));

        // 16-bit, TPDF-dithered, little-endian, padded to a whole frame.
        pcm.assign ((size_t) (frames * samplesPerFrame * 2), 0);

        for (int s = 0; s < audio.getNumSamples(); ++s)
            for (int ch = 0; ch < 2; ++ch)
            {
                const float v = audio.getSample (ch, s) * 32767.0f + (random.nextFloat() - random.nextFloat());
                pcm[(size_t) (s * 2 + ch)] = (juce::int16) juce::jlimit (-32768, 32767, juce::roundToInt (v));
            }

        for (auto& v : pcm)
            v = (juce::int16) juce::ByteOrder::swapIfBigEndian ((juce::uint16) v);

        bin.write (pcm.data(), pcm.size() * sizeof (juce::int16));
        frame += frames;

        // The song on its own, as a CD-quality WAV (for the plant, or streaming).
        const auto wav = folder.getChildFile (juce::File::createLegalFileName (name + " - " + juce::String ((int) i + 1).paddedLeft ('0', 2) + " "
                                                                               + (song.title.isNotEmpty() ? song.title : song.file.getFileNameWithoutExtension())) + ".wav");
        wav.deleteFile();
        std::unique_ptr<juce::OutputStream> stream (wav.createOutputStream().release());

        if (auto w = juce::WavAudioFormat().createWriterFor (stream, juce::AudioFormatWriterOptions().withSampleRate (cdRate).withNumChannels (2).withBitsPerSample (16)))
        {
            juce::AudioBuffer<float> exact (2, (int) frames * samplesPerFrame);
            exact.clear();

            for (int ch = 0; ch < 2; ++ch)
                for (int s = 0; s < exact.getNumSamples(); ++s)
                    exact.setSample (ch, s, pcm[(size_t) (s * 2 + ch)] / 32768.0f);

            w->writeFromAudioSampleBuffer (exact, 0, exact.getNumSamples());
        }
    }

    bin.flush();

    if (! cueFile.replaceWithText (cue))
        return "Couldn't write " + cueFile.getFullPathName();

    // The DDP master for the plant, from the same image.
    if (auto error = Ddp::write (disc, binFile, folder.getChildFile (name + " DDP")); error.isNotEmpty())
        return "DDP: " + error;

    if (log != nullptr)
        log->add ("DDP: " + folder.getChildFile (name + " DDP").getFullPathName());

    if (frame + 150 > maxFrames)
        return "Written, but " + msf (frame + 150) + " is longer than a CD holds (79:57).";

    return {};
}

//==============================================================================
namespace
{
    class AlbumWindow : public juce::DocumentWindow
    {
    public:
        AlbumWindow() : DocumentWindow ("Album Assembly", PT::panelBg, closeButton)
        {
            setContentOwned (new Content(), true);
            setResizable (true, false);
            setUsingNativeTitleBar (true);
            centreWithSize (getWidth(), getHeight());
            setVisible (true);
        }

        void closeButtonPressed() override   { setVisible (false); }

    private:
        class Content : public juce::Component, public juce::FileDragAndDropTarget, private juce::TableListBoxModel
        {
        public:
            Content()
            {
                for (auto* c : std::initializer_list<juce::Component*> { &table, &addButton, &removeButton, &upButton, &downButton, &editButton, &infoButton, &exportButton, &total })
                    addAndMakeVisible (c);

                auto& h = table.getHeader();
                h.addColumn ("#", 1, 30);
                h.addColumn ("Title", 2, 200);
                h.addColumn ("Performer", 3, 120);
                h.addColumn ("ISRC", 4, 110);
                h.addColumn ("Gap", 5, 50);
                h.addColumn ("Length", 6, 60);
                h.addColumn ("Starts", 7, 70);
                table.setModel (this);

                addButton.onClick = [this]
                {
                    chooser = std::make_unique<juce::FileChooser> ("Add the album's masters", juce::File::getSpecialLocation (juce::File::userMusicDirectory),
                                                                   formats().getWildcardForAllFormats());
                    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles | juce::FileBrowserComponent::canSelectMultipleItems,
                                          [this] (const juce::FileChooser& fc) { for (auto& f : fc.getResults()) add (f); refresh(); });
                };
                removeButton.onClick = [this] { if (auto r = table.getSelectedRow(); juce::isPositiveAndBelow (r, (int) album.songs.size())) album.songs.erase (album.songs.begin() + r); refresh(); };
                upButton.onClick = [this] { move (-1); };
                downButton.onClick = [this] { move (1); };
                editButton.onClick = [this] { editSong (table.getSelectedRow()); };
                infoButton.onClick = [this] { editAlbum(); };
                exportButton.onClick = [this] { exportIt(); };
                refresh();
                setSize (700, 440);
            }

            void resized() override
            {
                auto r = getLocalBounds().reduced (10);
                auto bar = r.removeFromBottom (26);

                for (auto* b : { &addButton, &removeButton, &upButton, &downButton, &editButton, &infoButton })
                {
                    b->setBounds (bar.removeFromLeft (b == &addButton || b == &infoButton ? 100 : 72));
                    bar.removeFromLeft (4);
                }

                exportButton.setBounds (bar.removeFromRight (130));
                r.removeFromBottom (4);
                total.setBounds (r.removeFromBottom (20));
                r.removeFromBottom (4);
                table.setBounds (r);
            }

            bool isInterestedInFileDrag (const juce::StringArray&) override   { return true; }
            void filesDropped (const juce::StringArray& files, int, int) override   { for (auto& f : files) add (juce::File (f)); refresh(); }

        private:
            Album album;
            juce::TableListBox table;
            juce::TextButton addButton { "Add Songs..." }, removeButton { "Remove" }, upButton { "Up" }, downButton { "Down" }, editButton { "Edit..." },
                             infoButton { "Album Info..." }, exportButton { "Export CD Image..." };
            juce::Label total;
            std::unique_ptr<juce::FileChooser> chooser;

            void add (const juce::File& f)
            {
                if (! f.existsAsFile())
                    return;

                Song s;
                s.file = f;
                s.title = f.getFileNameWithoutExtension();
                s.performer = album.artist;
                album.songs.push_back (s);
            }

            void move (int by)
            {
                const int r = table.getSelectedRow();

                if (juce::isPositiveAndBelow (r, (int) album.songs.size()) && juce::isPositiveAndBelow (r + by, (int) album.songs.size()))
                {
                    std::swap (album.songs[(size_t) r], album.songs[(size_t) (r + by)]);
                    refresh();
                    table.selectRow (r + by);
                }
            }

            juce::int64 lengthFrames (const Song& s) const
            {
                std::unique_ptr<juce::AudioFormatReader> reader (formats().createReaderFor (s.file));
                return reader != nullptr ? (juce::int64) std::ceil ((double) reader->lengthInSamples / reader->sampleRate * 75.0) : 0;
            }

            void refresh()
            {
                table.updateContent();
                repaint();   // (the empty album's hint, and the table)
                juce::int64 frames = 150;

                for (size_t i = 0; i < album.songs.size(); ++i)
                    frames += (i > 0 ? juce::roundToInt (album.songs[i].gapBefore * 75.0) : 0) + lengthFrames (album.songs[i]);

                total.setText (juce::String ((int) album.songs.size()) + " songs, " + msf (frames).substring (0, 5) + " of 79:57"
                                   + (frames > maxFrames ? "  -- too long for a CD" : juce::String())
                                   + (album.title.isNotEmpty() ? "   \"" + album.title + "\"" + (album.artist.isNotEmpty() ? " by " + album.artist : juce::String()) : juce::String()),
                               juce::dontSendNotification);
                exportButton.setEnabled (! album.songs.empty());
            }

            void editSong (int row)
            {
                if (! juce::isPositiveAndBelow (row, (int) album.songs.size()))
                    return;

                auto& s = album.songs[(size_t) row];
                auto* w = new juce::AlertWindow ("Song " + juce::String (row + 1), s.file.getFileName(), juce::MessageBoxIconType::NoIcon);
                w->addTextEditor ("title", s.title, "Title");
                w->addTextEditor ("performer", s.performer, "Performer");
                w->addTextEditor ("isrc", s.isrc, "ISRC (12 characters, e.g. USABC2600001)");
                w->addTextEditor ("gap", juce::String (s.gapBefore, 2), row == 0 ? "Gap before (the first song: the CD's own 2 s)" : "Gap before (seconds; 0 runs on)");
                w->addButton ("OK", 1, juce::KeyPress (juce::KeyPress::returnKey));
                w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
                w->enterModalState (true, juce::ModalCallbackFunction::create ([this, w, row] (int r)
                {
                    if (r != 1 || ! juce::isPositiveAndBelow (row, (int) album.songs.size()))
                        return;

                    auto& song = album.songs[(size_t) row];
                    song.title = w->getTextEditorContents ("title").trim();
                    song.performer = w->getTextEditorContents ("performer").trim();
                    song.isrc = w->getTextEditorContents ("isrc").trim();
                    song.gapBefore = juce::jlimit (0.0, 60.0, w->getTextEditorContents ("gap").getDoubleValue());
                    refresh();
                }), true);
            }

            void editAlbum()
            {
                auto* w = new juce::AlertWindow ("Album Info", "On the disc as CD-Text and the catalogue number.", juce::MessageBoxIconType::NoIcon);
                w->addTextEditor ("title", album.title, "Album title");
                w->addTextEditor ("artist", album.artist, "Artist");
                w->addTextEditor ("upc", album.upc, "UPC / EAN (12 or 13 digits)");
                w->addButton ("OK", 1, juce::KeyPress (juce::KeyPress::returnKey));
                w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
                w->enterModalState (true, juce::ModalCallbackFunction::create ([this, w] (int r)
                {
                    if (r != 1)
                        return;

                    const auto oldArtist = album.artist;
                    album.title = w->getTextEditorContents ("title").trim();
                    album.artist = w->getTextEditorContents ("artist").trim();
                    album.upc = w->getTextEditorContents ("upc").removeCharacters (" -");

                    for (auto& s : album.songs)
                        if (s.performer.isEmpty() || s.performer == oldArtist)
                            s.performer = album.artist;

                    refresh();
                }), true);
            }

            void exportIt()
            {
                chooser = std::make_unique<juce::FileChooser> ("A folder for the CD image", juce::File::getSpecialLocation (juce::File::userMusicDirectory));
                chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories, [this] (const juce::FileChooser& fc)
                {
                    const auto folder = fc.getResult();

                    if (folder == juce::File())
                        return;

                    const auto name = juce::File::createLegalFileName (album.title.isNotEmpty() ? album.title : juce::String ("Album"));
                    const auto error = exportImage (album, folder, name);
                    juce::AlertWindow::showMessageBoxAsync (error.isEmpty() ? juce::MessageBoxIconType::InfoIcon : juce::MessageBoxIconType::WarningIcon, "Album Assembly",
                        error.isEmpty() ? name + ".cue / .bin and a WAV per song are in " + folder.getFullPathName()
                                              + ".\n\nFor the plant: the \"" + name + " DDP\" folder (DDP 2.00 with its checksums). Check it in a DDP player (HOFA, Sonoris) before you send it. To burn a CD, use the .cue."
                                        : error);
                });
            }

            // An empty album says how to start one.
            void paintOverChildren (juce::Graphics& g) override
            {
                if (album.songs.empty())
                {
                    g.setColour (PT::textDimmed);
                    g.setFont (juce::FontOptions (13.0f));
                    g.drawFittedText ("Add Songs... or drop finished mixes here to start the album. They play in this order, with the gaps you set.",
                                      table.getBounds().reduced (20).withTrimmedTop (table.getHeaderHeight()), juce::Justification::centred, 3);
                }
            }

            int getNumRows() override   { return (int) album.songs.size(); }

            void paintRowBackground (juce::Graphics& g, int, int, int, bool selected) override
            {
                if (selected)
                    g.fillAll (juce::Colours::steelblue.withAlpha (0.5f));
            }

            void paintCell (juce::Graphics& g, int row, int column, int width, int height, bool) override
            {
                if (! juce::isPositiveAndBelow (row, (int) album.songs.size()))
                    return;

                auto& s = album.songs[(size_t) row];
                juce::String text;

                if (column == 7)
                {
                    juce::int64 frames = 150;

                    for (int i = 0; i < row; ++i)
                        frames += (i > 0 ? juce::roundToInt (album.songs[(size_t) i].gapBefore * 75.0) : 0) + lengthFrames (album.songs[(size_t) i]);

                    text = msf (frames + (row > 0 ? juce::roundToInt (s.gapBefore * 75.0) : 0)).substring (0, 5);
                }

                switch (column)
                {
                    case 1: text = juce::String (row + 1); break;
                    case 2: text = s.title; break;
                    case 3: text = s.performer; break;
                    case 4: text = s.isrc; break;
                    case 5: text = row == 0 ? juce::String ("2.0") : juce::String (s.gapBefore, 1); break;
                    case 6: text = songLength (s.file); break;
                    default: break;
                }

                g.setColour (juce::Colours::white);
                g.setFont (13.0f);
                g.drawText (text, 4, 0, width - 8, height, juce::Justification::centredLeft, true);
            }

            void cellDoubleClicked (int row, int, const juce::MouseEvent&) override   { editSong (row); }
        };
    };

    std::unique_ptr<AlbumWindow> window;
}

void showWindow()
{
    if (window == nullptr)
        window = std::make_unique<AlbumWindow>();

    window->setVisible (true);
    window->toFront (true);
}

juce::String test (const juce::File& folder)
{
    juce::String report;
    folder.createDirectory();

    auto write = [&] (const juce::String& name, double rate, int channels, double seconds, double hz)
    {
        juce::AudioBuffer<float> b (channels, (int) (rate * seconds));

        for (int ch = 0; ch < channels; ++ch)
            for (int i = 0; i < b.getNumSamples(); ++i)
                b.setSample (ch, i, 0.3f * (float) std::sin (juce::MathConstants<double>::twoPi * hz * i / rate));

        auto f = folder.getChildFile (name + ".wav");
        f.deleteFile();
        std::unique_ptr<juce::OutputStream> stream (f.createOutputStream().release());

        if (auto w = juce::WavAudioFormat().createWriterFor (stream, juce::AudioFormatWriterOptions().withSampleRate (rate).withNumChannels (channels).withBitsPerSample (24)))
            w->writeFromAudioSampleBuffer (b, 0, b.getNumSamples());

        return f;
    };

    Album album;
    album.title = "Test Album";
    album.artist = "ToneMatic";
    album.upc = "0123456789012";
    album.songs.push_back ({ write ("song1", 44100.0, 2, 5.0, 440.0), "First", {}, "USABC2600001", 2.0 });
    album.songs.push_back ({ write ("song2", 48000.0, 1, 6.5, 330.0), "Second", {}, {}, 0.0 });
    album.songs.push_back ({ write ("song3", 44100.0, 2, 4.2, 550.0), "Third", "Guest", "US-ABC-26-00003", 1.5 });

    juce::StringArray log;
    const auto error = exportImage (album, folder.getChildFile ("cd"), "Test Album", &log);
    report << "export: " << (error.isEmpty() ? juce::String ("ok") : error) << juce::newLine;

    for (auto& l : log)
        report << "  " << l << juce::newLine;

    const auto bin = folder.getChildFile ("cd").getChildFile ("Test Album.bin");
    report << "bin: " << bin.getSize() << " bytes = " << (bin.getSize() / 2352) << " frames, whole frames: " << (bin.getSize() % 2352 == 0 ? "yes" : "no") << juce::newLine;

    auto cue = folder.getChildFile ("cd").getChildFile ("Test Album.cue").loadFileAsString();
    juce::StringArray lines;
    lines.addLines (cue);
    lines.removeEmptyStrings();
    report << "cue (" << lines.size() << " lines):" << juce::newLine;

    for (auto& l : lines)
        report << "  " << l << juce::newLine;

    report << "a too-short song: " << exportImage ({ "x", "y", "", { { write ("short", 44100.0, 2, 2.0, 440.0), "Short", {}, {}, 2.0 } } }, folder.getChildFile ("cd2"), "x") << juce::newLine;
    return report;
}
}
