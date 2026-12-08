#include "MasterTap.h"

// Not in the engine's public headers, but where its last-stage hook lives.
#include <tracktion_engine/playback/graph/tracktion_EditNodeBuilder.h>

namespace
{
    struct TapState
    {
        static constexpr int fifoFrames = 1 << 17; // ~2.7 s at 48 kHz

        juce::AbstractFifo fifo { fifoFrames };
        std::vector<float> fifoData = std::vector<float> ((size_t) fifoFrames * 2);
        std::atomic<bool> analysing { false };

        juce::AbstractFifo glanceFifo { fifoFrames };
        std::vector<float> glanceData = std::vector<float> ((size_t) fifoFrames * 2);
        std::atomic<bool> glancing { false };
        std::atomic<double> sampleRate { 48000.0 };

        juce::SpinLock referenceLock;
        std::shared_ptr<const juce::AudioBuffer<float>> reference;
        std::atomic<bool> playingReference { false }, transportPlaying { false };
        std::atomic<float> referenceGain { 1.0f };
        std::atomic<juce::int64> referencePosition { 0 };

        juce::SpinLock captureLock;
        std::unique_ptr<juce::AudioFormatWriter::ThreadedWriter> capture;
    };

    TapState& tap()
    {
        static TapState s;
        return s;
    }

    //==============================================================================
    class MasterTapNode final : public tracktion::graph::Node
    {
    public:
        explicit MasterTapNode (std::unique_ptr<tracktion::graph::Node> in) : input (std::move (in)) {}

        tracktion::graph::NodeProperties getNodeProperties() override
        {
            auto props = input->getNodeProperties();
            props.numberOfChannels = juce::jmax (2, props.numberOfChannels);

            if (props.nodeID != 0)
                tracktion::hash_combine (props.nodeID, static_cast<size_t> (0x546f6e656d617469)); // "Tonemati"

            return props;
        }

        std::vector<tracktion::graph::Node*> getDirectInputNodes() override   { return { input.get() }; }
        bool isReadyToProcess() override   { return input->hasProcessed(); }

        void prepareToPlay (const tracktion::graph::PlaybackInitialisationInfo& info) override
        {
            tap().sampleRate = info.sampleRate;
        }

        void process (ProcessContext& pc) override
        {
            auto source = input->getProcessedOutput();
            pc.buffers.midi.copyFrom (source.midi);

            auto out = tracktion::graph::toAudioBuffer (pc.buffers.audio);
            auto in = tracktion::graph::toAudioBuffer (source.audio);
            const int n = out.getNumSamples();
            const int outChannels = out.getNumChannels();

            if (outChannels == 0)
                return;

            for (int ch = 0; ch < outChannels; ++ch)
            {
                if (in.getNumChannels() > 0)
                    out.copyFrom (ch, 0, in, juce::jmin (ch, in.getNumChannels() - 1), 0, n);
                else
                    out.clear (ch, 0, n);
            }

            auto& s = tap();

            if (s.playingReference.load())
                playReference (out);

            if (s.analysing.load())
                push (out, s.fifo, s.fifoData);

            if (s.glancing.load())
                push (out, s.glanceFifo, s.glanceData);

            capture (out);
        }

        static void capture (const juce::AudioBuffer<float>& out)
        {
            auto& s = tap();
            const juce::SpinLock::ScopedTryLockType lock (s.captureLock);

            if (lock.isLocked() && s.capture != nullptr)
                s.capture->write (out.getArrayOfReadPointers(), out.getNumSamples());
        }

    private:
        std::unique_ptr<tracktion::graph::Node> input;

        static void playReference (juce::AudioBuffer<float>& out)
        {
            auto& s = tap();
            const juce::SpinLock::ScopedTryLockType lock (s.referenceLock);

            if (! lock.isLocked() || s.reference == nullptr || s.reference->getNumSamples() == 0)
                return;

            auto& ref = *s.reference;
            const auto length = (juce::int64) ref.getNumSamples();
            const float gain = s.referenceGain.load();
            const bool advance = s.transportPlaying.load();
            auto pos = s.referencePosition.load();
            const int n = out.getNumSamples();

            for (int ch = 0; ch < out.getNumChannels(); ++ch)
            {
                auto* src = ref.getReadPointer (juce::jmin (ch, ref.getNumChannels() - 1));
                auto* dst = out.getWritePointer (ch);

                for (int i = 0; i < n; ++i)
                {
                    auto p = advance ? pos + i : pos;
                    dst[i] = p < length ? src[p] * gain : 0.0f; // silence after the reference ends
                }
            }

            if (advance)
                s.referencePosition = pos + n;
        }

