#include "SpeechToText.h"
#include "pt/PTColours.h"

#include <whisper.h>

namespace SpeechToText
{
namespace
{
    constexpr const char* modelUrl = "https://huggingface.co/ggerganov/whisper.cpp/resolve/main/ggml-base.bin";
    constexpr juce::int64 modelBytes = 147951465;

    const juce::Identifier transcriptType { "TONEMATIC_TRANSCRIPT" }, wordType { "WORD" },
                           startProp { "start" }, endProp { "end" }, textProp { "text" };

    juce::File modelsFolder()   { return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("ToneMatic").getChildFile ("Models"); }

    // A clip's audio as Whisper takes it: mono, 16 kHz.
    std::vector<float> read16k (te::AudioClipBase& clip, double& sourceStart, double& speed)
    {
        std::unique_ptr<juce::AudioFormatReader> reader (clip.edit.engine.getAudioFileFormatManager().readFormatManager
                                                             .createReaderFor (clip.getAudioFile().getFile()));

        if (reader == nullptr || reader->sampleRate <= 0.0)
            return {};

        const auto pos = clip.getPosition();
        speed = juce::jmax (0.01, clip.getSpeedRatio());
        sourceStart = pos.getOffset().inSeconds() * speed;
        const auto first = (juce::int64) (sourceStart * reader->sampleRate);
        const auto length = juce::jmin ((juce::int64) (pos.getLength().inSeconds() * speed * reader->sampleRate), reader->lengthInSamples - first);

        if (length <= 0)
            return {};

        juce::AudioBuffer<float> raw ((int) juce::jmax (1u, reader->numChannels), (int) length);
        reader->read (&raw, 0, (int) length, first, true, true);
        std::vector<float> mono ((size_t) length, 0.0f);

        for (int ch = 0; ch < raw.getNumChannels(); ++ch)
            juce::FloatVectorOperations::addWithMultiply (mono.data(), raw.getReadPointer (ch), 1.0f / (float) raw.getNumChannels(), (int) length);

        const double ratio = reader->sampleRate / WHISPER_SAMPLE_RATE;
        std::vector<float> out ((size_t) (length / ratio));
        juce::WindowedSincInterpolator interp;
        interp.process (ratio, mono.data(), out.data(), (int) out.size(), (int) mono.size(), 0);
        return out;
    }

