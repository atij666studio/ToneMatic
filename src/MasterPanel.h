#pragma once

#include <JuceHeader.h>
#include "Loudness.h"
#include <deque>

namespace te = tracktion;

// The Master tab (beside Edit and Mix): everything for finishing a mix.
//  - Master chain: the session's master inserts, top to bottom in signal
//    order (click to open, dot to bypass, drag to reorder, right-click for
//    options, "+" for the Plugin Browser), and the master fader.
//  - Loudness: Integrated / Short-term / Momentary LUFS, True Peak and
//    Loudness Range against a delivery target (Spotify, Apple Music, CD,
//    podcast, broadcast...), with a scrolling history.
//  - Stereo: a goniometer and a correlation (phase) meter.
//  - Spectrum: a smoothed analyser, 20 Hz - 20 kHz.
//  - Reference A/B: load a commercial track and flip between it (B) and
//    your mix (A) in step with the transport, level-matched so the louder
//    one doesn't win by default.
// Everything is measured at the very end of the output (MasterTap), after
// the master inserts and fader -- what you hear is what's measured.
class MasterPanel : public juce::Component,
                    private juce::Timer
{
public:
    MasterPanel (te::Edit&);
    ~MasterPanel() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    void visibilityChanged() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;

    struct Target { const char* name; float lufs, truePeak; };
    static const std::vector<Target>& getTargets();
    Target getTarget() const;

    // The mix's own meter (never fed by the reference).
    const LoudnessMeter& getMixMeter() const noexcept   { return mixMeter; }

    // The mix's long-term average spectrum since the last reset: power per
    // FFT bin (fftSize / 2 + 1 of them) and the bin width in Hz; empty
    // until something has played.
    std::vector<float> getAverageSpectrumDb (double& binHz) const;

    // The master chain's plugins, in order.
    static juce::Array<te::Plugin*> getMasterPlugins (te::Edit&);
    static void addMasterPlugin (te::Edit&, te::Plugin::Ptr, int index = -1);

    void resetMeters();

    // A text summary of the measurements (WaveLab's / PT's loudness report):
    // target, integrated, maximum short-term and momentary, true peak, range,
    // PLR, overs, and the reference's -- for a delivery note. "Report" copies or saves it.
    juce::String makeReport() const;

    // The long-term average spectrum of some audio (power per bin, dB, as
    // getAverageSpectrumDb) -- the reference track's tonal balance.
    static std::vector<float> averageSpectrumDb (const juce::AudioBuffer<float>&, double sampleRate);

    // --batch master-tools: overs, PLR, the spectrum's peak hold, the reference's
    // average spectrum and the report, from test signals.
    juce::String runTest();

    // Extra buttons the app wires up (Export Master, Mastering Assistant).
    std::function<void()> onExport, onAssistant;

private:
    te::Edit& edit;

    // --- controls ---------------------------------------------------------
    juce::ComboBox targetBox;
    juce::TextButton resetButton { "Reset Meters" };
    juce::TextButton loadRefButton { "Load Reference..." };
    juce::TextButton aButton { "A  Mix" }, bButton { "B  Reference" };
    juce::ToggleButton matchButton { "Level-match" };
    juce::TextButton exportButton { "Export Master..." };
    juce::TextButton assistantButton { "Mastering Assistant..." };
    juce::TextButton reportButton { "Report" };
    juce::Slider masterFader;

    // --- layout (painted regions) -----------------------------------------
    int readoutRows = 1;
    juce::Rectangle<int> chainArea, faderArea, faderValueArea, meterArea, readoutArea, historyArea, scopeArea, correlationArea, spectrumArea, refInfoArea;

    // --- master chain list ------------------------------------------------
    static constexpr int chainRowHeight = 28;
    juce::Rectangle<int> chainRowBounds (int row) const;
    int chainRowAt (juce::Point<int>) const;     // -1 none; plugins.size() = the "+" row
    int dragRow = -1, dropRow = -1, dragStartY = 0;
    juce::String chainSignature;
    void paintChain (juce::Graphics&);

    // --- measurement ------------------------------------------------------
    LoudnessMeter mixMeter, refMeter;
    double meterRate = 0.0;
    std::vector<float> frames;
    float peakHold[2] { 0.0f, 0.0f }; // linear, decaying

    // Overs: each time the output's sample peak goes above the target's
    // ceiling counts once (since the last Reset); and the loudest moments.
    int overs = 0;
    bool overNow = false;
    int samplesUnderCeiling = 0;
    float maxShortTerm = LoudnessMeter::silence, maxMomentary = LoudnessMeter::silence;
    double corrLR = 0.0, corrLL = 0.0, corrRR = 0.0;
    float correlation = 0.0f;

    static constexpr int scopeSize = 1024;
    std::vector<juce::Point<float>> scope = std::vector<juce::Point<float>> (scopeSize);
    int scopePos = 0;

    static constexpr int fftOrder = 12, fftSize = 1 << fftOrder;
    juce::dsp::FFT fft { fftOrder };
    juce::dsp::WindowingFunction<float> window { (size_t) fftSize, juce::dsp::WindowingFunction<float>::hann };
    std::vector<float> spectrumRing = std::vector<float> (fftSize);
    int spectrumPos = 0, samplesSinceFft = 0;
    std::vector<float> fftData = std::vector<float> (fftSize * 2);
    std::vector<float> spectrumDb = std::vector<float> (fftSize / 2 + 1, -120.0f);   // displayed, with ballistics
    std::vector<double> spectrumSum = std::vector<double> (fftSize / 2 + 1, 0.0);     // long-term average (mix only)
    std::vector<float> spectrumPeak = std::vector<float> (fftSize / 2 + 1, -120.0f);  // the highest each bin has been (since Reset)
    std::vector<float> referenceSpectrum;                                              // the reference file's average, when one's loaded
    int spectrumFrames = 0;

    struct HistoryPoint { float shortTerm, momentary; bool reference; };
    std::deque<HistoryPoint> history;
    int samplesSinceHistory = 0;

    // --- reference ----------------------------------------------------------
    juce::String referenceName;
    float referenceLufs = LoudnessMeter::silence, referenceTruePeak = LoudnessMeter::silence;
    bool loadingReference = false;
    std::shared_ptr<juce::FileChooser> chooser;
    double lastTransportSeconds = 0.0;
    void loadReference (const juce::File&);
    void setB (bool);
    void updateReferenceGain();

    bool wasPlaying = false;
    juce::uint32 lastRepaint = 0;

    void timerCallback() override;
    void analyse (const float* interleaved, int numFrames);
    void runFft();
    void paintReadouts (juce::Graphics&);
    void paintHistory (juce::Graphics&);
    void paintScope (juce::Graphics&);
    void paintSpectrum (juce::Graphics&);
    void paintMasterMeter (juce::Graphics&);


    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MasterPanel)
};
