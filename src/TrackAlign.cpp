#include "TrackAlign.h"
#include "TrackStacks.h"

namespace TrackAlign
{
static const juce::Identifier invertId ("invert"), delayId ("delayMs");

Plugin::Plugin (te::PluginCreationInfo info) : te::Plugin (info)
{
    auto* um = getUndoManager();
    invert.referTo (state, invertId, um, false);
    delayMs.referTo (state, delayId, um, 0.0f);
    update();
}

Plugin::~Plugin()
{
    notifyListenersOfDeletion();
}

void Plugin::update()
{
    invertNow = invert.get();
    delaySamples = juce::roundToInt (juce::jlimit (0.0f, maxMs, delayMs.get()) * sampleRate / 1000.0);
}

void Plugin::initialise (const te::PluginInitialisationInfo& info)
{
    sampleRate = info.sampleRate;
    line.setSize (maxChannels, (int) std::ceil (maxMs * sampleRate / 1000.0) + 8);
    reset();
    update();
}

void Plugin::reset()
{
    line.clear();
    writePos = 0;
}

void Plugin::valueTreePropertyChanged (juce::ValueTree& v, const juce::Identifier& id)
{
    te::Plugin::valueTreePropertyChanged (v, id);

    if (v == state)
    {
        invert.forceUpdateOfCachedValue();
        delayMs.forceUpdateOfCachedValue();
        update();
    }
}

void Plugin::applyToBuffer (const te::PluginRenderContext& fc)
{
    if (fc.destBuffer == nullptr || fc.bufferNumSamples <= 0)
        return;

    auto& buffer = *fc.destBuffer;
    const int start = fc.bufferStartSample, n = fc.bufferNumSamples;
    const int channels = juce::jmin (buffer.getNumChannels(), maxChannels);

    if (invertNow)
        for (int ch = 0; ch < channels; ++ch)
            juce::FloatVectorOperations::negate (buffer.getWritePointer (ch, start), buffer.getReadPointer (ch, start), n);

    const int d = juce::jmin (delaySamples.load(), line.getNumSamples() - 1);
    const int size = line.getNumSamples();

    if (size == 0)
        return;

    // Through the delay line (always written, so a change of time has the past ready).
    for (int ch = 0; ch < channels; ++ch)
    {
        auto* io = buffer.getWritePointer (ch, start);
        auto* store = line.getWritePointer (ch);
        int w = writePos;

        for (int i = 0; i < n; ++i)
        {
            store[w] = io[i];
            int r = w - d;
            if (r < 0) r += size;
            io[i] = store[r];
            if (++w == size) w = 0;
        }
    }

    writePos = (writePos + n) % size;
}

//==============================================================================
Plugin* find (te::Track& track)
{
    for (auto* p : track.pluginList)
        if (auto* a = dynamic_cast<Plugin*> (p))
            return a;

    return nullptr;
}

static Plugin* getOrCreate (te::Track& track)
{
    if (auto* a = find (track))
        return a;

    auto created = track.edit.getPluginCache().createNewPlugin (Plugin::xmlTypeName, {});

    if (created == nullptr)
        return nullptr;

    // Just before the fader: after any instrument and inserts.
    auto* fader = TrackStacks::getVolumePlugin (track);
    const int index = fader != nullptr ? track.pluginList.indexOf (fader) : -1;
    track.pluginList.insertPlugin (created, index, nullptr);
    return find (track);
}

bool isInverted (te::Track& track)   { auto* a = find (track); return a != nullptr && a->invert.get(); }
float getDelayMs (te::Track& track)  { auto* a = find (track); return a != nullptr ? a->delayMs.get() : 0.0f; }

void setInverted (te::Track& track, bool on, bool ownUndoStep)
{
    if (on == isInverted (track))
        return;

    if (ownUndoStep)
        track.edit.getUndoManager().beginNewTransaction (on ? "Polarity Invert" : "Polarity Normal");

    if (auto* a = getOrCreate (track))
        a->invert = on;
}

void setDelayMs (te::Track& track, float ms, bool ownUndoStep)
{
    ms = juce::jlimit (-maxMs, maxMs, ms);

    if (std::abs (ms - getDelayMs (track)) < 1.0e-4f)
        return;

    if (ownUndoStep)
        track.edit.getUndoManager().beginNewTransaction ("Track Delay");

    if (auto* a = getOrCreate (track))
    {
        a->delayMs = ms;
        track.edit.restartPlayback();   // (a new latency for delay compensation)
    }
}

juce::String describeDelay (float ms)
{
    if (std::abs (ms) < 0.005f)
        return "0 ms";

    return (ms > 0 ? "+" : "") + juce::String (ms, std::abs (ms) < 10.0f ? 2 : 1) + " ms";
}

void showDelayDialog (te::Track& track, std::function<void()> onChanged)
{
    const double rate = track.edit.engine.getDeviceManager().getSampleRate();
    auto* w = new juce::AlertWindow ("Track Delay - " + track.getName(),
                                     "Slide this track later (+) or earlier (-), up to 100 ms -- to line up two mics on one source. "
                                     "Type ms, or samples with \"smp\" (e.g. -32 smp at " + juce::String (rate / 1000.0, 1) + " kHz).",
                                     juce::MessageBoxIconType::NoIcon);
    w->addTextEditor ("t", juce::String (getDelayMs (track), 2));
    w->addButton ("OK", 1, juce::KeyPress (juce::KeyPress::returnKey));
    w->addButton ("Zero", 2);
    w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));

    const auto trackID = track.itemID;
    auto* edit = &track.edit;

    w->enterModalState (true, juce::ModalCallbackFunction::create ([w, trackID, edit, rate, onChanged] (int r)
    {
        auto* t = te::findTrackForID (*edit, trackID);

        if (t == nullptr || r == 0)
            return;

        auto text = w->getTextEditorContents ("t").trim();
        float ms = text.getFloatValue();

        if (text.containsIgnoreCase ("smp") || text.containsIgnoreCase ("sample"))
            ms = (float) (ms * 1000.0 / rate);

        setDelayMs (*t, r == 2 ? 0.0f : ms);

        if (onChanged)
            onChanged();
    }), true);
}
}
