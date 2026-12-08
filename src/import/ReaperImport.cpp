#include "ReaperImport.h"

namespace
{
    //==============================================================================
    // The .rpp text as a tree: "<NAME args" opens a block, ">" closes it,
    // every other line is a list of tokens (a keyword and its values).
    struct Node
    {
        juce::StringArray header;                 // the block's own "<NAME ..." tokens
        std::vector<juce::StringArray> lines;     // keyword lines, in order
        std::vector<std::unique_ptr<Node>> children;
        std::vector<int> childLineIndex;          // where each child sits among `lines`

        juce::String name() const   { return header.isEmpty() ? juce::String() : header[0]; }

        const juce::StringArray* find (const juce::String& key) const
        {
            for (auto& l : lines)
                if (! l.isEmpty() && l[0] == key)
                    return &l;

            return nullptr;
        }

        const Node* child (const juce::String& n) const
        {
            for (auto& c : children)
                if (c->name() == n)
                    return c.get();

            return nullptr;
        }
    };

    // Splits a line into tokens; "double", 'single' and `back` quotes group.
    juce::StringArray tokenise (const juce::String& line)
    {
        juce::StringArray tokens;
        auto p = line.getCharPointer();

        while (! p.isEmpty())
        {
            while (! p.isEmpty() && juce::CharacterFunctions::isWhitespace (*p))
                ++p;

            if (p.isEmpty())
                break;

            juce::String token;
            auto c = *p;

            if (c == '"' || c == '\'' || c == '`')
            {
                ++p;

                while (! p.isEmpty() && *p != c)
                    token += *p++;

                if (! p.isEmpty())
                    ++p;
            }
            else
            {
                while (! p.isEmpty() && ! juce::CharacterFunctions::isWhitespace (*p))
                    token += *p++;
            }

            tokens.add (token);
        }

        return tokens;
    }

    std::unique_ptr<Node> parse (const juce::String& text)
    {
        auto root = std::make_unique<Node>();
        std::vector<Node*> stack { root.get() };

        for (auto& raw : juce::StringArray::fromLines (text))
        {
            auto line = raw.trim();

            if (line.isEmpty())
                continue;

            if (line.startsWithChar ('<'))
            {
                auto node = std::make_unique<Node>();
                node->header = tokenise (line.substring (1));
                auto* n = node.get();
                stack.back()->childLineIndex.push_back ((int) stack.back()->lines.size());
                stack.back()->children.push_back (std::move (node));
                stack.push_back (n);
            }
            else if (line == ">")
            {
                if (stack.size() > 1)
                    stack.pop_back();
            }
            else
            {
                stack.back()->lines.push_back (tokenise (line));
            }
        }

        return root;
    }

    double num (const juce::StringArray* l, int i, double fallback = 0.0)
    {
        return (l != nullptr && i < l->size()) ? (*l)[i].getDoubleValue() : fallback;
    }

    float gainToDb (double g)   { return g <= 0.0 ? -100.0f : (float) juce::Decibels::gainToDecibels (g, -100.0); }

    //==============================================================================
    // Finds a media file the way Reaper would, plus the usual places it ends
    // up when a project folder has been moved or copied.
    juce::File resolveMedia (const juce::String& path, const juce::File& projectDir)
    {
        if (path.isEmpty())
            return {};

        auto normalised = path.replaceCharacter ('\\', '/');
        auto fileName = normalised.fromLastOccurrenceOf ("/", false, false);

        juce::Array<juce::File> candidates;

        if (juce::File::isAbsolutePath (path))
            candidates.add (juce::File (path));
        else
            candidates.add (projectDir.getChildFile (normalised));

        for (auto sub : { "", "Media", "Audio", "Audio Files", "Recordings" })
            candidates.add (projectDir.getChildFile (sub).getChildFile (fileName));

        for (auto& f : candidates)
            if (f.existsAsFile())
                return f;

        return candidates.getFirst(); // offline, but keeps the original path
    }

