#pragma once

#include <JuceHeader.h>

namespace te = tracktion;

// PT's clip gain line (Reaper's take volume envelope): a gain curve drawn on
// an audio clip -- ride a vocal's words, dip a breath -- that belongs to the
// clip's audio, so it moves, trims and copies with it. Kept as a clip FX
// ("Clip Gain Line") holding points of (source time, dB); between points the
// gain is a straight line in dB, before the first and after the last it
// holds. The Edit window draws it over audio clips (View > Clip Gain Lines).
namespace ClipGainLine
{
    constexpr float minDb = -36.0f, maxDb = 12.0f;
    inline const juce::Identifier pointType { "GAINPOINT" }, timeProp { "t" }, dbProp { "db" };

    struct Point { double time; float db; };   // time: in the source file, seconds

    class Plugin : public te::Plugin
    {
    public:
        explicit Plugin (te::PluginCreationInfo info) : te::Plugin (info)
        {
            rebuild();
        }

        ~Plugin() override
        {
            watchedClip.state.removeListener (&watchedClip);
            notifyListenersOfDeletion();
        }

        static inline const char* xmlTypeName = "tonematicClipGainLine";
        static const char* getPluginName()   { return "Clip Gain Line"; }

        juce::String getName() const override                    { return getPluginName(); }
        juce::String getPluginType() override                    { return xmlTypeName; }
        juce::String getShortName (int) override                 { return "Gain Line"; }
        juce::String getSelectableDescription() override         { return getPluginName(); }
        juce::String getVendor() override                        { return "ToneMatic"; }
        bool canBeAddedToClip() override                         { return true; }
        int getNumOutputChannelsGivenInputs (int numInputs) override  { return numInputs; }
        BusLayout getBusses() const override                     { return BusLayout::singleStereoInOut(); }

        void initialise (const te::PluginInitialisationInfo& info) override
        {
            sampleRate = info.sampleRate;
            updateClipPosition();

            // Follow the clip as it's moved or trimmed while playing.
            if (auto* clip = getOwnerClip(); clip != nullptr && clip->state != watchedClip.state)
            {
                watchedClip.state.removeListener (&watchedClip);
                watchedClip.state = clip->state;
                watchedClip.state.addListener (&watchedClip);
            }
        }

        void deinitialise() override {}

        std::vector<Point> getPoints() const
        {
            std::vector<Point> points;

            for (auto p : state)
                if (p.hasType (pointType))
                    points.push_back ({ (double) p[timeProp], (float) p[dbProp] });

            std::sort (points.begin(), points.end(), [] (auto& a, auto& b) { return a.time < b.time; });
            return points;
        }

        // dB at a source time, through the points.
        static float dbAt (const std::vector<Point>& points, double time)
        {
            if (points.empty())         return 0.0f;
            if (time <= points.front().time)   return points.front().db;
            if (time >= points.back().time)    return points.back().db;

            for (size_t i = 1; i < points.size(); ++i)
                if (time <= points[i].time)
                {
                    auto& a = points[i - 1];
                    auto& b = points[i];
                    const auto f = b.time > a.time ? (time - a.time) / (b.time - a.time) : 0.0;
                    return a.db + (float) f * (b.db - a.db);
                }

            return points.back().db;
        }

        void applyToBuffer (const te::PluginRenderContext& fc) override
        {
            if (fc.destBuffer == nullptr || fc.bufferNumSamples <= 0)
                return;

            const juce::SpinLock::ScopedTryLockType sl (lock);

            if (! sl.isLocked() || active.empty())
                return;

            // Edit time -> the source time playing there.
            const auto start = clipStart.load(), offset = clipOffset.load(), speed = clipSpeed.load();
            const auto t0 = offset + (fc.editTime.getStart().inSeconds() - start) * speed;
            const auto t1 = offset + (fc.editTime.getEnd().inSeconds() - start) * speed;
            const int n = fc.bufferNumSamples;
            auto g0 = juce::Decibels::decibelsToGain (dbAt (active, t0), -100.0f);

            // A ramp every 32 samples, so a steep line stays smooth.
            for (int i = 0; i < n; i += 32)
            {
                const int len = juce::jmin (32, n - i);
                const auto g1 = juce::Decibels::decibelsToGain (dbAt (active, t0 + (t1 - t0) * (i + len) / n), -100.0f);

                for (int ch = 0; ch < fc.destBuffer->getNumChannels(); ++ch)
                    fc.destBuffer->applyGainRamp (ch, fc.bufferStartSample + i, len, g0, g1);

                g0 = g1;
            }
        }

