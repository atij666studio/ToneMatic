#include "ScoreView.h"
#include "pt/PTColours.h"

namespace ScoreView
{
namespace
{
    // Music symbols from Windows' own Segoe UI Symbol font.
    juce::String glyph (const char* utf8)   { return juce::String (juce::CharPointer_UTF8 (utf8)); }
    const char* const trebleClef = "\xf0\x9d\x84\x9e";
    const char* const bassClef   = "\xf0\x9d\x84\xa2";
    const char* const restGlyphs[] = { "\xf0\x9d\x84\xbb", "\xf0\x9d\x84\xbc", "\xf0\x9d\x84\xbd", "\xf0\x9d\x84\xbe", "\xf0\x9d\x84\xbf" };   // whole .. 16th

    juce::Font musicFont (float size)   { return juce::Font (juce::FontOptions ("Segoe UI Symbol", size, juce::Font::plain)); }

    // A note (or a piece of one, split at a bar line or into readable values), in 16ths.
    struct Piece
    {
        std::vector<int> pitches;   // a chord: one stem
        int start = 0, length = 0;  // within the bar
        bool tiedIn = false, tiedOut = false, rest = false;
    };

    struct Bar
    {
        std::array<std::vector<Piece>, 2> staves;   // treble, bass
    };

    // Readable values, longest first: whole, dotted half, half, dotted quarter, quarter, dotted 8th, 8th, 16th.
    const int values[] = { 16, 12, 8, 6, 4, 3, 2, 1 };

    std::vector<int> splitIntoValues (int start, int length, int beatLength, bool dotted = true)
    {
        std::vector<int> parts;

        while (length > 0)
        {
            int chosen = 1;

            for (auto v : values)
            {
                if (! dotted && (v == 12 || v == 6 || v == 3))   // rests aren't dotted
                    continue;

                if (! dotted && v > beatLength && start % v != 0)  // and a half rest starts on 1 or 3
                    continue;

                // Short values don't cross a beat; longer ones start on one.
                const bool fits = v <= length && (v >= beatLength ? start % beatLength == 0 : (start % beatLength) + v <= beatLength);

                if (fits)
                {
                    chosen = v;
                    break;
                }
            }

            parts.push_back (chosen);
            start += chosen;
            length -= chosen;
        }

        return parts;
    }

    struct Layout
    {
        int barLength = 16, beatLength = 4, numerator = 4, denominator = 4;
        std::vector<Bar> bars;
    };

    // A note for the score: beats from its start (bar 1, beat 1).
    struct Note { double beat, length; int pitch; };

    Layout buildFrom (const std::vector<Note>& notes, double totalBeats, int numerator, int denominator, int quantise)
    {
        Layout layout;
        layout.numerator = numerator;
        layout.denominator = juce::jmax (1, denominator);
        layout.barLength = juce::jmax (1, layout.numerator * 16 / layout.denominator);
        layout.beatLength = juce::jmax (1, 16 / layout.denominator);

        const int totalSixteenths = juce::jmax (layout.barLength, (int) std::ceil (totalBeats * 4.0 - 0.01));
        const int numBars = (totalSixteenths + layout.barLength - 1) / layout.barLength;
        layout.bars.resize ((size_t) numBars);

        auto q = [quantise] (double sixteenths) { return juce::roundToInt (sixteenths / quantise) * quantise; };

        // Notes quantised, grouped by staff and start into chords, cut at the next onset.
        std::array<std::map<int, std::pair<std::vector<int>, int>>, 2> onsets;   // staff -> start -> (pitches, length)

        for (auto& n : notes)
        {
            if (n.beat < -0.01 || n.beat >= totalBeats)
                continue;

            const int start = juce::jmax (0, q (n.beat * 4.0));
            const int length = juce::jmax (quantise, q (n.length * 4.0));
            auto& slot = onsets[n.pitch >= 60 ? 0 : 1][start];
            slot.first.push_back (n.pitch);
            slot.second = slot.second == 0 ? length : juce::jmin (slot.second, length);
        }

        for (int staff = 0; staff < 2; ++staff)
        {
            auto& events = onsets[(size_t) staff];

            for (auto it = events.begin(); it != events.end(); ++it)
            {
                auto next = std::next (it);
                int length = it->second.second;

                if (next != events.end())
                    length = juce::jmin (length, next->first - it->first);

                length = juce::jmin (length, numBars * layout.barLength - it->first);

                // Into the bars it covers (tied across bar lines), then readable values.
                int pos = it->first, left = length;
                bool tiedIn = false;

                while (left > 0)
                {
                    const int bar = pos / layout.barLength, inBar = pos % layout.barLength;
                    const int here = juce::jmin (left, layout.barLength - inBar);
                    auto parts = splitIntoValues (inBar, here, layout.beatLength);
                    int at = inBar;

                    for (size_t p = 0; p < parts.size(); ++p)
                    {
                        Piece piece;
                        piece.pitches = it->second.first;
                        std::sort (piece.pitches.begin(), piece.pitches.end());
                        piece.start = at;
                        piece.length = parts[p];
                        piece.tiedIn = tiedIn || p > 0;
                        piece.tiedOut = p + 1 < parts.size() || left > here;
                        layout.bars[(size_t) bar].staves[(size_t) staff].push_back (piece);
                        at += parts[p];
                    }

                    tiedIn = true;
                    pos += here;
                    left -= here;
                }
            }

            // Rests in the gaps.
            for (auto& bar : layout.bars)
            {
                auto& pieces = bar.staves[(size_t) staff];
                std::sort (pieces.begin(), pieces.end(), [] (const Piece& a, const Piece& b) { return a.start < b.start; });
                std::vector<Piece> rests;
                int cursor = 0;

                auto addRest = [&] (int from, int to)
                {
                    if (from == 0 && to == layout.barLength)   // a whole bar's rest
                    {
                        Piece r; r.rest = true; r.start = 0; r.length = layout.barLength;
                        rests.push_back (r);
                        return;
                    }

                    int at = from;

                    for (auto v : splitIntoValues (from, to - from, layout.beatLength, false))
                    {
                        Piece r; r.rest = true; r.start = at; r.length = v;
                        rests.push_back (r);
                        at += v;
                    }
                };

                for (auto& p : pieces)
                {
                    if (p.start > cursor)
                        addRest (cursor, p.start);

                    cursor = juce::jmax (cursor, p.start + p.length);
                }

                if (cursor < layout.barLength)
                    addRest (cursor, layout.barLength);

                pieces.insert (pieces.end(), rests.begin(), rests.end());
                std::sort (pieces.begin(), pieces.end(), [] (const Piece& a, const Piece& b) { return a.start < b.start; });
            }
        }

        return layout;
    }

    // One clip, from its own start.
    Layout build (te::MidiClip& clip, int quantise)
    {
        const auto& sig = clip.edit.tempoSequence.getTimeSigAt (clip.getPosition().getStart());
        const double offset = clip.getOffsetInBeats().inBeats();
        std::vector<Note> notes;

        for (auto* n : clip.getSequence().getNotes())
            notes.push_back ({ n->getStartBeat().inBeats() - offset, n->getLengthBeats().inBeats(), n->getNoteNumber() });

        return buildFrom (notes, clip.getLengthInBeats().inBeats(), sig.numerator.get(), sig.denominator.get(), quantise);
    }

