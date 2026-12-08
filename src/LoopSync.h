#pragma once

#include <JuceHeader.h>
#include "ClipTempo.h"

namespace te = tracktion;

// The Workspace browser's "Sync" preview (Logic's Apple Loops, Reaper's
// media explorer tempo match): a loop heard at the session's tempo, pitch
// unchanged, and -- while the song plays -- starting at the point in its
// bar that the song is at, so it drops in in time.
namespace LoopSync
{
    constexpr double maxSeconds = 60.0;   // longer files preview as they are

    // The file's tempo: its own loop metadata (ACID / Apple Loops), then a
    // tempo in its name ("Groove_120bpm.wav", "Beat 92 BPM"), then by ear.
    // 0 when none is found.
    inline double findBpm (te::Engine& engine, const juce::File& file)
    {
        te::AudioFile audioFile (engine, file);
        auto info = audioFile.getInfo();

        if (info.lengthInSamples > 0 && info.loopInfo.getNumBeats() > 0)
            if (auto bpm = info.loopInfo.getBpm (info); bpm >= 40.0 && bpm <= 300.0)
                return bpm;

        auto name = file.getFileNameWithoutExtension().toLowerCase();

        for (int i = name.indexOf ("bpm"); i > 0; i = name.indexOf (i + 1, "bpm"))
        {
            auto before = name.substring (0, i).trimEnd();
            auto digits = before.substring (before.length() - 3).retainCharacters ("0123456789");

            while (digits.isNotEmpty() && ! before.endsWith (digits))
                digits = digits.substring (1);

            if (auto bpm = digits.getDoubleValue(); bpm >= 40.0 && bpm <= 300.0)
                return bpm;
        }

        if (info.sampleRate > 0 && info.lengthInSamples / info.sampleRate <= maxSeconds)
            return ClipTempo::detectBpm (engine, file);

        return 0.0;
    }

    // The whole file stretched by `speedRatio` (2 = twice as long), pitch kept,
    // with Signalsmith Stretch -- offline, so it's done before the preview starts.
    inline bool render (te::Engine& engine, const juce::File& file, double speedRatio,
                        juce::AudioBuffer<float>& out, double& sampleRate)
    {
        std::unique_ptr<juce::AudioFormatReader> reader (engine.getAudioFileFormatManager().readFormatManager.createReaderFor (file));

        if (reader == nullptr || reader->lengthInSamples <= 0 || reader->lengthInSamples > (juce::int64) (reader->sampleRate * maxSeconds))
            return false;

        const int channels = juce::jlimit (1, 2, (int) reader->numChannels);
        const int length = (int) reader->lengthInSamples;
        sampleRate = reader->sampleRate;

        juce::AudioBuffer<float> in (channels, length);
        reader->read (&in, 0, length, 0, true, channels > 1);

        constexpr int block = 1024;
        te::TimeStretcher stretcher;
        stretcher.initialise (sampleRate, block, channels, te::TimeStretcher::defaultMode, {}, false);

        if (! stretcher.isInitialised() || ! stretcher.setSpeedAndPitch ((float) speedRatio, 0.0f))
            return false;

        const int wanted = juce::roundToInt (length * speedRatio);
        // The reported latency is input + output delay; the input half is
        // stretched along with the audio (Signalsmith's two halves are equal).
        const int latency = juce::roundToInt (stretcher.getLatencySamples() * (1.0 + speedRatio) * 0.5);
        out.setSize (channels, wanted + latency + block * 4);
        out.clear();

        juce::AudioBuffer<float> chunkIn (channels, stretcher.getMaxFramesNeeded()), chunkOut (channels, block);
        int readPos = 0, written = 0;

        auto append = [&] (int frames)
        {
            frames = juce::jmin (frames, out.getNumSamples() - written);

            for (int ch = 0; ch < channels; ++ch)
                out.copyFrom (ch, written, chunkOut, ch, 0, frames);

            written += frames;
        };

        while (readPos < length && written < out.getNumSamples())
        {
            const int need = stretcher.getFramesNeeded();
            chunkIn.clear();

            for (int ch = 0; ch < channels; ++ch)
                chunkIn.copyFrom (ch, 0, in, ch, readPos, juce::jmin (need, length - readPos));

            readPos += need;
            append (stretcher.processData (chunkIn.getArrayOfReadPointers(), need, chunkOut.getArrayOfWritePointers()));
        }

        for (int guard = 0; guard < 256 && written < out.getNumSamples(); ++guard)
        {
            const int n = stretcher.flush (chunkOut.getArrayOfWritePointers());

            if (n <= 0)
                break;

            append (n);
        }

        // Drop the stretcher's latency and keep exactly the stretched length,
        // so the loop's end meets its start.
        juce::AudioBuffer<float> trimmed (channels, wanted);
        trimmed.clear();

        for (int ch = 0; ch < channels; ++ch)
            trimmed.copyFrom (ch, 0, out, ch, juce::jmin (latency, written), juce::jmax (0, juce::jmin (wanted, written - latency)));

        out = std::move (trimmed);
        return true;
    }
}
