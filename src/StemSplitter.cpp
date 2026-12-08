#include "StemSplitter.h"
#include "SessionFiles.h"
#include "EngineHelpers.h"

#include <onnxruntime_cxx_api.h>

namespace StemSplitter
{
namespace
{
    constexpr double modelRate = 44100.0;
    constexpr int segment = 343980;                 // 7.8 s, the model's fixed input
    constexpr int overlap = segment / 4;
    constexpr const char* modelUrl4 = "https://huggingface.co/adowu/htdemucs-onnx/resolve/main/htdemucs_fp16weights.onnx";
    constexpr const char* modelUrl6 = "https://huggingface.co/adowu/htdemucs-6s-onnx/resolve/main/htdemucs_6s_fp16weights.onnx";
    const char* urlFor (int stems)   { return stems == 6 ? modelUrl6 : modelUrl4; }
    double sizeFor (int stems)       { return stems == 6 ? 136428532.0 : 165612636.0; }

    // Audio from a reader, resampled to 44.1 kHz stereo.
    juce::AudioBuffer<float> readAs44k (juce::AudioFormatReader& reader, juce::int64 start, juce::int64 length)
    {
        juce::AudioBuffer<float> raw (2, (int) length);
        raw.clear();
        reader.read (&raw, 0, (int) length, start, true, reader.numChannels > 1);

        if (reader.numChannels == 1)
            raw.copyFrom (1, 0, raw, 0, 0, raw.getNumSamples());

        if (std::abs (reader.sampleRate - modelRate) < 1.0)
            return raw;

        const double ratio = reader.sampleRate / modelRate;
        juce::AudioBuffer<float> out (2, (int) std::ceil (length / ratio));
        out.clear();

        for (int ch = 0; ch < 2; ++ch)
        {
            juce::WindowedSincInterpolator interp;
            interp.process (ratio, raw.getReadPointer (ch), out.getWritePointer (ch), out.getNumSamples(), raw.getNumSamples(), 0);
        }

        return out;
    }

