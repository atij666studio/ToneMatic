#include "Assistant.h"
#include "pt/PTColours.h"
#include "Actions.h"
#include "SongKey.h"
#include "ChordTrack.h"

namespace Assistant
{
namespace
{
    constexpr const char* apiUrl = "https://api.anthropic.com/v1/messages";
    constexpr const char* apiVersion = "2026-10-21";
    constexpr const char* fallbackBeta = "server-side-fallback-2026-07-01";
    constexpr const char* keySetting = "assistantApiKey";
    constexpr const char* modelSetting = "assistantModel";

    // Never run for the assistant: they end the session or remove things outside the undo history.
    const juce::StringArray blockedActions { "quit", "closeSession", "closeTab", "cleanUpSession", "newSession", "openSession", "openForeign" };

    struct Obj
    {
        juce::DynamicObject::Ptr o = new juce::DynamicObject();
        Obj& set (const juce::Identifier& k, const juce::var& v)   { o->setProperty (k, v); return *this; }
        operator juce::var() const   { return juce::var (o.get()); }
    };

    juce::var array (std::initializer_list<juce::var> items)
    {
        juce::Array<juce::var> a;

        for (auto& i : items)
            a.add (i);

        return a;
    }

    juce::var tool (const juce::String& name, const juce::String& description, juce::var properties, juce::StringArray required)
    {
        juce::Array<juce::var> req;

        for (auto& r : required)
            req.add (r);

        return Obj().set ("name", name).set ("description", description).set ("strict", true)
                    .set ("input_schema", Obj().set ("type", "object").set ("properties", properties).set ("required", req).set ("additionalProperties", false));
    }

    const char* systemPrompt =
        "You are the assistant inside ToneMatic, a digital audio workstation (in the spirit of Pro Tools, Logic and Reaper). "
        "The person using it asks you to do things in their open session or asks about it. Act through the tools: read the session "
        "with get_session before changing it and again afterwards to confirm the result, find actions with list_actions, run them with "
        "run_action, and use run_lua for anything that needs exact values (volumes, pans, names, notes, tempo) or several steps. "
        "Each run_lua call is one undo step, so the person can take a change back with Edit > Undo. Track numbers are 1-based as on screen. "
        "Volumes are in dB (0 is unity; -inf is silence), pan is -1 (left) to 1 (right). If a request is ambiguous, or would remove "
        "or overwrite someone's work, ask before doing it. Answer in a few plain sentences; say what you changed.";

