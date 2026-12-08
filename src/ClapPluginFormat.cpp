#include "ClapPluginFormat.h"

#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
 #pragma comment (lib, "user32.lib")
#endif

#include <clap/clap.h>

namespace
{
    //==============================================================================
    // A loaded .clap file: its entry point, initialised once, shared by every
    // plugin made from it, deinitialised and unloaded when the last one goes.
    struct ClapModule : juce::ReferenceCountedObject
    {
        using Ptr = juce::ReferenceCountedObjectPtr<ClapModule>;

        juce::File file;
        juce::DynamicLibrary library;
        const clap_plugin_entry* entry = nullptr;
        const clap_plugin_factory* factory = nullptr;

        ~ClapModule() override
        {
            if (entry != nullptr)
                entry->deinit();

            removeFromCache (this);
        }

        static Ptr load (const juce::File& f, juce::String& error)
        {
            const juce::ScopedLock sl (lock());

            for (auto* m : cache())
                if (m->file == f)
                    return m;

            Ptr m (new ClapModule());
            m->file = f;

            if (! m->library.open (f.getFullPathName()))
            {
                error = "couldn't load " + f.getFileName();
                return {};
            }

            m->entry = static_cast<const clap_plugin_entry*> (m->library.getFunction ("clap_entry"));

            if (m->entry == nullptr || ! clap_version_is_compatible (m->entry->clap_version))
            {
                m->entry = nullptr;
                error = f.getFileName() + " isn't a CLAP plugin this host can use";
                return {};
            }

            if (! m->entry->init (f.getFullPathName().toRawUTF8()))
            {
                m->entry = nullptr;
                error = f.getFileName() + " didn't start";
                return {};
            }

            m->factory = static_cast<const clap_plugin_factory*> (m->entry->get_factory (CLAP_PLUGIN_FACTORY_ID));

            if (m->factory == nullptr)
            {
                error = f.getFileName() + " has no plugins in it";
                return {};
            }

            cache().add (m.get());
            return m;
        }

    private:
        static juce::CriticalSection& lock()            { static juce::CriticalSection l; return l; }
        static juce::Array<ClapModule*>& cache()        { static juce::Array<ClapModule*> c; return c; }
        static void removeFromCache (ClapModule* m)     { const juce::ScopedLock sl (lock()); cache().removeFirstMatchingValue (m); }
    };

    // The file part and the CLAP id of a description's identifier ("path|id").
    juce::File fileOf (const juce::String& identifier)    { return juce::File (identifier.upToLastOccurrenceOf ("|", false, false).isEmpty() ? identifier : identifier.upToLastOccurrenceOf ("|", false, false)); }
    juce::String idOf (const juce::String& identifier)    { return identifier.containsChar ('|') ? identifier.fromLastOccurrenceOf ("|", false, false) : juce::String(); }

    bool hasFeature (const clap_plugin_descriptor& d, const char* feature)
    {
        if (d.features != nullptr)
            for (auto f = d.features; *f != nullptr; ++f)
                if (std::strcmp (*f, feature) == 0)
                    return true;

        return false;
    }

    juce::String categoryOf (const clap_plugin_descriptor& d)
    {
        if (hasFeature (d, CLAP_PLUGIN_FEATURE_INSTRUMENT))   return "Instrument";
        if (hasFeature (d, CLAP_PLUGIN_FEATURE_NOTE_EFFECT))  return "MIDI";
        if (hasFeature (d, CLAP_PLUGIN_FEATURE_COMPRESSOR) || hasFeature (d, CLAP_PLUGIN_FEATURE_LIMITER)) return "Dynamics";
        if (hasFeature (d, CLAP_PLUGIN_FEATURE_EQUALIZER))    return "EQ";
        if (hasFeature (d, CLAP_PLUGIN_FEATURE_REVERB))       return "Reverb";
        if (hasFeature (d, CLAP_PLUGIN_FEATURE_DELAY))        return "Delay";
        if (hasFeature (d, CLAP_PLUGIN_FEATURE_DISTORTION))   return "Distortion";
        if (hasFeature (d, CLAP_PLUGIN_FEATURE_FILTER))       return "Filter";
        return "Effect";
    }

    void describe (juce::PluginDescription& desc, const clap_plugin_descriptor& d, const juce::File& file)
    {
        desc.name = juce::String::fromUTF8 (d.name);
        desc.descriptiveName = d.description != nullptr ? juce::String::fromUTF8 (d.description) : desc.name;
        desc.pluginFormatName = ClapPluginFormat::formatName;
        desc.category = categoryOf (d);
        desc.manufacturerName = d.vendor != nullptr ? juce::String::fromUTF8 (d.vendor) : juce::String();
        desc.version = d.version != nullptr ? juce::String::fromUTF8 (d.version) : juce::String();
        desc.fileOrIdentifier = file.getFullPathName() + "|" + juce::String::fromUTF8 (d.id);
        desc.lastFileModTime = file.getLastModificationTime();
        desc.lastInfoUpdateTime = juce::Time::getCurrentTime();
        desc.uniqueId = desc.deprecatedUid = juce::String::fromUTF8 (d.id).hashCode();
        desc.isInstrument = hasFeature (d, CLAP_PLUGIN_FEATURE_INSTRUMENT);
        desc.numInputChannels = desc.isInstrument ? 0 : 2;
        desc.numOutputChannels = 2;
        desc.hasSharedContainer = false;
    }

    thread_local bool isAudioThread = false;

    //==============================================================================
    class ClapInstance;

    // A CLAP parameter as a JUCE one (0..1, mapped onto the plugin's range).
    class ClapParameter : public juce::AudioPluginInstance::HostedParameter
    {
    public:
        ClapParameter (ClapInstance& o, const clap_param_info& i) : owner (o), info (i)
        {
            value = (float) toNormalised (info.default_value);
        }