    bool writeWav (const juce::File& file, const juce::AudioBuffer<float>& audio, double rate)
    {
        file.deleteFile();
        std::unique_ptr<juce::OutputStream> stream (file.createOutputStream().release());

        if (stream == nullptr)
            return false;

        auto options = juce::AudioFormatWriterOptions().withSampleRate (rate).withNumChannels (audio.getNumChannels()).withBitsPerSample (24);

        if (auto writer = juce::WavAudioFormat().createWriterFor (stream, options))
            return writer->writeFromAudioSampleBuffer (audio, 0, audio.getNumSamples());

        return false;
    }
}

namespace
{
    juce::File modelsFolder()   { return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("ToneMatic").getChildFile ("Models"); }
    juce::File downloadedModel (int stems = 4) { return modelsFolder().getChildFile (stems == 6 ? "htdemucs_6s_fp16weights.onnx" : "htdemucs_fp16weights.onnx"); }
    juce::File choiceFile (int stems = 4)      { return modelsFolder().getChildFile (stems == 6 ? "model6.txt" : "model.txt"); }
}

juce::File getModelFile (int stems)
{
    if (const auto chosen = juce::File (choiceFile (stems).loadFileAsString().trim()); chosen.existsAsFile())
        return chosen;

    return downloadedModel (stems);
}

void useModel (const juce::File& f, int stems)
{
    modelsFolder().createDirectory();

    if (f == juce::File())
        choiceFile (stems).deleteFile();
    else
        choiceFile (stems).replaceWithText (f.getFullPathName());
}

juce::String checkModel (const juce::File& onnx, int* stems)
{
    if (! onnx.existsAsFile())
        return "not found";

    try
    {
        static Ort::Env env (ORT_LOGGING_LEVEL_ERROR, "ToneMatic check");
        Ort::SessionOptions options;
        Ort::Session session (env,
                              #if JUCE_WINDOWS
                               onnx.getFullPathName().toWideCharPointer(),
                              #else
                               onnx.getFullPathName().toRawUTF8(),
                              #endif
                               options);
        Ort::AllocatorWithDefaultOptions allocator;

        if (session.GetInputCount() != 1 || session.GetOutputCount() != 1)
            return juce::String ((int) session.GetInputCount()) + " inputs / " + juce::String ((int) session.GetOutputCount())
                   + " outputs (HT-Demucs for ToneMatic has one of each)";

        const juce::String in (session.GetInputNameAllocated (0, allocator).get()), out (session.GetOutputNameAllocated (0, allocator).get());
        auto inShape = session.GetInputTypeInfo (0).GetTensorTypeAndShapeInfo().GetShape();
        auto outShape = session.GetOutputTypeInfo (0).GetTensorTypeAndShapeInfo().GetShape();

        auto describe = [] (const std::vector<int64_t>& shape)
        {
            juce::StringArray dims;

            for (auto d : shape)
                dims.add (d < 0 ? juce::String ("?") : juce::String (d));

            return "[" + dims.joinIntoString (", ") + "]";
        };

        const bool inOk = in == "mix" && inShape.size() == 3 && (inShape[1] == 2) && (inShape[2] == segment || inShape[2] < 0);
        const bool outOk = out == "stems" && outShape.size() == 4 && (outShape[1] == 4 || outShape[1] == 6) && outShape[2] == 2;

        if (! inOk || ! outOk)
            return "takes \"" + in + "\" " + describe (inShape) + " and gives \"" + out + "\" " + describe (outShape)
                   + " -- a different model (ToneMatic runs HT-Demucs: \"mix\" [1, 2, 343980] -> \"stems\" [1, 4 or 6, 2, 343980])";

        if (stems != nullptr)
            *stems = (int) outShape[1];

        return {};
    }
    catch (const Ort::Exception& e)
    {
        return juce::String ("ONNX Runtime can't open it: ") + e.what();
    }
}

juce::Array<juce::File> findModelsOnComputer (juce::StringArray* lookedAt)
{
    // Where source-separation apps keep their models (RipX DAW, Ultimate
    // Vocal Remover, Demucs GUIs...), searched a few folders down.
    juce::Array<juce::File> roots;
    const auto programs = juce::File::getSpecialLocation (juce::File::globalApplicationsDirectory);
    const auto programsX86 = juce::File::getSpecialLocation (juce::File::globalApplicationsDirectoryX86);
    const auto local = juce::File::getSpecialLocation (juce::File::windowsLocalAppData);
    const auto roaming = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory);
    const auto programData = juce::File (juce::SystemStats::getEnvironmentVariable ("ProgramData", "C:\\ProgramData"));
    const auto documents = juce::File::getSpecialLocation (juce::File::userDocumentsDirectory);
    const juce::StringArray words { "RipX", "Hit'n'Mix", "HitnMix", "Hit n Mix", "Ultimate Vocal Remover", "UVR", "demucs", "Demucs", "Stem", "Spleeter" };

    for (auto& base : { programs, programsX86, local, local.getChildFile ("Programs"), roaming, programData, documents })
        for (auto& dir : base.findChildFiles (juce::File::findDirectories, false))
            for (auto& w : words)
                if (dir.getFileName().containsIgnoreCase (w))
                {
                    roots.addIfNotAlreadyThere (dir);
                    break;
                }

    juce::Array<juce::File> found;

    for (auto& root : roots)
        for (auto& f : root.findChildFiles (juce::File::findFiles, true, "*.onnx"))
        {
            if (f.getSize() < 20 * 1024 * 1024 || f == downloadedModel() || f == downloadedModel (6))   // (tiny ones aren't separation models)
                continue;

            const auto why = checkModel (f);

            if (lookedAt != nullptr)
                lookedAt->add (f.getFullPathName() + (why.isEmpty() ? ": usable" : ": " + why));

            if (why.isEmpty())
                found.add (f);
        }

    return found;
}

