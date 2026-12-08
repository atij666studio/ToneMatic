#include "SandboxedPlugin.h"
#include "../pt/PTColours.h"

const char* SandboxedPlugin::xmlTypeName = "tonematicSandbox";

//==============================================================================
// The pipe to the host: replies are matched to requests by id; a lost
// connection means the host (and so the plugin) is gone.
struct SandboxedPlugin::Link : public juce::ChildProcessCoordinator
{
    explicit Link (SandboxedPlugin& p) : owner (p) {}
    ~Link() override   { killWorkerProcess(); }

    juce::ValueTree request (juce::ValueTree command, int timeoutMs)
    {
        auto waiter = std::make_shared<Waiter>();
        const int id = ++nextId;
        command.setProperty ("id", id, nullptr);

        {
            const juce::ScopedLock sl (lock);
            waiting[id] = waiter;
        }

        if (sendMessageToWorker (Sandbox::pack (command)))
            waiter->event.wait (timeoutMs);

        const juce::ScopedLock sl (lock);
        waiting.erase (id);
        return waiter->reply;
    }

    void handleMessageFromWorker (const juce::MemoryBlock& mb) override
    {
        auto v = Sandbox::unpack (mb);

        if (v.hasType ("editorSize"))
        {
            juce::MessageManager::callAsync ([ref = juce::WeakReference<te::Selectable> (&owner), w = (int) v["width"], h = (int) v["height"]]
            {
                if (auto* sp = dynamic_cast<SandboxedPlugin*> (ref.get()); sp != nullptr && sp->onEditorResized)
                    sp->onEditorResized (w, h);
            });
            return;
        }

        const juce::ScopedLock sl (lock);

        if (auto it = waiting.find ((int) v["id"]); it != waiting.end())
        {
            it->second->reply = v;
            it->second->event.signal();
        }
    }

    void handleConnectionLost() override   { owner.markCrashed(); }

    struct Waiter { juce::WaitableEvent event; juce::ValueTree reply; };
    SandboxedPlugin& owner;
    juce::CriticalSection lock;
    std::map<int, std::shared_ptr<Waiter>> waiting;
    std::atomic<int> nextId { 0 };
};

//==============================================================================
juce::File SandboxedPlugin::getHostExecutable()
{
    return juce::File::getSpecialLocation (juce::File::currentExecutableFile).getSiblingFile ("TonematicPluginHost.exe");
}

juce::ValueTree SandboxedPlugin::createState (const juce::PluginDescription& desc, const juce::String& stateBase64)
{
    juce::ValueTree v (te::IDs::PLUGIN);
    v.setProperty (te::IDs::type, xmlTypeName, nullptr);

    if (auto xml = desc.createXml())
        v.setProperty (descProp, xml->toString (juce::XmlElement::TextFormat().singleLine()), nullptr);

    if (stateBase64.isNotEmpty())
        v.setProperty (stateProp, stateBase64, nullptr);

    return v;
}

SandboxedPlugin::SandboxedPlugin (te::PluginCreationInfo info) : Plugin (info)
{
    if (auto xml = juce::parseXML (state[descProp].toString()))
        description.loadFromXml (*xml);

    // A description without its format (Tracktion keeps only the identity): from the file.
    if (description.pluginFormatName.isEmpty())
    {
        const auto file = description.fileOrIdentifier.toLowerCase();
        description.pluginFormatName = file.endsWith (".vst3") ? "VST3" : file.contains (".lv2") ? "LV2" : "VST";
    }

    launch();

    if (loaded)
        sendState (state[stateProp].toString());

    startTimerHz (15);
}

SandboxedPlugin::~SandboxedPlugin()
{
    stopTimer();

    for (auto* p : params)
        p->detachFromCurrentValue();

    crashed = true;   // the host going away now is expected, not a crash
    link.reset();
    notifyListenersOfDeletion();
}

juce::String SandboxedPlugin::getName() const
{
    return description.name.isNotEmpty() ? description.name : juce::String ("Safe Mode plugin");
}

