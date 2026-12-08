#pragma once

#include <JuceHeader.h>
#include "AudioEncode.h"
#include "ClipProcess.h"
#include "RenderSafety.h"
#include "pt/PTColours.h"
#include "Loudness.h"
#include "MasterPanel.h"
#include "MarkersWindow.h"

namespace te = tracktion;

// Reaper's Render dialog / PT's Bounce options / Logic's Bounce + Export
// stems, in one place: File > Export... renders
//   - the Mix (everything you hear, through the master), or
//   - Stems: every audio track to its own file (its inserts and fader,
//     not the master's), named "<name> - <track>",
// over the whole session, the time selection or each region between markers
// (Reaper's region render: one file per marker, named after it), as WAV / AIFF / FLAC / Ogg,
// 16- / 24-bit or 32-bit float WAV, as it is, peak-normalised, or (the mix)
// brought to a loudness target -- Spotify's -14 LUFS, Apple's -16... --
// measured after rendering and never past the target's true-peak ceiling.
// Reaper's render queue too: "Add to Queue" keeps the dialog's settings,
// "Render Queue" renders every queued one in turn (kept per session while
// ToneMatic runs).
namespace Export
{
    struct Settings
    {
        bool stems = false;
        bool selectionOnly = false;
        bool regions = false;           // one file per marker, up to the next marker (or the end)
        juce::String format = "WAV";   // WAV, AIFF, FLAC, Ogg, MP3, AAC
        int bitDepth = 24;              // 16, 24, 32 (float, WAV only)
        bool dither = true;             // 16-bit: TPDF dither (noise far below the music instead of quantisation distortion)
        bool normalise = false;         // peak to -1 dBFS
        bool loudness = false;          // the mix to targetLufs, true peak at most ceilingDbTP
        float targetLufs = -14.0f, ceilingDbTP = -1.0f;
        juce::File folder;
        juce::String name;
    };

    inline juce::AudioFormat* getFormat (te::Engine& engine, const juce::String& name)
    {
        auto& fm = engine.getAudioFileFormatManager();

        if (name == "AIFF") return fm.getAiffFormat();
        if (name == "FLAC") return fm.getFlacFormat();
        if (name == "Ogg")  return fm.getOggFormat();
        return fm.getWavFormat();
    }

    inline juce::String getExtension (const juce::String& name)
    {
        return name == "AIFF" ? ".aif" : name == "FLAC" ? ".flac" : name == "Ogg" ? ".ogg" : name == "MP3" ? ".mp3" : name == "AAC" ? ".m4a" : ".wav";
    }

    // MP3 and AAC: rendered to a float WAV, then encoded (AudioEncode.h).
    inline bool isCompressed (const juce::String& name)   { return name == "MP3" || name == "AAC"; }

    // The Sampler loads its sounds on an async update, so a session rendered
    // straight after loading (--bounce, --batch) came out silent: apply any
    // pending loads first.
    inline void flushPendingPluginUpdates (te::Edit& edit)
    {
        for (auto* p : te::getAllPlugins (edit, false))
            if (auto* sampler = dynamic_cast<te::SamplerPlugin*> (p))
                sampler->flushPendingUpdates();
    }

    // Bounce to Disk's render: the tracks given, through the master, as a
    // 24-bit stereo file. Always stereo -- left to itself the renderer takes
    // the graph's channel count, and a rack insert (its MIDI pin counted)
    // made bounces three channels wide.
    inline bool renderMix (te::Edit& edit, const juce::File& file, te::TimeRange range, const juce::BigInteger& tracks)
    {
        flushPendingPluginUpdates (edit);
        const te::Edit::ScopedRenderStatus renderStatus (edit, true);

        te::Renderer::Parameters p (edit);
        p.destFile = file;
        p.audioFormat = edit.engine.getAudioFileFormatManager().getDefaultFormat();
        p.bitDepth = 24;
        RenderSafety::prepare (p, edit);
        p.time = range;
        p.usePlugins = true;
        p.useMasterPlugins = true;
        p.tracksToDo = tracks;
        p.canRenderInMono = false;
        p.channelConfig = te::ChannelConfiguration::stereo();

        file.deleteFile();
        return te::Renderer::renderToFile ("Bounce", p).existsAsFile();
    }

