#include "BatchConvert.h"
#include "pt/PTColours.h"
#include "AudioEncode.h"

namespace BatchConvert
{
namespace
{
    juce::AudioFormatManager& formats()
    {
        static juce::AudioFormatManager fm;

        if (fm.getNumKnownFormats() == 0)
            fm.registerBasicFormats();

        return fm;
    }

    juce::AudioFormat* writerFormat (const juce::String& name)
    {
        auto& fm = formats();

        for (int i = 0; i < fm.getNumKnownFormats(); ++i)
        {
            auto* f = fm.getKnownFormat (i);

            if ((name == "AIFF" && f->getFormatName().containsIgnoreCase ("AIFF"))
                 || (name == "FLAC" && f->getFormatName().containsIgnoreCase ("FLAC"))
                 || (name == "Ogg" && f->getFormatName().containsIgnoreCase ("Ogg"))
                 || ((name == "WAV" || name == "MP3" || name == "AAC") && f->getFormatName().containsIgnoreCase ("WAV")))
                return f;
        }

        return nullptr;
    }

    bool isCompressed (const juce::String& format)   { return format == "MP3" || format == "AAC"; }
}

juce::String extensionFor (const juce::String& format)
{
    return format == "AIFF" ? ".aif" : format == "FLAC" ? ".flac" : format == "Ogg" ? ".ogg" : format == "MP3" ? ".mp3" : format == "AAC" ? ".m4a" : ".wav";
}

juce::String convert (const juce::File& source, const Settings& s, juce::File* written)
{
    std::unique_ptr<juce::AudioFormatReader> reader (formats().createReaderFor (source));

    if (reader == nullptr || reader->lengthInSamples <= 0)
        return source.getFileName() + ": not an audio file this can read";

    if (reader->lengthInSamples > (juce::int64) std::numeric_limits<int>::max() / 2)
        return source.getFileName() + ": too long";

    // Read it all.
    const int inChannels = (int) juce::jmax (1u, reader->numChannels);
    juce::AudioBuffer<float> audio (inChannels, (int) reader->lengthInSamples);
    reader->read (&audio, 0, audio.getNumSamples(), 0, true, true);

    // Channels.
    const int channels = s.channels > 0 ? s.channels : inChannels;

    if (channels != inChannels)
    {
        juce::AudioBuffer<float> mixed (channels, audio.getNumSamples());
        mixed.clear();

        if (channels == 1)
            for (int ch = 0; ch < inChannels; ++ch)
                mixed.addFrom (0, 0, audio, ch, 0, audio.getNumSamples(), 1.0f / (float) inChannels);
        else
            for (int ch = 0; ch < channels; ++ch)
                mixed.copyFrom (ch, 0, audio, juce::jmin (ch, inChannels - 1), 0, audio.getNumSamples());

        audio = std::move (mixed);
    }

    // Sample rate (MP3 and AAC take 44.1 or 48 kHz).
    double rate = s.sampleRate > 0.0 ? s.sampleRate : reader->sampleRate;

    if (isCompressed (s.format) && rate != 44100.0 && rate != 48000.0)
        rate = 48000.0;

    if (std::abs (rate - reader->sampleRate) > 0.5)
    {
        const double ratio = reader->sampleRate / rate;
        juce::AudioBuffer<float> out (channels, (int) std::floor (audio.getNumSamples() / ratio));

        for (int ch = 0; ch < channels; ++ch)
        {
            juce::WindowedSincInterpolator interp;
            interp.process (ratio, audio.getReadPointer (ch), out.getWritePointer (ch), out.getNumSamples(), audio.getNumSamples(), 0);
        }

        audio = std::move (out);
    }

    // Level.
    if (s.normalizeDb <= 0.0f)
        if (const float peak = audio.getMagnitude (0, audio.getNumSamples()); peak > 1.0e-6f)
            audio.applyGain (juce::Decibels::decibelsToGain (s.normalizeDb) / peak);

    // Where: never over anything already there.
    const auto folder = s.folder != juce::File() ? s.folder : source.getParentDirectory().getChildFile ("Converted");
    folder.createDirectory();
    const auto dest = folder.getNonexistentChildFile (source.getFileNameWithoutExtension(), extensionFor (s.format), false);

    if (written != nullptr)
        *written = dest;

    auto* format = writerFormat (s.format);

    if (format == nullptr)
        return "No " + s.format + " writer";

    // MP3 / AAC: a WAV first, then Windows' encoder.
    const auto target = isCompressed (s.format) ? dest.getSiblingFile (dest.getFileNameWithoutExtension() + " (encoding).wav") : dest;
    int bits = isCompressed (s.format) ? 24 : s.format == "Ogg" ? 16 : s.bitDepth;

    if (bits == 32 && s.format != "WAV")
        bits = 24;

    // 16-bit: TPDF dither (as the export does).
    if (bits == 16 && s.format != "Ogg")
    {
        juce::Random random;
        const float lsb = 1.0f / 32768.0f;

        for (int ch = 0; ch < audio.getNumChannels(); ++ch)
        {
            auto* d = audio.getWritePointer (ch);

            for (int i = 0; i < audio.getNumSamples(); ++i)
                d[i] += (random.nextFloat() - random.nextFloat()) * lsb;
        }
    }

    {
        std::unique_ptr<juce::OutputStream> stream (target.createOutputStream().release());

        if (stream == nullptr)
            return "Couldn't write " + target.getFullPathName();

        auto options = juce::AudioFormatWriterOptions().withSampleRate (rate).withNumChannels (channels).withBitsPerSample (bits)
                           .withQualityOptionIndex (format->getQualityOptions().isEmpty() ? 0 : format->getQualityOptions().size() - 1);

        if (bits == 32)
            options = options.withSampleFormat (juce::AudioFormatWriterOptions::SampleFormat::floatingPoint);

        auto writer = format->createWriterFor (stream, options);

        if (writer == nullptr)
            return s.format + " can't be written at " + juce::String (rate / 1000.0, 1) + " kHz / " + juce::String (bits) + "-bit / " + juce::String (channels) + " ch";

        if (! writer->writeFromAudioSampleBuffer (audio, 0, audio.getNumSamples()))
            return "Couldn't write " + target.getFullPathName();
    }

    if (isCompressed (s.format))
    {
        const auto error = AudioEncode::encode (target, dest, s.format == "MP3" ? AudioEncode::Kind::mp3 : AudioEncode::Kind::aac, s.format == "MP3" ? 320 : 192);
        target.deleteFile();

        if (error.isNotEmpty())
            return source.getFileName() + ": " + error;
    }

    return {};
}

//==============================================================================
namespace
{
    class ConvertWindow : public juce::DocumentWindow
    {
    public:
        ConvertWindow() : DocumentWindow ("Batch Convert Files", PT::panelBg, closeButton)
        {
            setContentOwned (new Content(), true);
            setResizable (true, false);
            setUsingNativeTitleBar (true);
            centreWithSize (getWidth(), getHeight());
            setVisible (true);
        }