juce::ValueTree SandboxedPlugin::request (juce::ValueTree command, int timeoutMs)
{
    return link != nullptr && ! crashed ? link->request (command, timeoutMs) : juce::ValueTree();
}

// Starts the host, loads the plugin in it, and makes a ToneMatic parameter
// for each of the plugin's.
void SandboxedPlugin::launch()
{
    const auto exe = getHostExecutable();

    if (! exe.existsAsFile())
    {
        loadError = "TonematicPluginHost.exe is missing next to ToneMatic.";
        return;
    }

    const auto channelName = juce::Uuid().toString();

    if (! channel.create (channelName))
    {
        loadError = "Couldn't make the shared audio block.";
        return;
    }

    link = std::make_unique<Link> (*this);

    if (! link->launchWorkerProcess (exe, Sandbox::workerId, 0, 0))
    {
        loadError = "Couldn't start TonematicPluginHost.";
        link.reset();
        return;
    }

    juce::ValueTree c ("cmd");
    c.setProperty ("cmd", "load", nullptr);
    c.setProperty ("channel", channelName, nullptr);
    c.setProperty ("rate", rate, nullptr);
    c.setProperty ("block", blockSize, nullptr);

    if (auto xml = description.createXml())
        c.setProperty ("desc", xml->toString (juce::XmlElement::TextFormat().singleLine()), nullptr);

    auto reply = link->request (c, 30000);

    if (! reply.isValid() || reply.hasProperty ("error"))
    {
        loadError = reply.isValid() ? reply["error"].toString() : juce::String ("The plugin didn't answer.");
        link.reset();
        return;
    }

    acceptsMidi = (bool) reply["midi"];
    instrument = (bool) reply["instrument"];
    ownWindow = (bool) reply["editor"];
    latencySamples = (int) reply["latency"];

    // One parameter per plugin parameter, 0..1 as the plugin sees them
    // (only the first time: they belong to the plugin object).
    if (params.isEmpty())
    {
        int index = 0;

        for (auto pv : reply)
        {
            const auto name = pv["name"].toString();
            const int steps = (int) pv["steps"];
            const auto label = pv["label"].toString();
            auto* p = addParam ("p" + juce::String (index), name.isNotEmpty() ? name : "Parameter " + juce::String (index + 1),
                               { 0.0f, 1.0f },
                               [steps, label] (float v)
                               {
                                   const auto text = steps > 1 && steps < 100 ? juce::String (juce::roundToInt (v * (steps - 1)))
                                                                              : juce::String (v * 100.0f, 1) + " %";
                                   return label.isNotEmpty() && steps > 1 && steps < 100 ? text + " " + label : text;
                               },
                               [] (const juce::String& s) { return juce::jlimit (0.0f, 1.0f, s.getFloatValue() / 100.0f); });

            auto* value = values.add (new juce::CachedValue<float>());
            value->referTo (state, "p" + juce::String (index), nullptr, (float) pv["value"]);
            p->attachToCurrentValue (*value);
            params.add (p);
            ++index;
        }
    }

    lastSent.assign ((size_t) params.size(), -1.0f);
    seenOutSeq.assign ((size_t) params.size(), 0);
    timeouts = 0;
    crashed = false;
    loaded = true;
}

// Gives the plugin a saved state, then its parameter values again: ToneMatic
// keeps those (in the plugin's state, "p0", "p1"...) and they win over the
// blob -- some plugins (DPF's) don't restore parameters from their own state.
void SandboxedPlugin::sendState (const juce::String& stateBase64)
{
    if (stateBase64.isNotEmpty())
    {
        juce::ValueTree c ("cmd");
        c.setProperty ("cmd", "setState", nullptr);
        c.setProperty ("state", stateBase64, nullptr);
        request (c, 10000);
    }

    for (auto& v : lastSent)
        v = -1.0f;   // sent again with the next block
}