        double fromNormalised (float v) const   { return info.min_value + (info.max_value - info.min_value) * (double) v; }
        float toNormalised (double v) const     { return info.max_value > info.min_value ? (float) juce::jlimit (0.0, 1.0, (v - info.min_value) / (info.max_value - info.min_value)) : 0.0f; }

        float getValue() const override         { return value.load(); }
        void setValue (float newValue) override;
        float getDefaultValue() const override  { return toNormalised (info.default_value); }
        juce::String getName (int maximumLength) const override   { return juce::String::fromUTF8 (info.name).substring (0, maximumLength); }
        juce::String getLabel() const override  { return {}; }
        juce::String getText (float v, int maximumLength) const override;
        float getValueForText (const juce::String&) const override;
        int getNumSteps() const override
        {
            return (info.flags & CLAP_PARAM_IS_STEPPED) != 0 ? juce::jmax (2, (int) (info.max_value - info.min_value) + 1)
                                                            : juce::AudioProcessor::getDefaultNumParameterSteps();
        }
        bool isDiscrete() const override        { return (info.flags & CLAP_PARAM_IS_STEPPED) != 0; }
        bool isAutomatable() const override     { return (info.flags & CLAP_PARAM_IS_AUTOMATABLE) != 0; }
        juce::String getParameterID() const override   { return juce::String ((juce::int64) info.id); }

        // From the plugin (its own editor, a preset): no message back to it.
        void setFromPlugin (double plainValue)
        {
            const auto v = toNormalised (plainValue);

            if (std::abs (v - value.load()) > 1.0e-7f)
            {
                value = v;
                sendValueChangedMessageToListeners (v);
            }
        }

        ClapInstance& owner;
        clap_param_info info;
        std::atomic<float> value { 0.0f };
        std::atomic<bool> pending { false };   // changed here, still to tell the plugin
    };

    //==============================================================================
    class ClapInstance : public juce::AudioPluginInstance,
                         private juce::AsyncUpdater
    {
    public:
        static std::unique_ptr<ClapInstance> create (const juce::PluginDescription& desc, juce::String& error)
        {
            auto module = ClapModule::load (fileOf (desc.fileOrIdentifier), error);

            if (module == nullptr)
                return {};

            // Which of the file's plugins: by its id, else by the uniqueId hash.
            auto wanted = idOf (desc.fileOrIdentifier);
            const clap_plugin_descriptor* chosen = nullptr;

            for (uint32_t i = 0; i < module->factory->get_plugin_count (module->factory); ++i)
                if (auto* d = module->factory->get_plugin_descriptor (module->factory, i))
                    if ((wanted.isNotEmpty() && wanted == juce::String::fromUTF8 (d->id))
                        || (wanted.isEmpty() && juce::String::fromUTF8 (d->id).hashCode() == desc.uniqueId))
                        chosen = d;

            if (chosen == nullptr)
            {
                error = desc.name + " isn't in " + fileOf (desc.fileOrIdentifier).getFileName() + " any more";
                return {};
            }

            auto host = std::make_unique<Host>();
            const auto* plugin = module->factory->create_plugin (module->factory, &host->host, chosen->id);

            if (plugin == nullptr || ! plugin->init (plugin))
            {
                if (plugin != nullptr)
                    plugin->destroy (plugin);

                error = desc.name + " didn't start";
                return {};
            }

            return std::unique_ptr<ClapInstance> (new ClapInstance (module, std::move (host), plugin, *chosen, fileOf (desc.fileOrIdentifier)));
        }

        ~ClapInstance() override
        {
            *alive = false;
            cancelPendingUpdate();
            deactivate();
            plugin->destroy (plugin);
            host->owner = nullptr;
        }

        //==============================================================================
        const clap_plugin* getPlugin() const noexcept     { return plugin; }
        const clap_plugin_params* getParamsExt() const   { return params; }

        const juce::String getName() const override       { return juce::String::fromUTF8 (descriptor.name); }

        void fillInPluginDescription (juce::PluginDescription& d) const override
        {
            describe (d, descriptor, file);
            d.numInputChannels = getTotalNumInputChannels();
            d.numOutputChannels = getTotalNumOutputChannels();
        }

        void prepareToPlay (double sampleRate, int maxBlock) override
        {
            deactivate();
            rate = sampleRate;
            blockSize = juce::jmax (1, maxBlock);

            // Room for every port's channels, and the events of a block.
            scratchIn.setSize (juce::jmax (1, totalPortChannels (true)), blockSize);
            scratchOut.setSize (juce::jmax (1, totalPortChannels (false)), blockSize);
            inEvents.reserve (4096);
            outEvents.reserve (4096);

            if (plugin->activate (plugin, rate, 1, (uint32_t) blockSize))
            {
                active = true;
                processing = false;
            }

            refreshLatency();
        }

        void releaseResources() override   { deactivate(); }

        double getTailLengthSeconds() const override
        {
            if (tail != nullptr && rate > 0.0)
            {
                const auto frames = tail->get (plugin);
                return frames >= INT32_MAX ? 3600.0 : frames / rate;
            }

            return 0.0;
        }

        bool acceptsMidi() const override      { return numNotePorts (true) > 0; }
        bool producesMidi() const override     { return numNotePorts (false) > 0; }
        bool hasEditor() const override        { return gui != nullptr && gui->is_api_supported (plugin, CLAP_WINDOW_API_WIN32, false); }
        juce::AudioProcessorEditor* createEditor() override;

        int getNumPrograms() override                               { return 1; }
        int getCurrentProgram() override                            { return 0; }
        void setCurrentProgram (int) override                       {}
        const juce::String getProgramName (int) override            { return {}; }
        void changeProgramName (int, const juce::String&) override  {}

        void getStateInformation (juce::MemoryBlock& dest) override
        {
            if (state == nullptr)
                return;

            dest.reset();
            clap_ostream stream { &dest, [] (const clap_ostream* s, const void* data, uint64_t size) -> int64_t
            {
                static_cast<juce::MemoryBlock*> (s->ctx)->append (data, (size_t) size);
                return (int64_t) size;
            } };

            state->save (plugin, &stream);
        }

        void setStateInformation (const void* data, int size) override
        {
            if (state == nullptr || data == nullptr || size <= 0)
                return;

            juce::MemoryInputStream in (data, (size_t) size, false);
            clap_istream stream { &in, [] (const clap_istream* s, void* buffer, uint64_t size) -> int64_t
            {
                return static_cast<juce::MemoryInputStream*> (s->ctx)->read (buffer, (int) size);
            } };

            state->load (plugin, &stream);
            readAllParameterValues();
        }

        //==============================================================================
        void processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi) override
        {
            const juce::ScopedValueSetter<bool> audioThread (isAudioThread, true);
            const int n = buffer.getNumSamples();

            if (! active || n <= 0)
            {
                buffer.clear();
                return;
            }

            if (! processing)
                processing = plugin->start_processing (plugin);

            for (int done = 0; done < n;)
            {
                const int chunk = juce::jmin (n - done, blockSize);
                processChunk (buffer, done, chunk, midi);
                done += chunk;
            }
        }