    struct Callbacks
    {
        std::function<bool (float)> progress;
        std::atomic<bool> cancelled { false };
    };
}

juce::File getModelFile()   { return modelsFolder().getChildFile ("ggml-base.bin"); }
bool isModelInstalled()     { return getModelFile().getSize() == modelBytes; }

juce::String downloadModel (std::function<bool (double)> progress)
{
    const auto dest = getModelFile();
    dest.getParentDirectory().createDirectory();
    const auto part = dest.withFileExtension (".bin.part");
    part.deleteFile();

    // ToneMatic's own download first, Windows' curl if that fails (as for the stem model).
    if (auto stream = juce::URL (modelUrl).createInputStream (juce::URL::InputStreamOptions (juce::URL::ParameterHandling::inAddress)
                                                                   .withConnectionTimeoutMs (30000).withNumRedirectsToFollow (10)))
    {
        juce::FileOutputStream out (part);
        juce::HeapBlock<char> buffer (1 << 16);
        juce::int64 done = 0;

        while (out.openedOk() && ! stream->isExhausted())
        {
            const int n = stream->read (buffer, 1 << 16);

            if (n <= 0)
                break;

            out.write (buffer, (size_t) n);
            done += n;

            if (progress && ! progress ((double) done / (double) modelBytes))
            {
                out.flush();
                part.deleteFile();
                return "Cancelled.";
            }
        }
    }

    if (part.getSize() != modelBytes)
    {
        const auto curl = juce::File::getSpecialLocation (juce::File::windowsSystemDirectory).getChildFile ("curl.exe");
        juce::ChildProcess child;

        if (part.getSize() < 1024 * 1024)
            part.deleteFile();

        if (! curl.existsAsFile()
             || ! child.start (juce::StringArray { curl.getFullPathName(), "-sS", "-L", "--fail", "--retry", "3", "-C", "-", "-o", part.getFullPathName(), modelUrl },
                               juce::ChildProcess::wantStdErr))
            return "Couldn't download the speech model from huggingface.co.";

        while (child.isRunning())
        {
            if (progress && ! progress (juce::jlimit (0.0, 0.99, (double) part.getSize() / (double) modelBytes)))
            {
                child.kill();
                part.deleteFile();
                return "Cancelled.";
            }

            juce::Thread::sleep (250);
        }

        if (part.getSize() != modelBytes)
        {
            const auto output = child.readAllProcessOutput().trim();
            part.deleteFile();
            return "The speech model's download failed" + (output.isNotEmpty() ? ": " + output.getLastCharacters (300) : juce::String())
                   + ".\n\nIf a firewall blocks huggingface.co, download\n" + juce::String (modelUrl) + "\nin a browser into\n" + modelsFolder().getFullPathName();
        }
    }

    dest.deleteFile();
    return part.moveFileTo (dest) ? juce::String() : "Downloaded, but couldn't move it to " + dest.getFullPathName();
}

juce::String transcribe (const std::vector<float>& audio, std::vector<Word>& words, std::function<bool (float)> progress,
                         const juce::String& language, juce::String* detected)
{
    words.clear();

    if (! isModelInstalled())
        return "The speech model isn't installed.";

    if (audio.size() < WHISPER_SAMPLE_RATE / 4)
        return "Too short to transcribe.";

    whisper_log_set ([] (ggml_log_level, const char*, void*) {}, nullptr);
    auto cparams = whisper_context_default_params();
    cparams.use_gpu = false;
    auto* ctx = whisper_init_from_file_with_params (getModelFile().getFullPathName().toRawUTF8(), cparams);

    if (ctx == nullptr)
        return "The speech model couldn't be loaded.";

    Callbacks callbacks;
    callbacks.progress = progress;
    const auto lang = language.isEmpty() ? juce::String ("auto") : language;

    auto params = whisper_full_default_params (WHISPER_SAMPLING_GREEDY);
    params.n_threads = juce::jmax (1, juce::SystemStats::getNumCpus() - 1);
    params.print_progress = params.print_realtime = params.print_timestamps = params.print_special = false;
    params.token_timestamps = true;   // a segment per word:
    params.max_len = 1;
    params.split_on_word = true;
    params.language = lang.toRawUTF8();
    params.progress_callback = [] (whisper_context*, whisper_state*, int percent, void* user)
    {
        auto* c = static_cast<Callbacks*> (user);

        if (c->progress && ! c->progress ((float) percent / 100.0f))
            c->cancelled = true;
    };
    params.progress_callback_user_data = &callbacks;
    params.abort_callback = [] (void* user) { return static_cast<Callbacks*> (user)->cancelled.load(); };
    params.abort_callback_user_data = &callbacks;

    const int result = whisper_full (ctx, params, audio.data(), (int) audio.size());

    if (result == 0 && ! callbacks.cancelled)
    {
        for (int i = 0; i < whisper_full_n_segments (ctx); ++i)
        {
            const auto text = juce::String::fromUTF8 (whisper_full_get_segment_text (ctx, i)).trim();

            if (text.isEmpty() || text.startsWithChar ('[') || text.startsWithChar ('('))   // ([Music], (laughs)...)
                continue;

            words.push_back ({ whisper_full_get_segment_t0 (ctx, i) * 0.01, whisper_full_get_segment_t1 (ctx, i) * 0.01, text });
        }

        if (detected != nullptr)
            *detected = whisper_lang_str (whisper_full_lang_id (ctx));
    }

    whisper_free (ctx);

    if (callbacks.cancelled)
        return "Cancelled.";

    return result == 0 ? juce::String() : "Transcription failed (" + juce::String (result) + ").";
}

juce::String transcribeClip (te::AudioClipBase& clip, std::vector<Word>& words, std::function<bool (float)> progress)
{
    double sourceStart = 0.0, speed = 1.0;
    const auto audio = read16k (clip, sourceStart, speed);

    if (audio.empty())
        return "Couldn't read " + clip.getName() + "'s audio.";

    auto error = transcribe (audio, words, progress);
    const double start = clip.getPosition().getStart().inSeconds();

    for (auto& w : words)
    {
        w.start = start + w.start / speed;
        w.end = start + w.end / speed;
    }

    return error;
}

std::vector<Word> getTranscript (const te::Clip& clip)
{
    std::vector<Word> words;
    const double start = clip.getPosition().getStart().inSeconds();

    for (auto w : clip.state.getChildWithName (transcriptType))
        words.push_back ({ start + (double) w[startProp], start + (double) w[endProp], w[textProp].toString() });

    return words;
}

void setTranscript (te::Clip& clip, const std::vector<Word>& words)
{
    // (Times kept from the clip's start, so they move with it. Not an undo step: it's a note about the audio.)
    auto old = clip.state.getChildWithName (transcriptType);
    clip.state.removeChild (old, nullptr);
    juce::ValueTree t (transcriptType);
    const double start = clip.getPosition().getStart().inSeconds();

    for (auto& w : words)
    {
        juce::ValueTree v (wordType);
        v.setProperty (startProp, w.start - start, nullptr);
        v.setProperty (endProp, w.end - start, nullptr);
        v.setProperty (textProp, w.text, nullptr);
        t.appendChild (v, nullptr);
    }

    clip.state.appendChild (t, nullptr);
}

std::vector<Word> phrasesOf (const std::vector<Word>& words, double gap)
{
    std::vector<Word> phrases;

    for (auto& w : words)
    {
        const bool join = ! phrases.empty() && w.start - phrases.back().end < gap
                          && ! juce::String (".?!").containsChar (phrases.back().text.trimEnd().getLastCharacter())
                          && phrases.back().text.length() < 80;

        if (join)
        {
            auto& p = phrases.back();
            p.end = w.end;
            p.text << (juce::String (",.?!;:'").containsChar (w.text[0]) ? "" : " ") << w.text;
        }
        else
        {
            phrases.push_back (w);
        }
    }

    return phrases;
}

int addMarkers (te::Edit& edit, const std::vector<Word>& words)
{
    auto& mm = edit.getMarkerManager();
    int added = 0;
    edit.getUndoManager().beginNewTransaction ("Markers from Transcript");

    for (auto& p : phrasesOf (words))
        if (auto marker = mm.createMarker (mm.getNextUniqueID(), te::TimePosition::fromSeconds (p.start), {}, nullptr))
        {
            marker->setName (p.text.substring (0, 60));
            ++added;
        }

    return added;
}

int splitAtWords (te::AudioClipBase& clip, const std::vector<Word>& words)
{
    auto* track = dynamic_cast<te::ClipTrack*> (clip.getTrack());

    if (track == nullptr || words.empty())
        return 0;

    clip.edit.getUndoManager().beginNewTransaction ("Split at Words");
    te::Clip::Ptr current (&clip);
    int made = 0;

    // A little air either side of each word, never into the next one.
    for (size_t i = 0; i < words.size() && current != nullptr; ++i)
    {
        const double prevEnd = i > 0 ? words[i - 1].end : -1.0e9;
        const double nextStart = i + 1 < words.size() ? words[i + 1].start : 1.0e9;
        const double s = juce::jmax (words[i].start - 0.03, 0.5 * (prevEnd + words[i].start));
        const double e = juce::jmin (words[i].end + 0.06, 0.5 * (words[i].end + nextStart));
        const auto range = current->getPosition().time;

        if (e <= range.getStart().inSeconds() + 0.005 || s >= range.getEnd().inSeconds() - 0.005)
            continue;

        // The gap before the word goes.
        if (s > range.getStart().inSeconds() + 0.005)
        {
            auto right = track->splitClip (*current, te::TimePosition::fromSeconds (s));

            if (right == nullptr)
                break;

            current->removeFromParent();
            current = right;
        }

        te::Clip::Ptr rest;

        if (e < current->getPosition().getEnd().inSeconds() - 0.005)
            rest = track->splitClip (*current, te::TimePosition::fromSeconds (e));

        current->setName (words[i].text.trimCharactersAtEnd (",.?!;:"));
        current->state.removeChild (current->state.getChildWithName (transcriptType), nullptr);
        ++made;
        current = rest;
    }

    // What's left after the last word.
    if (current != nullptr)
        current->removeFromParent();

    return made;
}

//==============================================================================
namespace
{
    class TranscriptWindow : public juce::DocumentWindow, private juce::ListBoxModel
    {
    public:
        TranscriptWindow (te::AudioClipBase& c)
            : DocumentWindow ("Transcript: " + c.getName(), PT::panelBg, closeButton), clip (&c)
        {
            words = getTranscript (c);
            content.addAndMakeVisible (list);
            content.addAndMakeVisible (wordsButton);
            content.addAndMakeVisible (copyButton);
            content.addAndMakeVisible (markersButton);
            content.addAndMakeVisible (splitButton);
            list.setModel (this);
            list.setRowHeight (22);

            wordsButton.onClick = [this] { refresh(); };
            copyButton.onClick = [this]
            {
                juce::StringArray lines;

                for (auto& p : phrasesOf (words))
                    lines.add (p.text);

                juce::SystemClipboard::copyTextToClipboard (lines.joinIntoString ("\n"));
            };
            markersButton.onClick = [this] { if (clip != nullptr) addMarkers (clip->edit, words); };
            splitButton.onClick = [this]
            {
                if (auto* ac = dynamic_cast<te::AudioClipBase*> (clip.get()))
                {
                    splitAtWords (*ac, words);
                    setVisible (false);
                }
            };

            refresh();
            content.setSize (520, 460);
            setContentNonOwned (&content, true);
            setResizable (true, false);
            setUsingNativeTitleBar (true);
            centreWithSize (getWidth(), getHeight());
            setVisible (true);
        }