    // TPDF dither for a bit depth: two random values a step wide, summed --
    // the quantisation error becomes a steady hiss far below the music
    // instead of distortion on quiet passages and fades.
    inline void addTpdfDither (juce::AudioBuffer<float>& audio, int bits)
    {
        const float lsb = 1.0f / (float) (1 << (bits - 1));
        juce::Random rng;

        for (int ch = 0; ch < audio.getNumChannels(); ++ch)
        {
            auto* d = audio.getWritePointer (ch);

            for (int i = 0; i < audio.getNumSamples(); ++i)
                d[i] += (rng.nextFloat() - rng.nextFloat()) * lsb;
        }
    }

    inline bool wantsDither (const Settings& s)
    {
        return s.dither && s.bitDepth == 16 && s.format != "Ogg" && ! isCompressed (s.format);
    }

    // A dithered 16-bit file from a 32-bit float render: TPDF dither, then
    // the format's own writer rounds to 16 bits. (Tracktion's renderer has
    // a dither of its own, but it feeds its noise back into itself and
    // jumped by hundreds of steps on loud mixes.) The float file is deleted.
    inline bool writeDithered (te::Engine& engine, const juce::File& floatFile, const juce::File& dest, const Settings& s)
    {
        std::unique_ptr<juce::AudioFormatReader> reader (engine.getAudioFileFormatManager().readFormatManager.createReaderFor (floatFile));

        if (reader == nullptr)
            return false;

        const double rate = reader->sampleRate;
        juce::AudioBuffer<float> audio ((int) reader->numChannels, (int) reader->lengthInSamples);
        reader->read (&audio, 0, audio.getNumSamples(), 0, true, true);
        reader.reset();
        floatFile.deleteFile();

        addTpdfDither (audio, 16);

        for (int ch = 0; ch < audio.getNumChannels(); ++ch)
            juce::FloatVectorOperations::clip (audio.getWritePointer (ch), audio.getReadPointer (ch), -1.0f, 32767.0f / 32768.0f, audio.getNumSamples());

        auto* format = getFormat (engine, s.format);
        dest.deleteFile();
        std::unique_ptr<juce::OutputStream> out (dest.createOutputStream().release());

        if (out == nullptr)
            return false;

        const int quality = format->getQualityOptions().isEmpty() ? 0 : format->getQualityOptions().size() - 1;
        auto writer = format->createWriterFor (out, juce::AudioFormatWriterOptions().withSampleRate (rate).withNumChannels (audio.getNumChannels())
                                                                                   .withBitsPerSample (16).withQualityOptionIndex (quality));

        if (writer == nullptr)
            return false;

        return writer->writeFromAudioSampleBuffer (audio, 0, audio.getNumSamples());
    }