    // A whole track: every MIDI clip's notes where they play, from bar 1 of the session.
    Layout buildTrack (te::AudioTrack& track, int quantise)
    {
        auto& ts = track.edit.tempoSequence;
        const auto& sig = ts.getTimeSigAt (te::TimePosition());
        std::vector<Note> notes;
        double end = 0.0;

        for (auto* c : track.getClips())
            if (auto* mc = dynamic_cast<te::MidiClip*> (c); mc != nullptr && ! mc->isMuted())
            {
                const double clipStart = mc->getStartBeat().inBeats(), clipEnd = mc->getEndBeat().inBeats();
                const double offset = mc->getOffsetInBeats().inBeats();
                end = juce::jmax (end, clipEnd);

                for (auto* n : mc->getSequence().getNotes())
                {
                    const double beat = clipStart + n->getStartBeat().inBeats() - offset;

                    if (beat >= clipStart - 0.001 && beat < clipEnd)
                        notes.push_back ({ beat, juce::jmin (n->getLengthBeats().inBeats(), clipEnd - beat), n->getNoteNumber() });
                }
            }

        return buildFrom (notes, end, sig.numerator.get(), sig.denominator.get(), quantise);
    }

    // A pitch's place on the staff: diatonic steps (C0 = 0), and whether it's sharp.
    std::pair<int, bool> diatonic (int pitch)
    {
        static const int letter[] = { 0, 0, 1, 1, 2, 3, 3, 4, 4, 5, 5, 6 };
        static const bool sharp[] = { false, true, false, true, false, false, true, false, true, false, true, false };
        return { (pitch / 12 - 1) * 7 + letter[pitch % 12], sharp[pitch % 12] };
    }

    // Where things were drawn, for clicks: each bar's staves and each note head.
    struct HitMap
    {
        struct Staff { juce::Rectangle<float> area; int bar, staff; float contentX, inner, bottomY; };
        struct Head  { juce::Point<float> at; int pitch, bar, start; };
        std::vector<Staff> staves;
        std::vector<Head> heads;
        float space = 8.0f;
        int barLength = 16;
    };

    struct Painter
    {
        juce::Graphics& g;
        float s;            // staff space
        juce::Colour ink;
        int heads = 0, rests = 0;

        // Bottom lines: treble E4 (diatonic 30), bass G2 (18).
        static int bottomStep (int staff)   { return staff == 0 ? 30 : 18; }

        float yOf (int staff, float bottomLineY, int step) const   { return bottomLineY - (float) (step - bottomStep (staff)) * s * 0.5f; }

        void staffLines (float x1, float x2, float bottomLineY)
        {
            g.setColour (ink.withAlpha (0.8f));

            for (int i = 0; i < 5; ++i)
                g.drawHorizontalLine ((int) (bottomLineY - (float) i * s), x1, x2);
        }

        void head (float x, float y, bool open)
        {
            juce::Path p;
            p.addEllipse (-s * 0.62f, -s * 0.42f, s * 1.24f, s * 0.84f);
            p.applyTransform (juce::AffineTransform::rotation (-0.35f).translated (x, y));
            g.setColour (ink);

            if (open)
                g.strokePath (p, juce::PathStrokeType (s * 0.16f));
            else
                g.fillPath (p);

            ++heads;
        }

        void ledgers (int staff, float x, float bottomLineY, int step)
        {
            g.setColour (ink.withAlpha (0.8f));
            const int bottom = bottomStep (staff), top = bottom + 8;

            for (int st = bottom - 2; st >= step; st -= 2)
                g.drawHorizontalLine ((int) yOf (staff, bottomLineY, st), x - s * 0.95f, x + s * 0.95f);

            for (int st = top + 2; st <= step; st += 2)
                g.drawHorizontalLine ((int) yOf (staff, bottomLineY, st), x - s * 0.95f, x + s * 0.95f);
        }

        void rest (float x, float bottomLineY, int length)
        {
            const int index = length >= 16 ? 0 : length >= 8 ? 1 : length >= 4 ? 2 : length >= 2 ? 3 : 4;
            g.setColour (ink);
            g.setFont (musicFont (s * 4.0f));
            g.drawText (glyph (restGlyphs[index]), juce::Rectangle<float> (s * 3.0f, s * 6.0f).withCentre ({ x, bottomLineY - s * 2.0f }),
                        juce::Justification::centred, false);
            ++rests;
        }
    };

