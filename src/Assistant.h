#pragma once

#include <JuceHeader.h>
#include "Scripting.h"

namespace te = tracktion;
class ActionList;

// The Assistant (FL Studio's Gopher, Logic's and Cubase's AI helpers): ask in
// plain words -- "make the drums quieter and pan the guitars apart", "add
// four tracks called Vox 1-4", "what's the tempo and key?" -- and Claude
// does it in the session. Window > Assistant. It reads the session, runs
// ToneMatic's actions and writes small Lua scripts with the scripting API,
// each change one undo step (Edit > Undo takes it back). Online and
// optional: it needs an Anthropic API key (the user's own; usage is billed
// to it), kept in ToneMatic's settings on this computer, or the
// ANTHROPIC_API_KEY environment variable. A few actions it never runs
// (quit, close, clean up, delete files).
namespace Assistant
{
    struct Host
    {
        std::function<te::Edit*()> getEdit;
        const ActionList* actions = nullptr;
        std::function<void (const juce::String&)> runAction;
        std::function<Scripting::Context()> scriptContext;
    };

    // What the model sees of the session (JSON text).
    juce::String describeSession (te::Edit&);

    // One tool call, run here (message thread): the result text; isError set when it failed.
    juce::String runTool (Host&, const juce::String& name, const juce::var& input, bool& isError);

    // The Messages API request for a conversation so far.
    juce::var buildRequest (const juce::Array<juce::var>& messages, const juce::String& model);

    // A response's tool calls run, as the next user message (every tool_result in one message);
    // `log` gets a line per call. Empty var if the response called no tools.
    juce::var toolResultsFor (Host&, const juce::var& response, juce::StringArray& log);

    juce::String getApiKey (juce::PropertiesFile&);
    void showWindow (Host, juce::PropertiesFile&);

    // --batch assistant: the tools run offline on the test session, and a made-up response's tool calls answered.
    juce::String test (Host&);
}