    const char* luaDoc =
        "Run a Lua 5.4 script in the session (one undo step). The API is the table `tm`: "
        "tm.action(id) runs any action; tm.message(text); tm.tracks() -> count; tm.name(i) / tm.setName(i, s); "
        "tm.volume(i) / tm.setVolume(i, dB); tm.pan(i) / tm.setPan(i, -1..1); tm.mute(i [, on]) / tm.solo(i [, on]); "
        "tm.addTrack([name]) -> its number; tm.selected() -> list of selected track numbers; tm.clips(i) -> count; "
        "tm.clip(i, c) -> {name, start, length} (seconds); tm.addNote(i, c, pitch, beat, lengthBeats, velocity) into a MIDI clip; "
        "tm.play() / tm.stop() / tm.position() / tm.setPosition(seconds); tm.tempo() / tm.setTempo(bpm); print(...) goes to the result. "
        "Tracks are 1-based.";
}

juce::String describeSession (te::Edit& edit)
{
    auto& transport = edit.getTransport();
    auto& ts = edit.tempoSequence;
    juce::Array<juce::var> tracks, markers;
    int number = 0;

    for (auto* t : te::getAudioTracks (edit))
    {
        ++number;
        juce::Array<juce::var> plugins, clips;

        for (auto* p : t->pluginList)
            if (dynamic_cast<te::VolumeAndPanPlugin*> (p) == nullptr && dynamic_cast<te::LevelMeterPlugin*> (p) == nullptr)
                plugins.add (p->getName());

        for (auto* c : t->getClips())
            clips.add (Obj().set ("name", c->getName()).set ("type", dynamic_cast<te::MidiClip*> (c) != nullptr ? "midi" : "audio")
                            .set ("start", std::round (c->getPosition().getStart().inSeconds() * 100.0) / 100.0)
                            .set ("length", std::round (c->getPosition().getLength().inSeconds() * 100.0) / 100.0));

        auto* vp = t->getVolumePlugin();
        tracks.add (Obj().set ("number", number).set ("name", t->getName())
                         // (The saved values: what undo changes at once; the parameters follow a moment later.)
                         .set ("volume_db", vp != nullptr ? std::round (te::volumeFaderPositionToDB (vp->volume.get()) * 10.0) / 10.0 : 0.0)
                         .set ("pan", vp != nullptr ? std::round (vp->pan.get() * 100.0) / 100.0 : 0.0)
                         .set ("mute", t->isMuted (false)).set ("solo", t->isSolo (false))
                         .set ("plugins", plugins).set ("clips", clips));
    }

    for (auto* m : edit.getMarkerManager().getMarkers())
        markers.add (Obj().set ("name", m->getName()).set ("time", std::round (m->getPosition().getStart().inSeconds() * 100.0) / 100.0));

    juce::Array<juce::var> chords;

    for (auto& c : ChordTrack::getChords (edit))
        if (chords.size() < 32)
            chords.add (Obj().set ("beat", c.beat).set ("chord", c.getName()));

    auto& sig = ts.getTimeSigAt (transport.getPosition());
    const auto session = Obj().set ("name", edit.getName())
                              .set ("tempo_bpm", std::round (ts.getTempoAt (transport.getPosition()).getBpm() * 100.0) / 100.0)
                              .set ("time_signature", juce::String (sig.numerator.get()) + "/" + juce::String (sig.denominator.get()))
                              .set ("key", SongKey::get (edit).getName())
                              .set ("length_seconds", std::round (edit.getLength().inSeconds() * 10.0) / 10.0)
                              .set ("playhead_seconds", std::round (transport.getPosition().inSeconds() * 100.0) / 100.0)
                              .set ("playing", transport.isPlaying()).set ("looping", transport.looping.get())
                              .set ("tracks", tracks).set ("markers", markers).set ("chords", chords);

    return juce::JSON::toString (session, true);
}

juce::String runTool (Host& host, const juce::String& name, const juce::var& input, bool& isError)
{
    isError = false;
    auto* edit = host.getEdit ? host.getEdit() : nullptr;

    if (name == "get_session")
    {
        if (edit == nullptr)
            return isError = true, juce::String ("No session is open.");

        return describeSession (*edit);
    }

    if (name == "list_actions")
    {
        if (host.actions == nullptr)
            return isError = true, juce::String ("No actions available.");

        const auto filter = input["filter"].toString().trim();
        juce::StringArray lines;

        for (auto& a : host.actions->getAll())
            if (! blockedActions.contains (a.id)
                 && (filter.isEmpty() || a.id.containsIgnoreCase (filter) || a.name.containsIgnoreCase (filter) || a.category.containsIgnoreCase (filter)))
                lines.add (a.id + " -- " + a.name + " (" + a.category + ")");

        const int total = lines.size();
        lines.removeRange (80, lines.size());
        return lines.isEmpty() ? juce::String ("No action matches \"" + filter + "\".")
                               : lines.joinIntoString ("\n") + (total > 80 ? "\n(" + juce::String (total - 80) + " more: narrow the filter)" : juce::String());
    }

    if (name == "run_action")
    {
        const auto id = input["id"].toString().trim();

        if (blockedActions.contains (id))
            return isError = true, "\"" + id + "\" isn't available to the assistant (it would end or clear the session). Ask the person to do it.";

        if (host.actions == nullptr || host.actions->find (id) == nullptr)
            return isError = true, "There's no action \"" + id + "\". Use list_actions to find one.";

        if (edit != nullptr)
            edit->getUndoManager().beginNewTransaction ("Assistant: " + host.actions->find (id)->name);

        host.runAction (id);
        return "Ran \"" + host.actions->find (id)->name + "\". (Actions don't report back: use get_session to see the result; some open a window for the person.)";
    }

    if (name == "run_lua")
    {
        if (edit == nullptr || ! host.scriptContext)
            return isError = true, juce::String ("No session is open.");

        auto context = host.scriptContext();
        juce::String log;
        const auto error = Scripting::run (input["code"].toString(), "Assistant", context, &log);

        if (error.isNotEmpty())
            return isError = true, "Lua error: " + error + (log.isNotEmpty() ? "\nPrinted before it: " + log : juce::String());

        return log.isNotEmpty() ? "Done. Printed:\n" + log.trim() : juce::String ("Done (nothing printed).");
    }

    isError = true;
    return "Unknown tool " + name;
}

juce::var buildRequest (const juce::Array<juce::var>& messages, const juce::String& model)
{
    const auto tools = array ({
        tool ("get_session", "The open session as JSON: tempo, time signature, key, length, playhead, markers, chords, and every track "
                             "(number, name, volume_db, pan, mute, solo, plugins, clips with start/length in seconds).",
              Obj(), {}),
        tool ("list_actions", "Find ToneMatic actions (the commands in its menus) whose id, name or category contains the filter text. "
                              "Returns lines of `id -- name (category)`.",
              Obj().set ("filter", Obj().set ("type", "string").set ("description", "Text to look for, e.g. \"tempo\", \"track\", \"export\"; empty for all.")),
              { "filter" }),
        tool ("run_action", "Run one ToneMatic action by its id (from list_actions). Some open a window for the person to finish.",
              Obj().set ("id", Obj().set ("type", "string").set ("description", "The action's id."))
              , { "id" }),
        tool ("run_lua", luaDoc,
              Obj().set ("code", Obj().set ("type", "string").set ("description", "The Lua script.")), { "code" })
    });

    return Obj().set ("model", model.isNotEmpty() ? model : juce::String ("claude-opus-5-5"))
                .set ("max_tokens", 16000)
                .set ("output_config", Obj().set ("effort", "medium"))
                .set ("fallbacks", "default")
                .set ("system", systemPrompt)
                .set ("tools", tools)
                .set ("messages", messages);
}

juce::var toolResultsFor (Host& host, const juce::var& response, juce::StringArray& log)
{
    juce::Array<juce::var> results;

    if (auto* content = response["content"].getArray())
        for (auto& block : *content)
        {
            if (block["type"].toString() != "tool_use")
                continue;

            bool isError = false;
            const auto name = block["name"].toString();
            const auto text = runTool (host, name, block["input"], isError);
            auto result = Obj().set ("type", "tool_result").set ("tool_use_id", block["id"]).set ("content", text);

            if (isError)
                result.set ("is_error", true);

            results.add (result);
            log.add ((isError ? "(failed) " : "") + name + (name == "run_action" ? " " + block["input"]["id"].toString()
                                                            : name == "run_lua" ? " (" + juce::String (juce::StringArray::fromLines (block["input"]["code"].toString()).size()) + " lines)"
                                                            : juce::String()));
        }

    if (results.isEmpty())
        return {};

    return Obj().set ("role", "user").set ("content", results);
}

juce::String getApiKey (juce::PropertiesFile& settings)
{
    const auto saved = settings.getValue (keySetting).trim();
    return saved.isNotEmpty() ? saved : juce::SystemStats::getEnvironmentVariable ("ANTHROPIC_API_KEY", {}).trim();
}

//==============================================================================
namespace
{
    // The conversation with the API, on its own thread; tools run on the message thread.
    class Chat : private juce::Thread
    {
    public:
        Chat (Host h, juce::PropertiesFile& s) : Thread ("Assistant"), host (std::move (h)), settings (s) {}
        ~Chat() override   { stopThread (5000); }