        using juce::AudioPluginInstance::processBlock;

        // From a ClapParameter (automation, a knob): told to the plugin in the next block,
        // or now if it isn't playing.
        void parameterChangedByHost()
        {
            anyPending = true;

            if (! processing && params != nullptr && juce::MessageManager::existsAndIsCurrentThread())
                flushParameters();
        }

        juce::String valueToText (const ClapParameter& p, double plain) const
        {
            char text[256] = {};

            if (params != nullptr && params->value_to_text (plugin, p.info.id, plain, text, sizeof (text)))
                return juce::String::fromUTF8 (text);

            return juce::String (plain, 2);
        }

        bool textToValue (const ClapParameter& p, const juce::String& text, double& plain) const
        {
            return params != nullptr && params->text_to_value (plugin, p.info.id, text.toRawUTF8(), &plain);
        }

        //==============================================================================
        // The editor's side.
        const clap_plugin_gui* gui = nullptr;
        std::function<void (int, int)> onResizeRequest;
        std::shared_ptr<bool> alive = std::make_shared<bool> (true);   // (for calls back from the plugin, later)

    private:
        struct Host;

        juce::ReferenceCountedObjectPtr<ClapModule> module;
        std::unique_ptr<Host> host;
        const clap_plugin* plugin;
        const clap_plugin_descriptor& descriptor;
        juce::File file;

        const clap_plugin_params* params = nullptr;
        const clap_plugin_state* state = nullptr;
        const clap_plugin_latency* latency = nullptr;
        const clap_plugin_tail* tail = nullptr;
        const clap_plugin_audio_ports* audioPorts = nullptr;
        const clap_plugin_note_ports* notePorts = nullptr;

        double rate = 48000.0;
        int blockSize = 512;
        bool active = false;
        std::atomic<bool> processing { false }, anyPending { false }, restartWanted { false }, rescanWanted { false };
        int64_t steadyTime = 0;

        juce::AudioBuffer<float> scratchIn, scratchOut;
        std::vector<clap_audio_buffer> inBuffers, outBuffers;
        std::vector<float*> inPointers, outPointers;
        std::unordered_map<clap_id, ClapParameter*> paramsById;

        // A block's events, in time order (any CLAP event fits in this union).
        union Event
        {
            clap_event_header header;
            clap_event_note note;
            clap_event_midi midi;
            clap_event_param_value param;
            clap_event_param_gesture gesture;
        };

        std::vector<Event> inEvents, outEvents;
        clap_event_transport transport {};

        //==============================================================================
        ClapInstance (ClapModule::Ptr m, std::unique_ptr<Host> h, const clap_plugin* p, const clap_plugin_descriptor& d, const juce::File& f)
            : AudioPluginInstance (busesFor (p)), module (m), host (std::move (h)), plugin (p), descriptor (d), file (f)
        {
            host->owner = this;
            params      = static_cast<const clap_plugin_params*>      (plugin->get_extension (plugin, CLAP_EXT_PARAMS));
            state       = static_cast<const clap_plugin_state*>       (plugin->get_extension (plugin, CLAP_EXT_STATE));
            latency     = static_cast<const clap_plugin_latency*>     (plugin->get_extension (plugin, CLAP_EXT_LATENCY));
            tail        = static_cast<const clap_plugin_tail*>        (plugin->get_extension (plugin, CLAP_EXT_TAIL));
            audioPorts  = static_cast<const clap_plugin_audio_ports*> (plugin->get_extension (plugin, CLAP_EXT_AUDIO_PORTS));
            notePorts   = static_cast<const clap_plugin_note_ports*>  (plugin->get_extension (plugin, CLAP_EXT_NOTE_PORTS));
            gui         = static_cast<const clap_plugin_gui*>         (plugin->get_extension (plugin, CLAP_EXT_GUI));

            if (params != nullptr)
            {
                for (uint32_t i = 0; i < params->count (plugin); ++i)
                {
                    clap_param_info info {};

                    if (! params->get_info (plugin, i, &info) || (info.flags & CLAP_PARAM_IS_HIDDEN) != 0)
                        continue;

                    auto* p = new ClapParameter (*this, info);
                    paramsById[info.id] = p;
                    addHostedParameter (std::unique_ptr<HostedParameter> (p));
                }

                readAllParameterValues();
            }
        }

