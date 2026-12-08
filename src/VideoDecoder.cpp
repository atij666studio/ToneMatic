#include "VideoDecoder.h"

#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
 #include <mfapi.h>
 #include <mfidl.h>
 #include <mfreadwrite.h>
 #include <mferror.h>
 #include <propvarutil.h>
 #pragma comment (lib, "mfplat.lib")
 #pragma comment (lib, "mfreadwrite.lib")
 #pragma comment (lib, "mfuuid.lib")
 #pragma comment (lib, "propsys.lib")
#endif

#if JUCE_WINDOWS
namespace
{
    template <typename T>
    void release (T*& p)
    {
        if (p != nullptr)
        {
            p->Release();
            p = nullptr;
        }
    }

    // Media Foundation itself, started once for the app.
    bool startMediaFoundation()
    {
        static const bool ok = SUCCEEDED (MFStartup (MF_VERSION, MFSTARTUP_FULL));
        return ok;
    }

    IMFSourceReader* openReader (const juce::File& file, bool videoProcessing, juce::String& error)
    {
        if (! startMediaFoundation())
        {
            error = "Media Foundation isn't available on this Windows.";
            return nullptr;
        }

        IMFAttributes* attributes = nullptr;
        MFCreateAttributes (&attributes, 2);

        if (attributes != nullptr && videoProcessing)
            attributes->SetUINT32 (MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE);

        IMFSourceReader* reader = nullptr;
        const auto hr = MFCreateSourceReaderFromURL (file.getFullPathName().toWideCharPointer(), attributes, &reader);
        release (attributes);

        if (FAILED (hr) || reader == nullptr)
        {
            error = "Windows can't read this file (" + juce::String::toHexString ((int) hr) + ").";
            return nullptr;
        }

        return reader;
    }
}
#endif

VideoDecoder::VideoDecoder()
{
   #if JUCE_WINDOWS
    comInitialised = SUCCEEDED (CoInitializeEx (nullptr, COINIT_MULTITHREADED));
   #endif
}

VideoDecoder::~VideoDecoder()
{
    close();

   #if JUCE_WINDOWS
    if (comInitialised)
        CoUninitialize();
   #endif
}

void VideoDecoder::close()
{
   #if JUCE_WINDOWS
    auto* r = static_cast<IMFSourceReader*> (reader);
    release (r);
   #endif
    reader = nullptr;
    lastFrameTime = -1.0;
}

bool VideoDecoder::open (const juce::File& file, juce::String& error)
{
    close();

   #if JUCE_WINDOWS
    auto* r = openReader (file, true, error);

    if (r == nullptr)
        return false;

    // Only the first video stream, decoded to 32-bit RGB.
    r->SetStreamSelection ((DWORD) MF_SOURCE_READER_ALL_STREAMS, FALSE);
    r->SetStreamSelection ((DWORD) MF_SOURCE_READER_FIRST_VIDEO_STREAM, TRUE);

    IMFMediaType* type = nullptr;
    MFCreateMediaType (&type);
    type->SetGUID (MF_MT_MAJOR_TYPE, MFMediaType_Video);
    type->SetGUID (MF_MT_SUBTYPE, MFVideoFormat_RGB32);
    auto hr = r->SetCurrentMediaType ((DWORD) MF_SOURCE_READER_FIRST_VIDEO_STREAM, nullptr, type);
    release (type);

    if (FAILED (hr))
    {
        error = "This video's picture can't be decoded (no codec for it).";
        release (r);
        return false;
    }

    IMFMediaType* current = nullptr;
    r->GetCurrentMediaType ((DWORD) MF_SOURCE_READER_FIRST_VIDEO_STREAM, &current);

    UINT32 w = 0, h = 0, num = 0, den = 0;
    MFGetAttributeSize (current, MF_MT_FRAME_SIZE, &w, &h);
    MFGetAttributeRatio (current, MF_MT_FRAME_RATE, &num, &den);
    UINT32 s = 0;

    if (FAILED (current->GetUINT32 (MF_MT_DEFAULT_STRIDE, &s)))
        s = w * 4;

    release (current);
    width = (int) w;
    height = (int) h;
    stride = (int) (INT32) s;
    frameRate = den > 0 && num > 0 ? (double) num / den : 30.0;

    PROPVARIANT var;
    PropVariantInit (&var);
    duration = 0.0;

    if (SUCCEEDED (r->GetPresentationAttribute ((DWORD) MF_SOURCE_READER_MEDIASOURCE, MF_PD_DURATION, &var)))
    {
        ULONGLONG hundredNs = 0;
        PropVariantToUInt64 (var, &hundredNs);
        duration = hundredNs / 1.0e7;
    }

    PropVariantClear (&var);
    reader = r;
    lastFrame = juce::Image (juce::Image::RGB, juce::jmax (1, width), juce::jmax (1, height), true);
    return width > 0 && height > 0;
   #else
    juce::ignoreUnused (file);
    error = "Video needs Windows for now.";
    return false;
   #endif
}