        std::function<void (const juce::String& who, const juce::String& text)> onLine;   // (message thread)
        std::function<void (bool busy)> onBusy;

        bool isBusy() const   { return isThreadRunning(); }

        void send (const juce::String& text)
        {
            if (isThreadRunning())
                return;

            messages.add (Obj().set ("role", "user").set ("content", text));
            startThread();
        }

        void reset()   { if (! isThreadRunning()) messages.clear(); }

    private:
        Host host;
        juce::PropertiesFile& settings;
        juce::Array<juce::var> messages;

        void post (const juce::String& who, const juce::String& text)
        {
            juce::MessageManager::callAsync ([this, who, text] { if (onLine) onLine (who, text); });
        }

        // The API call (with two retries for overload and rate limits).
        juce::var call (juce::String& error)
        {
            const auto key = getApiKey (settings);
            const auto body = juce::JSON::toString (buildRequest (messages, settings.getValue (modelSetting, "claude-opus-5-5")), true);
            const juce::String headers = "Content-Type: application/json\r\nx-api-key: " + key + "\r\nanthropic-version: " + apiVersion
                                         + "\r\nanthropic-beta: " + fallbackBeta + "\r\n";

            for (int attempt = 0; attempt < 3 && ! threadShouldExit(); ++attempt)
            {
                int status = 0;
                auto stream = juce::URL (apiUrl).withPOSTData (body)
                                  .createInputStream (juce::URL::InputStreamOptions (juce::URL::ParameterHandling::inPostData)
                                                          .withExtraHeaders (headers).withConnectionTimeoutMs (600000).withStatusCode (&status));

                if (stream == nullptr)
                {
                    error = "Couldn't reach api.anthropic.com (no internet, or a firewall).";
                    continue;
                }

                const auto reply = juce::JSON::parse (stream->readEntireStreamAsString());

                if (status == 200)
                    return reply;

                error = "The API said " + juce::String (status) + ": " + reply["error"]["message"].toString();

                if (status != 429 && status != 529 && status < 500)
                    break;

                juce::Thread::sleep (2000 * (attempt + 1));
            }

            return {};
        }