        // The main input and output's channels (a plugin with none: an instrument or a MIDI effect).
        static BusesProperties busesFor (const clap_plugin* p)
        {
            auto* ports = static_cast<const clap_plugin_audio_ports*> (p->get_extension (p, CLAP_EXT_AUDIO_PORTS));
            int ins = 0, outs = 0;

            if (ports != nullptr)
            {
                clap_audio_port_info info {};

                if (ports->count (p, true) > 0 && ports->get (p, 0, true, &info))    ins = (int) info.channel_count;
                if (ports->count (p, false) > 0 && ports->get (p, 0, false, &info))  outs = (int) info.channel_count;
            }

            BusesProperties b;

            if (ins > 0)  b = b.withInput ("Input", juce::AudioChannelSet::canonicalChannelSet (ins), true);
            if (outs > 0) b = b.withOutput ("Output", juce::AudioChannelSet::canonicalChannelSet (outs), true);

            return b;
        }

        int numAudioPorts (bool input) const   { return audioPorts != nullptr ? (int) audioPorts->count (plugin, input) : 0; }
        int numNotePorts (bool input) const    { return notePorts != nullptr ? (int) notePorts->count (plugin, input) : 0; }

        int portChannels (bool input, int index) const
        {
            clap_audio_port_info info {};
            return audioPorts != nullptr && audioPorts->get (plugin, (uint32_t) index, input, &info) ? (int) info.channel_count : 0;
        }

        int totalPortChannels (bool input) const
        {
            int total = 0;

            for (int i = 0; i < numAudioPorts (input); ++i)
                total += portChannels (input, i);

            return total;
        }

        bool notesAsMidi() const
        {
            clap_note_port_info info {};
            return notePorts != nullptr && notePorts->count (plugin, true) > 0 && notePorts->get (plugin, 0, true, &info)
                    && (info.preferred_dialect == CLAP_NOTE_DIALECT_MIDI || (info.supported_dialects & CLAP_NOTE_DIALECT_CLAP) == 0);
        }

        void deactivate()
        {
            if (processing)
            {
                plugin->stop_processing (plugin);
                processing = false;
            }

            if (active)
            {
                plugin->deactivate (plugin);
                active = false;
            }
        }

        void refreshLatency()
        {
            if (latency != nullptr && active)
                setLatencySamples ((int) latency->get (plugin));
        }

        void readAllParameterValues()
        {
            if (params == nullptr)
                return;

            for (auto& [id, p] : paramsById)
            {
                double v = 0.0;

                if (params->get_value (plugin, id, &v))
                    p->setFromPlugin (v);
            }
        }

        //==============================================================================
        void processChunk (juce::AudioBuffer<float>& buffer, int start, int n, juce::MidiBuffer& midi)
        {
            // Audio: every port the plugin has, the main ones from the track.
            const int bufferChannels = buffer.getNumChannels();
            const int ins = numAudioPorts (true), outs = numAudioPorts (false);
            inBuffers.resize ((size_t) ins);
            outBuffers.resize ((size_t) outs);
            inPointers.resize ((size_t) juce::jmax (1, totalPortChannels (true)));
            outPointers.resize ((size_t) juce::jmax (1, totalPortChannels (false)));

            int used = 0;

            for (int port = 0; port < ins; ++port)
            {
                const int chans = portChannels (true, port);

                for (int c = 0; c < chans; ++c, ++used)
                {
                    auto* d = scratchIn.getWritePointer (used);

                    if (port == 0 && c < bufferChannels)
                        juce::FloatVectorOperations::copy (d, buffer.getReadPointer (c, start), n);
                    else
                        juce::FloatVectorOperations::clear (d, n);

                    inPointers[(size_t) used] = d;
                }

                inBuffers[(size_t) port] = { inPointers.data() + used - chans, nullptr, (uint32_t) chans, 0, 0 };
            }

            used = 0;

            for (int port = 0; port < outs; ++port)
            {
                const int chans = portChannels (false, port);

                for (int c = 0; c < chans; ++c, ++used)
                {
                    auto* d = scratchOut.getWritePointer (used);
                    juce::FloatVectorOperations::clear (d, n);
                    outPointers[(size_t) used] = d;
                }

                outBuffers[(size_t) port] = { outPointers.data() + used - chans, nullptr, (uint32_t) chans, 0, 0 };
            }

            // Events: parameter changes first, then the MIDI of this stretch, in time order.
            inEvents.clear();
            outEvents.clear();
            addPendingParameters();

            const bool asMidi = notesAsMidi();

            for (const auto meta : midi)
            {
                if (meta.samplePosition < start || meta.samplePosition >= start + n)
                    continue;

                const auto m = meta.getMessage();
                const auto time = (uint32_t) (meta.samplePosition - start);
                Event e {};

                if (! asMidi && (m.isNoteOn() || m.isNoteOff()))
                {
                    e.note.header = { sizeof (clap_event_note), time, CLAP_CORE_EVENT_SPACE_ID,
                                      (uint16_t) (m.isNoteOn() ? CLAP_EVENT_NOTE_ON : CLAP_EVENT_NOTE_OFF), 0 };
                    e.note.note_id = -1;
                    e.note.port_index = 0;
                    e.note.channel = (int16_t) (m.getChannel() - 1);
                    e.note.key = (int16_t) m.getNoteNumber();
                    e.note.velocity = m.getFloatVelocity();
                }
                else if (m.getRawDataSize() <= 3)
                {
                    e.midi.header = { sizeof (clap_event_midi), time, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_MIDI, 0 };
                    e.midi.port_index = 0;

                    for (int i = 0; i < m.getRawDataSize(); ++i)
                        e.midi.data[i] = m.getRawData()[i];
                }
                else
                {
                    continue;   // (sysex isn't passed on)
                }

                inEvents.push_back (e);
            }

            std::stable_sort (inEvents.begin(), inEvents.end(), [] (const Event& a, const Event& b) { return a.header.time < b.header.time; });

            clap_input_events in { this,
                                   [] (const clap_input_events* l) -> uint32_t { return (uint32_t) static_cast<ClapInstance*> (l->ctx)->inEvents.size(); },
                                   [] (const clap_input_events* l, uint32_t i) -> const clap_event_header* { return &static_cast<ClapInstance*> (l->ctx)->inEvents[i].header; } };
            clap_output_events out { this, [] (const clap_output_events* l, const clap_event_header* e) -> bool
            {
                auto* self = static_cast<ClapInstance*> (l->ctx);

                if (e->size > sizeof (Event) || self->outEvents.size() >= self->outEvents.capacity())
                    return false;

                Event copy {};
                std::memcpy (&copy, e, e->size);
                self->outEvents.push_back (copy);
                return true;
            } };

            fillTransport();

            clap_process process {};
            process.steady_time = steadyTime;
            process.frames_count = (uint32_t) n;
            process.transport = &transport;
            process.audio_inputs = inBuffers.data();
            process.audio_inputs_count = (uint32_t) ins;
            process.audio_outputs = outBuffers.data();
            process.audio_outputs_count = (uint32_t) outs;
            process.in_events = &in;
            process.out_events = &out;

            const auto status = plugin->process (plugin, &process);
            steadyTime += n;

            // The main output back to the track (an error: silence).
            for (int c = 0; c < bufferChannels; ++c)
            {
                if (status != CLAP_PROCESS_ERROR && outs > 0 && c < portChannels (false, 0))
                    buffer.copyFrom (c, start, scratchOut, c, 0, n);
                else
                    buffer.clear (c, start, n);
            }

            handleOutputEvents (midi, start);
        }