        static void push (const juce::AudioBuffer<float>& out, juce::AbstractFifo& fifo, std::vector<float>& data)
        {
            const int n = out.getNumSamples();
            auto* l = out.getReadPointer (0);
            auto* r = out.getReadPointer (juce::jmin (1, out.getNumChannels() - 1));

            const auto scope = fifo.write (n); // drops what doesn't fit

            auto copy = [&] (int start, int size, int from)
            {
                for (int i = 0; i < size; ++i)
                {
                    data[(size_t) (start + i) * 2]     = l[from + i];
                    data[(size_t) (start + i) * 2 + 1] = r[from + i];
                }
            };

            copy (scope.startIndex1, scope.blockSize1, 0);
            copy (scope.startIndex2, scope.blockSize2, scope.blockSize1);
        }
    };
}

void MasterTap::install()
{
    te::EditNodeBuilder::insertOptionalLastStageNode = [] (std::unique_ptr<tracktion::graph::Node> node)
    {
        return std::unique_ptr<tracktion::graph::Node> (std::make_unique<MasterTapNode> (std::move (node)));
    };
}

void MasterTap::setAnalysing (bool shouldAnalyse)
{
    auto& s = tap();

    if (shouldAnalyse && ! s.analysing.load())
        s.fifo.reset(); // start fresh, not with stale audio from before

    s.analysing = shouldAnalyse;
}

double MasterTap::getSampleRate()   { return tap().sampleRate.load(); }

void MasterTap::setGlancing (bool shouldGlance)
{
    auto& s = tap();

    if (shouldGlance && ! s.glancing.load())
        s.glanceFifo.reset();

    s.glancing = shouldGlance;
}

int MasterTap::readGlanceFrames (float* dest, int maxFrames)
{
    auto& s = tap();
    const auto scope = s.glanceFifo.read (juce::jmin (maxFrames, s.glanceFifo.getNumReady()));

    auto copy = [&] (int start, int size, int to)
    {
        std::memcpy (dest + (size_t) to * 2, s.glanceData.data() + (size_t) start * 2, sizeof (float) * (size_t) size * 2);
    };

    copy (scope.startIndex1, scope.blockSize1, 0);
    copy (scope.startIndex2, scope.blockSize2, scope.blockSize1);
    return scope.blockSize1 + scope.blockSize2;
}

int MasterTap::readFrames (float* dest, int maxFrames)
{
    auto& s = tap();
    const auto scope = s.fifo.read (juce::jmin (maxFrames, s.fifo.getNumReady()));

    auto copy = [&] (int start, int size, int to)
    {
        std::memcpy (dest + (size_t) to * 2, s.fifoData.data() + (size_t) start * 2, sizeof (float) * (size_t) size * 2);
    };

    copy (scope.startIndex1, scope.blockSize1, 0);
    copy (scope.startIndex2, scope.blockSize2, scope.blockSize1);
    return scope.blockSize1 + scope.blockSize2;
}

void MasterTap::setReference (std::shared_ptr<const juce::AudioBuffer<float>> audio)
{
    auto& s = tap();
    const juce::SpinLock::ScopedLockType lock (s.referenceLock);
    s.reference = std::move (audio);
}

bool MasterTap::hasReference()
{
    auto& s = tap();
    const juce::SpinLock::ScopedLockType lock (s.referenceLock);
    return s.reference != nullptr;
}

void MasterTap::setPlayingReference (bool b)    { tap().playingReference = b; }
bool MasterTap::isPlayingReference()            { return tap().playingReference.load(); }
void MasterTap::setReferenceGain (float g)      { tap().referenceGain = g; }
void MasterTap::setTransportPlaying (bool b)    { tap().transportPlaying = b; }

void MasterTap::setReferencePosition (double seconds)
{
    tap().referencePosition = (juce::int64) std::llround (juce::jmax (0.0, seconds) * getSampleRate());
}

double MasterTap::getReferencePosition()
{
    return (double) tap().referencePosition.load() / getSampleRate();
}

void MasterTap::startCapture (std::unique_ptr<juce::AudioFormatWriter::ThreadedWriter> writer)
{
    auto& s = tap();
    const juce::SpinLock::ScopedLockType lock (s.captureLock);
    s.capture = std::move (writer);
}

void MasterTap::stopCapture()
{
    std::unique_ptr<juce::AudioFormatWriter::ThreadedWriter> finished;

    {
        auto& s = tap();
        const juce::SpinLock::ScopedLockType lock (s.captureLock);
        finished = std::move (s.capture);
    }

    finished.reset();   // (writes what's left and closes the file -- outside the lock)
}

bool MasterTap::isCapturing()
{
    auto& s = tap();
    const juce::SpinLock::ScopedLockType lock (s.captureLock);
    return s.capture != nullptr;
}

void MasterTap::captureForTest (const juce::AudioBuffer<float>& block)
{
    MasterTapNode::capture (block);
}
