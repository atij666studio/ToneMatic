#pragma once

#include <JuceHeader.h>
#include <set>
#include "ClipTools.h"
#include "PiecewiseStretch.h"
#include "SessionFiles.h"

namespace te = tracktion;

// Warp markers on an audio clip: PT's Elastic Audio warp view, Logic's Flex
// Time, Reaper's stretch markers. Each marker pins a point of the clip's
// original audio (its source time) to a point in the clip (its warp time);
// dragging one stretches the audio either side of it (pitch kept) and leaves
// the other markers where they are. The first and last hold the file's start
// and end.
//
// Kept in the clip's state (a WARP child: the original file, and a MARK per
// marker), so markers save with the session and undo like any edit. The clip
// plays a warped copy of the original, rendered with PiecewiseStretch (the
// Pitch Editor's stretcher) in the background after each change and cached
// by its markers -- undo just switches back to the earlier copy.
//
// Times: "warp time" is the warped copy's time (the clip's content time,
// what its offset is measured in), "edit time" is the timeline.
namespace WarpMarkers
{
    inline const juce::Identifier warpType { "WARP" }, markType { "MARK" }, originalProp { "original" },
                                  sourceProp { "s" }, warpProp { "w" };

    inline juce::ValueTree getState (const te::AudioClipBase& clip)   { return clip.state.getChildWithName (warpType); }
    inline bool isOn (const te::AudioClipBase& clip)                  { return getState (clip).isValid(); }

    struct Marker { double source, warp; };

    inline std::vector<Marker> getMarkers (const te::AudioClipBase& clip)
    {
        std::vector<Marker> markers;

        for (auto m : getState (clip))
            if (m.hasType (markType))
                markers.push_back ({ (double) m[sourceProp], (double) m[warpProp] });

        std::sort (markers.begin(), markers.end(), [] (auto& a, auto& b) { return a.warp < b.warp; });
        return markers;
    }

    inline juce::File getOriginalFile (const te::AudioClipBase& clip)
    {
        auto path = getState (clip)[originalProp].toString();
        return path.isEmpty() ? juce::File() : te::SourceFileReference::findFileFromString (clip.edit, path);
    }

    //==============================================================================
    inline double speed (const te::AudioClipBase& clip)
    {
        auto r = clip.getSpeedRatio();
        return r > 0.0 ? r : 1.0;
    }

    inline double warpToEditTime (const te::AudioClipBase& clip, double warp)
    {
        auto pos = clip.getPosition();
        return pos.getStart().inSeconds() + (warp - pos.getOffset().inSeconds()) / speed (clip);
    }

    inline double editToWarpTime (const te::AudioClipBase& clip, double editTime)
    {
        auto pos = clip.getPosition();
        return pos.getOffset().inSeconds() + (editTime - pos.getStart().inSeconds()) * speed (clip);
    }

    // A warp time -> the source time playing there, through the markers.
    inline double warpToSource (const std::vector<Marker>& m, double warp)
    {
        if (m.size() < 2)
            return warp;

        for (size_t i = 1; i < m.size(); ++i)
        {
            if (warp <= m[i].warp || i + 1 == m.size())
            {
                auto& a = m[i - 1];
                auto& b = m[i];
                const auto span = b.warp - a.warp;
                return span > 0.0 ? a.source + (warp - a.warp) * (b.source - a.source) / span : a.source;
            }
        }

        return warp;
    }

    //==============================================================================
    // The warped copy for the clip's markers: where it goes, and making it.
    inline juce::File getRenderFile (const te::AudioClipBase& clip)
    {
        auto original = getOriginalFile (clip);
        juce::String key = original.getFullPathName();

        for (auto& m : getMarkers (clip))
            key << "|" << juce::String (m.source, 6) << ":" << juce::String (m.warp, 6);

        auto sessionFile = clip.edit.editFileRetriever ? clip.edit.editFileRetriever() : juce::File();
        auto folder = sessionFile != juce::File() ? SessionFiles::getAudioFolder (sessionFile).getChildFile ("Warped")
                                                  : clip.edit.getTempDirectory (true).getChildFile ("Warped");
        return folder.getChildFile (juce::File::createLegalFileName (original.getFileNameWithoutExtension())
                                     + "_warp_" + juce::String::toHexString (key.hashCode64()) + ".wav");
    }