        void addPendingParameters()
        {
            if (! anyPending.exchange (false))
                return;

            for (auto& [id, p] : paramsById)
                if (p->pending.exchange (false))
                {
                    Event e {};
                    e.param.header = { sizeof (clap_event_param_value), 0, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_PARAM_VALUE, 0 };
                    e.param.param_id = id;
                    e.param.cookie = p->info.cookie;
                    e.param.note_id = -1;
                    e.param.port_index = -1;
                    e.param.channel = -1;
                    e.param.key = -1;
                    e.param.value = p->fromNormalised (p->getValue());

                    if (inEvents.size() < inEvents.capacity())
                        inEvents.push_back (e);
                    else
                        p->pending = anyPending = true;   // (next block)
                }
        }

        void handleOutputEvents (juce::MidiBuffer& midi, int start)
        {
            for (auto& e : outEvents)
            {
                if (e.header.space_id != CLAP_CORE_EVENT_SPACE_ID)
                    continue;

                switch (e.header.type)
                {
                    case CLAP_EVENT_PARAM_VALUE:
                        if (auto it = paramsById.find (e.param.param_id); it != paramsById.end())
                            it->second->setFromPlugin (e.param.value);
                        break;

                    case CLAP_EVENT_PARAM_GESTURE_BEGIN:
                    case CLAP_EVENT_PARAM_GESTURE_END:
                        if (auto it = paramsById.find (e.gesture.param_id); it != paramsById.end())
                        {
                            if (e.header.type == CLAP_EVENT_PARAM_GESTURE_BEGIN) it->second->beginChangeGesture();
                            else                                                  it->second->endChangeGesture();
                        }
                        break;

                    case CLAP_EVENT_NOTE_ON:
                    case CLAP_EVENT_NOTE_OFF:
                        if (producesMidi())
                            midi.addEvent (e.header.type == CLAP_EVENT_NOTE_ON
                                             ? juce::MidiMessage::noteOn (juce::jlimit (1, 16, e.note.channel + 1), juce::jlimit (0, 127, (int) e.note.key), (float) e.note.velocity)
                                             : juce::MidiMessage::noteOff (juce::jlimit (1, 16, e.note.channel + 1), juce::jlimit (0, 127, (int) e.note.key), (float) e.note.velocity),
                                           start + (int) e.header.time);
                        break;

                    case CLAP_EVENT_MIDI:
                        if (producesMidi())
                            midi.addEvent (juce::MidiMessage (e.midi.data[0], e.midi.data[1], e.midi.data[2]), start + (int) e.header.time);
                        break;

                    default:
                        break;
                }
            }
        }

        void fillTransport()
        {
            transport = {};
            transport.header = { sizeof (clap_event_transport), 0, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_TRANSPORT, 0 };

            auto* playHead = getPlayHead();
            auto pos = playHead != nullptr ? playHead->getPosition() : juce::Optional<juce::AudioPlayHead::PositionInfo>();

            if (! pos.hasValue())
                return;

            if (auto bpm = pos->getBpm())
            {
                transport.flags |= CLAP_TRANSPORT_HAS_TEMPO;
                transport.tempo = *bpm;
            }

            if (auto beats = pos->getPpqPosition())
            {
                transport.flags |= CLAP_TRANSPORT_HAS_BEATS_TIMELINE;
                transport.song_pos_beats = (clap_beattime) std::llround (*beats * (double) CLAP_BEATTIME_FACTOR);

                if (auto bar = pos->getPpqPositionOfLastBarStart())
                    transport.bar_start = (clap_beattime) std::llround (*bar * (double) CLAP_BEATTIME_FACTOR);

                if (auto barCount = pos->getBarCount())
                    transport.bar_number = (int32_t) *barCount;
            }

            if (auto seconds = pos->getTimeInSeconds())
            {
                transport.flags |= CLAP_TRANSPORT_HAS_SECONDS_TIMELINE;
                transport.song_pos_seconds = (clap_sectime) std::llround (*seconds * (double) CLAP_SECTIME_FACTOR);
            }

            if (auto sig = pos->getTimeSignature())
            {
                transport.flags |= CLAP_TRANSPORT_HAS_TIME_SIGNATURE;
                transport.tsig_num = (uint16_t) sig->numerator;
                transport.tsig_denom = (uint16_t) sig->denominator;
            }

            if (pos->getIsPlaying())    transport.flags |= CLAP_TRANSPORT_IS_PLAYING;
            if (pos->getIsRecording())  transport.flags |= CLAP_TRANSPORT_IS_RECORDING;
            if (pos->getIsLooping())    transport.flags |= CLAP_TRANSPORT_IS_LOOP_ACTIVE;
        }