    //==============================================================================
    // One item's active take -> a clip.
    void readItem (const Node& item, const juce::File& projectDir, double bpm, Import::Track& track, Import::Project& project)
    {
        Import::Clip clip;
        clip.startSeconds = num (item.find ("POSITION"), 1);
        clip.lengthSeconds = num (item.find ("LENGTH"), 1);
        clip.muted = num (item.find ("MUTE"), 1) != 0.0;
        clip.fadeInSeconds = num (item.find ("FADEIN"), 2);
        clip.fadeOutSeconds = num (item.find ("FADEOUT"), 2);

        // Takes: the item's own lines up to the first TAKE line are take 1;
        // each "TAKE" line starts the next. "TAKE SEL" marks the active one.
        struct Take { int firstLine = 0, endLine = 0; bool selected = false; };
        std::vector<Take> takes { {} };

        for (int i = 0; i < (int) item.lines.size(); ++i)
        {
            auto& l = item.lines[(size_t) i];

            if (! l.isEmpty() && l[0] == "TAKE")
            {
                takes.back().endLine = i;
                takes.push_back ({ i + 1, 0, l.contains ("SEL") });
            }
        }

        takes.back().endLine = (int) item.lines.size();

        size_t active = 0;
        for (size_t i = 0; i < takes.size(); ++i)
            if (takes[i].selected)
                active = i;

        auto& take = takes[active];

        auto takeLine = [&] (const juce::String& key) -> const juce::StringArray*
        {
            for (int i = take.firstLine; i < take.endLine; ++i)
                if (! item.lines[(size_t) i].isEmpty() && item.lines[(size_t) i][0] == key)
                    return &item.lines[(size_t) i];

            return nullptr;
        };

        // The take's <SOURCE> block: the k-th source in the item, k = take index.
        const Node* source = nullptr;
        {
            size_t k = 0;

            for (auto& c : item.children)
                if (c->name() == "SOURCE")
                {
                    if (k == active)
                        source = c.get();
                    ++k;
                }
        }

        if (auto* nameLine = takeLine ("NAME"))
            clip.name = (*nameLine)[1];

        clip.sourceOffsetSeconds = num (takeLine ("SOFFS"), 1);

        // The take's "VOLPAN vol pan vol2 panlaw": both volume fields scale it.
        auto* volpan = takeLine ("VOLPAN");
        clip.gainDb = gainToDb (std::abs (num (volpan, 1, 1.0) * num (volpan, 3, 1.0)));

        if (auto* rate = takeLine ("PLAYRATE"); rate != nullptr && std::abs (num (rate, 1, 1.0) - 1.0) > 1.0e-6)
            project.notes.add ("\"" + clip.name + "\" on \"" + track.name + "\" plays at " + juce::String (num (rate, 1), 3)
                               + "x speed in Reaper -- imported at normal speed.");

        if (source == nullptr)
            return;

        // A SECTION (reversed/looped part of a file) wraps the real source.
        auto* real = source;

        if (source->header[1] == "SECTION")
        {
            if (auto* inner = source->child ("SOURCE"))
                real = inner;

            project.notes.add ("\"" + clip.name + "\" used a section/reverse of its source in Reaper -- imported plain.");
        }

        auto type = real->header[1];

        if (type == "MIDI" || type == "MIDIPOOL")
        {
            clip.isMidi = true;
            auto ppq = num (real->find ("HASDATA"), 2, 960.0);

            if (ppq <= 0.0)
                ppq = 960.0;

            // Events: "E delta status data1 data2" (hex bytes), delta in ticks.
            const double offsetBeats = clip.sourceOffsetSeconds * bpm / 60.0;
            const double lengthBeats = clip.lengthSeconds * bpm / 60.0;
            double ticks = 0.0;
            std::map<int, std::vector<std::pair<double, int>>> open; // pitch -> (start, velocity)

            for (auto& l : real->lines)
            {
                if (l.size() < 3 || (l[0] != "E" && l[0] != "e"))
                    continue;

                ticks += l[1].getDoubleValue();
                auto status = l[2].getHexValue32();
                auto data1 = l.size() > 3 ? l[3].getHexValue32() : 0;
                auto data2 = l.size() > 4 ? l[4].getHexValue32() : 0;
                auto beat = ticks / ppq - offsetBeats;
                auto kind = status & 0xf0;

                if (kind == 0x90 && data2 > 0)
                {
                    open[data1].push_back ({ beat, data2 });
                }
                else if (kind == 0x80 || (kind == 0x90 && data2 == 0))
                {
                    auto& starts = open[data1];

                    if (! starts.empty())
                    {
                        auto [startBeat, velocity] = starts.front();
                        starts.erase (starts.begin());

                        if (beat > 0.0 && startBeat < lengthBeats)
                            clip.notes.push_back ({ data1, juce::jmax (0.0, startBeat),
                                                    juce::jmin (beat, lengthBeats) - juce::jmax (0.0, startBeat), velocity });
                    }
                }
            }

            if (clip.name.isEmpty())
                clip.name = "MIDI";
        }
        else if (auto* file = real->find ("FILE"))
        {
            clip.audioFile = resolveMedia ((*file)[1], projectDir);
        }
        else
        {
            return; // EMPTY items, video, etc.
        }

        track.clips.push_back (std::move (clip));
    }
}