    // Draws the score; returns the height it needed.
    // The score of a layout, `width` wide; its height. `breaks` (if given) gets
    // the y between one system and the next (where a page may end).
    float paintLayout (juce::Graphics& g, const Layout& layout, float width, float scale, juce::String* stats, std::vector<float>* breaks = nullptr,
                       HitMap* hits = nullptr)
    {
        Painter p { g, 8.0f * scale, juce::Colour (0xff141414) };
        const float s = p.s;

        if (hits != nullptr)
        {
            *hits = {};
            hits->space = s;
            hits->barLength = layout.barLength;
        }

        const float margin = s * 3.0f, systemGap = s * 7.0f, staffGap = s * 9.0f;
        const float clefWidth = s * 4.2f, timeWidth = s * 2.6f;
        const float minPieceWidth = s * 3.2f;

        // Each bar as wide as its busiest staff needs.
        std::vector<float> barWidths;

        for (auto& bar : layout.bars)
            barWidths.push_back (juce::jmax (s * 10.0f, (float) juce::jmax (bar.staves[0].size(), bar.staves[1].size()) * minPieceWidth + s * 2.0f));

        g.setColour (juce::Colour (0xfffbf8f1));   // paper
        g.fillAll();

        float y = margin + s * 3.0f;
        size_t barIndex = 0;
        bool firstSystem = true;

        while (barIndex < layout.bars.size())
        {
            const float trebleBottom = y + s * 4.0f, bassBottom = trebleBottom + staffGap;
            float x = margin + clefWidth + (firstSystem ? timeWidth : 0.0f);

            // How many bars fit on this system.
            size_t end = barIndex;
            float used = 0.0f;

            while (end < layout.bars.size() && (end == barIndex || x + used + barWidths[end] <= width - margin))
                used += barWidths[end++];

            // Stretch the bars to the full width.
            const float stretch = end < layout.bars.size() ? (width - margin - x) / used : 1.0f;

            p.staffLines (margin, x + used * stretch, trebleBottom);
            p.staffLines (margin, x + used * stretch, bassBottom);
            g.setColour (p.ink);
            g.drawLine (margin, trebleBottom - s * 4.0f, margin, bassBottom, 1.2f * scale);   // the system's left line

            if (! firstSystem)   // the first bar's number, over the line's start
            {
                g.setFont (juce::Font (juce::FontOptions (s * 1.2f)));
                g.setColour (p.ink.withAlpha (0.6f));
                g.drawText (juce::String ((int) barIndex + 1), juce::Rectangle<float> (margin, trebleBottom - s * 6.2f, s * 4.0f, s * 1.5f),
                            juce::Justification::centredLeft, false);
                g.setColour (p.ink);
            }

            // Clefs (and the time signature on the first system).
            g.setFont (musicFont (s * 6.2f));
            g.drawText (glyph (trebleClef), juce::Rectangle<float> (s * 4.0f, s * 9.0f).withCentre ({ margin + s * 2.0f, trebleBottom - s * 1.4f }),
                        juce::Justification::centred, false);
            g.setFont (musicFont (s * 3.6f));
            g.drawText (glyph (bassClef), juce::Rectangle<float> (s * 4.0f, s * 6.0f).withCentre ({ margin + s * 2.0f, bassBottom - s * 2.6f }),
                        juce::Justification::centred, false);

            if (firstSystem)
            {
                g.setFont (juce::Font (juce::FontOptions ("Times New Roman", s * 2.3f, juce::Font::bold)));

                for (auto bottom : { trebleBottom, bassBottom })
                {
                    auto col = juce::Rectangle<float> (margin + clefWidth, bottom - s * 4.0f, timeWidth, s * 2.0f);
                    g.drawText (juce::String (layout.numerator), col, juce::Justification::centred, false);
                    g.drawText (juce::String (layout.denominator), col.translated (0.0f, s * 2.0f), juce::Justification::centred, false);
                }
            }

            for (size_t b = barIndex; b < end; ++b)
            {
                const float barWidth = barWidths[b] * stretch;
                const float inner = barWidth - s * 2.0f;

                for (int staff = 0; staff < 2; ++staff)
                {
                    const float bottom = staff == 0 ? trebleBottom : bassBottom;
                    const auto& pieces = layout.bars[b].staves[(size_t) staff];
                    const int middleStep = Painter::bottomStep (staff) + 4;

                    if (hits != nullptr)
                        hits->staves.push_back ({ juce::Rectangle<float> (x, bottom - s * 7.0f, barWidth, s * 10.0f), (int) b, staff, x + s, inner, bottom });

                    // Beam groups: runs of 8ths/16ths within one beat.
                    std::vector<int> group ((size_t) pieces.size(), -1);
                    int groups = 0;

                    for (size_t i = 0; i < pieces.size(); ++i)
                    {
                        const auto& pc = pieces[i];

                        if (pc.rest || pc.length > 3)
                            continue;

                        if (i > 0 && group[i - 1] >= 0 && pieces[i - 1].start / layout.beatLength == pc.start / layout.beatLength)
                            group[i] = group[i - 1];
                        else
                            group[i] = groups++;
                    }

                    std::map<int, std::vector<size_t>> members;

                    for (size_t i = 0; i < pieces.size(); ++i)
                        if (group[i] >= 0)
                            members[group[i]].push_back (i);

                    // Stem direction: per beam group (by its notes' average), else per chord.
                    auto stemUp = [&] (size_t i)
                    {
                        auto average = [&] (const Piece& pc)
                        {
                            float sum = 0.0f;
                            for (auto pitch : pc.pitches) sum += (float) diatonic (pitch).first;
                            return sum / (float) juce::jmax<size_t> (1, pc.pitches.size());
                        };

                        if (group[i] >= 0 && members[group[i]].size() > 1)
                        {
                            float sum = 0.0f;
                            for (auto m : members[group[i]]) sum += average (pieces[m]);
                            return sum / (float) members[group[i]].size() < (float) middleStep;
                        }

                        return average (pieces[i]) < (float) middleStep;
                    };

                    std::vector<juce::Point<float>> stemEnds (pieces.size());

                    for (size_t i = 0; i < pieces.size(); ++i)
                    {
                        const auto& pc = pieces[i];
                        const float px = x + s + inner * ((float) pc.start + 0.35f) / (float) layout.barLength;

                        if (pc.rest)
                        {
                            p.rest (pc.length >= layout.barLength ? x + barWidth * 0.5f : px, bottom, pc.length);
                            continue;
                        }

                        const bool up = stemUp (i);
                        float lowY = -1.0e9f, highY = 1.0e9f;

                        for (auto pitch : pc.pitches)
                        {
                            auto [step, sharp] = diatonic (pitch);
                            const float hy = p.yOf (staff, bottom, step);
                            p.ledgers (staff, px, bottom, step);
                            p.head (px, hy, pc.length >= 8);

                            if (hits != nullptr && ! pc.tiedIn)
                                hits->heads.push_back ({ { px, hy }, pitch, (int) b, pc.start });
                            lowY = juce::jmax (lowY, hy);
                            highY = juce::jmin (highY, hy);

                            if (sharp)
                            {
                                g.setFont (musicFont (s * 2.4f));
                                g.drawText (glyph ("\xe2\x99\xaf"), juce::Rectangle<float> (s * 1.6f, s * 3.0f).withCentre ({ px - s * 1.6f, hy }),
                                            juce::Justification::centred, false);
                            }

                            if (pc.length == 12 || pc.length == 6 || pc.length == 3)   // dotted
                                g.fillEllipse (juce::Rectangle<float> (s * 0.36f, s * 0.36f).withCentre ({ px + s * 1.05f, hy - s * 0.25f }));

                            if (pc.tiedOut)   // a tie toward the next note
                            {
                                juce::Path tie;
                                const float ty = hy + (up ? s * 0.7f : -s * 0.7f);
                                tie.startNewSubPath (px + s * 0.6f, ty);
                                tie.quadraticTo (px + s * 2.2f, ty + (up ? s * 0.7f : -s * 0.7f), px + s * 3.6f, ty);
                                g.strokePath (tie, juce::PathStrokeType (s * 0.13f));
                            }
                        }

                        if (pc.length < 16)   // the stem
                        {
                            const float sx = up ? px + s * 0.58f : px - s * 0.58f;
                            const float from = up ? lowY : highY;
                            const float to = up ? highY - s * 3.4f : lowY + s * 3.4f;
                            g.drawLine (sx, from, sx, to, s * 0.12f);
                            stemEnds[i] = { sx, to };

                            // A lone 8th or 16th: flags.
                            if (pc.length <= 3 && (group[i] < 0 || members[group[i]].size() < 2))
                                for (int f = 0; f < (pc.length == 1 ? 2 : 1); ++f)
                                {
                                    juce::Path flag;
                                    const float fy = to + (up ? 1.0f : -1.0f) * (float) f * s * 0.8f;
                                    flag.startNewSubPath (sx, fy);
                                    flag.quadraticTo (sx + s * 1.3f, fy + (up ? s * 1.2f : -s * 1.2f), sx + s * 0.9f, fy + (up ? s * 2.4f : -s * 2.4f));
                                    g.strokePath (flag, juce::PathStrokeType (s * 0.2f));
                                }
                        }
                    }

                    // Beams over each group's stems (a second one between 16ths).
                    for (auto& [id, list] : members)
                    {
                        if (list.size() < 2)
                            continue;

                        const auto a = stemEnds[list.front()], z = stemEnds[list.back()];
                        const bool up = stemUp (list.front());
                        auto beamY = [&] (float bx) { return a.y + (z.y - a.y) * (bx - a.x) / juce::jmax (1.0f, z.x - a.x); };
                        auto beam = [&] (float x1, float x2, float drop)
                        {
                            juce::Path path;
                            const float t = s * 0.45f;
                            path.addQuadrilateral (x1, beamY (x1) + drop, x2, beamY (x2) + drop, x2, beamY (x2) + drop + (up ? t : -t), x1, beamY (x1) + drop + (up ? t : -t));
                            g.fillPath (path);
                        };

                        beam (a.x, z.x, 0.0f);

                        for (size_t k = 0; k + 1 < list.size(); ++k)
                            if (pieces[list[k]].length == 1 && pieces[list[k + 1]].length == 1)
                                beam (stemEnds[list[k]].x, stemEnds[list[k + 1]].x, up ? s * 0.75f : -s * 0.75f);
                    }
                }

                x += barWidth;
                g.setColour (p.ink);
                g.drawLine (x, trebleBottom - s * 4.0f, x, trebleBottom, scale);
                g.drawLine (x, bassBottom - s * 4.0f, x, bassBottom, scale);

                // The next bar's number, small, over the bar line (one starting
                // the next line has its number there instead).
                if (b + 1 < end)
                {
                    g.setFont (juce::Font (juce::FontOptions (s * 1.2f)));
                    g.setColour (p.ink.withAlpha (0.6f));
                    g.drawText (juce::String ((int) b + 2), juce::Rectangle<float> (x - s * 2.0f, trebleBottom - s * 6.2f, s * 4.0f, s * 1.5f),
                                juce::Justification::centred, false);
                }
            }

            barIndex = end;
            firstSystem = false;
            y = bassBottom + systemGap;

            if (breaks != nullptr)
                breaks->push_back (bassBottom + systemGap * 0.55f);
        }

        if (stats != nullptr)
            *stats = "bars " + juce::String ((int) layout.bars.size()) + ", note heads " + juce::String (p.heads) + ", rests " + juce::String (p.rests);

        return y + margin;
    }