        void closeButtonPressed() override   { setVisible (false); }

    private:
        struct Content : public juce::Component
        {
            std::function<void()> onResize;
            void resized() override   { if (onResize) onResize(); }
        };

        te::Clip::Ptr clip;
        std::vector<Word> words, shown;
        Content content;
        juce::ListBox list;
        juce::ToggleButton wordsButton { "Words" };
        juce::TextButton copyButton { "Copy Text" }, markersButton { "Add Markers" }, splitButton { "Split Clip at Words" };

        void refresh()
        {
            shown = wordsButton.getToggleState() ? words : phrasesOf (words);
            list.updateContent();
            list.repaint();

            content.onResize = [this]
            {
                auto r = content.getLocalBounds().reduced (8);
                auto bar = r.removeFromBottom (28);
                wordsButton.setBounds (bar.removeFromLeft (80));
                splitButton.setBounds (bar.removeFromRight (150));
                bar.removeFromRight (6);
                markersButton.setBounds (bar.removeFromRight (110));
                bar.removeFromRight (6);
                copyButton.setBounds (bar.removeFromRight (100));
                r.removeFromBottom (6);
                list.setBounds (r);
            };
            content.resized();
        }

        int getNumRows() override   { return (int) shown.size(); }

        void paintListBoxItem (int row, juce::Graphics& g, int width, int height, bool selected) override
        {
            if (! juce::isPositiveAndBelow (row, (int) shown.size()))
                return;

            if (selected)
                g.fillAll (juce::Colours::steelblue.withAlpha (0.5f));

            auto& w = shown[(size_t) row];
            const int total = (int) w.start;
            g.setColour (juce::Colours::lightgrey);
            g.setFont (13.0f);
            g.drawText (juce::String (total / 60) + ":" + juce::String (total % 60).paddedLeft ('0', 2)
                            + "." + juce::String ((int) ((w.start - total) * 10.0)), 4, 0, 56, height, juce::Justification::centredLeft);
            g.setColour (juce::Colours::white);
            g.drawText (w.text, 64, 0, width - 68, height, juce::Justification::centredLeft, true);
        }

