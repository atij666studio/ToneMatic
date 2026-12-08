#pragma once

#include <JuceHeader.h>

namespace te = tracktion;

// Options > Measure Recording Latency (Reaper's / Logic's "round-trip"
// check). With an output wired to an input -- a cable, or the interface's
// own loopback -- it sends clicks out and times them coming back. The engine
// already moves recordings by the latency the driver reports; drivers often
// under-report, so takes land a few milliseconds late. What the driver
// didn't report becomes every audio input's record adjustment.
namespace LatencyCheck
{
    struct Result
    {
        bool ok = false;
        juce::String error;
        int roundTripSamples = 0, reportedSamples = 0;
        double sampleRate = 0.0;
        int pings = 0;

        double extraMs() const   { return sampleRate > 0.0 ? (roundTripSamples - reportedSamples) * 1000.0 / sampleRate : 0.0; }
    };

    // Plays the clicks on the current device and listens for them (added
    // alongside the engine's own audio callback, so the session keeps
    // running). Message thread; `done` comes back on it after about 4 s.
    // Every output and input, or only the given channels (a hardware
    // insert's send and return).
    class Pinger : public juce::AudioIODeviceCallback,
                   private juce::Timer
    {
    public:
        Pinger (juce::AudioDeviceManager& dm, std::function<void (Result)> doneCallback,
                std::vector<int> onlyOutputs = {}, std::vector<int> onlyInputs = {})
            : deviceManager (dm), done (std::move (doneCallback)),
              outputChannels (std::move (onlyOutputs)), inputChannels (std::move (onlyInputs))
        {
            deviceManager.addAudioCallback (this);
            startTimer (4200);
        }

        ~Pinger() override   { deviceManager.removeAudioCallback (this); }

        static constexpr int numPings = 8;

        // --batch latency: the clicks fed back through a simulated wire of a
        // known delay (with hiss), as the device's callback would see them.
        // With `channels`, the clicks may only go out of output 3 and are
        // listened for on input 4 only, while input 2 carries a louder echo
        // of output 1, earlier -- which must be ignored (a hardware insert's
        // own channels).
        static juce::String test (int delay, bool channels = false)
        {
            juce::AudioDeviceManager dm;
            Result got;
            Pinger p (dm, [&got] (Result r) { got = r; }, channels ? std::vector<int> { 2 } : std::vector<int>(),
                      channels ? std::vector<int> { 3 } : std::vector<int>());
            p.rate = 48000.0;
            p.reported = 200;
            const int block = 256;   // (a real round trip is never under one block)
            constexpr int numChans = 4;
            const int sendChan = channels ? 2 : 0, returnChan = channels ? 3 : 0;
            std::vector<float> sentOut, decoy;   // the send and a stray click, sample by sample
            std::vector<std::vector<float>> out (numChans, std::vector<float> ((size_t) block)), in (numChans, std::vector<float> ((size_t) block));
            juce::Random rng (7);

            for (int b = 0; b < (int) (48000 * 4.2 / block); ++b)
            {
                // The return: what went out of the send `delay` samples ago, plus hiss.
                for (int i = 0; i < block; ++i)
                {
                    const auto t = (juce::int64) b * block + i - delay, t1 = (juce::int64) b * block + i - delay / 2;

                    for (int ch = 0; ch < numChans; ++ch)
                        in[(size_t) ch][(size_t) i] = (rng.nextFloat() - 0.5f) * 0.004f;

                    in[(size_t) returnChan][(size_t) i] += t >= 0 && t < (juce::int64) sentOut.size() ? sentOut[(size_t) t] * 0.6f : 0.0f;

                    if (channels)
                        in[1][(size_t) i] += t1 >= 0 && t1 < (juce::int64) decoy.size() ? decoy[(size_t) t1] * 0.9f : 0.0f;
                }

                float* outs[numChans];
                const float* ins[numChans];

                for (int ch = 0; ch < numChans; ++ch)
                {
                    outs[ch] = out[(size_t) ch].data();
                    ins[ch] = in[(size_t) ch].data();
                }

                p.audioDeviceIOCallbackWithContext (ins, numChans, outs, numChans, block, {});
                sentOut.insert (sentOut.end(), out[(size_t) sendChan].begin(), out[(size_t) sendChan].end());
                decoy.insert (decoy.end(), out[(size_t) sendChan].begin(), out[(size_t) sendChan].end());

                if (channels)
                    for (int ch = 0; ch < numChans; ++ch)
                        if (ch != sendChan)
                            for (float v : out[(size_t) ch])
                                if (v != 0.0f)
                                    return "FAILED: a click went out of output " + juce::String (ch + 1) + ", which isn't the send";
            }

            p.timerCallback();
            return juce::String (channels ? "send 3 / return 4 (a stray echo on input 2): " : "") + "simulated " + juce::String (delay) + " samples: measured " + juce::String (got.roundTripSamples) + " from " + juce::String (got.pings)
                   + " clicks, " + (got.ok ? "ok" : "FAILED " + got.error) + ", correction " + juce::String (got.extraMs(), 2) + " ms";
        }

    private:
        juce::AudioDeviceManager& deviceManager;
        std::function<void (Result)> done;
        std::vector<int> outputChannels, inputChannels;   // (empty: all)
        double rate = 48000.0;
        juce::int64 sampleCount = 0, pingAt = -1;
        float noise = 0.0f;
        std::array<std::atomic<int>, numPings> delays {};
        std::atomic<int> found { 0 }, sent { 0 };
        int reported = 0;

        void audioDeviceAboutToStart (juce::AudioIODevice* device) override
        {
            rate = device->getCurrentSampleRate();
            reported = device->getInputLatencyInSamples() + device->getOutputLatencyInSamples();
            sampleCount = 0;
            pingAt = -1;
        }

        void audioDeviceStopped() override {}

        static bool uses (const std::vector<int>& only, int channel)
        {
            return only.empty() || std::find (only.begin(), only.end(), channel) != only.end();
        }

        void audioDeviceIOCallbackWithContext (const float* const* inputs, int numInputs, float* const* outputs, int numOutputs,
                                               int numSamples, const juce::AudioIODeviceCallbackContext&) override
        {
            const auto period = (juce::int64) (rate * 0.45), click = (juce::int64) (rate * 0.001);

            for (int i = 0; i < numSamples; ++i, ++sampleCount)
            {
                const auto phase = sampleCount % period;

                // A short click every 0.45 s (after 0.3 s to settle), on every output.
                float out = 0.0f;

                if (sampleCount > (juce::int64) (rate * 0.3) && phase < click && sent.load() < numPings)
                {
                    if (phase == 0)
                    {
                        pingAt = sampleCount;
                        sent.fetch_add (1);
                    }

                    out = 0.5f;
                }

                for (int ch = 0; ch < numOutputs; ++ch)
                    if (outputs[ch] != nullptr)   // (others get silence: JUCE mixes a second callback from an uncleared buffer)
                        outputs[ch][i] = uses (outputChannels, ch) ? out : 0.0f;

                // Listening: the loudest input, against the noise just before the click.
                float in = 0.0f;

                for (int ch = 0; ch < numInputs; ++ch)
                    if (inputs[ch] != nullptr && uses (inputChannels, ch))
                        in = juce::jmax (in, std::abs (inputs[ch][i]));

                if (pingAt < 0 || sampleCount < pingAt)
                    noise = juce::jmax (noise * 0.9995f, in);
                else if (const auto delay = sampleCount - pingAt; delay < period - click && in > juce::jmax (0.02f, noise * 4.0f))
                {
                    if (const int index = found.load(); index < numPings && index < sent.load())
                    {
                        delays[(size_t) index] = (int) delay;
                        found.store (index + 1);
                    }

                    pingAt = -1;   // (heard it: wait for the next)
                }
            }
        }

        void timerCallback() override
        {
            stopTimer();
            deviceManager.removeAudioCallback (this);
            Result r;
            r.sampleRate = rate;
            r.reportedSamples = reported;
            r.pings = found.load();

            if (r.pings < numPings / 2)
            {
                r.error = juce::String (r.pings) + " of " + juce::String (numPings) + " clicks came back. Is an output wired to an input "
                          "(or the interface's loopback on), with the input's level up?";
            }
            else
            {
                std::vector<int> d;

                for (int i = 0; i < r.pings; ++i)
                    d.push_back (delays[(size_t) i].load());

                std::sort (d.begin(), d.end());
                r.roundTripSamples = d[d.size() / 2];
                r.ok = std::abs (d.front() - d.back()) < (int) (rate * 0.002);   // (steady to within 2 ms)

                if (! r.ok)
                    r.error = "The clicks came back at different times (" + juce::String (d.front()) + " to " + juce::String (d.back())
                              + " samples) -- something else may be playing into the input.";
            }

            auto callback = std::move (done);
            callback (r);   // (may delete this)
        }
    };