    float paintScore (juce::Graphics& g, te::MidiClip& clip, float width, float scale, int quantise, juce::String* stats, HitMap* hits = nullptr)
    {
        return paintLayout (g, build (clip, quantise), width, scale, stats, nullptr, hits);
    }

    // A diatonic step (C0 = 0) as its natural pitch.
    int naturalPitch (int step)
    {
        static const int semis[] = { 0, 2, 4, 5, 7, 9, 11 };
        const int octave = (int) std::floor (step / 7.0);
        return juce::jlimit (0, 127, (octave + 1) * 12 + semis[((step % 7) + 7) % 7]);
    }

    //==============================================================================
    // Exports: a score of one or more parts (a clip, or every track with MIDI).
    struct Part
    {
        juce::String name;
        Layout layout;
    };

    // A piece's written value: whole .. 16th, dotted or not (lengths in 16ths).
    const char* typeOf (int sixteenths, bool& dotted)
    {
        dotted = sixteenths == 12 || sixteenths == 6 || sixteenths == 3;

        switch (dotted ? sixteenths * 2 / 3 : sixteenths)
        {
            case 16: return "whole";
            case 8:  return "half";
            case 4:  return "quarter";
            case 2:  return "eighth";
            default: return "16th";
        }
    }

    // MusicXML 4.0, partwise: a grand staff per part, divisions of a 16th.
    juce::String toMusicXml (const std::vector<Part>& parts, const juce::String& title, double bpm)
    {
        juce::XmlElement score ("score-partwise");
        score.setAttribute ("version", "4.0");
        score.createNewChildElement ("work")->createNewChildElement ("work-title")->addTextElement (title);

        auto* ident = score.createNewChildElement ("identification");
        auto* encoding = ident->createNewChildElement ("encoding");
        encoding->createNewChildElement ("software")->addTextElement ("ToneMatic");
        encoding->createNewChildElement ("encoding-date")->addTextElement (juce::Time::getCurrentTime().formatted ("%Y-%m-%d"));

        auto* list = score.createNewChildElement ("part-list");

        for (size_t i = 0; i < parts.size(); ++i)
        {
            auto* sp = list->createNewChildElement ("score-part");
            sp->setAttribute ("id", "P" + juce::String ((int) i + 1));
            sp->createNewChildElement ("part-name")->addTextElement (parts[i].name);
        }

        static const char* steps[] = { "C", "C", "D", "D", "E", "F", "F", "G", "G", "A", "A", "B" };
        static const bool sharp[] = { false, true, false, true, false, false, true, false, true, false, true, false };

        for (size_t i = 0; i < parts.size(); ++i)
        {
            const auto& layout = parts[i].layout;
            auto* part = score.createNewChildElement ("part");
            part->setAttribute ("id", "P" + juce::String ((int) i + 1));

            for (size_t b = 0; b < layout.bars.size(); ++b)
            {
                auto* measure = part->createNewChildElement ("measure");
                measure->setAttribute ("number", (int) b + 1);

                if (b == 0)
                {
                    auto* attributes = measure->createNewChildElement ("attributes");
                    attributes->createNewChildElement ("divisions")->addTextElement ("4");
                    attributes->createNewChildElement ("key")->createNewChildElement ("fifths")->addTextElement ("0");
                    auto* time = attributes->createNewChildElement ("time");
                    time->createNewChildElement ("beats")->addTextElement (juce::String (layout.numerator));
                    time->createNewChildElement ("beat-type")->addTextElement (juce::String (layout.denominator));
                    attributes->createNewChildElement ("staves")->addTextElement ("2");

                    for (auto [number, sign, line] : { std::tuple { 1, "G", 2 }, std::tuple { 2, "F", 4 } })
                    {
                        auto* clef = attributes->createNewChildElement ("clef");
                        clef->setAttribute ("number", number);
                        clef->createNewChildElement ("sign")->addTextElement (sign);
                        clef->createNewChildElement ("line")->addTextElement (juce::String (line));
                    }

                    if (i == 0 && bpm > 0.0)
                    {
                        auto* direction = measure->createNewChildElement ("direction");
                        direction->setAttribute ("placement", "above");
                        auto* metronome = direction->createNewChildElement ("direction-type")->createNewChildElement ("metronome");
                        metronome->createNewChildElement ("beat-unit")->addTextElement ("quarter");
                        metronome->createNewChildElement ("per-minute")->addTextElement (juce::String (juce::roundToInt (bpm)));
                        direction->createNewChildElement ("sound")->setAttribute ("tempo", juce::String (bpm, 2));
                    }
                }

                for (int staff = 0; staff < 2; ++staff)
                {
                    if (staff == 1)
                        measure->createNewChildElement ("backup")->createNewChildElement ("duration")->addTextElement (juce::String (layout.barLength));

                    for (auto& piece : layout.bars[b].staves[(size_t) staff])
                    {
                        bool dotted = false;
                        const auto* type = typeOf (piece.length, dotted);
                        const bool wholeBarRest = piece.rest && piece.length == layout.barLength;
                        const auto pitches = piece.rest ? std::vector<int> { -1 } : piece.pitches;

                        for (size_t k = 0; k < pitches.size(); ++k)
                        {
                            auto* note = measure->createNewChildElement ("note");

                            if (k > 0)
                                note->createNewChildElement ("chord");

                            if (piece.rest)
                            {
                                auto* rest = note->createNewChildElement ("rest");
                                if (wholeBarRest) rest->setAttribute ("measure", "yes");
                            }
                            else
                            {
                                const int pc = pitches[k] % 12;
                                auto* pitch = note->createNewChildElement ("pitch");
                                pitch->createNewChildElement ("step")->addTextElement (steps[pc]);
                                if (sharp[pc]) pitch->createNewChildElement ("alter")->addTextElement ("1");
                                pitch->createNewChildElement ("octave")->addTextElement (juce::String (pitches[k] / 12 - 1));
                            }

                            note->createNewChildElement ("duration")->addTextElement (juce::String (piece.length));

                            if (piece.tiedIn)  note->createNewChildElement ("tie")->setAttribute ("type", "stop");
                            if (piece.tiedOut) note->createNewChildElement ("tie")->setAttribute ("type", "start");

                            note->createNewChildElement ("voice")->addTextElement (staff == 0 ? "1" : "2");

                            if (! wholeBarRest)
                            {
                                note->createNewChildElement ("type")->addTextElement (type);
                                if (dotted) note->createNewChildElement ("dot");
                            }

                            note->createNewChildElement ("staff")->addTextElement (juce::String (staff + 1));

                            if (piece.tiedIn || piece.tiedOut)
                            {
                                auto* notations = note->createNewChildElement ("notations");
                                if (piece.tiedIn)  notations->createNewChildElement ("tied")->setAttribute ("type", "stop");
                                if (piece.tiedOut) notations->createNewChildElement ("tied")->setAttribute ("type", "start");
                            }
                        }
                    }
                }
            }
        }

        juce::XmlElement::TextFormat format;
        format.dtd = "<!DOCTYPE score-partwise PUBLIC \"-//Recordare//DTD MusicXML 4.0 Partwise//EN\" \"http://www.musicxml.org/dtds/partwise.dtd\">";
        return score.toString (format);
    }