        void closeButtonPressed() override   { setVisible (false); }

    private:
        class Content : public juce::Component, public juce::FileDragAndDropTarget, private juce::ListBoxModel
        {
        public:
            Content()
            {
                for (auto* c : std::initializer_list<juce::Component*> { &list, &addFiles, &addFolder, &clear, &format, &rate, &bits, &channels, &level,
                                                                          &folderButton, &folderLabel, &convertButton, &status })
                    addAndMakeVisible (c);

                list.setModel (this);
                format.addItemList ({ "WAV", "AIFF", "FLAC", "Ogg", "MP3", "AAC" }, 1);
                format.setSelectedId (1);
                rate.addItemList ({ "Rate as it is", "44.1 kHz", "48 kHz", "88.2 kHz", "96 kHz" }, 1);
                rate.setSelectedId (1);
                bits.addItemList ({ "16-bit", "24-bit", "32-bit float" }, 1);
                bits.setSelectedId (2);
                channels.addItemList ({ "Channels as is", "Mono", "Stereo" }, 1);
                channels.setSelectedId (1);
                level.addItemList ({ "Level as it is", "Normalize to -0.1 dB", "Normalize to -1 dB", "Normalize to -3 dB" }, 1);
                level.setSelectedId (1);
                folderLabel.setText ("Into a \"Converted\" folder beside each file", juce::dontSendNotification);

                addFiles.onClick = [this] { choose (false); };
                addFolder.onClick = [this] { choose (true); };
                clear.onClick = [this] { files.clear(); filesChanged(); };
                folderButton.onClick = [this]
                {
                    chooser = std::make_unique<juce::FileChooser> ("Put the converted files in", juce::File::getSpecialLocation (juce::File::userMusicDirectory));
                    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories, [this] (const juce::FileChooser& fc)
                    {
                        destination = fc.getResult();
                        folderLabel.setText (destination == juce::File() ? juce::String ("Into a \"Converted\" folder beside each file") : "Into " + destination.getFullPathName(),
                                             juce::dontSendNotification);
                    });
                };
                convertButton.onClick = [this] { run(); };
                updateStatus();
                setSize (620, 480);
            }

