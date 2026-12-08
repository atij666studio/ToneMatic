#include "StereoPan.h"
#include "TrackStacks.h"

namespace StereoPan
{
static const juce::Identifier modeId ("mode"), widthId ("width"), leftId ("leftPan"), rightId ("rightPan");

Plugin::Plugin (te::PluginCreationInfo info) : te::Plugin (info)
{
    auto* um = getUndoManager();
    mode.referTo (state, modeId, um, 0);
    width.referTo (state, widthId, um, 1.0f);
    leftPan.referTo (state, leftId, um, -1.0f);
    rightPan.referTo (state, rightId, um, 1.0f);

    widthParam = addParam ("stereoWidth", TRANS ("Stereo Width"), { 0.0f, 2.0f });
    leftParam = addParam ("leftPan", TRANS ("Left Pan"), { -1.0f, 1.0f });
    rightParam = addParam ("rightPan", TRANS ("Right Pan"), { -1.0f, 1.0f });
    widthParam->attachToCurrentValue (width);
    leftParam->attachToCurrentValue (leftPan);
    rightParam->attachToCurrentValue (rightPan);
    update();
}

Plugin::~Plugin()
{
    notifyListenersOfDeletion();
    widthParam->detachFromCurrentValue();
    leftParam->detachFromCurrentValue();
    rightParam->detachFromCurrentValue();
}

void Plugin::update()
{
    modeNow = mode.get();
    widthNow = juce::jlimit (0.0f, 2.0f, width.get());
    leftNow = juce::jlimit (-1.0f, 1.0f, leftPan.get());
    rightNow = juce::jlimit (-1.0f, 1.0f, rightPan.get());
}

float Plugin::valueOf (te::AutomatableParameter& p, const std::atomic<float>& setting)
{
    // (A setting reaches the parameter's current value a moment later, from the
    // message thread -- so it's read directly unless automation is playing.)
    return p.isAutomationActive() ? p.getCurrentValue() : setting.load();
}

void Plugin::valueTreePropertyChanged (juce::ValueTree& v, const juce::Identifier& id)
{
    te::Plugin::valueTreePropertyChanged (v, id);

    if (v == state)
    {
        mode.forceUpdateOfCachedValue();
        width.forceUpdateOfCachedValue();
        leftPan.forceUpdateOfCachedValue();
        rightPan.forceUpdateOfCachedValue();
        update();
    }
}

std::pair<float, float> Plugin::panGains (float pan)
{
    // Constant power: hard left (1, 0), centre (0.707, 0.707), hard right (0, 1).
    const auto angle = (juce::jlimit (-1.0f, 1.0f, pan) + 1.0f) * juce::MathConstants<float>::pi * 0.25f;
    return { std::cos (angle), std::sin (angle) };
}

void Plugin::applyToBuffer (const te::PluginRenderContext& fc)
{
    if (fc.destBuffer == nullptr || fc.bufferNumSamples <= 0 || fc.destBuffer->getNumChannels() < 2)
        return;

    auto& buffer = *fc.destBuffer;
    const int start = fc.bufferStartSample, n = fc.bufferNumSamples;
    auto* l = buffer.getWritePointer (0, start);
    auto* r = buffer.getWritePointer (1, start);

    if (modeNow.load() == (int) Mode::dualPan)
    {
        // (The parameters' current values: what automation is playing, or the knobs.)
        const auto [ll, lr] = panGains (valueOf (*leftParam, leftNow));    // where the left channel goes
        const auto [rl, rr] = panGains (valueOf (*rightParam, rightNow));  // and the right

        for (int i = 0; i < n; ++i)
        {
            const float inL = l[i], inR = r[i];
            l[i] = inL * ll + inR * rl;
            r[i] = inL * lr + inR * rr;
        }

        return;
    }

    const float w = juce::jlimit (0.0f, 2.0f, valueOf (*widthParam, widthNow));

    if (std::abs (w - 1.0f) < 1.0e-4f)
        return;

    // Mid/side: the side scaled by the width.
    for (int i = 0; i < n; ++i)
    {
        const float mid = (l[i] + r[i]) * 0.5f, side = (l[i] - r[i]) * 0.5f * w;
        l[i] = mid + side;
        r[i] = mid - side;
    }
}

//==============================================================================
Plugin* find (te::Track& track)
{
    for (auto* p : track.pluginList)
        if (auto* s = dynamic_cast<Plugin*> (p))
            return s;

    return nullptr;
}

Plugin* findOrCreate (te::Track& track)
{
    if (auto* s = find (track))
        return s;

    auto created = track.edit.getPluginCache().createNewPlugin (Plugin::xmlTypeName, {});

    if (created == nullptr)
        return nullptr;

    // Just before the fader (so its pan places what this has shaped).
    auto* fader = TrackStacks::getVolumePlugin (track);
    const int index = fader != nullptr ? track.pluginList.indexOf (fader) : -1;
    track.pluginList.insertPlugin (created, index, nullptr);
    return find (track);
}

Mode getMode (te::Track& t)       { auto* s = find (t); return s != nullptr && s->mode.get() == (int) Mode::dualPan ? Mode::dualPan : Mode::width; }
float getWidth (te::Track& t)     { auto* s = find (t); return s != nullptr ? juce::jlimit (0.0f, 2.0f, s->width.get()) : 1.0f; }
float getLeftPan (te::Track& t)   { auto* s = find (t); return s != nullptr ? s->leftPan.get() : -1.0f; }
float getRightPan (te::Track& t)  { auto* s = find (t); return s != nullptr ? s->rightPan.get() : 1.0f; }

void setMode (te::Track& track, Mode m, bool ownUndoStep)
{
    if (m == getMode (track))
        return;

    if (ownUndoStep)
        track.edit.getUndoManager().beginNewTransaction (m == Mode::dualPan ? "Dual Pan" : "Stereo Width");

    if (auto* s = findOrCreate (track))
    {
        s->mode = (int) m;

        // The two knobs place it: the fader's pan goes to the middle.
        if (m == Mode::dualPan)
            if (auto vp = TrackStacks::getVolumePlugin (track))
                vp->setPan (0.0f);
    }
}

void setWidth (te::Track& track, float w, bool ownUndoStep)
{
    w = juce::jlimit (0.0f, 2.0f, w);

    if (std::abs (w - getWidth (track)) < 1.0e-4f && getMode (track) == Mode::width)
        return;

    if (ownUndoStep)
        track.edit.getUndoManager().beginNewTransaction ("Stereo Width");

    if (auto* s = findOrCreate (track))
    {
        s->mode = (int) Mode::width;
        s->width = w;
    }
}

void setDualPan (te::Track& track, float left, float right, bool ownUndoStep)
{
    if (ownUndoStep)
        track.edit.getUndoManager().beginNewTransaction ("Dual Pan");

    if (auto* s = findOrCreate (track))
    {
        if (s->mode.get() != (int) Mode::dualPan)
            setMode (track, Mode::dualPan, false);

        s->leftPan = juce::jlimit (-1.0f, 1.0f, left);
        s->rightPan = juce::jlimit (-1.0f, 1.0f, right);
    }
}

static juce::String panText (float p)
{
    const int v = juce::roundToInt (p * 100.0f);
    return v == 0 ? juce::String ("C") : v < 0 ? "<" + juce::String (-v) : juce::String (v) + ">";
}

juce::String describe (te::Track& track)
{
    if (getMode (track) == Mode::dualPan)
        return "L" + panText (getLeftPan (track)) + " R" + panText (getRightPan (track));

    const auto w = getWidth (track);
    return w < 0.005f ? juce::String ("Mono") : juce::String (juce::roundToInt (w * 100.0f)) + "%";
}

//==============================================================================
juce::String runTest (te::Edit& edit)
{
    juce::String report;
    auto line = [&report] (const juce::String& t) { report << t << juce::newLine; };

    auto tracks = te::getAudioTracks (edit);

    if (tracks.isEmpty())
        return "no audio track";

    auto& track = *tracks.getFirst();
    line ("before: " + describe (track) + ", plugin " + (find (track) != nullptr ? "there" : "none"));

    // What a mode does to one block: left = 1, right = 0 (a signal only on the left).
    auto process = [&track] (float inL, float inR)
    {
        juce::AudioBuffer<float> buffer (2, 4);

        for (int i = 0; i < 4; ++i) { buffer.setSample (0, i, inL); buffer.setSample (1, i, inR); }

        if (auto* s = find (track))
        {
            s->initialise ({ te::TimePosition(), 48000.0, 4 });
            te::PluginRenderContext rc (&buffer, 0, 4, nullptr, 0.0, te::TimeRange(), false, false, false, false);
            s->applyToBuffer (rc);
        }

        return juce::String (buffer.getSample (0, 0), 3) + " / " + juce::String (buffer.getSample (1, 0), 3);
    };

    setWidth (track, 0.0f);
    line ("width 0 (" + describe (track) + "), left only in -> " + process (1.0f, 0.0f) + " (both 0.5: mono)");
    setWidth (track, 1.0f);
    line ("width 100% -> " + process (1.0f, 0.0f) + " (unchanged)");
    setWidth (track, 2.0f);
    line ("width 200% -> " + process (1.0f, 0.0f) + " (side doubled: 1.5 / -0.5)");

    if (auto vp = TrackStacks::getVolumePlugin (track))
        vp->setPan (0.4f);

    setDualPan (track, -1.0f, 1.0f);
    line ("dual pan hard L / hard R (" + describe (track) + "), left only in -> " + process (1.0f, 0.0f) + " (unchanged); fader pan now "
          + juce::String (TrackStacks::getVolumePlugin (track) != nullptr ? TrackStacks::getVolumePlugin (track)->getPan() : -9.0f, 2));
    setDualPan (track, 0.0f, 0.0f);
    line ("dual pan both centre (" + describe (track) + "), left only in -> " + process (1.0f, 0.0f) + " (0.707 / 0.707)");
    setDualPan (track, 1.0f, -1.0f);
    line ("dual pan swapped (" + describe (track) + "), left only in -> " + process (1.0f, 0.0f) + " (0 / 1)");

    edit.getUndoManager().undo();
    line ("undo: " + describe (track));

    // Automation: a width lane from 0 (mono) at 1 s to 2 (200%) at 3 s; at 2 s the stage plays 100%.
    setWidth (track, 1.0f);

    if (auto* stereo = find (track))
    {
        auto& curve = stereo->widthParam->getCurve();
        curve.clear (nullptr);
        curve.addPoint (te::TimePosition::fromSeconds (1.0), 0.0f, 0.0f, nullptr);
        curve.addPoint (te::TimePosition::fromSeconds (3.0), 2.0f, 0.0f, nullptr);
        stereo->widthParam->updateToFollowCurve (te::TimePosition::fromSeconds (2.0));
        line ("width automated 0 -> 200% over 1-3 s: at 2 s the parameter is " + juce::String (stereo->widthParam->getCurrentValue(), 2)
              + ", left only in -> " + process (1.0f, 0.0f) + " (unchanged at 100%)");
        stereo->widthParam->updateToFollowCurve (te::TimePosition::fromSeconds (1.0));
        line ("at 1 s: " + juce::String (stereo->widthParam->getCurrentValue(), 2) + ", left only in -> " + process (1.0f, 0.0f) + " (mono)");
        line ("lane key for the Edit window: " + stereo->itemID.toString() + "/" + stereo->widthParam->paramID);
        curve.clear (nullptr);
    }

    return report;
}
}
