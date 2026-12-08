#include "VideoExport.h"
#include "VideoDecoder.h"
#include "VideoWindow.h"
#include "ExportDialog.h"

#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
 #include <mfapi.h>
 #include <mfidl.h>
 #include <mfreadwrite.h>
 #include <codecapi.h>
 #pragma comment (lib, "mfplat.lib")
 #pragma comment (lib, "mfreadwrite.lib")
 #pragma comment (lib, "mfuuid.lib")
 #pragma comment (lib, "ole32.lib")
#endif

namespace VideoExport
{
namespace
{
    // The picture fitted into the frame, on black. (A software image -- its
    // pixels are read for every frame -- and drawn before it's returned: JUCE's
    // Direct2D images only take a drawing when its Graphics is gone.)
    juce::Image fitted (const juce::Image& source, int width, int height)
    {
        juce::Image frame (juce::SoftwareImageType().create (juce::Image::ARGB, width, height, true));

        {
            juce::Graphics g (frame);
            g.fillAll (juce::Colours::black);

            if (source.isValid())
                g.drawImageWithin (source, 0, 0, width, height, juce::RectanglePlacement::centred);
        }

        return frame;
    }

    // The mix as 16-bit stereo at 44.1 or 48 kHz (what the AAC encoder takes).
    bool readMix (const juce::File& wav, std::vector<juce::int16>& interleaved, int& rate, juce::String& error)
    {
        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (wav));

        if (reader == nullptr)
        {
            error = "the mix couldn't be read back";
            return false;
        }

        juce::AudioBuffer<float> audio ((int) reader->numChannels, (int) reader->lengthInSamples);
        reader->read (&audio, 0, audio.getNumSamples(), 0, true, true);
        const double sourceRate = reader->sampleRate;
        rate = juce::approximatelyEqual (sourceRate, 44100.0) ? 44100 : 48000;

        // (Any other rate resampled.)
        const double ratio = sourceRate / rate;
        const int frames = (int) std::floor (audio.getNumSamples() / ratio);
        interleaved.assign ((size_t) frames * 2, 0);

        for (int ch = 0; ch < 2; ++ch)
        {
            const float* src = audio.getReadPointer (juce::jmin (ch, audio.getNumChannels() - 1));
            std::vector<float> out ((size_t) frames);

            if (juce::approximatelyEqual (ratio, 1.0))
                std::copy (src, src + frames, out.begin());
            else
                juce::LagrangeInterpolator().process (ratio, src, out.data(), frames);

            for (int i = 0; i < frames; ++i)
                interleaved[(size_t) i * 2 + (size_t) ch] = (juce::int16) juce::jlimit (-32768, 32767, juce::roundToInt (out[(size_t) i] * 32767.0f));
        }

        return true;
    }

   #if JUCE_WINDOWS
    template <typename T> void release (T*& p)   { if (p != nullptr) { p->Release(); p = nullptr; } }

    struct ComScope
    {
        ComScope()  { ok = SUCCEEDED (CoInitializeEx (nullptr, COINIT_MULTITHREADED)); }
        ~ComScope() { if (ok) CoUninitialize(); }
        bool ok = false;
    };
   #endif
}