    // Renders `original` through `markers` into `dest` (any thread). True if written.
    inline bool renderFile (const juce::File& original, std::vector<Marker> markers, const juce::File& dest)
    {
        juce::AudioFormatManager fm;
        fm.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> reader (fm.createReaderFor (original));

        if (reader == nullptr || markers.size() < 2)
            return false;

        juce::AudioBuffer<float> in ((int) reader->numChannels, (int) reader->lengthInSamples), out;
        reader->read (&in, 0, in.getNumSamples(), 0, true, true);

        std::vector<std::pair<double, double>> map;

        for (auto& m : markers)
            map.push_back ({ m.source, m.warp });

        PiecewiseStretch::apply (in, reader->sampleRate, map, out);

        dest.getParentDirectory().createDirectory();
        auto temp = dest.getSiblingFile (dest.getFileNameWithoutExtension() + ".part");
        temp.deleteFile();
        std::unique_ptr<juce::AudioFormatWriter> writer;

        if (std::unique_ptr<juce::OutputStream> stream { temp.createOutputStream() })
            writer = juce::WavAudioFormat().createWriterFor (stream, juce::AudioFormatWriterOptions().withSampleRate (reader->sampleRate)
                                                                 .withNumChannels (out.getNumChannels()).withBitsPerSample (24));

        if (writer == nullptr || ! writer->writeFromAudioSampleBuffer (out, 0, out.getNumSamples()))
            return false;

        writer.reset();
        return temp.moveFileTo (dest);
    }

    // Points the clip at a rendered copy (not an undo step of its own: it
    // follows the markers, which are).
    inline void useFile (te::AudioClipBase& clip, const juce::File& file)
    {
        auto path = te::SourceFileReference::findPathFromFile (clip.edit, file, true).replaceCharacter ('\\', '/');

        if (clip.state[te::IDs::source].toString() != path)
            clip.state.setProperty (te::IDs::source, path, nullptr);
    }

    // The warped copies being rendered now (by path).
    inline std::set<juce::String>& rendering()
    {
        static std::set<juce::String> files;
        return files;
    }

    // True while the clip's new warped audio is still being made (it plays the previous one meanwhile).
    inline bool isRendering (const te::AudioClipBase& clip)
    {
        return isOn (clip) && rendering().count (getRenderFile (clip).getFullPathName()) > 0;
    }

    // Makes the clip play its markers' copy: switches straight to it if it's
    // been made already, otherwise renders it in the background (now: on
    // this thread, for tests and offline renders).
    inline void sync (te::AudioClipBase& clip, bool now = false)
    {
        if (! isOn (clip))
            return;

        auto dest = getRenderFile (clip);

        if (dest.existsAsFile())
            return useFile (clip, dest);

        if (now)
        {
            if (renderFile (getOriginalFile (clip), getMarkers (clip), dest))
                useFile (clip, dest);

            return;
        }

        auto& inProgress = rendering();

        if (! inProgress.insert (dest.getFullPathName()).second)
            return;

        te::Clip::Ptr cp (&clip);
        auto original = getOriginalFile (clip);
        auto markers = getMarkers (clip);

        juce::Thread::launch ([cp, original, markers, dest]
        {
            const bool ok = renderFile (original, markers, dest);

            juce::MessageManager::callAsync ([cp, dest, ok]
            {
                rendering().erase (dest.getFullPathName());

                if (auto* c = dynamic_cast<te::AudioClipBase*> (cp.get()); ok && c != nullptr && c->getTrack() != nullptr)
                    if (getRenderFile (*c) == dest)   // still what its markers want
                        useFile (*c, dest);
            });
        });
    }

    //==============================================================================
    inline void setOn (te::AudioClipBase& clip, bool on)
    {
        auto* um = &clip.edit.getUndoManager();

        if (on && ! isOn (clip))
        {
            const auto file = clip.getSourceFileReference().getFile();
            const auto length = te::AudioFile (clip.edit.engine, file).getLength();

            juce::ValueTree warp (warpType);
            warp.setProperty (originalProp, clip.state[te::IDs::source], nullptr);

            for (auto t : { 0.0, length })
            {
                juce::ValueTree m (markType);
                m.setProperty (sourceProp, t, nullptr);
                m.setProperty (warpProp, t, nullptr);
                warp.appendChild (m, nullptr);
            }

            clip.state.appendChild (warp, um);   // plays the original as it is until a marker moves
        }
        else if (! on && isOn (clip))
        {
            clip.state.setProperty (te::IDs::source, getState (clip)[originalProp], um);
            clip.state.removeChild (getState (clip), um);
        }
    }

    // A marker at this point of the timeline, pinning the audio that plays there now.
    inline void addAt (te::AudioClipBase& clip, double editTime)
    {
        if (! isOn (clip))
            return;

        const auto warp = editToWarpTime (clip, editTime);
        auto markers = getMarkers (clip);

        for (auto& m : markers)
            if (std::abs (m.warp - warp) < 0.005)
                return;

        juce::ValueTree m (markType);
        m.setProperty (sourceProp, warpToSource (markers, warp), nullptr);
        m.setProperty (warpProp, warp, nullptr);
        getState (clip).appendChild (m, &clip.edit.getUndoManager());
    }

    // The MARK tree of the index'th marker (in time order).
    inline juce::ValueTree markTree (const te::AudioClipBase& clip, int index)
    {
        auto markers = getMarkers (clip);

        if (index < 0 || index >= (int) markers.size())
            return {};

        for (auto m : getState (clip))
            if (m.hasType (markType) && (double) m[warpProp] == markers[(size_t) index].warp)
                return m;

        return {};
    }

