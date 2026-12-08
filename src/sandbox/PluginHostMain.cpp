// TonematicPluginHost: runs one plugin for ToneMatic in its own process
// ("Safe Mode"). If the plugin crashes or hangs, only this process goes;
// ToneMatic sees the pipe close (or the block time out) and silences it.
//
// Commands from ToneMatic (SandboxShared.h), each answered with a reply of the
// same id: load (desc XML, rate, block, channel name) -> parameters, latency,
// MIDI / instrument flags; prepare (rate, block); getState -> base64; setState;
// openEditor -> window handle and size; closeEditor; quit.
// Audio: a thread waits for "request", runs processBlock on the shared block,
// and signals "done".
#include "ClapPluginFormat.h"
#include <JuceHeader.h>
#include "SandboxShared.h"

namespace
{
    // TONEMATIC_HOST_TRACE=<file>: a line per step, for finding where a plugin
    // brings the host down.
    void trace (const juce::String& line)
    {
        static const auto file = juce::SystemStats::getEnvironmentVariable ("TONEMATIC_HOST_TRACE", {});

        if (file.isNotEmpty())
            juce::File (file).appendText (juce::Time::getCurrentTime().toString (false, true, true, true) + "  " + line + juce::newLine);
    }

    class Host : public juce::ChildProcessWorker,
                 private juce::Thread,
                 private juce::ComponentListener
    {
    public:
        Host() : juce::Thread ("Plugin host audio")
        {
            juce::addDefaultFormatsToManager (formats);
            formats.addFormat (new ClapPluginFormat());
        }

        ~Host() override
        {
            stopThread (2000);
            closeEditor();
            right.reset();
            plugin.reset();
        }

        void handleMessageFromCoordinator (const juce::MemoryBlock& mb) override
        {
            auto command = Sandbox::unpack (mb);

            // Plugins want their message thread.
            juce::MessageManager::callAsync ([this, command]
            {
                juce::ValueTree reply ("reply");
                reply.setProperty ("id", command["id"], nullptr);
                handle (command, reply);
                sendMessageToCoordinator (Sandbox::pack (reply));
            });
        }

        void handleConnectionLost() override
        {
            juce::MessageManager::callAsync ([] { juce::JUCEApplicationBase::quit(); });
        }

    private:
        juce::AudioPluginFormatManager formats;
        std::unique_ptr<juce::AudioPluginInstance> plugin;
        std::unique_ptr<juce::AudioPluginInstance> right;   // a mono plugin on a stereo track: a second copy for the right side
        Sandbox::Channel channel;
        std::atomic<bool> ready { false };
        std::vector<juce::uint32> lastInSeq;
        std::vector<float> lastOut;
        std::unique_ptr<juce::Component> editorHolder;
        juce::AudioProcessorEditor* editor = nullptr;
        juce::CriticalSection processLock;


        void handle (const juce::ValueTree& c, juce::ValueTree& reply)
        {
            const auto cmd = c["cmd"].toString();
            trace ("command " + cmd);

            if (cmd == "load")              load (c, reply);
            else if (cmd == "prepare")      prepare ((double) c["rate"], (int) c["block"]);
            else if (cmd == "getState")     reply.setProperty ("state", stateBase64(), nullptr);
            else if (cmd == "setState")     { setState (c["state"].toString()); reply.setProperty ("values", currentValues(), nullptr); }
            else if (cmd == "openEditor")   openEditor (reply);
            else if (cmd == "closeEditor")  closeEditor();
            else if (cmd == "quit")         juce::JUCEApplicationBase::quit();
            else if (cmd == "crashForTest") { volatile int* nowhere = nullptr; *nowhere = 1; }   // --batch safe-mode
        }

        void load (const juce::ValueTree& c, juce::ValueTree& reply)
        {
            juce::PluginDescription desc;

            if (auto xml = juce::parseXML (c["desc"].toString()); xml == nullptr || ! desc.loadFromXml (*xml))
            {
                reply.setProperty ("error", "Bad plugin description", nullptr);
                return;
            }

            if (! channel.open (c["channel"].toString()))
            {
                reply.setProperty ("error", "Couldn't open the shared audio block", nullptr);
                return;
            }

            juce::String error;
            trace ("creating " + desc.name + "  [" + c["desc"].toString() + "]");
            plugin = formats.createPluginInstance (desc, (double) c["rate"], (int) c["block"], error);
            trace (plugin != nullptr ? "created" : "failed: " + error);

            if (plugin == nullptr)
            {
                reply.setProperty ("error", error.isNotEmpty() ? error : "The plugin didn't load", nullptr);
                return;
            }

            // Stereo where it can (mono plugins as they are).
            auto layout = plugin->getBusesLayout();
            if (layout.inputBuses.size() > 0)   layout.inputBuses.getReference (0) = juce::AudioChannelSet::stereo();
            if (layout.outputBuses.size() > 0)  layout.outputBuses.getReference (0) = juce::AudioChannelSet::stereo();
            if (plugin->checkBusesLayoutSupported (layout))
                plugin->setBusesLayout (layout);

            // Mono in and out (Tracktion's multi-mono): a second instance for the right channel.
            if (plugin->getMainBusNumInputChannels() == 1 && plugin->getMainBusNumOutputChannels() == 1)
                right = formats.createPluginInstance (desc, (double) c["rate"], (int) c["block"], error);

            prepare ((double) c["rate"], (int) c["block"]);
            trace ("prepared");

            auto& params = plugin->getParameters();
            lastInSeq.assign ((size_t) Sandbox::maxParams, 0);
            lastOut.assign ((size_t) Sandbox::maxParams, -1.0f);

            for (int i = 0; i < juce::jmin (params.size(), Sandbox::maxParams); ++i)
            {
                auto* p = params[i];
                juce::ValueTree pv ("PARAM");
                pv.setProperty ("name", p->getName (64), nullptr);
                pv.setProperty ("value", p->getValue(), nullptr);
                pv.setProperty ("default", p->getDefaultValue(), nullptr);
                pv.setProperty ("steps", p->getNumSteps(), nullptr);
                pv.setProperty ("label", p->getLabel(), nullptr);
                reply.appendChild (pv, nullptr);
                lastOut[(size_t) i] = p->getValue();
            }

            reply.setProperty ("name", plugin->getName(), nullptr);
            reply.setProperty ("latency", plugin->getLatencySamples(), nullptr);
            reply.setProperty ("midi", plugin->acceptsMidi(), nullptr);
            reply.setProperty ("editor", plugin->hasEditor(), nullptr);
            reply.setProperty ("instrument", desc.isInstrument, nullptr);
            reply.setProperty ("ins", plugin->getTotalNumInputChannels(), nullptr);
            reply.setProperty ("outs", plugin->getTotalNumOutputChannels(), nullptr);

            trace ("loaded");
            ready = true;
            startThread (juce::Thread::Priority::highest);
        }

        void prepare (double rate, int block)
        {
            if (plugin == nullptr)
                return;

            const juce::ScopedLock sl (processLock);

            for (auto* p : { plugin.get(), right.get() })
                if (p != nullptr)
                {
                    p->releaseResources();
                    p->setRateAndBufferSizeDetails (rate, juce::jmin (block, Sandbox::maxBlock));
                    p->prepareToPlay (rate, juce::jmin (block, Sandbox::maxBlock));
                }
        }

        // Every parameter's value, "0.5,0.25,...", so ToneMatic can follow a state change.
        juce::String currentValues()
        {
            juce::StringArray values;

            if (plugin != nullptr)
                for (auto* p : plugin->getParameters())
                {
                    values.add (juce::String (p->getValue(), 7));

                    if (auto i = p->getParameterIndex(); juce::isPositiveAndBelow (i, (int) lastOut.size()))
                        lastOut[(size_t) i] = p->getValue();
                }

            return values.joinIntoString (",");
        }

        juce::String stateBase64()
        {
            if (plugin == nullptr)
                return {};

            juce::MemoryBlock mb;
            plugin->getStateInformation (mb);
            return mb.toBase64Encoding();
        }

        void setState (const juce::String& s)
        {
            juce::MemoryBlock mb;

            if (plugin != nullptr && mb.fromBase64Encoding (s) && mb.getSize() > 0)
                for (auto* p : { plugin.get(), right.get() })
                    if (p != nullptr)
                    {
                        const juce::ScopedLock sl (processLock);
                        p->setStateInformation (mb.getData(), (int) mb.getSize());
                    }

            // (ToneMatic sends every parameter value again after this, applied on the
            // message thread like any other change -- see run().)
        }

        // The plugin's window, in a borderless window ToneMatic embeds in its own.
        void openEditor (juce::ValueTree& reply)
        {
            if (plugin == nullptr || ! plugin->hasEditor())
                return;

            if (editorHolder == nullptr)
            {
                editor = plugin->createEditorAndMakeActive();

                if (editor == nullptr)
                    return;

                editorHolder = std::make_unique<juce::Component>();
                editorHolder->setOpaque (true);
                editorHolder->addAndMakeVisible (editor);
                editorHolder->setSize (editor->getWidth(), editor->getHeight());
                editor->addComponentListener (this);
                editorHolder->addToDesktop (0);
                editorHolder->setVisible (true);
            }

            reply.setProperty ("hwnd", juce::String::toHexString ((juce::pointer_sized_int) editorHolder->getWindowHandle()), nullptr);
            reply.setProperty ("width", editorHolder->getWidth(), nullptr);
            reply.setProperty ("height", editorHolder->getHeight(), nullptr);
        }

        void componentMovedOrResized (juce::Component& c, bool, bool wasResized) override
        {
            if (! wasResized || editorHolder == nullptr)
                return;

            editorHolder->setSize (c.getWidth(), c.getHeight());
            juce::ValueTree note ("editorSize");
            note.setProperty ("width", c.getWidth(), nullptr);
            note.setProperty ("height", c.getHeight(), nullptr);
            sendMessageToCoordinator (Sandbox::pack (note));
        }

        void closeEditor()
        {
            if (editor != nullptr)
            {
                editor->removeComponentListener (this);

                if (plugin != nullptr)
                    plugin->editorBeingDeleted (editor);

                delete editor;
                editor = nullptr;
            }

            editorHolder.reset();
        }

        // The audio: one block per request.
        void run() override
        {
            juce::MidiBuffer midi;
            juce::AudioBuffer<float> buffer;

            while (! threadShouldExit())
            {
                if (! channel.waitRequest (200) || ! ready)
                    continue;

                auto* l = channel.get();
                const int n = juce::jlimit (0, Sandbox::maxBlock, (int) l->numSamples);
                const int channels = juce::jlimit (1, Sandbox::maxChannels,
                                                   juce::jmax ((int) l->numIn, (int) l->numOut, plugin->getTotalNumInputChannels(),
                                                               plugin->getTotalNumOutputChannels()));
                float* pointers[Sandbox::maxChannels];

                for (int ch = 0; ch < channels; ++ch)
                {
                    pointers[ch] = l->audio[ch];

                    if (ch >= l->numIn)
                        juce::FloatVectorOperations::clear (pointers[ch], n);
                }

                buffer.setDataToReferTo (pointers, channels, n);

                // Parameter changes from ToneMatic.
                auto& params = plugin->getParameters();
                const int numParams = juce::jmin (params.size(), Sandbox::maxParams);

                for (int i = 0; i < numParams; ++i)
                    if (l->paramInSeq[i] != lastInSeq[(size_t) i])
                    {
                        lastInSeq[(size_t) i] = l->paramInSeq[i];
                        lastOut[(size_t) i] = l->paramIn[i];

                        // Set on the message thread, as a host's own controls would: some
                        // VST3s (DPF's) take values only through their edit controller.
                        juce::MessageManager::callAsync ([this, i, v = l->paramIn[i]]
                        {
                            if (plugin != nullptr && juce::isPositiveAndBelow (i, plugin->getParameters().size()))
                            {
                                auto* param = plugin->getParameters()[i];
                                param->beginChangeGesture();
                                param->setValueNotifyingHost (v);
                                param->endChangeGesture();
                            }
                        });
                    }

                // The right copy follows the left one's parameters.
                if (right != nullptr)
                {
                    auto& rp = right->getParameters();

                    for (int i = 0; i < juce::jmin (numParams, rp.size()); ++i)
                        if (rp[i]->getValue() != params[i]->getValue())
                            rp[i]->setValue (params[i]->getValue());
                }

                midi.clear();

                for (int i = 0; i < juce::jlimit (0, Sandbox::maxMidi, (int) l->numMidi); ++i)
                    midi.addEvent (l->midi[i].bytes, juce::jlimit (1, 3, (int) l->midi[i].size), juce::jlimit (0, juce::jmax (0, n - 1), (int) l->midi[i].sample));

                {
                    const juce::ScopedLock sl (processLock);
                    static int traced = 0;
                    if (traced < 3) trace ("process block " + juce::String (++traced));

                    if (right != nullptr && channels >= 2)
                    {
                        // Each side through its own copy (each sized for its own buses).
                        const int perCopy = juce::jmax (1, plugin->getTotalNumInputChannels(), plugin->getTotalNumOutputChannels());
                        juce::AudioBuffer<float> left (perCopy, n), rightSide (perCopy, n);
                        left.clear();
                        rightSide.clear();
                        left.copyFrom (0, 0, l->audio[0], n);
                        rightSide.copyFrom (0, 0, l->audio[1], n);
                        juce::MidiBuffer noMidi;
                        plugin->processBlock (left, midi);
                        right->processBlock (rightSide, noMidi);
                        juce::FloatVectorOperations::copy (l->audio[0], left.getReadPointer (0), n);
                        juce::FloatVectorOperations::copy (l->audio[1], rightSide.getReadPointer (0), n);
                    }
                    else
                    {
                        plugin->processBlock (buffer, midi);
                    }
                }

                // Changes made in the plugin's own window, back to ToneMatic.
                for (int i = 0; i < numParams; ++i)
                    if (auto v = params[i]->getValue(); std::abs (v - lastOut[(size_t) i]) > 1.0e-6f)
                    {
                        lastOut[(size_t) i] = v;
                        l->paramOut[i] = v;
                        ++l->paramOutSeq[i];
                    }

                l->numMidi = 0;
                channel.signalDone();
            }
        }
    };