juce::String downloadModel (std::function<bool (double)> progress, int stems)
{
    const auto* modelUrl = urlFor (stems);
    auto dest = downloadedModel (stems);
    dest.getParentDirectory().createDirectory();
    auto part = dest.withFileExtension (".onnx.part");
    part.deleteFile();
    juce::String firstError;

    // 1. ToneMatic's own download (Windows' internet stack, as the browser uses).
    {
        auto stream = juce::URL (modelUrl).createInputStream (juce::URL::InputStreamOptions (juce::URL::ParameterHandling::inAddress)
                                                                  .withConnectionTimeoutMs (30000)
                                                                  .withNumRedirectsToFollow (10));

        if (stream == nullptr || juce::SystemStats::getEnvironmentVariable ("TONEMATIC_TEST_DOWNLOAD", {}) == "curl")   // (the test: the fallback alone)
        {
            firstError = "couldn't reach huggingface.co";
        }
        else
        {
            const auto total = stream->getTotalLength();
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

                if (progress && ! progress (total > 0 ? (double) done / (double) total : -1.0))
                {
                    out.flush();
                    part.deleteFile();
                    return "Cancelled.";
                }
            }

            out.flush();

            if (! out.openedOk())
                firstError = "couldn't write " + part.getFullPathName();
            else if (done < 100 * 1024 * 1024 || (total > 0 && done != total))
                firstError = "the download stopped at " + juce::String (done / (1024 * 1024)) + " MB of " + juce::String (total / (1024 * 1024)) + " MB";
        }
    }

    // 2. Windows' own curl (in every Windows 10 / 11): resumes, retries.
    if (firstError.isNotEmpty())
    {
        const auto curl = juce::File::getSpecialLocation (juce::File::windowsSystemDirectory).getChildFile ("curl.exe");

        if (! curl.existsAsFile())
            return "The download failed (" + firstError + "), and Windows' curl isn't there to try again.";

        if (progress && ! progress (-1.0))
            return "Cancelled.";

        // A first try that got only a page or two (a proxy's or the site's error
        // page) isn't the start of the model: curl starts over rather than resume on it.
        if (part.getSize() < 1024 * 1024)
            part.deleteFile();

        juce::ChildProcess child;

        // -sS: no progress meter (its output is only read at the end, and a full
        // pipe would stall curl mid-download), but errors still come back.
        if (! child.start (juce::StringArray { curl.getFullPathName(), "-sS", "-L", "--fail", "--retry", "3", "--retry-delay", "2", "-C", "-",
                                               "-o", part.getFullPathName(), modelUrl }, juce::ChildProcess::wantStdErr))
            return "The download failed (" + firstError + "), and curl couldn't start.";

        while (child.isRunning())
        {
            if (progress && ! progress (juce::jlimit (0.0, 0.99, (double) part.getSize() / sizeFor (stems))))
            {
                child.kill();
                part.deleteFile();
                return "Cancelled.";
            }

            juce::Thread::sleep (250);
        }

        const auto output = child.readAllProcessOutput().trim();

        if (child.getExitCode() != 0 || part.getSize() < 100 * 1024 * 1024)
        {
            part.deleteFile();
            return "The download failed twice -- first: " + firstError + "; then curl: "
                   + (output.isNotEmpty() ? output.getLastCharacters (300) : "exit code " + juce::String ((int) child.getExitCode()))
                   + ".\n\nIf a firewall or antivirus blocks huggingface.co, download\n" + juce::String (modelUrl)
                   + "\nin a browser and pick it with \"Use a Model I Have\".";
        }
    }

    dest.deleteFile();

    if (! part.moveFileTo (dest))
        return "Downloaded, but couldn't move it to " + dest.getFullPathName();

    int got = 0;

    if (auto why = checkModel (dest, &got); why.isNotEmpty() || got != stems)
    {
        dest.deleteFile();
        return "The download isn't the model it should be: " + (why.isNotEmpty() ? why : juce::String (got) + " stems");
    }

    useModel ({}, stems);   // (the downloaded one)
    return {};
}

bool isModelInstalled (int stems)   { return getModelFile (stems).getSize() > 100 * 1024 * 1024; }