//==============================================================================
juce::String Import::importReaper (const juce::File& file, Project& project)
{
    auto text = file.loadFileAsString();

    if (! text.trimStart().startsWith ("<REAPER_PROJECT"))
        return file.getFileName() + " isn't a Reaper project.";

    project.sourceFormat = "Reaper";
    auto root = parse (text);

    if (root->children.empty())
        return "Couldn't read " + file.getFileName() + ".";

    auto& proj = *root->children.front();
    auto projectDir = file.getParentDirectory();
    int skippedMultichannelSends = 0, pannedSends = 0;

    if (auto* tempo = proj.find ("TEMPO"))
    {
        project.bpm = num (tempo, 1, 120.0);
        project.timeSigNumerator = juce::jmax (1, (int) num (tempo, 2, 4.0));
        project.timeSigDenominator = juce::jmax (1, (int) num (tempo, 3, 4.0));
    }

    // The tempo map: "PT seconds bpm shape" -- shape 0 glides (linearly) to
    // the next point, 1 jumps.
    if (auto* env = proj.child ("TEMPOENVEX"))
    {
        bool first = true;

        for (auto& l : env->lines)
        {
            if (l.size() < 3 || l[0] != "PT")
                continue;

            Import::TempoChange change { l[1].getDoubleValue(), l[2].getDoubleValue(), l.size() > 3 && l[3].getIntValue() == 0 };

            if (change.bpm <= 0.0)
                continue;

            if (first && change.seconds <= 1.0e-6)
            {
                project.bpm = change.bpm; // the starting tempo, and whether it ramps on
                project.tempoChanges.push_back (change);
            }
            else
            {
                project.tempoChanges.push_back (change);
            }

            first = false;
        }
    }

    // Markers ("MARKER id pos name flags"); a region is two lines with the
    // same id -- only its start is kept.
    std::set<int> seenIds;

    for (auto& l : proj.lines)
        if (l.size() >= 3 && l[0] == "MARKER")
        {
            auto id = l[1].getIntValue();

            if (seenIds.insert (id).second)
                project.markers.push_back ({ l.size() > 3 && l[3].isNotEmpty() ? l[3] : "Marker " + juce::String (id), l[2].getDoubleValue() });
        }

    // Tracks.
    for (auto& t : proj.children)
    {
        if (t->name() != "TRACK")
            continue;

        Track track;

        if (auto* name = t->find ("NAME"))
            track.name = (*name)[1];

        if (track.name.isEmpty())
            track.name = "Track " + juce::String ((int) project.tracks.size() + 1);

        if (auto* volpan = t->find ("VOLPAN"))
        {
            track.volumeDb = gainToDb (num (volpan, 1, 1.0));
            track.pan = (float) num (volpan, 2, 0.0);
        }

        if (auto* ms = t->find ("MUTESOLO"))
        {
            track.muted = num (ms, 1) != 0.0;
            track.solo = num (ms, 2) != 0.0;
        }

        if (auto* fx = t->child ("FXCHAIN"))
            for (auto& plugin : fx->children)
                if (plugin->header.size() > 1)
                    track.pluginNames.add (plugin->header[1]);

        if (auto* bus = t->find ("ISBUS"))
            track.folderDepth = (int) num (bus, 2, 0.0);

        if (auto* mainSend = t->find ("MAINSEND"))
            track.toMaster = num (mainSend, 1, 1.0) != 0.0;

        // Receives: "AUXRECV source mode volume pan mute mono phase srcChan
        // dstChan ...". Mode 0 is post-fader; 1 (pre-FX) and 3 (pre-fader)
        // both come in as pre-fader. Only the main stereo pair can be sent
        // in ToneMatic, so multichannel routing (a multi-output instrument's
        // separate outs) is left out and reported.
        for (auto& l : t->lines)
        {
            if (l.isEmpty() || l[0] != "AUXRECV" || l.size() < 4)
                continue;

            const int srcChan = l.size() > 8 ? l[8].getIntValue() : 0;
            const int dstChan = l.size() > 9 ? l[9].getIntValue() : 0;
            const bool muted = l.size() > 5 && l[5].getIntValue() != 0;

            if (srcChan != 0 || dstChan != 0)
            {
                ++skippedMultichannelSends;
                continue;
            }

            if (muted)
                continue;

            if (std::abs (l[4].getDoubleValue()) > 0.01)
                ++pannedSends;

            track.receives.push_back ({ l[1].getIntValue(), gainToDb (l[3].getDoubleValue()), l[2].getIntValue() != 0 });
        }

        for (auto& item : t->children)
            if (item->name() == "ITEM")
                readItem (*item, projectDir, project.bpm, track, project);

        project.tracks.push_back (std::move (track));
    }

    if (pannedSends > 0)
        project.notes.add (juce::String (pannedSends) + " send(s) were panned in Reaper; they come in centred.");

    if (skippedMultichannelSends > 0)
        project.notes.add (juce::String (skippedMultichannelSends) + " multichannel route(s) (e.g. a multi-output drum "
                           "instrument's separate outs into their own tracks) weren't brought across -- ToneMatic sends "
                           "a track's main stereo pair.");

    // The master track's plugins, for the report.
    if (auto* masterFx = proj.child ("MASTERFXLIST"))
    {
        juce::StringArray names;

        for (auto& plugin : masterFx->children)
            if (plugin->header.size() > 1)
                names.add (plugin->header[1]);

        if (! names.isEmpty())
            project.notes.add ("The master bus had plugins that weren't brought across: " + names.joinIntoString (", "));
    }

    return {};
}