    // Every audio input's record adjustment, in ms (what the driver didn't report).
    inline void apply (te::Engine& engine, double extraMs)
    {
        auto& dm = engine.getDeviceManager();

        for (int i = 0; i < dm.getNumWaveInDevices(); ++i)
            if (auto* in = dm.getWaveInDevice (i))
                in->setRecordAdjustmentMs (extraMs);
    }

    inline double currentAdjustmentMs (te::Engine& engine)
    {
        auto& dm = engine.getDeviceManager();
        return dm.getNumWaveInDevices() > 0 ? dm.getWaveInDevice (0)->getRecordAdjustmentMs() : 0.0;
    }

    // The dialog: what to wire up, Measure, the result and Use It.
    inline void showDialog (te::Engine& engine)
    {
        auto& dm = engine.getDeviceManager().deviceManager;
        auto* device = dm.getCurrentAudioDevice();

        if (device == nullptr)
        {
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Measure Recording Latency", "No audio device is open.");
            return;
        }

        const auto now = currentAdjustmentMs (engine);
        auto text = juce::String ("Wire an output of ") + device->getName() + " to one of its inputs with a cable (or switch on "
                    "the interface's loopback), turn the speakers down, and press Measure: eight clicks go out and are timed coming back.\n\n"
                    "The driver reports " + juce::String (device->getInputLatencyInSamples() + device->getOutputLatencyInSamples())
                    + " samples of round trip; ToneMatic already corrects for that. Any more becomes the correction for every input."
                    + (std::abs (now) > 0.001 ? "\n\nNow: recordings move " + juce::String (now, 2) + " ms earlier." : juce::String());

        auto* w = new juce::AlertWindow ("Measure Recording Latency", text, juce::MessageBoxIconType::NoIcon);
        w->addButton ("Measure", 1, juce::KeyPress (juce::KeyPress::returnKey));

        if (std::abs (now) > 0.001)
            w->addButton ("Reset to 0", 2);

        w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
        w->enterModalState (true, juce::ModalCallbackFunction::create ([&engine] (int result)
        {
            if (result == 2)
            {
                apply (engine, 0.0);
                return;
            }

            if (result != 1)
                return;

            auto pinger = std::make_shared<std::unique_ptr<Pinger>>();
            *pinger = std::make_unique<Pinger> (engine.getDeviceManager().deviceManager, [&engine, pinger] (Result r)
            {
                juce::MessageManager::callAsync ([pinger] { pinger->reset(); });

                if (! r.ok)
                {
                    juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Measure Recording Latency", r.error);
                    return;
                }

                const auto extra = r.extraMs();
                juce::String msg;
                msg << "Round trip: " << r.roundTripSamples << " samples (" << juce::String (r.roundTripSamples * 1000.0 / r.sampleRate, 2) << " ms), "
                    << r.pings << " clicks.\nThe driver reports " << r.reportedSamples << " samples.\n\n"
                    << (std::abs (extra) < 0.05 ? juce::String ("They agree: recordings already land in time.")
                                                : "Recordings will move " + juce::String (extra, 2) + " ms " + (extra > 0 ? "earlier" : "later")
                                                  + " to land in time.");

                juce::AlertWindow::showOkCancelBox (juce::MessageBoxIconType::InfoIcon, "Measure Recording Latency", msg, "Use It", "Cancel", nullptr,
                                                    juce::ModalCallbackFunction::create ([&engine, extra] (int ok) { if (ok == 1) apply (engine, extra); }));
            });
        }), true);
    }
}