    // Moves a marker to a point of the timeline (kept between its
    // neighbours); the end markers stay put. Call sync() when the drag ends.
    inline void moveTo (te::AudioClipBase& clip, int index, double editTime)
    {
        auto markers = getMarkers (clip);

        if (index <= 0 || index >= (int) markers.size() - 1)
            return;

        const auto lo = markers[(size_t) index - 1].warp + 0.005, hi = markers[(size_t) index + 1].warp - 0.005;

        if (hi > lo)
            if (auto m = markTree (clip, index); m.isValid())
                m.setProperty (warpProp, juce::jlimit (lo, hi, editToWarpTime (clip, editTime)), &clip.edit.getUndoManager());
    }

    inline void remove (te::AudioClipBase& clip, int index)
    {
        auto markers = getMarkers (clip);

        if (index > 0 && index < (int) markers.size() - 1)
            if (auto m = markTree (clip, index); m.isValid())
                getState (clip).removeChild (m, &clip.edit.getUndoManager());
    }

    // Back to no warping (the end markers where they started).
    inline void clear (te::AudioClipBase& clip)
    {
        if (! isOn (clip))
            return;

        auto* um = &clip.edit.getUndoManager();
        auto state = getState (clip);
        auto markers = getMarkers (clip);

        for (int i = state.getNumChildren(); --i >= 0;)
        {
            auto m = state.getChild (i);

            if ((double) m[warpProp] == markers.front().warp || (double) m[warpProp] == markers.back().warp)
                m.setProperty (warpProp, m[sourceProp], um);
            else
                state.removeChild (i, um);
        }
    }

    // A marker at every transient in the clip as it plays now; returns how many were added.
    inline int addAtTransients (te::AudioClipBase& clip)
    {
        if (! isOn (clip))
            return 0;

        const auto offset = clip.getPosition().getOffset().inSeconds();
        auto markers = getMarkers (clip);
        auto state = getState (clip);
        int added = 0;

        for (auto t : ClipTools::findTransients (ClipTools::getEnvelopeDb (clip)))
        {
            const auto warp = offset + t;   // the envelope reads the playing file from the clip's offset
            bool nearOne = false;

            for (auto& m : markers)
                nearOne = nearOne || std::abs (m.warp - warp) < 0.02;

            if (nearOne || t < 0.01)
                continue;

            juce::ValueTree m (markType);
            m.setProperty (sourceProp, warpToSource (markers, warp), nullptr);
            m.setProperty (warpProp, warp, nullptr);
            state.appendChild (m, &clip.edit.getUndoManager());
            markers.push_back ({ (double) m[sourceProp], warp });
            std::sort (markers.begin(), markers.end(), [] (auto& a, auto& b) { return a.warp < b.warp; });
            ++added;
        }

        return added;
    }

    // Audio quantize (PT's Elastic Audio quantize, Logic's Flex quantize):
    // markers at the transients (if it has none yet), then each moved
    // `strength` of the way to its grid line (`snap`: an edit time -> its
    // grid line). Two hits on one grid line keep only the first's marker.
    // Returns how many markers moved; call sync() after.
    inline int quantize (te::AudioClipBase& clip, std::function<double (double)> snap, double strength = 1.0)
    {
        setOn (clip, true);

        if (getMarkers (clip).size() <= 2)
            addAtTransients (clip);

        auto markers = getMarkers (clip);
        juce::Array<juce::ValueTree> trees;

        for (int i = 0; i < (int) markers.size(); ++i)
            trees.add (markTree (clip, i));

        auto* um = &clip.edit.getUndoManager();
        double previous = markers.front().warp;
        int moved = 0;

        for (int i = 1; i < (int) markers.size() - 1; ++i)
        {
            const auto w = markers[(size_t) i].warp;
            const auto target = editToWarpTime (clip, snap (warpToEditTime (clip, w)));
            const auto to = w + (target - w) * strength;

            if (to <= previous + 0.005 || to >= markers.back().warp - 0.005)
            {
                getState (clip).removeChild (trees[i], um);   // collides with the one before
                continue;
            }

            if (std::abs (to - w) > 1.0e-6)
            {
                trees[i].setProperty (warpProp, to, um);
                ++moved;
            }

            previous = to;
        }

        return moved;
    }

    // The marker within `pixels` of this edit time (none at the ends), or -1.
    inline int markerNear (const te::AudioClipBase& clip, double editTime, double secondsPerPixel, int pixels = 4)
    {
        if (! isOn (clip))
            return -1;

        auto markers = getMarkers (clip);
        int best = -1;
        double bestDistance = pixels * secondsPerPixel;

        for (int i = 1; i < (int) markers.size() - 1; ++i)
        {
            const auto d = std::abs (warpToEditTime (clip, markers[(size_t) i].warp) - editTime);

            if (d <= bestDistance)
            {
                best = i;
                bestDistance = d;
            }
        }

        return best;
    }
}