        // Parameters changed while it isn't playing: told to it now, on the message thread.
        void flushParameters()
        {
            inEvents.clear();
            outEvents.clear();
            addPendingParameters();

            clap_input_events in { this,
                                   [] (const clap_input_events* l) -> uint32_t { return (uint32_t) static_cast<ClapInstance*> (l->ctx)->inEvents.size(); },
                                   [] (const clap_input_events* l, uint32_t i) -> const clap_event_header* { return &static_cast<ClapInstance*> (l->ctx)->inEvents[i].header; } };
            clap_output_events out { this, [] (const clap_output_events* l, const clap_event_header* e) -> bool
            {
                auto* self = static_cast<ClapInstance*> (l->ctx);

                if (e->size > sizeof (Event))
                    return false;

                Event copy {};
                std::memcpy (&copy, e, e->size);
                self->outEvents.push_back (copy);
                return true;
            } };

            params->flush (plugin, &in, &out);
            juce::MidiBuffer ignored;
            handleOutputEvents (ignored, 0);
        }

        // Asked for from any thread by the plugin: done on the message thread.
        void handleAsyncUpdate() override
        {
            if (rescanWanted.exchange (false))
                readAllParameterValues();

            if (restartWanted.exchange (false) && active)
            {
                const auto r = rate;
                const auto b = blockSize;
                prepareToPlay (r, b);
            }

            refreshLatency();

            if (! processing && anyPending.load() && params != nullptr)
                flushParameters();

            if (mainThreadCallbackWanted.exchange (false))
                plugin->on_main_thread (plugin);
        }

        std::atomic<bool> mainThreadCallbackWanted { false };

        //==============================================================================
        // What the plugin can ask of the host.
        struct Host
        {
            ClapInstance* owner = nullptr;
            clap_host host;
            clap_host_params hostParams;
            clap_host_latency hostLatency;
            clap_host_state hostState;
            clap_host_gui hostGui;
            clap_host_thread_check threadCheck;
            clap_host_log log;
            clap_host_tail hostTail;

            static ClapInstance* ownerOf (const clap_host* h)   { return static_cast<Host*> (h->host_data)->owner; }