        void listBoxItemClicked (int row, const juce::MouseEvent&) override
        {
            if (clip != nullptr && juce::isPositiveAndBelow (row, (int) shown.size()))
                clip->edit.getTransport().setPosition (te::TimePosition::fromSeconds (shown[(size_t) row].start));
        }
    };

    std::unique_ptr<TranscriptWindow> window;

    class TranscribeJob : public juce::ThreadWithProgressWindow
    {
    public:
        explicit TranscribeJob (te::AudioClipBase& c) : ThreadWithProgressWindow ("Transcribing \"" + c.getName() + "\"...", true, true), clip (&c) {}

        void run() override
        {
            if (! isModelInstalled())
            {
                setStatusMessage ("Downloading the speech model (148 MB, once)...");
                error = downloadModel ([this] (double p) { setProgress (p); return ! threadShouldExit(); });

                if (error.isNotEmpty())
                    return;
            }

            setStatusMessage ("Listening...");
            setProgress (0.0);

            if (auto* ac = dynamic_cast<te::AudioClipBase*> (clip.get()))
                error = transcribeClip (*ac, words, [this] (float p) { setProgress (p); return ! threadShouldExit(); });
        }

        void threadComplete (bool) override
        {
            if (error.isNotEmpty())
            {
                if (error != "Cancelled.")
                    juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Transcribe", error);
            }
            else if (auto* ac = dynamic_cast<te::AudioClipBase*> (clip.get()))
            {
                if (words.empty())
                    juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Transcribe", "No words heard in \"" + ac->getName() + "\".");
                else
                {
                    setTranscript (*ac, words);
                    showTranscript (*ac);
                }
            }