bool VideoDecoder::readFrameAt (double seconds, juce::Image& frame)
{
   #if JUCE_WINDOWS
    auto* r = static_cast<IMFSourceReader*> (reader);

    if (r == nullptr)
        return false;

    const double frameLength = 1.0 / frameRate;

    // Already showing that frame.
    if (lastFrameTime >= 0.0 && seconds >= lastFrameTime && seconds < lastFrameTime + frameLength)
    {
        frame = lastFrame;
        return true;
    }

    // Behind, or far ahead: seek (to the keyframe before; then decode forward).
    if (lastFrameTime < 0.0 || seconds < lastFrameTime || seconds > lastFrameTime + 2.0)
    {
        PROPVARIANT var;
        InitPropVariantFromInt64 ((LONGLONG) (juce::jmax (0.0, seconds) * 1.0e7), &var);
        r->SetCurrentPosition (GUID_NULL, var);
        PropVariantClear (&var);
        lastFrameTime = -1.0;
    }

    for (int guard = 0; guard < 2000; ++guard)
    {
        DWORD flags = 0;
        LONGLONG stamp = 0;
        IMFSample* sample = nullptr;

        if (FAILED (r->ReadSample ((DWORD) MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, nullptr, &flags, &stamp, &sample)))
            return false;

        if ((flags & MF_SOURCE_READERF_ENDOFSTREAM) != 0)
        {
            release (sample);
            frame = lastFrame;
            return lastFrameTime >= 0.0;
        }

        if (sample == nullptr)
            continue;

        const double t = stamp / 1.0e7;

        // Only copy the frame that's due (skip the ones decoded on the way there).
        if (t + frameLength > seconds)
        {
            IMFMediaBuffer* buffer = nullptr;

            if (SUCCEEDED (sample->ConvertToContiguousBuffer (&buffer)))
            {
                BYTE* data = nullptr;
                DWORD length = 0;

                if (SUCCEEDED (buffer->Lock (&data, nullptr, &length)))
                {
                    juce::Image::BitmapData out (lastFrame, juce::Image::BitmapData::writeOnly);
                    const int rowBytes = std::abs (stride);
                    const bool bottomUp = stride < 0;

                    for (int y = 0; y < height; ++y)
                    {
                        const BYTE* src = data + (size_t) (bottomUp ? height - 1 - y : y) * (size_t) rowBytes;

                        if ((size_t) (src - data) + (size_t) width * 4 > (size_t) length)
                            break;

                        auto* dst = out.getLinePointer (y);

                        for (int x = 0; x < width; ++x)
                        {
                            // RGB32 is B, G, R, X.
                            reinterpret_cast<juce::PixelRGB*> (dst + x * out.pixelStride)->setARGB (255, src[x * 4 + 2], src[x * 4 + 1], src[x * 4]);
                        }
                    }

                    buffer->Unlock();
                }

                release (buffer);
            }

            release (sample);
            lastFrameTime = t;
            frame = lastFrame;
            return true;
        }

        release (sample);
    }

    return false;
   #else
    juce::ignoreUnused (seconds, frame);
    return false;
   #endif
}