    class HostApp : public juce::JUCEApplication
    {
    public:
        const juce::String getApplicationName() override       { return "TonematicPluginHost"; }
        const juce::String getApplicationVersion() override    { return "1.0"; }
        bool moreThanOneInstanceAllowed() override             { return true; }

        void initialise (const juce::String& commandLine) override
        {
            // --scan <format> <file or identifier> <out.xml>: ToneMatic's plugin
            // scan, one plugin per run, so a plugin that crashes while being
            // scanned takes only this process down. Writes what it found.
            auto args = juce::StringArray::fromTokens (commandLine, true);

            for (auto& a : args)
                a = a.unquoted();

            if (args.size() >= 4 && args[0] == "--scan")
            {
                // Once the message loop runs: a plugin's licence / first-run
                // dialog needs it, and can stay up until the user deals with it.
                juce::MessageManager::callAsync ([this, args] { scan (args); });
                return;
            }

            host = std::make_unique<Host>();

            if (! host->initialiseFromCommandLine (commandLine, Sandbox::workerId, 0))
            {
                host.reset();
                quit();   // started by hand: nothing to do
            }
        }

        void shutdown() override   { host.reset(); }

        void scan (const juce::StringArray& args)
        {
            juce::AudioPluginFormatManager formats;
            juce::addDefaultFormatsToManager (formats);
            formats.addFormat (new ClapPluginFormat());
            juce::XmlElement found ("SCAN");

            for (auto* format : formats.getFormats())
                if (format->getName() == args[1])
                {
                    juce::OwnedArray<juce::PluginDescription> types;
                    format->findAllTypesForFile (types, args[2]);

                    for (auto* t : types)
                        found.addChildElement (t->createXml().release());
                }

            found.writeTo (juce::File (args[3]));
            setApplicationReturnValue (0);
            quit();
        }

    private:
        std::unique_ptr<Host> host;
    };
}

START_JUCE_APPLICATION (HostApp)