    // Brings a rendered file to a loudness target with plain gain (no
    // limiting): all the way when the true peak allows, otherwise as far as
    // the ceiling does. Rewrites the file in its own format; returns a line
    // for the report.
    inline juce::String applyLoudnessTarget (te::Engine& engine, const juce::File& file, const Settings& s)
    {
        auto& formats = engine.getAudioFileFormatManager().readFormatManager;
        std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));

        if (reader == nullptr || reader->lengthInSamples <= 0)
            return "(couldn't read it back to measure)";

        const double rate = reader->sampleRate;
        const int channels = (int) reader->numChannels;
        const int bits = (int) reader->bitsPerSample;
        const bool isFloat = reader->usesFloatingPointData;
        juce::AudioBuffer<float> audio (channels, (int) reader->lengthInSamples);
        reader->read (&audio, 0, audio.getNumSamples(), 0, true, true);
        reader.reset();

        float truePeak = 0.0f;
        const float lufs = LoudnessMeter::measureIntegrated (audio, rate, &truePeak);

        if (lufs <= -70.0f)
            return "(silent -- left as it is)";

        const float wanted = s.targetLufs - lufs;
        const float allowed = s.ceilingDbTP - truePeak;
        const float gainDb = juce::jmin (wanted, allowed);
        audio.applyGain (juce::Decibels::decibelsToGain (gainDb));


        auto* format = file.hasFileExtension ("wav") ? engine.getAudioFileFormatManager().getWavFormat() : getFormat (engine, s.format);   // (its own format: a float render is a WAV)
        auto temp = file.getSiblingFile (file.getFileNameWithoutExtension() + ".tmp" + file.getFileExtension());
        temp.deleteFile();

        {
            std::unique_ptr<juce::OutputStream> out (temp.createOutputStream().release());
            std::unique_ptr<juce::AudioFormatWriter> writer;

            if (out != nullptr)
            {
                const int quality = format->getQualityOptions().isEmpty() ? 0 : format->getQualityOptions().size() - 1;
                writer = format->createWriterFor (out, juce::AudioFormatWriterOptions().withSampleRate (rate).withNumChannels ((int) channels)
                                                                                    .withBitsPerSample (isFloat ? 32 : bits).withQualityOptionIndex (quality));
            }

            if (writer == nullptr || ! writer->writeFromAudioSampleBuffer (audio, 0, audio.getNumSamples()))
            {
                temp.deleteFile();
                return "(couldn't rewrite it at the new level)";
            }
        }

        temp.moveFileTo (file);

        juce::String line;
        line << "Loudness " << juce::String (lufs + gainDb, 1) << " LUFS, true peak " << juce::String (truePeak + gainDb, 1) << " dBTP";

        if (wanted - gainDb > 0.2f)
            line << "\n  " << juce::String (wanted - gainDb, 1) << " LU short of " << juce::String (s.targetLufs, 1)
                 << " LUFS: any louder would go past " << juce::String (s.ceilingDbTP, 1)
                 << " dBTP. A limiter on the master (or the Mastering Assistant) gets it there.";

        return line;
    }

    // The regions a region render makes: each marker up to the next one
    // (the last up to the session's end), named after the marker.
    struct Region { te::TimeRange range; juce::String name; };

    inline std::vector<Region> getRegions (te::Edit& edit)
    {
        std::vector<Region> regions;
        auto markers = MarkersWindow::getSortedMarkers (edit);
        const auto end = te::TimePosition() + edit.getLength();

        for (int i = 0; i < markers.size(); ++i)
        {
            const auto start = markers[i]->getPosition().getStart();
            const auto stop = i + 1 < markers.size() ? markers[i + 1]->getPosition().getStart() : end;

            if (stop > start)
                regions.push_back ({ { start, stop }, markers[i]->getName().isNotEmpty() ? markers[i]->getName()
                                                                                           : "Region " + juce::String (i + 1) });
        }

        return regions;
    }

    // One line describing a render, for the queue.
    inline juce::String describe (const Settings& s)
    {
        juce::String line;
        line << (s.stems ? "Stems" : "Mix") << ", " << (s.regions ? "each region" : s.selectionOnly ? "selection" : "whole session")
             << ", " << s.format;

        if (s.format == "WAV" || s.format == "AIFF" || s.format == "FLAC")
            line << " " << (s.bitDepth == 32 ? juce::String ("32f") : juce::String (s.bitDepth)) << (wantsDither (s) ? " dithered" : "");

        if (s.loudness)        line << ", " << juce::String (s.targetLufs, 0) << " LUFS";
        else if (s.normalise)  line << ", peak -1 dB";

        return line << " -> \"" << s.name << "\"";
    }

    inline juce::Array<juce::File> renderRange (te::Edit&, const Settings&, te::TimeRange, juce::StringArray*);

    // Renders; returns the files written (missing ones came out silent).
    inline juce::Array<juce::File> render (te::Edit& edit, const Settings& s, te::TimeRange selection, juce::StringArray* notes = nullptr)
    {
        flushPendingPluginUpdates (edit);
        juce::Array<juce::File> written;
        auto whole = s.selectionOnly && ! selection.isEmpty() ? selection
                                                              : te::TimeRange (te::TimePosition(), te::TimePosition() + edit.getLength());
        std::vector<Region> spans { { whole, {} } };

        if (s.regions)
        {
            spans = getRegions (edit);

            if (spans.empty())
            {
                if (notes != nullptr)
                    notes->add ("There are no markers, so the whole session went into one file.");

                spans = { { whole, {} } };
            }
        }

        for (auto& span : spans)
        {
            auto one = s;
            one.regions = false;
            one.selectionOnly = true;

            if (span.name.isNotEmpty())
                one.name = s.name + " - " + span.name;

            written.addArray (renderRange (edit, one, span.range, notes));
        }

        return written;
    }

    // One range (render() above splits regions into these).
    inline juce::Array<juce::File> renderRange (te::Edit& edit, const Settings& s, te::TimeRange range, juce::StringArray* notes)
    {
        juce::Array<juce::File> written;

        if (range.getLength().inSeconds() <= 0.0)
            return written;

        auto* format = getFormat (edit.engine, s.format);
        const int depth = s.format == "Ogg" ? 16 : s.format == "WAV" ? s.bitDepth : juce::jmin (24, s.bitDepth);
        auto tracks = te::getAllTracks (edit);
        s.folder.createDirectory();

        // Dithered 16-bit: rendered in float first; loudness, then dither, at the end.
        const bool dither = wantsDither (s);
        const bool compressed = isCompressed (s.format);

        auto renderOne = [&] (const juce::BigInteger& tracksToDo, const juce::File& file, bool useMaster, bool loudness = false)
        {
            const bool viaFloat = dither || compressed;
            const auto target = viaFloat ? file.getSiblingFile (file.getFileNameWithoutExtension() + ".render-float.wav") : file;

            te::Renderer::Parameters p (edit);
            p.tracksToDo = tracksToDo;
            p.destFile = target;
            p.audioFormat = viaFloat ? edit.engine.getAudioFileFormatManager().getWavFormat() : format;
            p.bitDepth = viaFloat ? 32 : depth;
            p.quality = format->getQualityOptions().isEmpty() ? 0 : format->getQualityOptions().size() - 1;
            RenderSafety::prepare (p, edit);
            p.time = range;
            p.usePlugins = true;
            p.useMasterPlugins = useMaster;
            p.shouldNormalise = s.normalise;
            p.normaliseToLevelDb = -1.0f;
            p.canRenderInMono = false; // stereo files, like every DAW's bounce
            p.channelConfig = te::ChannelConfiguration::stereo();

            file.deleteFile();
            target.deleteFile();

            if (! te::Renderer::renderToFile ("Export", p).existsAsFile())
                return;

            if (loudness)
            {
                auto note = applyLoudnessTarget (edit.engine, target, s);

                if (notes != nullptr)
                    notes->add (note);
            }

            if (compressed)
            {
                const auto error = AudioEncode::encode (target, file, s.format == "MP3" ? AudioEncode::Kind::mp3 : AudioEncode::Kind::aac,
                                                        s.format == "MP3" ? 320 : 192);
                target.deleteFile();

                if (error.isNotEmpty())
                {
                    if (notes != nullptr)
                        notes->add (error);

                    return;
                }
            }
            else if (dither && ! writeDithered (edit.engine, target, file, s))
                return;

            written.add (file);
        };

        if (! s.stems)
        {
            // Only what you'd hear: muted / un-soloed audio tracks left out
            // (Bounce to Disk does the same).
            juce::BigInteger bits;

            for (int i = 0; i < tracks.size(); ++i)
                if (dynamic_cast<te::AudioTrack*> (tracks[i]) == nullptr || tracks[i]->shouldBePlayed())
                    bits.setBit (i);

            auto file = s.folder.getChildFile (juce::File::createLegalFileName (s.name) + getExtension (s.format));
            renderOne (bits, file, true, s.loudness);
        }
        else
        {
            for (int i = 0; i < tracks.size(); ++i)
            {
                if (auto* at = dynamic_cast<te::AudioTrack*> (tracks[i]))
                {
                    juce::BigInteger bits;
                    bits.setBit (i);
                    auto file = s.folder.getChildFile (juce::File::createLegalFileName (s.name + " - " + at->getName())
                                                         + getExtension (s.format));
                    renderOne (bits, file, false);
                }
            }
        }

        return written;
    }

    // The render queue: settings and the time selection they were queued with.
    struct QueuedRender { Settings settings; te::TimeRange selection; };

    inline std::vector<QueuedRender>& getQueue (te::Edit& edit)
    {
        static std::map<juce::String, std::vector<QueuedRender>> queues;   // per session
        return queues[juce::String::toHexString ((juce::pointer_sized_int) &edit) + edit.getName()];
    }

    //==============================================================================
    class Dialog : public juce::Component
    {
    public:
        // defaultLevel: 0 as it is, 1 peak, 2 + n MasterPanel::getTargets()[n].
        static void show (te::Edit& edit, te::TimeRange selection, const juce::File& defaultFolder, const juce::String& defaultName,
                          int defaultLevel = 0)
        {
            juce::DialogWindow::LaunchOptions o;
            o.content.setOwned (new Dialog (edit, selection, defaultFolder, defaultName, defaultLevel));
            o.dialogTitle = "Export";
            o.dialogBackgroundColour = PT::panelBg;
            o.escapeKeyTriggersCloseButton = true;
            o.useNativeTitleBar = true;
            o.resizable = false;
            o.launchAsync();
        }

        Dialog (te::Edit& e, te::TimeRange sel, const juce::File& folder, const juce::String& name, int defaultLevel)
            : edit (e), selection (sel)
        {
            settings.folder = folder;
            settings.name = name;

            addRow ("What", what, { "Mix (what you hear)", "Stems (each track)" });
            addRow ("Range", range, { "Whole session", "Time selection", "Each marker to the next (one file each)" });
            addRow ("Format", format, { "WAV", "AIFF", "FLAC", "Ogg", "MP3", "AAC" });
            addRow ("Bit depth", depth, { "16-bit (dithered: CD, streaming)", "16-bit (no dither)", "24-bit", "32-bit float (WAV)" });
            depth.setSelectedItemIndex (2, juce::dontSendNotification);
            depth.setTooltip ("16-bit files are dithered by default: a whisper of noise instead of the grainy distortion "
                              "quiet passages and fade-outs get when 24-bit audio is cut down to 16");

            juce::StringArray levels { "As it is", "Peak-normalise to -1 dBFS" };

            for (auto& t : MasterPanel::getTargets())
                levels.add ("Loudness: " + juce::String (t.name));

            addRow ("Level", level, levels);
            level.setTooltip ("Loudness targets apply to the mix: it's measured after rendering and turned up or down to "
                              "the target, but never past the target's true-peak ceiling");
            level.setSelectedItemIndex (defaultLevel, juce::dontSendNotification);
            range.setItemEnabled (2, ! selection.isEmpty());
            range.setItemEnabled (3, ! getRegions (edit).empty());
            range.setTooltip ("Each marker to the next: a file per region, named after its marker (the last runs to the session's end)");

            queueLabel.setFont (juce::FontOptions (12.0f));
            queueLabel.setColour (juce::Label::textColourId, PT::textSecondary);
            queueLabel.setJustificationType (juce::Justification::topLeft);
            addAndMakeVisible (queueLabel);
            addAndMakeVisible (queueButton);
            addAndMakeVisible (renderQueueButton);
            addAndMakeVisible (clearQueueButton);
            queueButton.setTooltip ("Keep these settings in the render queue (change them and add more: a WAV, an MP3-ready "
                                    "loudness version, stems...), then Render Queue does them all");
            queueButton.onClick = [this]
            {
                getQueue (edit).push_back ({ settingsFromControls(), selection });
                updateQueue();
            };
            renderQueueButton.onClick = [this]
            {
                auto queue = getQueue (edit);
                getQueue (edit).clear();
                updateQueue();
                renderAndReport (queue);
            };
            clearQueueButton.onClick = [this] { getQueue (edit).clear(); updateQueue(); };
            updateQueue();

            addAndMakeVisible (nameLabel);
            addAndMakeVisible (nameEditor);
            nameEditor.setTitle ("File name");
            nameEditor.setText (name);
            addAndMakeVisible (folderButton);
            addAndMakeVisible (exportButton);
            addAndMakeVisible (cancelButton);
            updateFolderButton();

            folderButton.onClick = [this]
            {
                chooser = std::make_shared<juce::FileChooser> ("Export to folder", settings.folder);
                chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
                                      [sp = juce::Component::SafePointer<Dialog> (this)] (const juce::FileChooser& fc)
                {
                    if (sp != nullptr && fc.getResult() != juce::File())
                    {
                        sp->settings.folder = fc.getResult();
                        sp->updateFolderButton();
                    }
                });
            };

            exportButton.onClick = [this] { doExport(); };
            cancelButton.onClick = [this] { close(); };
            setSize (460, 400);
        }

        void resized() override
        {
            auto r = getLocalBounds().reduced (14);

            for (auto& row : rows)
            {
                auto line = r.removeFromTop (26);
                row.first->setBounds (line.removeFromLeft (90));
                row.second->setBounds (line);
                r.removeFromTop (6);
            }

            auto nameLine = r.removeFromTop (26);
            nameLabel.setBounds (nameLine.removeFromLeft (90));
            nameEditor.setBounds (nameLine);
            r.removeFromTop (6);
            folderButton.setBounds (r.removeFromTop (26).withTrimmedLeft (90));
            r.removeFromTop (10);

            auto queueButtons = r.removeFromTop (26);
            queueButton.setBounds (queueButtons.removeFromLeft (110));
            queueButtons.removeFromLeft (6);
            renderQueueButton.setBounds (queueButtons.removeFromLeft (130));
            queueButtons.removeFromLeft (6);
            clearQueueButton.setBounds (queueButtons.removeFromLeft (60));
            r.removeFromTop (4);
            queueLabel.setBounds (r.removeFromTop (juce::jmax (0, r.getHeight() - 36)));

            auto buttons = r.removeFromBottom (28);
            cancelButton.setBounds (buttons.removeFromRight (90));
            buttons.removeFromRight (8);
            exportButton.setBounds (buttons.removeFromRight (90));
        }

    private:
        te::Edit& edit;
        te::TimeRange selection;
        Settings settings;

        juce::ComboBox what, range, format, depth;
        std::vector<std::pair<std::unique_ptr<juce::Label>, juce::ComboBox*>> rows;
        juce::ComboBox level;
        juce::Label nameLabel { {}, "Name" };
        juce::TextEditor nameEditor;
        juce::TextButton folderButton, exportButton { "Export" }, cancelButton { "Cancel" };
        juce::TextButton queueButton { "Add to Queue" }, renderQueueButton { "Render Queue" }, clearQueueButton { "Clear" };
        juce::Label queueLabel;
        std::shared_ptr<juce::FileChooser> chooser;

        void addRow (const juce::String& label, juce::ComboBox& box, juce::StringArray items)
        {
            box.addItemList (items, 1);
            box.setSelectedItemIndex (0, juce::dontSendNotification);
            addAndMakeVisible (box);
            auto l = std::make_unique<juce::Label> (juce::String(), label);
            addAndMakeVisible (*l);
            rows.push_back ({ std::move (l), &box });
        }

        void updateFolderButton()
        {
            folderButton.setButtonText ("Folder: " + settings.folder.getFullPathName());
            folderButton.setTooltip (settings.folder.getFullPathName());
        }

        void updateQueue()
        {
            auto& queue = getQueue (edit);
            juce::String text;

            if (queue.empty())
                text = "Render queue: empty";
            else
                text << "Render queue (" << (int) queue.size() << "):";

            for (size_t i = 0; i < queue.size() && i < 4; ++i)
                text << juce::newLine << (int) i + 1 << ". " << describe (queue[i].settings);

            if (queue.size() > 4)
                text << juce::newLine << "... and " << (int) queue.size() - 4 << " more";

            queueLabel.setText (text, juce::dontSendNotification);
            renderQueueButton.setButtonText ("Render Queue" + (queue.empty() ? juce::String() : " (" + juce::String ((int) queue.size()) + ")"));
            renderQueueButton.setEnabled (! queue.empty());
            clearQueueButton.setEnabled (! queue.empty());
        }

        Settings settingsFromControls()
        {
            settings.stems = what.getSelectedItemIndex() == 1;
            settings.selectionOnly = range.getSelectedItemIndex() == 1;
            settings.regions = range.getSelectedItemIndex() == 2;
            settings.format = format.getText();
            settings.bitDepth = depth.getSelectedItemIndex() <= 1 ? 16 : depth.getSelectedItemIndex() == 2 ? 24 : 32;
            settings.dither = depth.getSelectedItemIndex() == 0;
            const int levelIndex = level.getSelectedItemIndex();
            settings.normalise = levelIndex == 1 || (levelIndex >= 2 && settings.stems); // stems: peak, not loudness
            settings.loudness = levelIndex >= 2 && ! settings.stems;

            if (levelIndex >= 2)
            {
                auto& t = MasterPanel::getTargets()[(size_t) (levelIndex - 2)];
                settings.targetLufs = t.lufs;
                settings.ceilingDbTP = t.truePeak;
            }
            settings.name = nameEditor.getText().trim().isEmpty() ? juce::String ("Export") : nameEditor.getText().trim();
            return settings;
        }

        void doExport()
        {
            renderAndReport ({ { settingsFromControls(), selection } });
        }

        void renderAndReport (const std::vector<QueuedRender>& renders)
        {
            // (A reversed, transposed or stretched clip's audio may still be being made.)
            juce::Component::SafePointer<Dialog> safe (this);
            ClipProcess::whenProxiesReady (edit, [safe, renders] { if (safe != nullptr) safe->renderNow (renders); });
        }

        void renderNow (const std::vector<QueuedRender>& renders)
        {
            juce::StringArray notes;
            juce::Array<juce::File> files;

            for (auto& job : renders)
                files.addArray (Export::render (edit, job.settings, job.selection, &notes));

            settings.folder = renders.empty() ? settings.folder : renders.back().settings.folder;

            juce::String report = files.isEmpty() ? juce::String ("Nothing was written -- everything came out silent.")
                                                  : "Exported " + juce::String (files.size()) + (files.size() == 1 ? " file" : " files")
                                                      + " to " + settings.folder.getFullPathName() + ":\n";

            for (auto& f : files)
                report << "\n" << f.getFileName();

            for (auto& n : notes)
                report << "\n\n" << n;

            juce::AlertWindow::showMessageBoxAsync (files.isEmpty() ? juce::MessageBoxIconType::WarningIcon
                                                                    : juce::MessageBoxIconType::InfoIcon, "Export", report);

            if (! files.isEmpty())
                close();
        }

        void close()
        {
            if (auto* w = findParentComponentOfClass<juce::DialogWindow>())
                w->exitModalState (0);
        }
    };
}
