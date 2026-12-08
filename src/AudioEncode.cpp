#include "AudioEncode.h"

#if JUCE_WINDOWS
 #include <windows.h>
 #include <mfapi.h>
 #include <mfidl.h>
 #include <mfreadwrite.h>
 #pragma comment (lib, "mfplat.lib")
 #pragma comment (lib, "mfreadwrite.lib")
 #pragma comment (lib, "mfuuid.lib")
 #pragma comment (lib, "ole32.lib")
#endif

namespace AudioEncode
{
juce::String getExtension (Kind k)   { return k == Kind::mp3 ? ".mp3" : ".m4a"; }

namespace
{
    // The WAV as 16-bit stereo interleaved at 44.1 or 48 kHz (dithered).
    bool readPcm (const juce::File& wav, std::vector<juce::int16>& pcm, int& rate, juce::String& error)
    {
        juce::AudioFormatManager fm;
        fm.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> reader (fm.createReaderFor (wav));

        if (reader == nullptr)
        {
            error = "Couldn't read the rendered mix.";
            return false;
        }

        juce::AudioBuffer<float> audio (2, (int) reader->lengthInSamples);
        reader->read (&audio, 0, audio.getNumSamples(), 0, true, reader->numChannels > 1);

        if (reader->numChannels == 1)
            audio.copyFrom (1, 0, audio, 0, 0, audio.getNumSamples());

        rate = (int) reader->sampleRate;

        if (rate != 44100 && rate != 48000)
        {
            // To 48 kHz.
            const double ratio = reader->sampleRate / 48000.0;
            const int outLength = (int) std::floor (audio.getNumSamples() / ratio);
            juce::AudioBuffer<float> resampled (2, outLength);

            for (int ch = 0; ch < 2; ++ch)
            {
                juce::LagrangeInterpolator interpolator;
                interpolator.process (ratio, audio.getReadPointer (ch), resampled.getWritePointer (ch), outLength);
            }

            audio = std::move (resampled);
            rate = 48000;
        }

        pcm.resize ((size_t) audio.getNumSamples() * 2);
        juce::Random random;

        for (int i = 0; i < audio.getNumSamples(); ++i)
            for (int ch = 0; ch < 2; ++ch)
            {
                const float dither = (random.nextFloat() - random.nextFloat()) / 32768.0f;
                const float v = juce::jlimit (-1.0f, 1.0f, audio.getSample (ch, i) + dither);
                pcm[(size_t) i * 2 + (size_t) ch] = (juce::int16) juce::roundToInt (v * 32767.0f);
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

juce::String encode (const juce::File& wav, const juce::File& dest, Kind kind, int kbps)
{
   #if JUCE_WINDOWS
    ComScope com;
    static const bool started = SUCCEEDED (MFStartup (MF_VERSION, MFSTARTUP_FULL));

    if (! started)
        return "Media Foundation isn't available on this Windows.";

    juce::String error;
    std::vector<juce::int16> pcm;
    int rate = 48000;

    if (! readPcm (wav, pcm, rate, error))
        return error;

    // AAC tops out at 192 kbit/s in Windows' encoder (and takes 96, 128, 160 or 192).
    if (kind == Kind::aac)
        kbps = kbps >= 192 ? 192 : kbps >= 160 ? 160 : kbps >= 128 ? 128 : 96;

    dest.deleteFile();
    IMFAttributes* attributes = nullptr;
    MFCreateAttributes (&attributes, 2);
    attributes->SetGUID (MF_TRANSCODE_CONTAINERTYPE, kind == Kind::mp3 ? MFTranscodeContainerType_MP3 : MFTranscodeContainerType_MPEG4);
    IMFSinkWriter* writer = nullptr;
    auto hr = MFCreateSinkWriterFromURL (dest.getFullPathName().toWideCharPointer(), nullptr, attributes, &writer);
    release (attributes);

    if (FAILED (hr) || writer == nullptr)
        return "Couldn't write " + dest.getFullPathName();

    DWORD stream = 0;
    bool ok = true;

    {
        IMFMediaType* type = nullptr;
        MFCreateMediaType (&type);
        type->SetGUID (MF_MT_MAJOR_TYPE, MFMediaType_Audio);
        type->SetGUID (MF_MT_SUBTYPE, kind == Kind::mp3 ? MFAudioFormat_MP3 : MFAudioFormat_AAC);
        type->SetUINT32 (MF_MT_AUDIO_SAMPLES_PER_SECOND, (UINT32) rate);
        type->SetUINT32 (MF_MT_AUDIO_NUM_CHANNELS, 2);
        type->SetUINT32 (MF_MT_AUDIO_AVG_BYTES_PER_SECOND, (UINT32) kbps * 1000 / 8);

        if (kind == Kind::aac)
            type->SetUINT32 (MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
        else
            type->SetUINT32 (MF_MT_AUDIO_BLOCK_ALIGNMENT, 1);

        ok = SUCCEEDED (writer->AddStream (type, &stream));
        release (type);
    }

    if (ok)
    {
        IMFMediaType* input = nullptr;
        MFCreateMediaType (&input);
        input->SetGUID (MF_MT_MAJOR_TYPE, MFMediaType_Audio);
        input->SetGUID (MF_MT_SUBTYPE, MFAudioFormat_PCM);
        input->SetUINT32 (MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
        input->SetUINT32 (MF_MT_AUDIO_SAMPLES_PER_SECOND, (UINT32) rate);
        input->SetUINT32 (MF_MT_AUDIO_NUM_CHANNELS, 2);
        input->SetUINT32 (MF_MT_AUDIO_BLOCK_ALIGNMENT, 4);
        input->SetUINT32 (MF_MT_AUDIO_AVG_BYTES_PER_SECOND, (UINT32) rate * 4);
        ok = SUCCEEDED (writer->SetInputMediaType (stream, input, nullptr));
        release (input);

        if (! ok)
            error = kind == Kind::mp3 ? "Windows' MP3 encoder didn't accept " + juce::String (rate) + " Hz at " + juce::String (kbps) + " kbit/s."
                                      : "Windows' AAC encoder didn't accept " + juce::String (rate) + " Hz at " + juce::String (kbps) + " kbit/s.";
    }

    ok = ok && SUCCEEDED (writer->BeginWriting());

    // In blocks of 4096 frames, timed in 100 ns units.
    const size_t frames = pcm.size() / 2;

    for (size_t at = 0; ok && at < frames; at += 4096)
    {
        const size_t count = juce::jmin ((size_t) 4096, frames - at);
        const DWORD size = (DWORD) (count * 4);
        IMFMediaBuffer* buffer = nullptr;
        BYTE* data = nullptr;

        if (FAILED (MFCreateMemoryBuffer (size, &buffer)) || FAILED (buffer->Lock (&data, nullptr, nullptr)))
        {
            release (buffer);
            ok = false;
            break;
        }

        memcpy (data, pcm.data() + at * 2, size);
        buffer->Unlock();
        buffer->SetCurrentLength (size);

        IMFSample* sample = nullptr;
        MFCreateSample (&sample);
        sample->AddBuffer (buffer);
        sample->SetSampleTime ((LONGLONG) ((double) at * 1.0e7 / rate));
        sample->SetSampleDuration ((LONGLONG) ((double) count * 1.0e7 / rate));
        ok = SUCCEEDED (writer->WriteSample (stream, sample));
        release (sample);
        release (buffer);
    }

    ok = ok && SUCCEEDED (writer->Finalize());
    release (writer);

    if (! ok)
    {
        dest.deleteFile();
        return error.isNotEmpty() ? error : "The encoder stopped part way.";
    }

    return {};
   #else
    juce::ignoreUnused (wav, dest, kind, kbps);
    return "MP3 / AAC export is only on Windows for now.";
   #endif
}
}