            void resized() override
            {
                auto r = getLocalBounds().reduced (10);
                auto top = r.removeFromTop (26);
                addFiles.setBounds (top.removeFromLeft (100));
                top.removeFromLeft (6);
                addFolder.setBounds (top.removeFromLeft (100));
                top.removeFromLeft (6);
                clear.setBounds (top.removeFromLeft (70));
                r.removeFromTop (6);

                auto bottom = r.removeFromBottom (24);
                convertButton.setBounds (bottom.removeFromRight (110));
                status.setBounds (bottom);
                r.removeFromBottom (8);
                auto folderRow = r.removeFromBottom (26);
                folderButton.setBounds (folderRow.removeFromLeft (110));
                folderRow.removeFromLeft (8);
                folderLabel.setBounds (folderRow);
                r.removeFromBottom (6);
                auto options = r.removeFromBottom (26);
                const int w = options.getWidth() / 5;
                format.setBounds (options.removeFromLeft (w).reduced (2, 0));
                rate.setBounds (options.removeFromLeft (w).reduced (2, 0));
                bits.setBounds (options.removeFromLeft (w).reduced (2, 0));
                channels.setBounds (options.removeFromLeft (w).reduced (2, 0));
                level.setBounds (options.reduced (2, 0));
                r.removeFromBottom (6);
                list.setBounds (r);
            }

            bool isInterestedInFileDrag (const juce::StringArray&) override   { return true; }
            void filesDropped (const juce::StringArray& dropped, int, int) override
            {
                for (auto& path : dropped)
                    add (juce::File (path));

                filesChanged();
            }

        private:
            juce::ListBox list;
            juce::TextButton addFiles { "Add Files..." }, addFolder { "Add Folder..." }, clear { "Clear" }, folderButton { "Output Folder..." }, convertButton { "Convert" };
            juce::ComboBox format, rate, bits, channels, level;
            juce::Label folderLabel, status;
            juce::Array<juce::File> files;
            juce::File destination;
            std::unique_ptr<juce::FileChooser> chooser;

            void add (const juce::File& f)
            {
                if (f.isDirectory())
                {
                    for (auto& c : f.findChildFiles (juce::File::findFiles, true, formats().getWildcardForAllFormats()))
                        files.addIfNotAlreadyThere (c);
                }
                else if (f.existsAsFile())
                {
                    files.addIfNotAlreadyThere (f);
                }
            }

            void choose (bool folder)
            {
                chooser = std::make_unique<juce::FileChooser> (folder ? "Add every audio file in a folder" : "Add audio files",
                                                               juce::File::getSpecialLocation (juce::File::userMusicDirectory),
                                                               folder ? juce::String() : formats().getWildcardForAllFormats());
                const int flags = juce::FileBrowserComponent::openMode
                                  | (folder ? juce::FileBrowserComponent::canSelectDirectories : juce::FileBrowserComponent::canSelectFiles | juce::FileBrowserComponent::canSelectMultipleItems);

                chooser->launchAsync (flags, [this] (const juce::FileChooser& fc)
                {
                    for (auto& f : fc.getResults())
                        add (f);

                    filesChanged();
                });
            }

            // The list, its empty hint and the count, after files are added or removed.
            void filesChanged()
            {
                list.updateContent();
                repaint();
                updateStatus();
            }

            void updateStatus()
            {
                status.setText (juce::String (files.size()) + " file(s)", juce::dontSendNotification);
                convertButton.setEnabled (! files.isEmpty());
            }

            Settings settings() const
            {
                Settings s;
                s.format = format.getText();
                const double rates[] = { 0.0, 44100.0, 48000.0, 88200.0, 96000.0 };
                s.sampleRate = rates[juce::jlimit (0, 4, rate.getSelectedId() - 1)];
                s.bitDepth = bits.getSelectedId() == 1 ? 16 : bits.getSelectedId() == 3 ? 32 : 24;
                s.channels = channels.getSelectedId() - 1;
                const float levels[] = { 1.0f, -0.1f, -1.0f, -3.0f };
                s.normalizeDb = levels[juce::jlimit (0, 3, level.getSelectedId() - 1)];
                s.folder = destination;
                return s;
            }

            void run()
            {
                struct Job : public juce::ThreadWithProgressWindow
                {
                    Job (juce::Array<juce::File> f, Settings s, juce::Component::SafePointer<Content> o)
                        : ThreadWithProgressWindow ("Converting...", true, true), files (f), settings (s), owner (o) {}

                    void run() override
                    {
                        for (int i = 0; i < files.size() && ! threadShouldExit(); ++i)
                        {
                            setStatusMessage (files[i].getFileName());
                            setProgress ((double) i / files.size());

                            if (auto error = convert (files[i], settings); error.isNotEmpty())
                                errors.add (error);
                            else
                                ++done;
                        }
                    }

                    void threadComplete (bool) override
                    {
                        if (owner != nullptr)
                            owner->status.setText (juce::String (done) + " converted" + (errors.isEmpty() ? juce::String() : ", " + juce::String (errors.size()) + " not"),
                                                   juce::dontSendNotification);

                        if (! errors.isEmpty())
                            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Batch Convert", errors.joinIntoString ("\n"));

                        delete this;
                    }

                    juce::Array<juce::File> files;
                    Settings settings;
                    juce::Component::SafePointer<Content> owner;
                    juce::StringArray errors;
                    int done = 0;
                };

                (new Job (files, settings(), this))->launchThread();
            }