        juce::var runToolsOnMessageThread (const juce::var& response, juce::StringArray& log)
        {
            juce::var result;
            juce::WaitableEvent done;

            juce::MessageManager::callAsync ([&] { result = toolResultsFor (host, response, log); done.signal(); });

            while (! done.wait (100))
                if (threadShouldExit())
                    return {};

            return result;
        }

        void run() override
        {
            juce::MessageManager::callAsync ([this] { if (onBusy) onBusy (true); });

            if (getApiKey (settings).isEmpty())
            {
                post ("ToneMatic", "The Assistant needs an Anthropic API key: click Settings.");
                messages.removeLast();
            }
            else
            {
                for (int turn = 0; turn < 20 && ! threadShouldExit(); ++turn)
                {
                    juce::String error;
                    const auto response = call (error);

                    if (response.isVoid())
                    {
                        post ("ToneMatic", error);
                        messages.removeLast();   // (so the person can just send it again)
                        break;
                    }

                    // The whole content goes back as it came (thinking blocks included).
                    messages.add (Obj().set ("role", "assistant").set ("content", response["content"]));

                    if (auto* content = response["content"].getArray())
                        for (auto& block : *content)
                            if (block["type"].toString() == "text" && block["text"].toString().trim().isNotEmpty())
                                post ("Assistant", block["text"].toString().trim());

                    const auto stop = response["stop_reason"].toString();

                    if (stop == "refusal")
                    {
                        post ("ToneMatic", "Claude declined this request.");
                        break;
                    }

                    if (stop == "max_tokens")
                    {
                        post ("ToneMatic", "(The answer was cut short.)");
                        break;
                    }

                    if (stop != "tool_use")
                        break;

                    juce::StringArray log;
                    const auto results = runToolsOnMessageThread (response, log);

                    for (auto& l : log)
                        post ("tool", l);

                    if (results.isVoid())
                        break;

                    messages.add (results);
                }
            }

            juce::MessageManager::callAsync ([this] { if (onBusy) onBusy (false); });
        }
    };