void SandboxedPlugin::initialise (const te::PluginInitialisationInfo& info)
{
    rate = info.sampleRate;
    blockSize = info.blockSizeSamples;

    // Switched back on after a crash: start it again, with its last state.
    if (crashed && isEnabled())
    {
        link.reset();
        loaded = false;
        launch();

        if (loaded)
        {
            hasCrashed = false;
            sendState (state[stateProp].toString());
        }
    }

    juce::ValueTree c ("cmd");
    c.setProperty ("cmd", "prepare", nullptr);
    c.setProperty ("rate", rate, nullptr);
    c.setProperty ("block", juce::jmin (blockSize, Sandbox::maxBlock), nullptr);
    request (c, 10000);
    for (int i = 0; i < params.size(); ++i)   // send each value again (the host was re-prepared)
        lastSent[(size_t) i] = -1.0f;
}

void SandboxedPlugin::markCrashed()
{
    if (crashed.exchange (true))
        return;

    juce::MessageManager::callAsync ([ref = juce::WeakReference<te::Selectable> (this)]
    {
        auto* sp = dynamic_cast<SandboxedPlugin*> (ref.get());

        if (sp == nullptr)
            return;

        sp->hasCrashed = true;

        if (auto& handler = te::Plugin::crashHandler())
            handler (*sp);
    });
}

void SandboxedPlugin::applyToBuffer (const te::PluginRenderContext& fc)
{
    if (fc.destBuffer == nullptr || fc.bufferNumSamples <= 0)
        return;

    auto& buffer = *fc.destBuffer;
    const int numSamples = fc.bufferNumSamples;
    auto* l = channel.get();

    if (! loaded || crashed || l == nullptr)
    {
        if (instrument)
            buffer.clear (fc.bufferStartSample, numSamples);

        if (fc.bufferForMidiMessages != nullptr)
            fc.bufferForMidiMessages->clear();

        return;
    }

    // Parameters that changed (automation, ToneMatic's knobs).
    for (int i = 0; i < params.size(); ++i)
        if (auto v = params[i]->getCurrentValue(); v != lastSent[(size_t) i])
        {
            lastSent[(size_t) i] = v;
            l->paramIn[i] = v;
            ++l->paramInSeq[i];
        }

    const int channels = juce::jmin (buffer.getNumChannels(), Sandbox::maxChannels);
    const int timeoutMs = juce::jmax (250, (int) (4000.0 * numSamples / rate));

    for (int done = 0; done < numSamples;)
    {
        const int chunk = juce::jmin (numSamples - done, Sandbox::maxBlock);
        l->numSamples = chunk;
        l->numIn = instrument ? 0 : channels;
        l->numOut = channels;

        for (int ch = 0; ch < channels; ++ch)
            juce::FloatVectorOperations::copy (l->audio[ch], buffer.getReadPointer (ch, fc.bufferStartSample + done), chunk);

        // The block's MIDI (timestamps are seconds from its start).
        int count = 0;

        if (fc.bufferForMidiMessages != nullptr && acceptsMidi)
            for (auto& m : *fc.bufferForMidiMessages)
            {
                const int at = juce::roundToInt (m.getTimeStamp() * rate) - done;

                if (at < 0 || at >= chunk || m.getRawDataSize() > 3 || count >= Sandbox::maxMidi)
                    continue;

                auto& e = l->midi[count++];
                e.sample = at;
                e.size = m.getRawDataSize();
                std::memcpy (e.bytes, m.getRawData(), (size_t) e.size);
            }

        l->numMidi = count;
        channel.signalRequest();

        if (! channel.waitDone (timeoutMs))
        {
            ++blocksTimedOut;
            // A plugin that stops answering is treated like one that crashed.
            if (++timeouts >= 3)
                markCrashed();

            buffer.clear (fc.bufferStartSample + done, numSamples - done);
            return;
        }

        timeouts = 0;
        ++blocksProcessed;

        for (int ch = 0; ch < channels; ++ch)
            juce::FloatVectorOperations::copy (buffer.getWritePointer (ch, fc.bufferStartSample + done), l->audio[ch], chunk);

        done += chunk;
    }

    if (instrument && fc.bufferForMidiMessages != nullptr)
        fc.bufferForMidiMessages->clear();
}