    // A4 pages at 200 dpi: the title, then each part's systems (a page never
    // breaks inside one), the part's name above its first.
    juce::Array<juce::Image> toPages (const std::vector<Part>& parts, const juce::String& title)
    {
        constexpr int pageWidth = 1654, pageHeight = 2339, top = 140, bottom = 120;
        const auto paper = juce::Colour (0xfffbf8f1), ink = juce::Colour (0xff141414);
        juce::Array<juce::Image> pages;
        int y = 0;

        auto newPage = [&]
        {
            pages.add (juce::Image (juce::Image::RGB, pageWidth, pageHeight, true));
            juce::Graphics g (pages.getReference (pages.size() - 1));
            g.fillAll (paper);
            g.setColour (ink.withAlpha (0.5f));
            g.setFont (juce::FontOptions (22.0f));
            g.drawText (juce::String (pages.size()), juce::Rectangle<int> (0, pageHeight - 90, pageWidth, 40), juce::Justification::centred);
            y = top;

            if (pages.size() == 1)
            {
                g.setColour (ink);
                g.setFont (juce::FontOptions ("Times New Roman", 64.0f, juce::Font::bold));
                g.drawText (title, juce::Rectangle<int> (0, y, pageWidth, 90), juce::Justification::centred);
                y += 140;
            }
        };

        newPage();

        for (auto& part : parts)
        {
            // The part drawn once, tall, then placed system by system.
            std::vector<float> breaks;
            juce::Image probe (juce::Image::RGB, 1, 1, false);
            float height = 0.0f;
            {
                juce::Graphics g (probe);
                height = paintLayout (g, part.layout, (float) pageWidth, 2.0f, nullptr);
            }

            juce::Image tall (juce::Image::RGB, pageWidth, juce::jmax (1, (int) height), true);
            {
                juce::Graphics g (tall);
                paintLayout (g, part.layout, (float) pageWidth, 2.0f, nullptr, &breaks);
            }

            const int nameHeight = 60;
            int from = 0;
            bool first = true;

            for (size_t i = 0; i < breaks.size(); ++i)
            {
                const int to = i + 1 < breaks.size() ? juce::roundToInt (breaks[i]) : tall.getHeight();
                const int h = to - from + (first ? nameHeight : 0);

                if (y + h > pageHeight - bottom && y > top)
                    newPage();

                juce::Graphics g (pages.getReference (pages.size() - 1));

                if (first)
                {
                    g.setColour (ink);
                    g.setFont (juce::FontOptions ("Times New Roman", 34.0f, juce::Font::italic));
                    g.drawText (part.name, juce::Rectangle<int> (80, y, pageWidth - 160, nameHeight), juce::Justification::bottomLeft);
                    y += nameHeight;
                    first = false;
                }

                g.drawImage (tall, 0, y, pageWidth, to - from, 0, from, pageWidth, to - from);
                y += to - from;
                from = to;
            }

            y += 40;
        }

        return pages;
    }

    // A PDF of page images (JPEG, one per A4 page) -- JUCE has no PDF writer.
    bool writePdf (const juce::File& file, const juce::Array<juce::Image>& pages, const juce::String& title)
    {
        juce::MemoryOutputStream pdf;
        std::vector<juce::int64> offsets;
        const int numObjects = 3 + 3 * pages.size();   // catalog, pages, info, then page / contents / image each
        offsets.resize ((size_t) numObjects + 1, 0);

        auto begin = [&] (int number) { offsets[(size_t) number] = pdf.getPosition(); pdf << number << " 0 obj\n"; };

        pdf << "%PDF-1.4\n%\xe2\xe3\xcf\xd3\n";

        begin (1);
        pdf << "<< /Type /Catalog /Pages 2 0 R >>\nendobj\n";

        begin (2);
        pdf << "<< /Type /Pages /Count " << pages.size() << " /Kids [";
        for (int i = 0; i < pages.size(); ++i) pdf << " " << (4 + 3 * i) << " 0 R";
        pdf << " ] >>\nendobj\n";

        begin (3);
        auto safeTitle = title.replace ("\\", "\\\\").replace ("(", "\\(").replace (")", "\\)");
        pdf << "<< /Title (" << safeTitle << ") /Producer (ToneMatic) >>\nendobj\n";

        for (int i = 0; i < pages.size(); ++i)
        {
            const int page = 4 + 3 * i, contents = page + 1, image = page + 2;
            juce::MemoryOutputStream jpeg;
            juce::JPEGImageFormat format;
            format.setQuality (0.92f);
            format.writeImageToStream (pages[i], jpeg);

            begin (page);
            pdf << "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 595.28 841.89] /Resources << /XObject << /Im0 " << image
                << " 0 R >> >> /Contents " << contents << " 0 R >>\nendobj\n";

            const juce::String draw ("q 595.28 0 0 841.89 0 0 cm /Im0 Do Q");
            begin (contents);
            pdf << "<< /Length " << draw.length() << " >>\nstream\n" << draw << "\nendstream\nendobj\n";

            begin (image);
            pdf << "<< /Type /XObject /Subtype /Image /Width " << pages[i].getWidth() << " /Height " << pages[i].getHeight()
                << " /ColorSpace /DeviceRGB /BitsPerComponent 8 /Filter /DCTDecode /Length " << (juce::int64) jpeg.getDataSize() << " >>\nstream\n";
            pdf.write (jpeg.getData(), jpeg.getDataSize());
            pdf << "\nendstream\nendobj\n";
        }

        const auto xref = pdf.getPosition();
        pdf << "xref\n0 " << (numObjects + 1) << "\n0000000000 65535 f \n";

        for (int i = 1; i <= numObjects; ++i)
            pdf << juce::String (offsets[(size_t) i]).paddedLeft ('0', 10) << " 00000 n \n";

        pdf << "trailer\n<< /Size " << (numObjects + 1) << " /Root 1 0 R /Info 3 0 R >>\nstartxref\n" << xref << "\n%%EOF\n";

        file.deleteFile();
        return file.replaceWithData (pdf.getData(), pdf.getDataSize());
    }