            Host()
            {
                host.clap_version = CLAP_VERSION;
                host.host_data = this;
                host.name = "ToneMatic";
                host.vendor = "ATIJ 666 Studio";
                host.url = "";
                host.version = "1.0";
                host.get_extension = [] (const clap_host* h, const char* id) -> const void*
                {
                    auto* self = static_cast<Host*> (h->host_data);
                    if (std::strcmp (id, CLAP_EXT_PARAMS) == 0)        return &self->hostParams;
                    if (std::strcmp (id, CLAP_EXT_LATENCY) == 0)       return &self->hostLatency;
                    if (std::strcmp (id, CLAP_EXT_STATE) == 0)         return &self->hostState;
                    if (std::strcmp (id, CLAP_EXT_GUI) == 0)           return &self->hostGui;
                    if (std::strcmp (id, CLAP_EXT_THREAD_CHECK) == 0)  return &self->threadCheck;
                    if (std::strcmp (id, CLAP_EXT_LOG) == 0)           return &self->log;
                    if (std::strcmp (id, CLAP_EXT_TAIL) == 0)          return &self->hostTail;
                    return nullptr;
                };
                host.request_restart = [] (const clap_host* h)   { if (auto* o = ownerOf (h)) { o->restartWanted = true; o->triggerAsyncUpdate(); } };
                host.request_process = [] (const clap_host*) {};   // (the graph always processes)
                host.request_callback = [] (const clap_host* h)  { if (auto* o = ownerOf (h)) { o->mainThreadCallbackWanted = true; o->triggerAsyncUpdate(); } };

                hostParams.rescan = [] (const clap_host* h, clap_param_rescan_flags) { if (auto* o = ownerOf (h)) { o->rescanWanted = true; o->triggerAsyncUpdate(); } };
                hostParams.clear = [] (const clap_host*, clap_id, clap_param_clear_flags) {};
                hostParams.request_flush = [] (const clap_host* h) { if (auto* o = ownerOf (h)) { o->anyPending = true; o->triggerAsyncUpdate(); } };

                hostLatency.changed = [] (const clap_host* h)    { if (auto* o = ownerOf (h)) o->triggerAsyncUpdate(); };
                hostTail.changed = [] (const clap_host*) {};
                hostState.mark_dirty = [] (const clap_host* h)   { if (auto* o = ownerOf (h)) o->updateHostDisplay (ChangeDetails().withNonParameterStateChanged (true)); };

                hostGui.resize_hints_changed = [] (const clap_host*) {};
                hostGui.request_resize = [] (const clap_host* h, uint32_t w, uint32_t hh) -> bool
                {
                    auto* o = ownerOf (h);

                    if (o == nullptr || o->onResizeRequest == nullptr)
                        return false;

                    juce::MessageManager::callAsync ([o, w, hh, alive = o->alive]
                    {
                        if (*alive && o->onResizeRequest != nullptr)
                            o->onResizeRequest ((int) w, (int) hh);
                    });
                    return true;
                };
                hostGui.request_show = [] (const clap_host*) -> bool { return false; };
                hostGui.request_hide = [] (const clap_host*) -> bool { return false; };
                hostGui.closed = [] (const clap_host*, bool) {};

                threadCheck.is_main_thread = [] (const clap_host*) -> bool { return juce::MessageManager::existsAndIsCurrentThread(); };
                threadCheck.is_audio_thread = [] (const clap_host*) -> bool { return isAudioThread; };

                log.log = [] (const clap_host*, clap_log_severity severity, const char* msg)
                {
                    if (severity >= CLAP_LOG_ERROR && msg != nullptr)
                        DBG ("CLAP: " << msg);
                };
            }
        };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ClapInstance)
    };

    void ClapParameter::setValue (float newValue)
    {
        value = juce::jlimit (0.0f, 1.0f, newValue);
        pending = true;
        owner.parameterChangedByHost();
    }

    juce::String ClapParameter::getText (float v, int maximumLength) const
    {
        return owner.valueToText (*this, fromNormalised (v)).substring (0, maximumLength);
    }

    float ClapParameter::getValueForText (const juce::String& text) const
    {
        double plain = 0.0;
        return owner.textToValue (*this, text, plain) ? toNormalised (plain) : getValue();
    }

    //==============================================================================
    // The plugin's own window, embedded: a child window it draws into.
    class ClapEditor : public juce::AudioProcessorEditor
    {
    public:
        explicit ClapEditor (ClapInstance& p) : AudioProcessorEditor (p), instance (p), plugin (p.getPlugin()), gui (p.gui)
        {
           #if JUCE_WINDOWS
            if (gui == nullptr || ! gui->create (plugin, CLAP_WINDOW_API_WIN32, false))
            {
                setSize (360, 80);
                return;
            }

            created = true;
            uint32_t w = 600, h = 400;
            gui->get_size (plugin, &w, &h);

            container = CreateWindowExW (0, L"STATIC", L"", WS_POPUP | WS_CLIPCHILDREN | WS_CLIPSIBLINGS, 0, 0, (int) w, (int) h,
                                         nullptr, nullptr, GetModuleHandleW (nullptr), nullptr);
            clap_window window {};
            window.api = CLAP_WINDOW_API_WIN32;
            window.win32 = container;
            gui->set_parent (plugin, &window);
            gui->show (plugin);

            embedded.setHWND (container);
            addAndMakeVisible (embedded);
            setPhysicalSize ((int) w, (int) h);

            instance.onResizeRequest = [this] (int nw, int nh) { setPhysicalSize (nw, nh); };
            resizable = gui->can_resize (plugin);
            setResizable (resizable, false);
           #else
            setSize (360, 80);
           #endif
        }

        ~ClapEditor() override
        {
            instance.onResizeRequest = nullptr;

           #if JUCE_WINDOWS
            embedded.setHWND (nullptr);

            if (created)
            {
                gui->hide (plugin);
                gui->destroy (plugin);
            }

            if (container != nullptr)
                DestroyWindow (container);
           #endif

            instance.editorBeingDeleted (this);
        }

        void paint (juce::Graphics& g) override
        {
            if (! created)
            {
                g.fillAll (juce::Colour (0xff2b2b2b));
                g.setColour (juce::Colours::lightgrey);
                g.drawText ("This CLAP plugin has no window ToneMatic can show.", getLocalBounds(), juce::Justification::centred);
            }
        }

        void resized() override
        {
           #if JUCE_WINDOWS
            embedded.setBounds (getLocalBounds());

            // Resized here (the window's corner): the plugin agrees a size and takes it.
            if (created && resizable && ! settingSize)
            {
                const auto scale = physicalScale();
                auto w = (uint32_t) juce::roundToInt (getWidth() * scale), h = (uint32_t) juce::roundToInt (getHeight() * scale);

                if (gui->adjust_size (plugin, &w, &h))
                    gui->set_size (plugin, w, h);
            }
           #endif
        }

    private:
        ClapInstance& instance;
        const clap_plugin* plugin;
        const clap_plugin_gui* gui;
        bool created = false, resizable = false, settingSize = false;
       #if JUCE_WINDOWS
        HWND container = nullptr;
        juce::HWNDComponent embedded;
       #endif

        // Windows plugins size themselves in physical pixels.
        double physicalScale() const
        {
            if (auto* d = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay())
                return d->scale * juce::Desktop::getInstance().getGlobalScaleFactor();

            return 1.0;
        }

        void setPhysicalSize (int w, int h)
        {
            const juce::ScopedValueSetter<bool> svs (settingSize, true);
            const auto scale = physicalScale();
            setSize (juce::jmax (40, juce::roundToInt (w / scale)), juce::jmax (30, juce::roundToInt (h / scale)));
           #if JUCE_WINDOWS
            if (created)
                gui->set_size (plugin, (uint32_t) w, (uint32_t) h);
           #endif
        }
    };

    juce::AudioProcessorEditor* ClapInstance::createEditor()
    {
        return hasEditor() ? new ClapEditor (*this) : nullptr;
    }
}

//==============================================================================
void ClapPluginFormat::findAllTypesForFile (juce::OwnedArray<juce::PluginDescription>& results, const juce::String& fileOrIdentifier)
{
    juce::String error;
    const auto file = fileOf (fileOrIdentifier);
    auto module = ClapModule::load (file, error);

    if (module == nullptr)
        return;

    const auto wanted = idOf (fileOrIdentifier);

    for (uint32_t i = 0; i < module->factory->get_plugin_count (module->factory); ++i)
        if (auto* d = module->factory->get_plugin_descriptor (module->factory, i))
            if (wanted.isEmpty() || wanted == juce::String::fromUTF8 (d->id))
            {
                auto* desc = results.add (new juce::PluginDescription());
                describe (*desc, *d, file);
            }
}

bool ClapPluginFormat::fileMightContainThisPluginType (const juce::String& fileOrIdentifier)
{
    return fileOf (fileOrIdentifier).hasFileExtension (".clap");
}

juce::String ClapPluginFormat::getNameOfPluginFromIdentifier (const juce::String& fileOrIdentifier)
{
    return fileOf (fileOrIdentifier).getFileNameWithoutExtension();
}

bool ClapPluginFormat::doesPluginStillExist (const juce::PluginDescription& desc)
{
    return fileOf (desc.fileOrIdentifier).exists();
}

juce::StringArray ClapPluginFormat::searchPathsForPlugins (const juce::FileSearchPath& paths, bool recursive, bool)
{
    juce::StringArray found;

    for (int i = 0; i < paths.getNumPaths(); ++i)
        for (const auto& entry : juce::RangedDirectoryIterator (paths[i], recursive, "*.clap", juce::File::findFilesAndDirectories))
            found.addIfNotAlreadyThere (entry.getFile().getFullPathName());

    return found;
}