    class Panel : public juce::Component
    {
    public:
        Panel (Host host, juce::PropertiesFile& s) : settings (s), chat (std::move (host), s)
        {
            for (auto* c : std::initializer_list<juce::Component*> { &transcript, &input, &sendButton, &newButton, &settingsButton, &status })
                addAndMakeVisible (c);

            transcript.setMultiLine (true);
            transcript.setReadOnly (true);
            transcript.setScrollbarsShown (true);
            transcript.setFont (juce::FontOptions (14.0f));
            input.setMultiLine (false);
            input.setTextToShowWhenEmpty ("Ask, e.g. \"turn the drums down 3 dB and pan the guitars apart\"", juce::Colours::grey);
            input.onReturnKey = [this] { send(); };
            sendButton.onClick = [this] { send(); };
            newButton.onClick = [this] { chat.reset(); transcript.clear(); };
            settingsButton.onClick = [this] { showSettings(); };

            chat.onLine = [this] (const juce::String& who, const juce::String& text)
            {
                transcript.moveCaretToEnd();
                transcript.insertTextAtCaret ((who == "tool" ? "   > " + text : who + ": " + text) + "\n" + (who == "tool" ? "" : "\n"));
            };
            chat.onBusy = [this] (bool busy)
            {
                status.setText (busy ? "Working..." : (getApiKey (settings).isEmpty() ? "No API key yet (Settings)" : "Model: " + settings.getValue (modelSetting, "claude-opus-5-5")),
                                juce::dontSendNotification);
                sendButton.setEnabled (! busy);
            };
            chat.onBusy (false);
            setSize (520, 560);
        }

        void resized() override
        {
            auto r = getLocalBounds().reduced (8);
            auto top = r.removeFromTop (24);
            settingsButton.setBounds (top.removeFromRight (80));
            top.removeFromRight (6);
            newButton.setBounds (top.removeFromRight (90));
            status.setBounds (top);
            r.removeFromTop (6);
            auto bottom = r.removeFromBottom (28);
            sendButton.setBounds (bottom.removeFromRight (70));
            bottom.removeFromRight (6);
            input.setBounds (bottom);
            r.removeFromBottom (6);
            transcript.setBounds (r);
        }

    private:
        juce::PropertiesFile& settings;
        Chat chat;
        juce::TextEditor transcript, input;
        juce::TextButton sendButton { "Send" }, newButton { "New Chat" }, settingsButton { "Settings" };
        juce::Label status;

        void send()
        {
            const auto text = input.getText().trim();

            if (text.isEmpty() || chat.isBusy())
                return;

            input.clear();
            chat.onLine ("You", text);
            chat.send (text);
        }

        void showSettings()
        {
            auto* w = new juce::AlertWindow ("Assistant Settings",
                                             "The Assistant uses Claude through your own Anthropic API key (console.anthropic.com); what it does is billed to that key. "
                                             "The key is kept in ToneMatic's settings file on this computer. Without one, ANTHROPIC_API_KEY is used if it's set.",
                                             juce::MessageBoxIconType::NoIcon);
            w->addTextEditor ("key", settings.getValue (keySetting), "API key");
            w->getTextEditor ("key")->setPasswordCharacter ((juce::juce_wchar) 0x2022);
            const juce::StringArray models { "claude-opus-5-5", "claude-sonnet-5-5", "claude-haiku-5-5" };
            w->addComboBox ("model", { "Claude Opus 5.5 (most capable)", "Claude Sonnet 5.5 (cheaper, fast)", "Claude Haiku 5.5 (cheapest)" }, "Model");
            w->getComboBoxComponent ("model")->setSelectedItemIndex (juce::jmax (0, models.indexOf (settings.getValue (modelSetting, "claude-opus-5-5"))));
            w->addButton ("Save", 1, juce::KeyPress (juce::KeyPress::returnKey));
            w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
            juce::Component::SafePointer<Panel> self (this);

            w->enterModalState (true, juce::ModalCallbackFunction::create ([w, self, models] (int r)
            {
                if (r != 1 || self == nullptr)
                    return;

                self->settings.setValue (keySetting, w->getTextEditorContents ("key").trim());
                self->settings.setValue (modelSetting, models[juce::jmax (0, w->getComboBoxComponent ("model")->getSelectedItemIndex())]);
                self->chat.onBusy (false);
            }), true);
        }
    };

    class AssistantWindow : public juce::DocumentWindow
    {
    public:
        AssistantWindow (Host host, juce::PropertiesFile& s) : DocumentWindow ("Assistant", PT::panelBg, closeButton)
        {
            setContentOwned (new Panel (std::move (host), s), true);
            setResizable (true, false);
            setUsingNativeTitleBar (true);
            centreWithSize (getWidth(), getHeight());
            setVisible (true);
        }

        void closeButtonPressed() override   { setVisible (false); }
    };