juce::String separate (const juce::AudioBuffer<float>& mix, std::vector<juce::AudioBuffer<float>>& stems,
                       std::function<bool (float)> progress, int count)
{
    if (! isModelInstalled (count))
        return "The " + juce::String (count) + "-stem model isn't installed.";

    stems.resize ((size_t) count);

    try
    {
        static Ort::Env env (ORT_LOGGING_LEVEL_WARNING, "ToneMatic");
        Ort::SessionOptions options;
        options.SetIntraOpNumThreads (juce::jmax (1, juce::SystemStats::getNumCpus() - 1));
        options.SetGraphOptimizationLevel (GraphOptimizationLevel::ORT_ENABLE_ALL);
        Ort::Session session (env,
                             #if JUCE_WINDOWS
                              getModelFile (count).getFullPathName().toWideCharPointer(),   // (ORTCHAR_T: wchar_t on Windows)
                             #else
                              getModelFile (count).getFullPathName().toRawUTF8(),
                             #endif
                              options);
        auto memory = Ort::MemoryInfo::CreateCpu (OrtArenaAllocator, OrtMemTypeDefault);

        const int total = mix.getNumSamples();
        const int stride = segment - overlap;
        const int chunks = juce::jmax (1, (total + stride - 1) / stride);

        // The cross-fade each chunk is weighted by (as the model's reference code).
        std::vector<float> window ((size_t) segment, 1.0f);

        for (int i = 0; i < overlap; ++i)
        {
            window[(size_t) i] = (float) i / (float) (overlap - 1);
            window[(size_t) (segment - 1 - i)] = window[(size_t) i];
        }

        for (auto& s : stems)
        {
            s.setSize (2, total);
            s.clear();
        }

        std::vector<float> weight ((size_t) total, 0.0f);
        std::vector<float> input ((size_t) 2 * segment);
        const std::array<int64_t, 3> inShape { 1, 2, segment };
        const char* inNames[] = { "mix" };
        const char* outNames[] = { "stems" };

        for (int c = 0; c < chunks; ++c)
        {
            if (progress && ! progress ((float) c / (float) chunks))
                return "Cancelled.";

            const int start = c * stride;
            const int length = juce::jmin (segment, total - start);
            std::fill (input.begin(), input.end(), 0.0f);

            for (int ch = 0; ch < 2; ++ch)
                std::memcpy (input.data() + (size_t) ch * segment, mix.getReadPointer (ch, start), sizeof (float) * (size_t) length);

            auto tensor = Ort::Value::CreateTensor<float> (memory, input.data(), input.size(), inShape.data(), inShape.size());
            auto outputs = session.Run (Ort::RunOptions { nullptr }, inNames, &tensor, 1, outNames, 1);
            const float* out = outputs[0].GetTensorData<float>();   // (1, count, 2, segment)

            for (int s = 0; s < count; ++s)
                for (int ch = 0; ch < 2; ++ch)
                {
                    const float* src = out + ((size_t) s * 2 + (size_t) ch) * segment;
                    float* dst = stems[(size_t) s].getWritePointer (ch, start);

                    for (int i = 0; i < length; ++i)
                        dst[i] += src[i] * window[(size_t) i];
                }

            for (int i = 0; i < length; ++i)
                weight[(size_t) (start + i)] += window[(size_t) i];
        }

        for (auto& s : stems)
            for (int ch = 0; ch < 2; ++ch)
            {
                float* d = s.getWritePointer (ch);

                for (int i = 0; i < total; ++i)
                    d[i] /= juce::jmax (1.0e-8f, weight[(size_t) i]);
            }

        if (progress)
            progress (1.0f);

        return {};
    }
    catch (const Ort::Exception& e)
    {
        return "The stem model couldn't run: " + juce::String (e.what());
    }
    catch (const std::exception& e)
    {
        return juce::String ("Stem splitting failed: ") + e.what();
    }
}

//==============================================================================
namespace
{
    // The model, downloaded with a progress window.
    class ModelDownload : public juce::ThreadWithProgressWindow
    {
    public:
        explicit ModelDownload (int s)
            : ThreadWithProgressWindow (s == 6 ? "Downloading the six-stem model (136 MB)..." : "Downloading the stem model (166 MB)...", true, true), stems (s) {}