            // An empty list says how to fill it.
            void paintOverChildren (juce::Graphics& g) override
            {
                if (files.isEmpty())
                {
                    g.setColour (PT::textDimmed);
                    g.setFont (juce::FontOptions (13.0f));
                    g.drawFittedText ("Add Files... or Add Folder..., or drop audio files here.", list.getBounds().reduced (20), juce::Justification::centred, 3);
                }
            }

            int getNumRows() override   { return files.size(); }

            void paintListBoxItem (int row, juce::Graphics& g, int width, int height, bool selected) override
            {
                if (selected)
                    g.fillAll (juce::Colours::steelblue.withAlpha (0.5f));

                g.setColour (juce::Colours::white);
                g.setFont (13.0f);
                g.drawText (files[row].getFullPathName(), 6, 0, width - 12, height, juce::Justification::centredLeft, true);
            }

            void deleteKeyPressed (int row) override
            {
                files.remove (row);
                filesChanged();
            }
        };
    };

    std::unique_ptr<ConvertWindow> window;
}

void showWindow()
{
    if (window == nullptr)
        window = std::make_unique<ConvertWindow>();

    window->setVisible (true);
    window->toFront (true);
}

juce::String test (const juce::File& folder)
{
    juce::String report;
    folder.createDirectory();

    auto write = [&] (const juce::String& name, double rate, int channels, float level)
    {
        juce::AudioBuffer<float> b (channels, (int) rate * 2);

        for (int ch = 0; ch < channels; ++ch)
            for (int i = 0; i < b.getNumSamples(); ++i)
                b.setSample (ch, i, level * (float) std::sin (juce::MathConstants<double>::twoPi * 440.0 * i / rate));

        auto f = folder.getChildFile (name + ".wav");
        f.deleteFile();
        std::unique_ptr<juce::OutputStream> stream (f.createOutputStream().release());

        if (auto w = juce::WavAudioFormat().createWriterFor (stream, juce::AudioFormatWriterOptions().withSampleRate (rate).withNumChannels (channels).withBitsPerSample (24)))
            w->writeFromAudioSampleBuffer (b, 0, b.getNumSamples());

        return f;
    };

    const auto a = write ("convert_mono48k", 48000.0, 1, 0.25f), b = write ("convert_stereo44k", 44100.0, 2, 0.5f);
    folder.getChildFile ("Converted").deleteRecursively();

    auto describe = [] (const juce::File& f)
    {
        std::unique_ptr<juce::AudioFormatReader> r (formats().createReaderFor (f));

        if (r == nullptr)
            return f.getFileName() + " unreadable";

        juce::AudioBuffer<float> buf ((int) r->numChannels, (int) r->lengthInSamples);
        r->read (&buf, 0, buf.getNumSamples(), 0, true, true);
        return f.getFileName() + " " + juce::String (r->sampleRate / 1000.0, 1) + " kHz " + juce::String ((int) r->bitsPerSample) + "-bit "
               + juce::String ((int) r->numChannels) + " ch " + juce::String ((double) r->lengthInSamples / r->sampleRate, 2) + " s, peak "
               + juce::String (juce::Decibels::gainToDecibels (buf.getMagnitude (0, buf.getNumSamples())), 2) + " dB";
    };

    Settings flac;
    flac.format = "FLAC";
    flac.sampleRate = 44100.0;
    flac.bitDepth = 16;
    flac.channels = 2;
    flac.normalizeDb = -1.0f;

    for (auto& f : { a, b })
    {
        juce::File out;
        const auto error = convert (f, flac, &out);
        report << f.getFileName() << " -> " << (error.isEmpty() ? describe (out) : error) << juce::newLine;
    }

    Settings mp3;
    mp3.format = "MP3";
    juce::File out;
    const auto error = convert (a, mp3, &out);
    report << a.getFileName() << " -> " << (error.isEmpty() ? out.getFileName() + " " + juce::String (out.getSize() / 1024) + " KB" : error) << juce::newLine;

    juce::File again;
    convert (b, flac, &again);
    report << "again: " << again.getFileName() << " (nothing overwritten)" << juce::newLine;
    return report;
}
}