juce::String encode (const juce::File& mixWav, const juce::File& video, double videoStart, const juce::File& picture,
                     const juce::File& output, std::function<bool (float)> progress)
{
   #if JUCE_WINDOWS
    ComScope com;
    static const bool started = SUCCEEDED (MFStartup (MF_VERSION, MFSTARTUP_FULL));

    if (! started)
        return "Media Foundation isn't available on this Windows.";

    juce::String error;
    std::vector<juce::int16> pcm;
    int rate = 48000;

    if (! readMix (mixWav, pcm, rate, error))
        return error;

    const auto audioFrames = (juce::int64) pcm.size() / 2;
    const double seconds = (double) audioFrames / rate;

    // Where the frames come from, and their size and rate.
    VideoDecoder decoder;
    juce::Image still, frame;
    int width = 1920, height = 1080;
    double fps = 30.0;

    if (video.existsAsFile())
    {
        if (! decoder.open (video, error))
            return "The video couldn't be opened: " + error;

        width = decoder.getWidth();
        height = decoder.getHeight();
        fps = juce::jlimit (1.0, 120.0, decoder.getFrameRate());
    }
    else
    {
        auto image = juce::ImageFileFormat::loadFrom (picture);

        if (! image.isValid())
            return "The picture couldn't be opened.";

        still = fitted (image, width, height);
    }

    width &= ~1;    // (H.264 wants even sizes)
    height &= ~1;
    const UINT32 fpsNum = (UINT32) juce::roundToInt (fps * 1000.0), fpsDen = 1000;
    const auto frameDuration = (LONGLONG) std::llround (1.0e7 / fps);
    const auto totalFrames = (juce::int64) std::ceil (seconds * fps);

    // The writer: H.264 + AAC into an MP4.
    output.deleteFile();
    IMFAttributes* attributes = nullptr;
    MFCreateAttributes (&attributes, 1);
    attributes->SetUINT32 (MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, juce::SystemStats::getEnvironmentVariable ("TONEMATIC_VIDEO_HW", "0") == "1" ? TRUE : FALSE);
    IMFSinkWriter* writer = nullptr;
    auto hr = MFCreateSinkWriterFromURL (output.getFullPathName().toWideCharPointer(), nullptr, attributes, &writer);
    release (attributes);

    if (FAILED (hr) || writer == nullptr)
        return "Couldn't write " + output.getFullPathName();

    DWORD videoStream = 0, audioStream = 0;

    auto setUp = [&]() -> juce::String
    {
        IMFMediaType* type = nullptr;

        MFCreateMediaType (&type);
        type->SetGUID (MF_MT_MAJOR_TYPE, MFMediaType_Video);
        type->SetGUID (MF_MT_SUBTYPE, MFVideoFormat_H264);
        type->SetUINT32 (MF_MT_AVG_BITRATE, (UINT32) juce::jlimit (2000000.0, 20000000.0, width * height * fps * 0.14));
        type->SetUINT32 (MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
        MFSetAttributeSize (type, MF_MT_FRAME_SIZE, (UINT32) width, (UINT32) height);
        MFSetAttributeRatio (type, MF_MT_FRAME_RATE, fpsNum, fpsDen);
        MFSetAttributeRatio (type, MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
        hr = writer->AddStream (type, &videoStream);
        release (type);
        if (FAILED (hr)) return "the H.264 encoder isn't available";

        // In: NV12, the encoder's own format (converted here from the images:
        // left to Media Foundation, RGB frames came out black).
        MFCreateMediaType (&type);
        type->SetGUID (MF_MT_MAJOR_TYPE, MFMediaType_Video);
        type->SetGUID (MF_MT_SUBTYPE, MFVideoFormat_NV12);
        type->SetUINT32 (MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
        type->SetUINT32 (MF_MT_DEFAULT_STRIDE, (UINT32) width);
        MFSetAttributeSize (type, MF_MT_FRAME_SIZE, (UINT32) width, (UINT32) height);
        MFSetAttributeRatio (type, MF_MT_FRAME_RATE, fpsNum, fpsDen);
        MFSetAttributeRatio (type, MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
        hr = writer->SetInputMediaType (videoStream, type, nullptr);
        release (type);
        if (FAILED (hr)) return "the video frames can't be encoded (" + juce::String::toHexString ((int) hr) + ")";

        MFCreateMediaType (&type);
        type->SetGUID (MF_MT_MAJOR_TYPE, MFMediaType_Audio);
        type->SetGUID (MF_MT_SUBTYPE, MFAudioFormat_AAC);
        type->SetUINT32 (MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
        type->SetUINT32 (MF_MT_AUDIO_SAMPLES_PER_SECOND, (UINT32) rate);
        type->SetUINT32 (MF_MT_AUDIO_NUM_CHANNELS, 2);
        type->SetUINT32 (MF_MT_AUDIO_AVG_BYTES_PER_SECOND, 24000);   // 192 kbit/s
        hr = writer->AddStream (type, &audioStream);
        release (type);
        if (FAILED (hr)) return "the AAC encoder isn't available";

        MFCreateMediaType (&type);
        type->SetGUID (MF_MT_MAJOR_TYPE, MFMediaType_Audio);
        type->SetGUID (MF_MT_SUBTYPE, MFAudioFormat_PCM);
        type->SetUINT32 (MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
        type->SetUINT32 (MF_MT_AUDIO_SAMPLES_PER_SECOND, (UINT32) rate);
        type->SetUINT32 (MF_MT_AUDIO_NUM_CHANNELS, 2);
        type->SetUINT32 (MF_MT_AUDIO_BLOCK_ALIGNMENT, 4);
        type->SetUINT32 (MF_MT_AUDIO_AVG_BYTES_PER_SECOND, (UINT32) rate * 4);
        hr = writer->SetInputMediaType (audioStream, type, nullptr);
        release (type);
        if (FAILED (hr)) return "the mix can't be encoded (" + juce::String::toHexString ((int) hr) + ")";

        return SUCCEEDED (writer->BeginWriting()) ? juce::String() : juce::String ("the encoder didn't start");
    };

    if (auto problem = setUp(); problem.isNotEmpty())
    {
        release (writer);
        output.deleteFile();
        return "Couldn't make the video: " + problem + ".";
    }

    auto writeBytes = [&] (DWORD stream, const void* data, DWORD size, LONGLONG time, LONGLONG duration) -> bool
    {
        IMFMediaBuffer* buffer = nullptr;
        IMFSample* sample = nullptr;
        BYTE* dest = nullptr;

        if (FAILED (MFCreateMemoryBuffer (size, &buffer)) || FAILED (buffer->Lock (&dest, nullptr, nullptr)))
        {
            release (buffer);
            return false;
        }

        std::memcpy (dest, data, size);
        buffer->Unlock();
        buffer->SetCurrentLength (size);
        MFCreateSample (&sample);
        sample->AddBuffer (buffer);
        sample->SetSampleTime (time);
        sample->SetSampleDuration (duration);
        const bool ok = SUCCEEDED (writer->WriteSample (stream, sample));
        release (sample);
        release (buffer);
        return ok;
    };

    std::vector<juce::uint8> pixels ((size_t) width * (size_t) height * 3 / 2);   // NV12: Y, then interleaved U V at half size
    juce::ImagePixelData* lastConverted = nullptr;   // (the image now in `pixels`)
    juce::int64 audioWritten = 0;
    const juce::int64 audioChunk = 1024;
    bool ok = true;

    for (juce::int64 i = 0; i < totalFrames && ok; ++i)
    {
        const auto time = i * frameDuration;

        // The audio up to the end of this frame, first.
        const auto audioUntil = juce::jmin (audioFrames, (juce::int64) std::ceil ((double) (time + frameDuration) * rate / 1.0e7));

        while (audioWritten < audioUntil && ok)
        {
            const auto n = juce::jmin (audioChunk, audioFrames - audioWritten);
            ok = writeBytes (audioStream, pcm.data() + audioWritten * 2, (DWORD) (n * 4),
                             (LONGLONG) std::llround (audioWritten * 1.0e7 / rate), (LONGLONG) std::llround (n * 1.0e7 / rate));
            audioWritten += n;
        }

        // The frame.
        if (decoder.isOpen())
        {
            juce::Image next;

            if (decoder.readFrameAt (videoStart + (double) i / fps, next) && next.isValid())
                frame = next.getWidth() == width && next.getHeight() == height ? next : next.rescaled (width, height);
            else if (! frame.isValid())
                frame = fitted ({}, width, height);
        }
        else
        {
            frame = still;
        }

        // BT.601 (video range), chroma from each 2 x 2 block -- straight from the
        // pixel rows; a still picture only once.
        if (frame.getPixelData().get() != lastConverted)
        {
            if (frame.getPixelData() != nullptr && dynamic_cast<juce::SoftwareImageType*> (frame.getPixelData()->createType().get()) == nullptr)
                frame = juce::SoftwareImageType().convert (frame);   // (pixels read on the CPU)

            lastConverted = frame.getPixelData().get();
            const juce::Image::BitmapData bits (frame, juce::Image::BitmapData::readOnly);
            const int stride = bits.pixelStride;   // 4 (BGRA) or 3 (BGR)
            auto* lumaPlane = pixels.data();
            auto* chromaPlane = pixels.data() + (size_t) width * (size_t) height;

            for (int y = 0; y < height; y += 2)
            {
                const auto* row0 = bits.getLinePointer (juce::jmin (y, bits.height - 1));
                const auto* row1 = bits.getLinePointer (juce::jmin (y + 1, bits.height - 1));
                auto* luma0 = lumaPlane + (size_t) y * (size_t) width;
                auto* luma1 = luma0 + width;
                auto* uv = chromaPlane + (size_t) (y / 2) * (size_t) width;

                for (int x = 0; x < width; x += 2)
                {
                    int r = 0, g = 0, b = 0;

                    for (int k = 0; k < 4; ++k)
                    {
                        const int px = juce::jmin (x + (k & 1), bits.width - 1);
                        const auto* p = (k < 2 ? row0 : row1) + px * stride;
                        const int pb = p[0], pg = p[1], pr = p[2];
                        auto* luma = (k < 2 ? luma0 : luma1);
                        luma[x + (k & 1)] = (juce::uint8) (16 + ((66 * pr + 129 * pg + 25 * pb + 128) >> 8));
                        r += pr; g += pg; b += pb;
                    }

                    r >>= 2; g >>= 2; b >>= 2;
                    uv[x]     = (juce::uint8) juce::jlimit (16, 240, 128 + ((-38 * r - 74 * g + 112 * b + 128) >> 8));
                    uv[x + 1] = (juce::uint8) juce::jlimit (16, 240, 128 + ((112 * r - 94 * g - 18 * b + 128) >> 8));
                }
            }
        }

        ok = ok && writeBytes (videoStream, pixels.data(), (DWORD) pixels.size(), time, frameDuration);

        if (progress && ! progress ((float) (i + 1) / (float) juce::jmax ((juce::int64) 1, totalFrames)))
        {
            release (writer);
            output.deleteFile();
            return "Cancelled.";
        }
    }

    while (audioWritten < audioFrames && ok)
    {
        const auto n = juce::jmin (audioChunk, audioFrames - audioWritten);
        ok = writeBytes (audioStream, pcm.data() + audioWritten * 2, (DWORD) (n * 4),
                         (LONGLONG) std::llround (audioWritten * 1.0e7 / rate), (LONGLONG) std::llround (n * 1.0e7 / rate));
        audioWritten += n;
    }

    ok = ok && SUCCEEDED (writer->Finalize());
    release (writer);

    if (! ok)
    {
        output.deleteFile();
        return "The encoder stopped part way.";
    }

    return {};
   #else
    juce::ignoreUnused (mixWav, video, videoStart, picture, output, progress);
    return "Video export needs Windows (Media Foundation).";
   #endif
}

juce::String exportSession (te::Edit& edit, const juce::File& output, const juce::File& picture, std::function<bool (float)> progress)
{
    // The stretch of the session: the video's, where it sits; else the whole song.
    const auto video = picture.existsAsFile() ? juce::File() : VideoWindow::getVideoFile (edit);
    double from = 0.0, to = edit.getLength().inSeconds(), videoStart = 0.0;

    if (video.existsAsFile())
    {
        VideoDecoder probe;
        juce::String error;

        if (! probe.open (video, error))
            return "The video couldn't be opened: " + error;

        const auto offset = VideoWindow::getOffset (edit);
        from = juce::jmax (0.0, offset);
        to = offset + probe.getDuration();
        videoStart = from - offset;
    }
    else if (! picture.existsAsFile())
    {
        return "Import a video first (File > Import Video), or pick a picture to put the song on.";
    }

    if (to - from < 0.1)
        return "There's nothing to export there.";

    // The mix, rendered first (every track, through the master).
    const auto wav = juce::File::createTempFile (".wav");
    juce::BigInteger all;
    all.setRange (0, te::getAllTracks (edit).size(), true);

    if (! Export::renderMix (edit, wav, { te::TimePosition::fromSeconds (from), te::TimePosition::fromSeconds (to) }, all))
        return "The mix couldn't be rendered.";

    auto result = encode (wav, video, videoStart, picture, output, std::move (progress));
    wav.deleteFile();
    return result;
}

namespace
{
    // The encode, with a progress bar (the mix is rendered before it opens).
    class EncodeTask : public juce::ThreadWithProgressWindow
    {
    public:
        EncodeTask (juce::File w, juce::File v, double start, juce::File pic, juce::File out)
            : ThreadWithProgressWindow ("Exporting the video...", true, true), wav (w), video (v), picture (pic), output (out), videoStart (start) {}

        void run() override
        {
            result = encode (wav, video, videoStart, picture, output, [this] (float p)
            {
                setProgress (p);
                return ! threadShouldExit();
            });
        }

        void threadComplete (bool cancelled) override
        {
            wav.deleteFile();

            if (cancelled || result == "Cancelled.")
                output.deleteFile();
            else if (result.isNotEmpty())
                juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Export Video", result);
            else
                output.revealToUser();

            delete this;
        }

    private:
        juce::File wav, video, picture, output;
        double videoStart;
        juce::String result;
    };

    void start (te::Edit& edit, const juce::File& picture)
    {
        auto chooser = std::make_shared<juce::FileChooser> ("Export the video", juce::File::getSpecialLocation (juce::File::userDocumentsDirectory)
                                                                                  .getChildFile (edit.getName() + ".mp4"), "*.mp4");
        te::Edit* e = &edit;

        chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting,
                              [chooser, e, picture] (const juce::FileChooser& fc)
        {
            auto out = fc.getResult().withFileExtension ("mp4");

            if (fc.getResult() == juce::File())
                return;

            // The range and the mix here, on the message thread; the encode on its own.
            const auto video = picture.existsAsFile() ? juce::File() : VideoWindow::getVideoFile (*e);
            double from = 0.0, to = e->getLength().inSeconds(), videoStart = 0.0;

            if (video.existsAsFile())
            {
                VideoDecoder probe;
                juce::String error;

                if (probe.open (video, error))
                {
                    const auto offset = VideoWindow::getOffset (*e);
                    from = juce::jmax (0.0, offset);
                    to = offset + probe.getDuration();
                    videoStart = from - offset;
                }
            }

            const auto wav = juce::File::createTempFile (".wav");
            juce::BigInteger all;
            all.setRange (0, te::getAllTracks (*e).size(), true);

            if (to - from < 0.1 || ! Export::renderMix (*e, wav, { te::TimePosition::fromSeconds (from), te::TimePosition::fromSeconds (to) }, all))
            {
                juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Export Video", "The mix couldn't be rendered.");
                return;
            }

            (new EncodeTask (wav, video, videoStart, picture, out))->launchThread();
        });
    }
}

void showDialog (te::Edit& edit)
{
    const bool hasVideo = VideoWindow::getVideoFile (edit).existsAsFile();
    te::Edit* e = &edit;

    auto pickPicture = [e]
    {
        auto chooser = std::make_shared<juce::FileChooser> ("A picture for the video (cover art)", juce::File(), "*.png;*.jpg;*.jpeg;*.gif");
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [chooser, e] (const juce::FileChooser& fc)
        {
            if (fc.getResult().existsAsFile())
                start (*e, fc.getResult());
        });
    };

    if (! hasVideo)
    {
        pickPicture();
        return;
    }

    juce::AlertWindow::showYesNoCancelBox (juce::MessageBoxIconType::QuestionIcon, "Export Video",
                                           "Put the mix on the session's video (" + VideoWindow::getVideoFile (edit).getFileName()
                                             + "), or make a video of the whole song on a picture?",
                                           "On the Video", "On a Picture...", "Cancel", nullptr,
                                           juce::ModalCallbackFunction::create ([e, pickPicture] (int result)
    {
        if (result == 1)       start (*e, {});
        else if (result == 2)  pickPicture();
    }));
}

//==============================================================================
juce::String test (te::Edit& edit, const juce::File& folder)
{
    juce::String r;
    folder.createDirectory();

    // A picture with a red top-left corner (so an upside-down video shows).
    const auto pictureFile = folder.getChildFile ("cover.png");
    {
        juce::Image cover (juce::Image::RGB, 1600, 900, true);

        {
            juce::Graphics g (cover);   // (drawn before it's written: see fitted)
            g.fillAll (juce::Colour (0xff1f3a5f));
            g.setColour (juce::Colours::red);
            g.fillRect (0, 0, 400, 225);
        }

        pictureFile.deleteFile();
        juce::FileOutputStream out (pictureFile);
        juce::PNGImageFormat().writeImageToStream (cover, out);
    }

    auto check = [&r] (const juce::File& mp4)
    {
        VideoDecoder d;
        juce::String error;

        if (! d.open (mp4, error))
        {
            r << "  can't open it again: " << error << juce::newLine;
            return;
        }

        juce::Image frame;
        d.readFrameAt (1.0, frame);

        if (frame.isValid())   // (to look at)
        {
            const auto png = mp4.withFileExtension (".frame.png");
            png.deleteFile();
            juce::FileOutputStream out (png);
            juce::PNGImageFormat().writeImageToStream (frame, out);
        }
        const auto corner = frame.isValid() ? frame.getPixelAt (frame.getWidth() / 20, frame.getHeight() / 20) : juce::Colour();
        const auto opposite = frame.isValid() ? frame.getPixelAt (frame.getWidth() * 19 / 20, frame.getHeight() * 19 / 20) : juce::Colour();
        r << "  " << (int) (mp4.getSize() / 1024) << " KB, " << d.getWidth() << " x " << d.getHeight() << " at " << juce::String (d.getFrameRate(), 2)
          << " fps, " << juce::String (d.getDuration(), 2) << " s; top-left " << corner.toDisplayString (false) << ", bottom-right "
          << opposite.toDisplayString (false) << juce::newLine;

        const auto wav = mp4.withFileExtension (".soundtrack.wav");

        if (VideoDecoder::extractAudio (mp4, wav, error))
        {
            juce::AudioFormatManager fm;
            fm.registerBasicFormats();

            if (std::unique_ptr<juce::AudioFormatReader> rd (fm.createReaderFor (wav)); rd != nullptr)
            {
                juce::AudioBuffer<float> b ((int) rd->numChannels, (int) rd->lengthInSamples);
                rd->read (&b, 0, b.getNumSamples(), 0, true, true);
                r << "  soundtrack: " << juce::String (b.getNumSamples() / rd->sampleRate, 2) << " s, "
                  << juce::String (juce::Decibels::gainToDecibels (b.getRMSLevel (0, 0, b.getNumSamples()), -150.0f), 1) << " dB RMS" << juce::newLine;
            }
        }
    };

    // (Any video decoded the same way, to compare: TONEMATIC_VIDEO_PROBE.)
    if (auto probe = juce::SystemStats::getEnvironmentVariable ("TONEMATIC_VIDEO_PROBE", {}); probe.isNotEmpty())
    {
        r << "probe " << juce::File (probe).getFileName() << ":" << juce::newLine;
        const auto copy = folder.getChildFile ("probe.mp4");
        juce::File (probe).copyFileTo (copy);
        check (copy);
        copy.deleteFile();
    }

    // The mix's own level, to compare.
    {
        const auto wav = folder.getChildFile ("mix.wav");
        juce::BigInteger all;
        all.setRange (0, te::getAllTracks (edit).size(), true);
        Export::renderMix (edit, wav, { te::TimePosition(), edit.getLength() }, all);
        juce::AudioFormatManager fm;
        fm.registerBasicFormats();

        if (std::unique_ptr<juce::AudioFormatReader> rd (fm.createReaderFor (wav)); rd != nullptr)
        {
            juce::AudioBuffer<float> b ((int) rd->numChannels, (int) rd->lengthInSamples);
            rd->read (&b, 0, b.getNumSamples(), 0, true, true);
            r << "the mix: " << juce::String (b.getNumSamples() / rd->sampleRate, 2) << " s, "
              << juce::String (juce::Decibels::gainToDecibels (b.getRMSLevel (0, 0, b.getNumSamples()), -150.0f), 1) << " dB RMS" << juce::newLine;
        }
    }

    const auto onPicture = folder.getChildFile ("on picture.mp4");
    const auto t0 = juce::Time::getMillisecondCounterHiRes();
    auto error = exportSession (edit, onPicture, pictureFile);
    r << "on a picture: " << (error.isEmpty() ? "written" : error) << " (" << juce::String ((juce::Time::getMillisecondCounterHiRes() - t0) / 1000.0, 1) << " s)" << juce::newLine;

    if (error.isEmpty())
        check (onPicture);

    // That video as the session's, 2 s into it: the second export on its frames.
    edit.state.setProperty (VideoWindow::fileProp, onPicture.getFullPathName(), nullptr);
    edit.state.setProperty (VideoWindow::offsetProp, 2.0, nullptr);
    const auto onVideo = folder.getChildFile ("on video.mp4");
    error = exportSession (edit, onVideo, {});
    r << "on the video (placed at 2 s): " << (error.isEmpty() ? "written" : error) << juce::newLine;

    if (error.isEmpty())
        check (onVideo);

    return r;
}
}