void SandboxedPlugin::timerCallback()
{
    auto* l = channel.get();

    if (l == nullptr || ! loaded)
        return;

    for (int i = 0; i < params.size(); ++i)
        if (l->paramOutSeq[i] != seenOutSeq[(size_t) i])
        {
            seenOutSeq[(size_t) i] = l->paramOutSeq[i];
            lastSent[(size_t) i] = l->paramOut[i];   // don't send it straight back
            params[i]->setParameter (l->paramOut[i], juce::sendNotificationSync);
        }
}

void SandboxedPlugin::flushPluginStateToValueTree()
{
    te::Plugin::flushPluginStateToValueTree();

    if (! isRunning())
        return;

    juce::ValueTree c ("cmd");
    c.setProperty ("cmd", "getState", nullptr);

    if (auto reply = request (c, 5000); reply.isValid() && reply["state"].toString().isNotEmpty())
        state.setProperty (stateProp, reply["state"], nullptr);
}

void SandboxedPlugin::restorePluginStateFromValueTree (const juce::ValueTree& v)
{
    if (! v.hasProperty (stateProp))
        return;

    state.setProperty (stateProp, v[stateProp], nullptr);
    sendState (v[stateProp].toString());
}

//==============================================================================
// The plugin's own window, from the host process, embedded here (Windows: an HWND).
#if JUCE_WINDOWS
namespace
{
    class SandboxEditor : public te::Plugin::EditorComponent
    {
    public:
        explicit SandboxEditor (SandboxedPlugin& p) : plugin (p)
        {
            juce::ValueTree c ("cmd");
            c.setProperty ("cmd", "openEditor", nullptr);
            auto reply = plugin.request (c, 15000);

            if (reply.isValid() && reply.hasProperty ("hwnd"))
            {
                embedded.setHWND ((void*) (juce::pointer_sized_int) reply["hwnd"].toString().getHexValue64());
                addAndMakeVisible (embedded);
                setSize (juce::jmax (100, (int) reply["width"]), juce::jmax (60, (int) reply["height"]));
            }
            else
            {
                message = plugin.isRunning() ? "This plugin has no window of its own." : "The plugin isn't running (it crashed or didn't load).";
                setSize (380, 120);
            }

            plugin.onEditorResized = [sp = juce::Component::SafePointer<SandboxEditor> (this)] (int w, int h)
            {
                if (sp != nullptr)
                    sp->setSize (w, h);
            };
        }

        ~SandboxEditor() override
        {
            plugin.onEditorResized = nullptr;
            embedded.setHWND (nullptr);
            juce::ValueTree c ("cmd");
            c.setProperty ("cmd", "closeEditor", nullptr);
            plugin.request (c, 2000);
        }

        bool allowWindowResizing() override                               { return false; }
        juce::ComponentBoundsConstrainer* getBoundsConstrainer() override { return nullptr; }

        void paint (juce::Graphics& g) override
        {
            g.fillAll (PT::panelBg);
            g.setColour (PT::textSecondary);
            g.drawFittedText (message, getLocalBounds().reduced (12), juce::Justification::centred, 3);
        }

        void resized() override   { embedded.setBounds (getLocalBounds()); }

    private:
        SandboxedPlugin& plugin;
        juce::HWNDComponent embedded;
        juce::String message;
    };
}
#endif

std::unique_ptr<te::Plugin::EditorComponent> SandboxedPlugin::createEditor()
{
   #if JUCE_WINDOWS
    // No window of its own (DPF plugins built without one): ToneMatic's knob panel.
    if (! ownWindow && isRunning())
        return {};

    return std::make_unique<SandboxEditor> (*this);
   #else
    return {};
   #endif
}