        // Where the owning clip sits (read by the audio thread).
        void updateClipPosition()
        {
            if (auto* clip = getOwnerClip())
            {
                auto pos = clip->getPosition();
                clipStart = pos.getStart().inSeconds();
                clipOffset = pos.getOffset().inSeconds();

                if (auto* ac = dynamic_cast<te::AudioClipBase*> (clip))
                    clipSpeed = ac->getSpeedRatio() > 0.0 ? ac->getSpeedRatio() : 1.0;
            }
        }

    private:
        // The owning clip's state: its start, offset or speed changing updates the cache.
        struct ClipWatcher : public juce::ValueTree::Listener
        {
            Plugin& owner;
            juce::ValueTree state;

            explicit ClipWatcher (Plugin& p) : owner (p) {}

            void valueTreePropertyChanged (juce::ValueTree& v, const juce::Identifier&) override
            {
                if (v == state)
                    owner.updateClipPosition();
            }
        };

        ClipWatcher watchedClip { *this };
        juce::SpinLock lock;
        std::vector<Point> active;
        std::atomic<double> clipStart { 0.0 }, clipOffset { 0.0 }, clipSpeed { 1.0 };
        double sampleRate = 48000.0;

        void rebuild()
        {
            auto points = getPoints();
            const juce::SpinLock::ScopedLockType sl (lock);
            active = std::move (points);
        }

        // (te::Plugin already listens to its state.)
        void valueTreeChildAdded (juce::ValueTree& p, juce::ValueTree& c) override         { te::Plugin::valueTreeChildAdded (p, c); rebuild(); }
        void valueTreeChildRemoved (juce::ValueTree& p, juce::ValueTree& c, int i) override { te::Plugin::valueTreeChildRemoved (p, c, i); rebuild(); }
        void valueTreePropertyChanged (juce::ValueTree& v, const juce::Identifier& id) override
        {
            te::Plugin::valueTreePropertyChanged (v, id);

            if (v.hasType (pointType))
                rebuild();
        }

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Plugin)
    };

    //==============================================================================
    inline Plugin* find (te::Clip& clip)
    {
        if (auto* list = clip.getPluginList())
            for (auto* p : *list)
                if (auto* line = dynamic_cast<Plugin*> (p))
                    return line;

        return nullptr;
    }

    inline Plugin* getOrCreate (te::Clip& clip)
    {
        if (auto* existing = find (clip))
            return existing;

        auto* list = clip.getPluginList();

        if (list == nullptr)
            return nullptr;

        auto plugin = clip.edit.getPluginCache().createNewPlugin (Plugin::xmlTypeName, {});
        list->insertPlugin (plugin, 0, nullptr);
        return dynamic_cast<Plugin*> (plugin.get());
    }

    inline double editToSource (te::AudioClipBase& clip, double editTime)
    {
        auto pos = clip.getPosition();
        return pos.getOffset().inSeconds() + (editTime - pos.getStart().inSeconds()) * (clip.getSpeedRatio() > 0.0 ? clip.getSpeedRatio() : 1.0);
    }

    inline double sourceToEdit (te::AudioClipBase& clip, double source)
    {
        auto pos = clip.getPosition();
        return pos.getStart().inSeconds() + (source - pos.getOffset().inSeconds()) / (clip.getSpeedRatio() > 0.0 ? clip.getSpeedRatio() : 1.0);
    }

    // A point at this edit time and level; returns its tree.
    inline juce::ValueTree addPoint (te::AudioClipBase& clip, double editTime, float db)
    {
        auto* line = getOrCreate (clip);

        if (line == nullptr)
            return {};

        juce::ValueTree p (pointType);
        p.setProperty (timeProp, editToSource (clip, editTime), nullptr);
        p.setProperty (dbProp, juce::jlimit (minDb, maxDb, db), nullptr);
        line->state.appendChild (p, &clip.edit.getUndoManager());
        return p;
    }
}