            delete this;
        }

        te::Clip::Ptr clip;
        std::vector<Word> words;
        juce::String error;
    };
}

void showTranscript (te::AudioClipBase& clip)
{
    window = std::make_unique<TranscriptWindow> (clip);
}

void transcribeAndShow (te::AudioClipBase& clip)
{
    auto start = [cp = te::Clip::Ptr (&clip)]
    {
        if (auto* ac = dynamic_cast<te::AudioClipBase*> (cp.get()))
            (new TranscribeJob (*ac))->launchThread();
    };

    if (isModelInstalled())
        return start();

    juce::AlertWindow::showAsync (juce::MessageBoxOptions().withIconType (juce::MessageBoxIconType::QuestionIcon).withTitle ("Transcribe")
                                      .withMessage ("Transcribing uses Whisper (OpenAI's speech recognition, run on this computer): a 148 MB model, "
                                                    "downloaded once into " + modelsFolder().getFullPathName() + ".")
                                      .withButton ("Download and Transcribe").withButton ("Cancel"),
                                  [start] (int r) { if (r == 1) start(); });
}

juce::String test (te::Edit& edit, const juce::File& speechFile)
{
    juce::String report;

    if (! isModelInstalled())
        report << "download: " << (downloadModel ({}).isEmpty() ? juce::String ("ok") : juce::String ("failed")) << juce::newLine;

    if (! speechFile.existsAsFile())
        return report + "no speech file (TONEMATIC_SPEECH_FILE)\n";

    auto track = edit.insertNewAudioTrack (te::TrackInsertPoint (nullptr, te::getAllTracks (edit).getLast()), nullptr);
    track->setName ("Speech");
    std::unique_ptr<juce::AudioFormatReader> reader (edit.engine.getAudioFileFormatManager().readFormatManager.createReaderFor (speechFile));

    if (reader == nullptr)
        return report + "can't read the speech file\n";

    const double length = (double) reader->lengthInSamples / reader->sampleRate;
    const auto at = te::TimePosition::fromSeconds (100.0);
    auto clip = track->insertWaveClip ("Speech", speechFile, { { at, at + te::TimeDuration::fromSeconds (length) }, {} }, false);

    std::vector<Word> words;
    const auto t0 = juce::Time::getMillisecondCounterHiRes();
    const auto error = transcribeClip (*clip, words);

    if (error.isNotEmpty())
        return report + error + "\n";

    report << "transcribed " << juce::String (length, 1) << " s in " << juce::String ((juce::Time::getMillisecondCounterHiRes() - t0) / 1000.0, 1)
           << " s: " << (int) words.size() << " words" << juce::newLine;

    for (auto& p : phrasesOf (words))
        report << "  " << juce::String (p.start, 2) << "-" << juce::String (p.end, 2) << "  " << p.text << juce::newLine;

    setTranscript (*clip, words);
    report << "kept on the clip: " << (int) getTranscript (*clip).size() << " words, first at " << juce::String (getTranscript (*clip).front().start, 2) << " s" << juce::newLine;
    report << "markers: " << addMarkers (edit, words) << juce::newLine;

    const int clips = splitAtWords (*clip, words);
    juce::StringArray names;

    for (auto* c : track->getClips())
        names.add (c->getName() + "@" + juce::String (c->getPosition().getStart().inSeconds(), 2));

    report << "split: " << clips << " clips: " << names.joinIntoString (" ") << juce::newLine;
    edit.getUndoManager().undo();
    report << "undone: " << track->getClips().size() << " clip(s)" << juce::newLine;
    return report;
}
}