        int stems;

        std::function<void (const juce::String& error)> onDone;

        // (JUCE's async pattern: the job deletes itself when it's done.)
        void threadComplete (bool) override
        {
            if (onDone)
                onDone (error);

            delete this;
        }

        void run() override
        {
            error = downloadModel ([this] (double p)
            {
                setProgress (p);   // (-1: the spinning bar)
                return ! threadShouldExit();
            }, stems);
        }

        juce::String error;
    };

    // The separation, in the background with a progress window.
    class SplitJob : public juce::ThreadWithProgressWindow
    {
    public:
        SplitJob (te::AudioClipBase& c, int s) : ThreadWithProgressWindow ("Splitting \"" + c.getName() + "\" into stems...", true, true), clip (&c), stems (s)
        {
            source = c.getSourceFileReference().getFile();
            sessionFile = c.edit.editFileRetriever ? c.edit.editFileRetriever() : juce::File();
            offsetSeconds = c.getPosition().getOffset().inSeconds();
            lengthSeconds = c.getPosition().getLength().inSeconds();
            name = c.getName();
        }

        void run() override
        {
            juce::AudioFormatManager formats;
            formats.registerBasicFormats();
            std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (source));

            if (reader == nullptr)
            {
                error = "Couldn't read " + source.getFullPathName();
                return;
            }

            setStatusMessage ("Reading the audio...");
            const auto start = (juce::int64) (offsetSeconds * reader->sampleRate);
            const auto length = juce::jmin ((juce::int64) (lengthSeconds * reader->sampleRate), reader->lengthInSamples - start);
            auto mix = readAs44k (*reader, start, length);

            setStatusMessage (stems == 6 ? "Separating drums, bass, guitar, piano, other and vocals (this takes a while)..."
                                         : "Separating drums, bass, other and vocals (this takes a while)...");
            std::vector<juce::AudioBuffer<float>> audio;
            error = separate (mix, audio, [this] (float p) { setProgress (p); return ! threadShouldExit(); }, stems);

            if (error.isNotEmpty())
                return;

            setStatusMessage ("Writing the stems...");
            auto folder = (sessionFile != juce::File() ? sessionFile.getParentDirectory() : source.getParentDirectory())
                              .getChildFile ("Audio Files").getChildFile ("Stems");
            folder.createDirectory();

            for (int s = 0; s < stems; ++s)
            {
                auto f = folder.getNonexistentChildFile (juce::File::createLegalFileName (name + " - " + stemNames (stems)[s]), ".wav", false);

                if (! writeWav (f, audio[(size_t) s], modelRate))
                {
                    error = "Couldn't write " + f.getFullPathName();
                    return;
                }

                files.add (f);
            }
        }

        std::function<void (SplitJob&)> onDone;

        void threadComplete (bool) override
        {
            if (onDone)
                onDone (*this);

            delete this;
        }

        te::Clip::Ptr clip;
        int stems = 4;
        juce::File source, sessionFile;
        double offsetSeconds = 0, lengthSeconds = 0;
        juce::String name, error;
        juce::Array<juce::File> files;
    };

    void addStemTracks (te::AudioClipBase& clip, const juce::Array<juce::File>& files)
    {
        auto& edit = clip.edit;
        auto* sourceTrack = dynamic_cast<te::AudioTrack*> (clip.getTrack());

        if (sourceTrack == nullptr)
            return;

        edit.getUndoManager().beginNewTransaction ("Split into Stems");
        const auto start = clip.getPosition().getStart().inSeconds();
        te::Track* after = sourceTrack;

        for (int s = 0; s < files.size(); ++s)
        {
            auto track = edit.insertNewAudioTrack (te::TrackInsertPoint (after->getParentTrack(), after), nullptr);

            if (track == nullptr)
                continue;

            track->setName (clip.getName() + " " + stemNames (files.size() == 6 ? 6 : 4)[s]);
            SessionFiles::importAudio (*track, files[s], start);
            after = track.get();
        }

        clip.setMuted (true);
    }
}