    // To a .pdf, or MusicXML (.musicxml / .xml); an error, or empty.
    juce::String exportParts (const std::vector<Part>& parts, const juce::File& file, const juce::String& title, double bpm)
    {
        if (parts.empty())
            return "There's no MIDI to write out.";

        if (file.hasFileExtension ("pdf"))
            return writePdf (file, toPages (parts, title), title) ? juce::String() : "Couldn't write " + file.getFullPathName();

        file.deleteFile();
        return file.replaceWithText (toMusicXml (parts, title, bpm)) ? juce::String() : "Couldn't write " + file.getFullPathName();
    }

    void askAndExport (const juce::String& suggestedName, std::function<std::vector<Part>()> makeParts, std::function<double()> bpmOf)
    {
        auto chooser = std::make_shared<juce::FileChooser> ("Export the score -- PDF, or MusicXML for MuseScore, Sibelius, Dorico, Finale",
                                                            juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile (suggestedName + ".pdf"),
                                                            "*.pdf;*.musicxml;*.xml");
        chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting,
                              [chooser, suggestedName, makeParts, bpmOf] (const juce::FileChooser& fc)
        {
            auto f = fc.getResult();

            if (f == juce::File())
                return;

            if (! f.hasFileExtension ("pdf;musicxml;xml"))
                f = f.withFileExtension ("pdf");

            if (auto error = exportParts (makeParts(), f, suggestedName, bpmOf()); error.isNotEmpty())
                juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Export Score", error);
            else
                f.revealToUser();
        });
    }


    //==============================================================================
    class ScoreComponent : public juce::Component,
                           private juce::Timer
    {
    public:
        explicit ScoreComponent (te::MidiClip& c) : clip (&c)
        {
            for (auto* b : { &zoomOut, &zoomIn, &quantButton, &exportButton })
                addAndMakeVisible (b);

            addAndMakeVisible (lengthBox);
            lengthBox.addItemList ({ "Whole", "Half", "Quarter", "8th", "16th" }, 1);
            lengthBox.setSelectedItemIndex (2, juce::dontSendNotification);
            lengthBox.setTooltip ("Click a staff to add a note this long (Shift or # for a sharp); drag a note up or down; Alt+click or Delete removes it");
            addAndMakeVisible (sharpButton);
            sharpButton.setClickingTogglesState (true);
            sharpButton.setTooltip ("Add sharps (or hold Shift)");

            zoomOut.onClick = [this] { setScale (scale / 1.2f); };
            zoomIn.onClick = [this] { setScale (scale * 1.2f); };
            quantButton.onClick = [this]
            {
                quantise = quantise == 1 ? 2 : 1;
                quantButton.setButtonText (quantise == 1 ? "Show 1/16" : "Show 1/8");
                updateSize();
            };
            exportButton.onClick = [this]
            {
                juce::PopupMenu m;
                m.addItem ("As PNG (a picture)...", [this] { exportPng(); });
                m.addItem ("As PDF or MusicXML...", [this]
                {
                    if (clip == nullptr)
                        return;

                    te::MidiClip::Ptr c (clip.get());
                    const int qt = quantise;
                    askAndExport (clip->getName() + " - score",
                                  [c, qt] { return std::vector<Part> { { c->getName(), build (*c, qt) } }; },
                                  [c] { return c->edit.tempoSequence.getTempoAt (c->getPosition().getStart()).getBpm(); });
                });
                m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&exportButton));
            };

