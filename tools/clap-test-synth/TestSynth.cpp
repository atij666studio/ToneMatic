// A tiny CLAP instrument for testing Tonematic's CLAP hosting (--batch clap):
// a sine per held note (CLAP note events or MIDI), one "Gain" parameter
// (0..1, automatable, reported back when changed), its state saved and
// loaded. Built by CMake as TonematicClapTestSynth.clap; not shipped.
#include <clap/clap.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <array>

namespace
{
    constexpr clap_id gainId = 1;

    struct Synth
    {
        clap_plugin plugin {};
        const clap_host* host = nullptr;
        double rate = 48000.0, gain = 0.5;
        std::array<double, 128> phase {};
        std::array<bool, 128> held {};

        void noteOn (int key)    { if (key >= 0 && key < 128) { held[(size_t) key] = true; phase[(size_t) key] = 0.0; } }
        void noteOff (int key)   { if (key >= 0 && key < 128) held[(size_t) key] = false; }

        void handle (const clap_event_header* e)
        {
            if (e->space_id != CLAP_CORE_EVENT_SPACE_ID)
                return;

            if (e->type == CLAP_EVENT_NOTE_ON)   noteOn (((const clap_event_note*) e)->key);
            if (e->type == CLAP_EVENT_NOTE_OFF)  noteOff (((const clap_event_note*) e)->key);

            if (e->type == CLAP_EVENT_MIDI)
            {
                auto* m = (const clap_event_midi*) e;
                const int status = m->data[0] & 0xf0;
                if (status == 0x90 && m->data[2] > 0) noteOn (m->data[1]);
                else if (status == 0x80 || status == 0x90) noteOff (m->data[1]);
            }

            if (e->type == CLAP_EVENT_PARAM_VALUE && ((const clap_event_param_value*) e)->param_id == gainId)
                gain = ((const clap_event_param_value*) e)->value;
        }
    };

    Synth* self (const clap_plugin* p) { return (Synth*) p->plugin_data; }

    const char* features[] = { CLAP_PLUGIN_FEATURE_INSTRUMENT, CLAP_PLUGIN_FEATURE_SYNTHESIZER, CLAP_PLUGIN_FEATURE_STEREO, nullptr };

    const clap_plugin_descriptor descriptor = { CLAP_VERSION_INIT, "com.tonematic.test-synth", "Tonematic Test Synth", "ATIJ 666 Studio",
                                                "", "", "", "1.0", "Sines, for testing CLAP hosting", features };

    const clap_plugin_audio_ports audioPorts = {
        [] (const clap_plugin*, bool isInput) -> uint32_t { return isInput ? 0 : 1; },
        [] (const clap_plugin*, uint32_t index, bool isInput, clap_audio_port_info* info) -> bool
        {
            if (isInput || index != 0) return false;
            info->id = 0;
            std::strcpy (info->name, "Out");
            info->flags = CLAP_AUDIO_PORT_IS_MAIN;
            info->channel_count = 2;
            info->port_type = CLAP_PORT_STEREO;
            info->in_place_pair = CLAP_INVALID_ID;
            return true;
        } };

    const clap_plugin_note_ports notePorts = {
        [] (const clap_plugin*, bool isInput) -> uint32_t { return isInput ? 1 : 0; },
        [] (const clap_plugin*, uint32_t index, bool isInput, clap_note_port_info* info) -> bool
        {
            if (! isInput || index != 0) return false;
            info->id = 0;
            info->supported_dialects = CLAP_NOTE_DIALECT_CLAP | CLAP_NOTE_DIALECT_MIDI;
            info->preferred_dialect = CLAP_NOTE_DIALECT_CLAP;
            std::strcpy (info->name, "Notes");
            return true;
        } };

    const clap_plugin_params params = {
        [] (const clap_plugin*) -> uint32_t { return 1; },
        [] (const clap_plugin*, uint32_t index, clap_param_info* info) -> bool
        {
            if (index != 0) return false;
            std::memset (info, 0, sizeof (*info));
            info->id = gainId;
            info->flags = CLAP_PARAM_IS_AUTOMATABLE;
            std::strcpy (info->name, "Gain");
            info->min_value = 0.0;
            info->max_value = 1.0;
            info->default_value = 0.5;
            return true;
        },
        [] (const clap_plugin* p, clap_id id, double* value) -> bool { if (id != gainId) return false; *value = self (p)->gain; return true; },
        [] (const clap_plugin*, clap_id id, double value, char* out, uint32_t size) -> bool
        {
            if (id != gainId) return false;
            std::snprintf (out, size, "%.0f %%", value * 100.0);
            return true;
        },
        [] (const clap_plugin*, clap_id id, const char* text, double* value) -> bool
        {
            if (id != gainId) return false;
            *value = std::atof (text) / 100.0;
            return true;
        },
        [] (const clap_plugin* p, const clap_input_events* in, const clap_output_events*)
        {
            for (uint32_t i = 0; i < in->size (in); ++i)
                self (p)->handle (in->get (in, i));
        } };