juce::String splitClipNow (te::AudioClipBase& clip, int stems)
{
    SplitJob job (clip, stems);
    job.run();

    if (job.error.isNotEmpty())
        return job.error;

    addStemTracks (clip, job.files);
    return {};
}

void splitClip (te::AudioClipBase& clip, int stems)
{
    te::Clip::Ptr keep (&clip);

    auto run = [keep, stems]
    {
        auto* c = dynamic_cast<te::AudioClipBase*> (keep.get());

        if (c == nullptr)
            return;

        auto* job = new SplitJob (*c, stems);
        job->onDone = [keep] (SplitJob& j)
        {
            auto* ac = dynamic_cast<te::AudioClipBase*> (keep.get());

            if (j.error.isNotEmpty())
            {
                if (j.error != "Cancelled.")
                    juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Split into Stems", j.error);

                return;
            }

            if (ac != nullptr)
                addStemTracks (*ac, j.files);
        };
        job->launchThread();
    };

    if (isModelInstalled (stems))
        return run();

    // No model yet: one already on this computer (checked), or the download.
    juce::StringArray lookedAt;
    auto found = findModelsOnComputer (&lookedAt);
    found.removeIf ([stems] (const juce::File& f) { int n = 0; return checkModel (f, &n).isNotEmpty() || n != stems; });

    if (! found.isEmpty())
    {
        useModel (found[0], stems);
        run();
        return;
    }

    auto startDownload = [run, stems]
    {
        auto* download = new ModelDownload (stems);
        download->onDone = [run, stems] (const juce::String& error)
        {
            if (error.isNotEmpty() || ! isModelInstalled (stems))
                juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Split into Stems",
                                                        error.isNotEmpty() ? error : juce::String ("The download didn't finish."));
            else
                run();
        };
        download->launchThread();
    };

    juce::String text (stems == 6 ? "Six-stem splitting uses HT-Demucs 6s, a source-separation model that adds guitar and piano (136 MB, once; kept in "
                                      + modelsFolder().getFullPathName() + "). Its piano stem is the least clean of the six."
                                  : "Stem splitting uses HT-Demucs, a source-separation model (166 MB, once; kept in "
                                      + modelsFolder().getFullPathName() + ").");

    if (! lookedAt.isEmpty())
        text << "\n\nModels found on this computer, but in a form ToneMatic can't run:\n" << lookedAt.joinIntoString ("\n")
             << "\n(Apps like RipX keep their separation models in their own formats.)";

    auto* w = new juce::AlertWindow ("Split into Stems", text, juce::MessageBoxIconType::QuestionIcon);
    w->addButton ("Download It", 1, juce::KeyPress (juce::KeyPress::returnKey));
    w->addButton ("Use a Model I Have...", 2);
    w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
    w->enterModalState (true, juce::ModalCallbackFunction::create ([run, startDownload, stems] (int result)
    {
        if (result == 1)
        {
            startDownload();
            return;
        }

        if (result != 2)
            return;

        auto chooser = std::make_shared<juce::FileChooser> ("An HT-Demucs model (.onnx)", juce::File::getSpecialLocation (juce::File::userHomeDirectory), "*.onnx");
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [chooser, run, stems] (const juce::FileChooser& fc)
        {
            const auto f = fc.getResult();

            if (! f.existsAsFile())
                return;

            int n = 0;

            if (auto why = checkModel (f, &n); why.isNotEmpty() || n != stems)
            {
                juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Split into Stems",
                                                        f.getFileName() + " can't be used: "
                                                            + (why.isNotEmpty() ? why : "it gives " + juce::String (n) + " stems, not " + juce::String (stems)));
                return;
            }

            useModel (f, stems);
            run();
        });
    }), true);
}