bool VideoDecoder::extractAudio (const juce::File& video, const juce::File& wav, juce::String& error, std::function<bool (float)> progress)
{
   #if JUCE_WINDOWS
    const bool com = SUCCEEDED (CoInitializeEx (nullptr, COINIT_MULTITHREADED));
    bool ok = false;
    auto* r = openReader (video, false, error);

    if (r != nullptr)
    {
        r->SetStreamSelection ((DWORD) MF_SOURCE_READER_ALL_STREAMS, FALSE);
        r->SetStreamSelection ((DWORD) MF_SOURCE_READER_FIRST_AUDIO_STREAM, TRUE);

        // Decoded to 32-bit float PCM at the file's own rate and channels.
        IMFMediaType* type = nullptr;
        MFCreateMediaType (&type);
        type->SetGUID (MF_MT_MAJOR_TYPE, MFMediaType_Audio);
        type->SetGUID (MF_MT_SUBTYPE, MFAudioFormat_Float);
        const auto hr = r->SetCurrentMediaType ((DWORD) MF_SOURCE_READER_FIRST_AUDIO_STREAM, nullptr, type);
        release (type);

        IMFMediaType* current = nullptr;

        if (FAILED (hr) || FAILED (r->GetCurrentMediaType ((DWORD) MF_SOURCE_READER_FIRST_AUDIO_STREAM, &current)))
        {
            error = "This video has no sound Windows can decode.";
        }
        else
        {
            UINT32 channels = 2, rate = 48000;
            current->GetUINT32 (MF_MT_AUDIO_NUM_CHANNELS, &channels);
            current->GetUINT32 (MF_MT_AUDIO_SAMPLES_PER_SECOND, &rate);
            release (current);

            PROPVARIANT var;
            PropVariantInit (&var);
            double length = 0.0;

            if (SUCCEEDED (r->GetPresentationAttribute ((DWORD) MF_SOURCE_READER_MEDIASOURCE, MF_PD_DURATION, &var)))
            {
                ULONGLONG hundredNs = 0;
                PropVariantToUInt64 (var, &hundredNs);
                length = hundredNs / 1.0e7;
            }

            PropVariantClear (&var);

            wav.deleteFile();
            std::unique_ptr<juce::AudioFormatWriter> writer;

            if (std::unique_ptr<juce::OutputStream> stream { wav.createOutputStream() })
                writer = juce::WavAudioFormat().createWriterFor (stream, juce::AudioFormatWriterOptions().withSampleRate (rate)
                                                                     .withNumChannels ((int) juce::jlimit (1u, 2u, channels)).withBitsPerSample (24));

            if (writer == nullptr)
            {
                error = "Couldn't write " + wav.getFullPathName();
            }
            else
            {
                const int outChannels = (int) juce::jlimit (1u, 2u, channels);
                juce::AudioBuffer<float> block (outChannels, 8192);
                double written = 0.0;
                ok = true;

                for (;;)
                {
                    DWORD flags = 0;
                    IMFSample* sample = nullptr;

                    if (FAILED (r->ReadSample ((DWORD) MF_SOURCE_READER_FIRST_AUDIO_STREAM, 0, nullptr, &flags, nullptr, &sample)))
                    {
                        error = "Decoding the sound failed part way.";
                        ok = false;
                        break;
                    }

                    if ((flags & MF_SOURCE_READERF_ENDOFSTREAM) != 0)
                    {
                        release (sample);
                        break;
                    }

                    if (sample == nullptr)
                        continue;

                    IMFMediaBuffer* buffer = nullptr;

                    if (SUCCEEDED (sample->ConvertToContiguousBuffer (&buffer)))
                    {
                        BYTE* data = nullptr;
                        DWORD bytes = 0;

                        if (SUCCEEDED (buffer->Lock (&data, nullptr, &bytes)))
                        {
                            auto* f = reinterpret_cast<const float*> (data);
                            const int frames = (int) (bytes / (sizeof (float) * channels));
                            block.setSize (outChannels, frames, false, false, true);

                            for (int i = 0; i < frames; ++i)
                                for (int ch = 0; ch < outChannels; ++ch)
                                    block.setSample (ch, i, f[i * (int) channels + ch]);

                            writer->writeFromAudioSampleBuffer (block, 0, frames);
                            written += frames / (double) rate;
                            buffer->Unlock();
                        }

                        release (buffer);
                    }

                    release (sample);

                    if (progress && length > 0.0 && ! progress ((float) (written / length)))
                    {
                        error = "Cancelled.";
                        ok = false;
                        break;
                    }
                }
            }
        }

        release (r);
    }

    if (com)
        CoUninitialize();

    return ok;
   #else
    juce::ignoreUnused (video, wav, progress);
    error = "Video needs Windows for now.";
    return false;
   #endif
}
