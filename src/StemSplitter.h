#pragma once

#include <JuceHeader.h>

namespace te = tracktion;

// Stem Splitter (Logic 11's): an audio clip split into Drums, Bass, Other
// and Vocals -- or six, with Guitar and Piano too -- by HT-Demucs (Meta's source-separation model, run with ONNX
// Runtime on the CPU). Right-click an audio clip > Split into Stems: the
// four stems come in as new tracks under the clip's, lined up with it, and
// the clip is muted. The model (~166 MB; the six-stem one 136 MB) is
// downloaded once, the first time, into %APPDATA%/Tonematic/Models.
namespace StemSplitter
{
    // In the models' output order. `count`: 4, or 6 for the six-stem model.
    inline const juce::StringArray& stemNames (int count = 4)
    {
        static const juce::StringArray four { "Drums", "Bass", "Other", "Vocals" };
        static const juce::StringArray six { "Drums", "Bass", "Other", "Vocals", "Guitar", "Piano" };
        return count == 6 ? six : four;
    }

    // The model in use: one picked from this computer (a compatible
    // HT-Demucs ONNX file another app installed), or the one downloaded into
    // %APPDATA%/Tonematic/Models.
    juce::File getModelFile (int stems = 4);
    bool isModelInstalled (int stems = 4);

    // Whether ToneMatic can run this model: one input "mix" (2 x 343980
    // samples, 7.8 s at 44.1 kHz) and one output "stems" (4 x 2 x 343980).
    // "" or why not.
    // (The six-stem model gives "stems" [1, 6, 2, 343980]; `stems` gets 4 or 6.)
    juce::String checkModel (const juce::File& onnx, int* stems = nullptr);

    // Compatible models already on this computer (RipX, Ultimate Vocal
    // Remover, Demucs installs...), and every ONNX file looked at with why
    // it can't be used (for the report).
    juce::Array<juce::File> findModelsOnComputer (juce::StringArray* lookedAt = nullptr);

    // Use this model from now on (kept in %APPDATA%/Tonematic/Models/model.txt); empty: the downloaded one.
    void useModel (const juce::File&, int stems = 4);

    // Downloads the model (blocking, any thread): ToneMatic's own download,
    // then Windows' curl if that fails. "" or the error. progress: 0..1, or
    // -1 while the size isn't known; it returns false to cancel.
    juce::String downloadModel (std::function<bool (double)> progress, int stems = 4);

    // Splits 44.1 kHz stereo audio into the stems (`count` of them, in
    // stemNames() order). `progress` gets 0..1 and returns false to cancel. Runs on any thread.
    juce::String separate (const juce::AudioBuffer<float>& mix44k, std::vector<juce::AudioBuffer<float>>& stems,
                           std::function<bool (float)> progress, int count = 4);

    // The whole job for a clip: download the model if needed (asking first),
    // separate in the background with a progress window, add the stem tracks.
    void splitClip (te::AudioClipBase&, int stems = 4);

    // The same job run here and now, without a window (for tests): "" or the error.
    juce::String splitClipNow (te::AudioClipBase&, int stems = 4);

    // --batch stem-model: the model in use, the checks, the search (and with
    // TONEMATIC_TEST_DOWNLOAD set, the download into a scratch copy).
    juce::String testModels();

    // --batch stems: a file split and each stem's level reported.
    juce::String test (te::Engine&, const juce::File& audioFile, const juce::File& outFolder, int stems = 4);
}