//==============================================================================
juce::String testModels()
{
    juce::String r;
    r << "model in use: " << getModelFile().getFullPathName() << ", check: " << (checkModel (getModelFile()).isEmpty() ? "usable" : checkModel (getModelFile())) << juce::newLine;

    // Not a model at all, and a model of another shape: why each can't be used.
    auto junk = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("tonematic-not-a-model.onnx");
    junk.replaceWithText ("not an onnx file");
    r << "a text file: " << checkModel (junk).upToFirstOccurrenceOf ("\n", false, false).substring (0, 120) << juce::newLine;
    junk.deleteFile();

    juce::StringArray lookedAt;
    const auto found = findModelsOnComputer (&lookedAt);
    r << "on this computer: " << found.size() << " usable, " << lookedAt.size() << " looked at" << juce::newLine;

    for (auto& l : lookedAt)
        r << "  " << l << juce::newLine;

    // The download itself, into a scratch copy (the real one isn't touched).
    if (juce::SystemStats::getEnvironmentVariable ("TONEMATIC_TEST_DOWNLOAD", {}).isNotEmpty())
    {
        const auto keep = downloadedModel().withFileExtension (".onnx.keep");
        downloadedModel().moveFileTo (keep);
        const auto t0 = juce::Time::getMillisecondCounter();
        const auto error = downloadModel ({});
        r << "download: " << (error.isEmpty() ? "ok, " + juce::String (downloadedModel().getSize() / (1024 * 1024)) + " MB in "
                                                + juce::String ((juce::Time::getMillisecondCounter() - t0) / 1000) + " s, check "
                                                + (checkModel (downloadedModel()).isEmpty() ? juce::String ("usable") : checkModel (downloadedModel()))
                                              : error) << juce::newLine;
        downloadedModel().deleteFile();
        keep.moveFileTo (downloadedModel());
    }

    return r;
}

juce::String test (te::Engine&, const juce::File& audioFile, const juce::File& outFolder, int count)
{
    juce::String report;
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (audioFile));

    if (reader == nullptr)
        return "Couldn't read " + audioFile.getFullPathName();

    auto mix = readAs44k (*reader, 0, reader->lengthInSamples);
    report << audioFile.getFileName() << ": " << juce::String (mix.getNumSamples() / modelRate, 2) << " s at 44.1 kHz" << juce::newLine;

    std::vector<juce::AudioBuffer<float>> stems;
    const auto t0 = juce::Time::getMillisecondCounterHiRes();
    auto error = separate (mix, stems, {}, count);

    if (error.isNotEmpty())
        return report + error;

    report << "separated in " << juce::String ((juce::Time::getMillisecondCounterHiRes() - t0) / 1000.0, 1) << " s" << juce::newLine;

    auto rmsDb = [] (const juce::AudioBuffer<float>& b)
    {
        double sum = 0.0;

        for (int ch = 0; ch < b.getNumChannels(); ++ch)
            for (int i = 0; i < b.getNumSamples(); ++i)
                sum += (double) b.getSample (ch, i) * b.getSample (ch, i);

        return juce::Decibels::gainToDecibels ((float) std::sqrt (sum / juce::jmax (1, b.getNumChannels() * b.getNumSamples())), -120.0f);
    };

    report << "mix    " << juce::String (rmsDb (mix), 1) << " dB" << juce::newLine;
    juce::AudioBuffer<float> sum (2, mix.getNumSamples());
    sum.clear();
    outFolder.createDirectory();

    for (int s = 0; s < count; ++s)
    {
        report << stemNames (count)[s].paddedRight (' ', 7) << juce::String (rmsDb (stems[(size_t) s]), 1) << " dB" << juce::newLine;

        for (int ch = 0; ch < 2; ++ch)
            sum.addFrom (ch, 0, stems[(size_t) s], ch, 0, sum.getNumSamples());

        writeWav (outFolder.getChildFile (stemNames (count)[s] + ".wav"), stems[(size_t) s], modelRate);
    }

    // The stems should add back up to the mix.
    juce::AudioBuffer<float> diff (sum);

    for (int ch = 0; ch < 2; ++ch)
        diff.addFrom (ch, 0, mix, ch, 0, mix.getNumSamples(), -1.0f);

    report << "stems summed vs the mix: difference " << juce::String (rmsDb (diff), 1) << " dB" << juce::newLine;
    return report;
}
}