            viewport.setViewedComponent (&page, false);
            addAndMakeVisible (viewport);
            page.owner = this;
            setSize (1000, 640);
            startTimerHz (2);   // follows edits made in the MIDI editor
        }

        te::MidiClip* getClip() const   { return clip.get(); }

        // --batch score-edit: a quarter note added on the treble's bottom line (E4) at beat 3,
        // dragged up a step (F4), a sharp added with Shift, one deleted with Alt+click.
        static juce::String runEditTest (te::MidiClip& c)
        {
            juce::String r;
            auto& seq = c.getSequence();
            seq.clear (&c.edit.getUndoManager());
            ScoreComponent comp (c);
            comp.setSize (1000, 640);

            auto layOut = [&comp]
            {
                comp.updateSize();
                juce::Image image (juce::Image::RGB, juce::jmax (1, comp.page.getWidth()), juce::jmax (1, comp.page.getHeight()), true, juce::SoftwareImageType());
                juce::Graphics g (image);
                comp.page.paint (g);
            };

            auto click = [&comp] (juce::Point<float> at, juce::ModifierKeys mods)
            {
                auto source = juce::Desktop::getInstance().getMainMouseSource();
                comp.page.mouseDown (juce::MouseEvent (source, at, mods.withFlags (juce::ModifierKeys::leftButtonModifier), 1.0f, 0, 0, 0, 0,
                                                       &comp.page, &comp.page, juce::Time::getCurrentTime(), at, juce::Time::getCurrentTime(), 1, false));
            };

            auto notesNow = [&seq]
            {
                juce::StringArray list;

                for (auto* n : seq.getNotes())
                    list.add (juce::MidiMessage::getMidiNoteName (n->getNoteNumber(), true, true, 3) + "@" + juce::String (n->getStartBeat().inBeats(), 2)
                              + "x" + juce::String (n->getLengthBeats().inBeats(), 2));

                return list.isEmpty() ? juce::String ("none") : list.joinIntoString (" ");
            };

            layOut();

            if (comp.page.hits.staves.empty())
                return "no staves drawn\n";

            // (Bar 1's treble staff as it's laid out now: adding notes widens bars.)
            auto at = [&] (int sixteenth, int stepAboveBottomLine)
            {
                const auto st = comp.page.hits.staves.front();
                const float sp = comp.page.hits.space;
                return juce::Point<float> (st.contentX + st.inner * ((float) sixteenth + 0.35f) / (float) comp.page.hits.barLength,
                                           st.bottomY - stepAboveBottomLine * sp * 0.5f);
            };

            click (at (8, 0), {});
            r << "click the bottom line at beat 3: " << notesNow() << juce::newLine;

            layOut();
            auto source = juce::Desktop::getInstance().getMainMouseSource();
            const auto head = at (8, 0);
            click (head, {});
            const auto to = head.translated (0.0f, -comp.page.hits.space * 0.5f);
            comp.page.mouseDrag (juce::MouseEvent (source, to, juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier), 1.0f, 0, 0, 0, 0,
                                                   &comp.page, &comp.page, juce::Time::getCurrentTime(), head, juce::Time::getCurrentTime(), 1, true));
            r << "dragged up a step: " << notesNow() << juce::newLine;

            layOut();
            comp.lengthBox.setSelectedItemIndex (3, juce::dontSendNotification);   // 8th
            click (at (0, 4), juce::ModifierKeys (juce::ModifierKeys::shiftModifier));   // the middle line (B4) + Shift: B#? -> C5
            click (at (2, 2), {});                                                      // G4 at beat 1.5
            r << "an 8th with Shift on the middle line at beat 1, one on G at 1.5: " << notesNow() << juce::newLine;

            layOut();
            click (at (2, 2), juce::ModifierKeys (juce::ModifierKeys::altModifier));
            r << "Alt+click the G: " << notesNow() << juce::newLine;
            return r;
        }

        void resized() override
        {
            auto r = getLocalBounds();
            auto bar = r.removeFromTop (34).reduced (6, 4);
            zoomOut.setBounds (bar.removeFromLeft (34));
            zoomIn.setBounds (bar.removeFromLeft (34).translated (4, 0));
            bar.removeFromLeft (12);
            quantButton.setBounds (bar.removeFromLeft (90));
            bar.removeFromLeft (12);
            lengthBox.setBounds (bar.removeFromLeft (100));
            bar.removeFromLeft (4);
            sharpButton.setBounds (bar.removeFromLeft (30));
            exportButton.setBounds (bar.removeFromRight (130));
            viewport.setBounds (r);
            updateSize();
        }

        void paint (juce::Graphics& g) override   { g.fillAll (PT::headerBg); }

    private:
        struct Page : public juce::Component
        {
            ScoreComponent* owner = nullptr;
            HitMap hits;

            Page()   { setWantsKeyboardFocus (true); }

            void paint (juce::Graphics& g) override
            {
                if (owner == nullptr || owner->clip == nullptr)
                    return;

                paintScore (g, *owner->clip, (float) getWidth(), owner->scale, owner->quantise, nullptr, &hits);

                // The selected note.
                for (auto& h : hits.heads)
                    if (owner->isSelected (h))
                    {
                        g.setColour (PT::toolSelected.withAlpha (0.45f));
                        g.fillEllipse (juce::Rectangle<float> (hits.space * 1.9f, hits.space * 1.5f).withCentre (h.at));
                    }
            }

            void mouseDown (const juce::MouseEvent& e) override
            {
                grabKeyboardFocus();

                if (owner != nullptr)
                    owner->pageMouseDown (e, hits);
            }

            void mouseDrag (const juce::MouseEvent& e) override   { if (owner != nullptr) owner->pageMouseDrag (e, hits); }

            bool keyPressed (const juce::KeyPress& k) override
            {
                if (owner != nullptr && (k == juce::KeyPress::deleteKey || k == juce::KeyPress::backspaceKey))
                    return owner->deleteSelected();

                return false;
            }
        };

        // Editing: the note a head stands for, adding, moving and deleting.
        te::MidiNote* selected = nullptr;
        int dragStartStep = 0, dragStartPitch = 0;

        double contentBeatOf (int bar, int start, const HitMap& map) const
        {
            return clip->getOffsetInBeats().inBeats() + (bar * map.barLength + start) / 4.0;
        }

        te::MidiNote* noteFor (const HitMap::Head& h, const HitMap& map) const
        {
            const double beat = contentBeatOf (h.bar, h.start, map);
            te::MidiNote* best = nullptr;
            double bestDistance = 1.0e9;

            for (auto* n : clip->getSequence().getNotes())
                if (n->getNoteNumber() == h.pitch)
                    if (const double d = std::abs (n->getStartBeat().inBeats() - beat); d < bestDistance && d < 0.26 * quantise)
                    {
                        best = n;
                        bestDistance = d;
                    }

            return best;
        }

        bool isSelected (const HitMap::Head& h) const
        {
            return selected != nullptr && clip != nullptr && clip->getSequence().getNotes().contains (selected) && noteFor (h, page.hits) == selected;
        }

        void pageMouseDown (const juce::MouseEvent& e, const HitMap& map)
        {
            if (clip == nullptr)
                return;

            auto& um = clip->edit.getUndoManager();
            const auto p = e.position;

            // On a head: select it (Alt: delete it).
            for (auto& h : map.heads)
                if (h.at.getDistanceFrom (p) < map.space * 0.9f)
                {
                    selected = noteFor (h, map);

                    if (selected != nullptr && e.mods.isAltDown())
                    {
                        um.beginNewTransaction ("Delete Note (score)");
                        clip->getSequence().removeNote (*selected, &um);
                        selected = nullptr;
                    }
                    else if (selected != nullptr)
                    {
                        um.beginNewTransaction ("Move Note (score)");
                        dragStartPitch = selected->getNoteNumber();
                        dragStartStep = stepAt (p.y, map);
                    }

                    updateSize();
                    return;
                }

            // On a staff: a new note of the chosen length there (Alt+click on nothing does nothing).
            for (auto& st : map.staves)
                if (st.area.contains (p) && ! e.mods.isAltDown())
                {
                    const int sixteenths = noteLengths[juce::jlimit (0, 4, lengthBox.getSelectedItemIndex())];
                    const int raw = juce::roundToInt ((p.x - st.contentX) / juce::jmax (1.0f, st.inner) * (float) map.barLength - 0.35f);
                    const int start = juce::jlimit (0, map.barLength - 1, (raw / juce::jmax (1, juce::jmin (sixteenths, 4))) * juce::jmax (1, juce::jmin (sixteenths, 4)));
                    const int step = Painter::bottomStep (st.staff) + juce::roundToInt ((st.bottomY - p.y) / (map.space * 0.5f));
                    const int pitch = juce::jlimit (0, 127, naturalPitch (step) + (sharpButton.getToggleState() || e.mods.isShiftDown() ? 1 : 0));
                    um.beginNewTransaction ("Add Note (score)");
                    selected = clip->getSequence().addNote (pitch, te::BeatPosition::fromBeats (contentBeatOf (st.bar, start, map)),
                                                            te::BeatDuration::fromBeats (sixteenths / 4.0), 100, 0, &um);

                    if (auto* t = clip->getAudioTrack())
                        t->playGuideNote (pitch, te::MidiChannel (1), 100, true, true, true);

                    updateSize();
                    return;
                }

            selected = nullptr;
            page.repaint();
        }

        int stepAt (float y, const HitMap& map) const
        {
            for (auto& st : map.staves)
                if (y >= st.area.getY() && y < st.area.getBottom())
                    return Painter::bottomStep (st.staff) + juce::roundToInt ((st.bottomY - y) / (map.space * 0.5f));

            return 0;
        }

        // Dragging a selected head: up or down the staff, by lines and spaces (its sharp kept if the new note has one).
        void pageMouseDrag (const juce::MouseEvent& e, const HitMap& map)
        {
            if (selected == nullptr || clip == nullptr || ! clip->getSequence().getNotes().contains (selected))
                return;

            const int steps = -juce::roundToInt ((float) e.getDistanceFromDragStartY() / (map.space * 0.5f));
            const auto [startStep, wasSharp] = diatonic (dragStartPitch);
            int pitch = naturalPitch (startStep + steps);

            if (wasSharp && diatonic (pitch + 1).second)
                ++pitch;

            if (pitch != selected->getNoteNumber())
            {
                selected->setNoteNumber (pitch, &clip->edit.getUndoManager());

                if (auto* t = clip->getAudioTrack())
                    t->playGuideNote (pitch, te::MidiChannel (1), 100, true, true, true);

                page.repaint();
            }

            juce::ignoreUnused (dragStartStep);
        }

        bool deleteSelected()
        {
            if (selected == nullptr || clip == nullptr || ! clip->getSequence().getNotes().contains (selected))
                return false;

            auto& um = clip->edit.getUndoManager();
            um.beginNewTransaction ("Delete Note (score)");
            clip->getSequence().removeNote (*selected, &um);
            selected = nullptr;
            updateSize();
            return true;
        }

        static constexpr int noteLengths[] = { 16, 8, 4, 2, 1 };   // whole .. 16th, in 16ths

        te::MidiClip::Ptr clip;
        float scale = 1.25f;
        int quantise = 1;
        juce::TextButton zoomOut { "-" }, zoomIn { "+" }, quantButton { "Show 1/16" }, exportButton { "Export..." }, sharpButton { "#" };
        juce::ComboBox lengthBox;
        juce::Viewport viewport;
        Page page;
        std::shared_ptr<juce::FileChooser> chooser;
        int lastNoteCount = -1;

        void setScale (float newScale)
        {
            scale = juce::jlimit (0.6f, 3.0f, newScale);
            updateSize();
        }

        void updateSize()
        {
            if (clip == nullptr)
                return;

            const int width = juce::jmax (400, viewport.getWidth() - viewport.getScrollBarThickness());
            juce::Image probe (juce::Image::RGB, 1, 1, false);
            juce::Graphics g (probe);
            const auto height = paintScore (g, *clip, (float) width, scale, quantise, nullptr);
            page.setSize (width, juce::jmax ((int) height, viewport.getHeight() - viewport.getScrollBarThickness()));   // paper to the bottom
            page.repaint();
        }

        void timerCallback() override
        {
            if (clip == nullptr)
                return;

            const int notes = clip->getSequence().getNumNotes();

            if (notes != lastNoteCount)
            {
                lastNoteCount = notes;
                updateSize();
            }
            else
            {
                page.repaint();
            }
        }

        void exportPng()
        {
            chooser = std::make_shared<juce::FileChooser> ("Export the score",
                                                           juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile (clip->getName() + " - score.png"),
                                                           "*.png");
            chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting,
                                  [this] (const juce::FileChooser& fc)
            {
                auto f = fc.getResult();

                if (f == juce::File() || clip == nullptr)
                    return;

                auto image = render (*clip, 1700, 2.0f, quantise);
                f.deleteFile();
                juce::FileOutputStream out (f);
                juce::PNGImageFormat().writeImageToStream (image, out);
            });
        }
    };

    class ScoreWindow : public juce::DocumentWindow
    {
    public:
        explicit ScoreWindow (te::MidiClip& clip)
            : DocumentWindow ("Score - " + clip.getName(), PT::panelBg, DocumentWindow::allButtons)
        {
            setUsingNativeTitleBar (true);
            setContentOwned (content = new ScoreComponent (clip), true);
            setResizable (true, false);
            centreWithSize (getWidth(), getHeight());
            setVisible (true);
        }

        void closeButtonPressed() override;
        ScoreComponent* content = nullptr;
    };

    juce::OwnedArray<ScoreWindow>& windows()
    {
        static juce::OwnedArray<ScoreWindow> w;
        return w;
    }

    void ScoreWindow::closeButtonPressed()
    {
        auto* self = this;
        juce::MessageManager::callAsync ([self] { windows().removeObject (self); });
    }
}