    const clap_plugin_state state = {
        [] (const clap_plugin* p, const clap_ostream* s) -> bool { return s->write (s, &self (p)->gain, sizeof (double)) == sizeof (double); },
        [] (const clap_plugin* p, const clap_istream* s) -> bool { return s->read (s, &self (p)->gain, sizeof (double)) == sizeof (double); } };

    const clap_plugin* create (const clap_host* host)
    {
        auto* s = new Synth();
        s->host = host;
        s->plugin.desc = &descriptor;
        s->plugin.plugin_data = s;
        s->plugin.init = [] (const clap_plugin*) { return true; };
        s->plugin.destroy = [] (const clap_plugin* p) { delete self (p); };
        s->plugin.activate = [] (const clap_plugin* p, double rate, uint32_t, uint32_t) { self (p)->rate = rate; return true; };
        s->plugin.deactivate = [] (const clap_plugin*) {};
        s->plugin.start_processing = [] (const clap_plugin*) { return true; };
        s->plugin.stop_processing = [] (const clap_plugin*) {};
        s->plugin.reset = [] (const clap_plugin* p) { self (p)->held.fill (false); };
        s->plugin.process = [] (const clap_plugin* p, const clap_process* process) -> clap_process_status
        {
            auto* synth = self (p);
            const uint32_t n = process->frames_count;
            uint32_t next = 0;
            const uint32_t numEvents = process->in_events->size (process->in_events);

            for (uint32_t i = 0; i < n; ++i)
            {
                while (next < numEvents)
                {
                    auto* e = process->in_events->get (process->in_events, next);
                    if (e->time > i) break;
                    synth->handle (e);
                    ++next;
                }

                double sum = 0.0;

                for (int k = 0; k < 128; ++k)
                    if (synth->held[(size_t) k])
                    {
                        const double hz = 440.0 * std::pow (2.0, (k - 69) / 12.0);
                        sum += std::sin (synth->phase[(size_t) k]) * 0.2;
                        synth->phase[(size_t) k] += 2.0 * 3.14159265358979 * hz / synth->rate;
                    }

                const float v = (float) (sum * synth->gain);
                process->audio_outputs[0].data32[0][i] = v;
                process->audio_outputs[0].data32[1][i] = v;
            }

            return CLAP_PROCESS_CONTINUE;
        };
        s->plugin.get_extension = [] (const clap_plugin*, const char* id) -> const void*
        {
            if (std::strcmp (id, CLAP_EXT_AUDIO_PORTS) == 0) return &audioPorts;
            if (std::strcmp (id, CLAP_EXT_NOTE_PORTS) == 0)  return &notePorts;
            if (std::strcmp (id, CLAP_EXT_PARAMS) == 0)      return &params;
            if (std::strcmp (id, CLAP_EXT_STATE) == 0)       return &state;
            return nullptr;
        };
        s->plugin.on_main_thread = [] (const clap_plugin*) {};
        return &s->plugin;
    }

    const clap_plugin_factory factory = {
        [] (const clap_plugin_factory*) -> uint32_t { return 1; },
        [] (const clap_plugin_factory*, uint32_t index) -> const clap_plugin_descriptor* { return index == 0 ? &descriptor : nullptr; },
        [] (const clap_plugin_factory*, const clap_host* host, const char* id) -> const clap_plugin*
        {
            return std::strcmp (id, descriptor.id) == 0 ? create (host) : nullptr;
        } };
}

extern "C"
{
   #ifdef _WIN32
    __declspec (dllexport)
   #endif
    const clap_plugin_entry clap_entry = {
        CLAP_VERSION_INIT,
        [] (const char*) { return true; },
        [] () {},
        [] (const char* id) -> const void* { return std::strcmp (id, CLAP_PLUGIN_FACTORY_ID) == 0 ? &factory : nullptr; } };
}