    std::unique_ptr<AssistantWindow> window;
}

void showWindow (Host host, juce::PropertiesFile& settings)
{
    if (window == nullptr)
        window = std::make_unique<AssistantWindow> (std::move (host), settings);

    window->setVisible (true);
    window->toFront (true);
}

juce::String test (Host& host)
{
    juce::String report;
    auto* edit = host.getEdit();

    if (edit == nullptr)
        return "no session\n";

    bool err = false;
    const auto session = juce::JSON::parse (runTool (host, "get_session", Obj(), err));
    report << "get_session: " << session["tracks"].size() << " tracks, tempo " << session["tempo_bpm"].toString() << ", first track "
           << session["tracks"][0]["name"].toString() << " (" << session["tracks"][0]["clips"].size() << " clip(s))" << juce::newLine;

    const auto found = runTool (host, "list_actions", Obj().set ("filter", "tempo"), err);
    report << "list_actions \"tempo\": " << juce::StringArray::fromLines (found).size() << " lines, e.g. " << juce::StringArray::fromLines (found)[0] << juce::newLine;
    report << "run_action quit: " << runTool (host, "run_action", Obj().set ("id", "quit"), err).substring (0, 60) << " (error: " << (err ? "yes" : "no") << ")" << juce::newLine;
    report << "run_action nonsense: " << runTool (host, "run_action", Obj().set ("id", "nonsense"), err).substring (0, 40) << " (error: " << (err ? "yes" : "no") << ")" << juce::newLine;

    // A made-up response, as the API sends it: text, then two tool calls.
    const auto response = juce::JSON::parse (R"json({
        "stop_reason": "tool_use",
        "content": [
            { "type": "thinking", "thinking": "", "signature": "x" },
            { "type": "text", "text": "I'll lower the first track and add the vocal tracks." },
            { "type": "tool_use", "id": "toolu_1", "name": "run_lua",
              "input": { "code": "tm.setVolume(1, -6)\ntm.setPan(1, -0.5)\nfor i = 1, 2 do tm.addTrack('Vox ' .. i) end\nprint(tm.tracks(), tm.volume(1))" } },
            { "type": "tool_use", "id": "toolu_2", "name": "run_lua", "input": { "code": "tm.nope()" } }
        ] })json");

    juce::StringArray log;
    const auto results = toolResultsFor (host, response, log);
    report << "tool calls: " << log.joinIntoString ("; ") << juce::newLine;
    report << "results message: role " << results["role"].toString() << ", " << results["content"].size() << " tool_result blocks: "
           << results["content"][0]["content"].toString().replace ("\n", " ") << " | " << results["content"][1]["content"].toString().substring (0, 60)
           << " (is_error " << results["content"][1]["is_error"].toString() << ")" << juce::newLine;

    const auto after = juce::JSON::parse (describeSession (*edit));
    report << "after: track 1 at " << after["tracks"][0]["volume_db"].toString() << " dB, pan " << after["tracks"][0]["pan"].toString()
           << "; last tracks " << after["tracks"][after["tracks"].size() - 2]["name"].toString() << ", " << after["tracks"][after["tracks"].size() - 1]["name"].toString() << juce::newLine;
    edit->getUndoManager().undo();
    const auto undone = juce::JSON::parse (describeSession (*edit));
    report << "one undo: " << undone["tracks"].size() << " tracks, track 1 at " << undone["tracks"][0]["volume_db"].toString() << " dB" << juce::newLine;

    // The request as it would go out.
    juce::Array<juce::var> messages;
    messages.add (Obj().set ("role", "user").set ("content", "Turn track 1 down"));
    messages.add (Obj().set ("role", "assistant").set ("content", response["content"]));
    messages.add (results);
    const auto request = buildRequest (messages, "claude-opus-5-5");
    report << "request: model " << request["model"].toString() << ", effort " << request["output_config"]["effort"].toString() << ", fallbacks "
           << request["fallbacks"].toString() << ", " << request["tools"].size() << " tools, " << request["messages"].size()
           << " messages; sampling fields: " << (request.hasProperty ("temperature") || request.hasProperty ("top_p") ? "PRESENT" : "none")
           << "; " << juce::JSON::toString (request, true).length() << " bytes" << juce::newLine;
    return report;
}
}