void show (te::MidiClip& clip)
{
    for (auto* w : windows())
        if (w->content->getClip() == &clip)
        {
            w->toFront (true);
            return;
        }

    windows().add (new ScoreWindow (clip));
}

void closeAll()   { windows().clear(); }

juce::String testEditing (te::MidiClip& clip)   { return ScoreComponent::runEditTest (clip); }

namespace
{
    std::vector<Part> sessionParts (te::Edit& edit, int quantise)
    {
        std::vector<Part> parts;

        for (auto* t : te::getAudioTracks (edit))
            for (auto* c : t->getClips())
                if (dynamic_cast<te::MidiClip*> (c) != nullptr && ! c->isMuted())
                {
                    parts.push_back ({ t->getName(), buildTrack (*t, quantise) });
                    break;
                }

        return parts;
    }

    juce::String titleOf (te::Edit& edit)
    {
        auto file = edit.editFileRetriever ? edit.editFileRetriever() : juce::File();
        return file != juce::File() ? file.getFileNameWithoutExtension() : edit.getName();
    }
}

juce::String exportSession (te::Edit& edit, const juce::File& file, int quantiseSixteenths)
{
    return exportParts (sessionParts (edit, quantiseSixteenths), file, titleOf (edit),
                        edit.tempoSequence.getTempoAt (te::TimePosition()).getBpm());
}

void showExportDialog (te::Edit& edit)
{
    te::Edit* e = &edit;
    askAndExport (titleOf (edit) + " - score",
                  [e] { return sessionParts (*e, 1); },
                  [e] { return e->tempoSequence.getTempoAt (te::TimePosition()).getBpm(); });
}

juce::Image render (te::MidiClip& clip, int width, float scale, int quantise, juce::String* stats)
{
    juce::Image probe (juce::Image::RGB, 1, 1, false);
    float height = 0.0f;
    {
        juce::Graphics g (probe);
        height = paintScore (g, clip, (float) width, scale, quantise, nullptr);
    }

    juce::Image image (juce::Image::RGB, width, juce::jmax (1, (int) height), true);
    juce::Graphics g (image);
    paintScore (g, clip, (float) width, scale, quantise, stats);
    return image;
}
}