juce::FileSearchPath ClapPluginFormat::getDefaultLocationsToSearch()
{
    juce::FileSearchPath paths;
   #if JUCE_WINDOWS
    paths.add (juce::File (juce::SystemStats::getEnvironmentVariable ("COMMONPROGRAMFILES", "C:\\Program Files\\Common Files")).getChildFile ("CLAP"));
    paths.add (juce::File::getSpecialLocation (juce::File::windowsLocalAppData).getChildFile ("Programs").getChildFile ("Common").getChildFile ("CLAP"));
   #elif JUCE_MAC
    paths.add (juce::File ("~/Library/Audio/Plug-Ins/CLAP"));
    paths.add (juce::File ("/Library/Audio/Plug-Ins/CLAP"));
   #else
    paths.add (juce::File ("~/.clap"));
    paths.add (juce::File ("/usr/lib/clap"));
   #endif
    return paths;
}

void ClapPluginFormat::createPluginInstance (const juce::PluginDescription& desc, double rate, int block, PluginCreationCallback callback)
{
    juce::String error;
    auto instance = ClapInstance::create (desc, error);

    if (instance != nullptr)
    {
        instance->setRateAndBufferSizeDetails (rate, block);
        callback (std::move (instance), {});
    }
    else
    {
        callback (nullptr, error);
    }
}

//==============================================================================
juce::String ClapPluginFormat::test (const juce::File& clapFile)
{
    juce::String r;
    ClapPluginFormat format;
    juce::OwnedArray<juce::PluginDescription> found;
    format.findAllTypesForFile (found, clapFile.getFullPathName());
    r << clapFile.getFileName() << ": " << found.size() << " plugin(s)" << juce::newLine;

    for (auto* d : found)
    {
        r << "  " << d->name << " by " << d->manufacturerName << " " << d->version << " (" << d->category
          << (d->isInstrument ? ", instrument" : "") << ") -- " << d->fileOrIdentifier.fromLastOccurrenceOf ("|", false, false) << juce::newLine;

        juce::String error;
        auto instance = format.createInstanceFromDescription (*d, 48000.0, 512, error);

        if (instance == nullptr)
        {
            r << "    FAILED to load: " << error << juce::newLine;
            continue;
        }

        const int ins = instance->getTotalNumInputChannels(), outs = instance->getTotalNumOutputChannels();
        r << "    loaded: " << ins << " in, " << outs << " out, " << instance->getParameters().size() << " parameters, MIDI in "
          << (instance->acceptsMidi() ? "yes" : "no") << ", editor " << (instance->hasEditor() ? "yes" : "no") << juce::newLine;

        instance->prepareToPlay (48000.0, 512);
        r << "    latency " << instance->getLatencySamples() << " samples" << juce::newLine;

        // A 220 Hz tone (and a chord, for an instrument) through it; halfway, its
        // first parameter is moved (as automation would), and the level measured either side.
        juce::AudioBuffer<float> buffer (juce::jmax (2, juce::jmax (ins, outs)), 512);
        double phase = 0.0, energy = 0.0, energyAfter = 0.0;
        auto& ps = instance->getParameters();
        juce::String paramChange;

        for (int b = 0; b < 94; ++b)
        {
            if (b == 40 && ! ps.isEmpty())
            {
                auto* p = ps[0];
                const auto before = p->getText (p->getValue(), 40);
                p->setValueNotifyingHost (p->getValue() < 0.65f ? 0.8f : 0.2f);
                paramChange << "\"" << p->getName (40) << "\": " << before << " -> " << p->getText (p->getValue(), 40);
            }

            buffer.clear();

            for (int i = 0; i < 512; ++i, phase += 220.0 / 48000.0)
                for (int c = 0; c < juce::jmin (2, ins); ++c)
                    buffer.setSample (c, i, 0.3f * (float) std::sin (juce::MathConstants<double>::twoPi * phase));

            juce::MidiBuffer midi;

            if (b == 0)
                for (int note : { 60, 64, 67 })
                    midi.addEvent (juce::MidiMessage::noteOn (1, note, (juce::uint8) 100), 0);

            if (b == 80)
                for (int note : { 60, 64, 67 })
                    midi.addEvent (juce::MidiMessage::noteOff (1, note), 0);

            instance->processBlock (buffer, midi);

            for (int c = 0; c < juce::jmin (2, outs); ++c)
            {
                const auto e = std::pow (buffer.getRMSLevel (c, 0, 512), 2.0);
                if (b >= 4 && b < 40)   energy += e;
                if (b >= 44 && b < 80)  energyAfter += e;
            }
        }

        auto level = [outs] (double e) { return juce::String (juce::Decibels::gainToDecibels (std::sqrt (e / (36.0 * juce::jmax (1, juce::jmin (2, outs)))), -150.0), 2) + " dB"; };
        r << "    output " << level (energy) << " RMS";

        if (paramChange.isNotEmpty())
            r << "; " << paramChange << " -> " << level (energyAfter);

        r << juce::newLine;

        // The state saved and loaded into a fresh copy.

        juce::MemoryBlock saved;
        instance->getStateInformation (saved);
        auto copy = format.createInstanceFromDescription (*d, 48000.0, 512, error);

        if (copy != nullptr)
        {
            copy->setStateInformation (saved.getData(), (int) saved.getSize());
            const bool same = ps.isEmpty() || std::abs (copy->getParameters()[0]->getValue() - ps[0]->getValue()) < 1.0e-4f;
            r << "    state: " << (int) saved.getSize() << " bytes, a fresh copy loaded from it " << (same ? "matches" : "DIFFERS") << juce::newLine;
        }

        instance->releaseResources();
    }

    return r;
}
