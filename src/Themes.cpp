#include "Themes.h"

namespace Themes
{
    using PT::ButtonLook, PT::FaderLook, PT::KnobLook, PT::MeterLook, PT::ClipLook, PT::KeyLook;

    const ColourField colourFields[] =
    {
        { "windowBg",       "Window",                  "Chrome",   &Palette::windowBg },
        { "panelBg",        "Panels",                  "Chrome",   &Palette::panelBg },
        { "headerBg",       "Headers",                 "Chrome",   &Palette::headerBg },
        { "recessedBg",     "Fields and wells",        "Chrome",   &Palette::recessedBg },
        { "timelineBg",     "Track lanes",             "Tracks",   &Palette::timelineBg },
        { "rulerBg",        "Rulers",                  "Tracks",   &Palette::rulerBg },
        { "gridLine",       "Grid lines",              "Tracks",   &Palette::gridLine },
        { "barLine",        "Bar lines",               "Tracks",   &Palette::barLine },
        { "selectionFill",  "Time selection",          "Tracks",   &Palette::selectionFill },
        { "loopRange",      "Loop range",              "Tracks",   &Palette::loopRange },
        { "clipOffline",    "Offline clips",           "Tracks",   &Palette::clipOffline },
        { "automationLine", "Automation",              "Tracks",   &Palette::automationLine },
        { "textPrimary",    "Text",                    "Text",     &Palette::textPrimary },
        { "textSecondary",  "Secondary text",          "Text",     &Palette::textSecondary },
        { "textDimmed",     "Dimmed text",             "Text",     &Palette::textDimmed },
        { "counterBg",      "Counter",                 "Text",     &Palette::counterBg },
        { "counterText",    "Counter digits",          "Text",     &Palette::counterText },
        { "buttonFace",     "Buttons",                 "Controls", &Palette::buttonFace },
        { "buttonFaceLit",  "Buttons (hover)",         "Controls", &Palette::buttonFaceLit },
        { "toolSelected",   "Accent / selected",       "Controls", &Palette::toolSelected },
        { "insertActive",   "Inserts",                 "Controls", &Palette::insertActive },
        { "insertBypassed", "Bypassed inserts",        "Controls", &Palette::insertBypassed },
        { "fxLit",          "FX in use",               "Controls", &Palette::fxLit },
        { "recordLit",      "Record",                  "Buttons",  &Palette::recordLit },
        { "recordDim",      "Record (off)",            "Buttons",  &Palette::recordDim },
        { "soloLit",        "Solo",                    "Buttons",  &Palette::soloLit },
        { "soloDim",        "Solo (off)",              "Buttons",  &Palette::soloDim },
        { "muteLit",        "Mute",                    "Buttons",  &Palette::muteLit },
        { "muteDim",        "Mute (off)",              "Buttons",  &Palette::muteDim },
        { "monitorLit",     "Input monitor",           "Buttons",  &Palette::monitorLit },
        { "monitorDim",     "Input monitor (off)",     "Buttons",  &Palette::monitorDim },
        { "markerColour",   "Markers",                 "Rulers",   &Palette::markerColour },
        { "meterColour",    "Meter changes",           "Rulers",   &Palette::meterColour },
        { "tempoColour",    "Tempo changes",           "Rulers",   &Palette::tempoColour },
        { "chordColour",    "Chords",                  "Rulers",   &Palette::chordColour },
    };

    const int numColourFields = (int) std::size (colourFields);

    const juce::StringArray buttonLooks { "Flat", "Raised", "Glossy" },
                            faderLooks  { "Console", "Rounded", "Minimal" },
                            knobLooks   { "Console", "Flat" },
                            meterLooks  { "LED", "Smooth" },
                            clipLooks   { "Pale", "Dark", "Solid" },
                            keyLooks    { "Hardware", "Theme buttons" };

    //==============================================================================
    const std::vector<Theme>& builtIns()
    {
        static const std::vector<Theme> themes = []
        {
            std::vector<Theme> t;

            // Pro Tools: graphite chrome, near-black lanes, pale clips, console
            // faders and LED meters; mixer inserts at the top of each strip.
            t.push_back ({ "Pro Tools (Graphite)", "Pro Tools 10's charcoal chrome, near-black lanes, pale clips, console faders, inserts at the top of the mixer",
              { 0xff4a4a4a, 0xff3d3d3d, 0xff383838, 0xff2c2c2c,
                0xff14161f, 0xff2f2f2f, 0xff23232b, 0xff45454f,
                0xffe8e8e8, 0xffa8a8a8, 0xff707070,
                0xff0a0a0c, 0xffd8f0ea,
                0xff5a5a5a, 0xff6a6a6a, 0xff3b7fc4,
                0xffd0392b, 0xff5c3330, 0xffe8c13b, 0xff5c5335, 0xffd0663b, 0xff5c4535, 0xff5ba8d0, 0xff35505c,
                0xff6c6c74, 0xff3a5f96, 0xff4cc38a, 0xff6b2626, 0x335b8fd6, 0xff5bb85b,
                0xffe89a3c, 0xff8fb8e0, 0xffd8c060, 0xffb07fd0, 0xff4fd6a8 },
              { ButtonLook::flat, 2.0f, FaderLook::console, KnobLook::console, MeterLook::led, ClipLook::pale, "Arial" },
              { false, false, false, true, false } });

            // Logic: neutral dark greys, Logic blue, raised rounded buttons,
            // pill faders, flat knobs, smooth meters, regions in the track's colour; M S R I.
            t.push_back ({ "Logic Pro", "Logic's neutral greys and blue: rounded buttons and faders, smooth meters, regions in the track's colour, M S R buttons",
              { 0xff2c2c2e, 0xff353537, 0xff3a3a3c, 0xff222224,
                0xff242426, 0xff3a3a3c, 0xff2e2e30, 0xff48484b,
                0xffececec, 0xffa2a2a6, 0xff6c6c70,
                0xff1a1a1c, 0xfff2f2f2,
                0xff48484b, 0xff56565a, 0xff3b8eea,
                0xffe8423a, 0xff5a2c2a, 0xfff2d43b, 0xff5c5530, 0xff58a7e8, 0xff2f4a62, 0xffe9a03b, 0xff5c4628,
                0xff58585c, 0xff3b6ea8, 0xff3b8eea, 0xff6b2626, 0x33ffffff, 0xffe8c13b,
                0xffc58be3, 0xff8fb8e0, 0xffe8c13b, 0xffb07fd0, 0xffffd44a },
              { ButtonLook::raised, 5.0f, FaderLook::rounded, KnobLook::flat, MeterLook::smooth, ClipLook::solid, "Segoe UI", KeyLook::themed },
              { false, false, false, false, true } });

            // Cubase: blue-grey chrome, raised buttons, events in the track's
            // colour, the transport along the bottom; M S R I.
            t.push_back ({ "Cubase", "Blue-grey chrome, raised buttons, events in the track's colour, the transport along the bottom, M S R buttons",
              { 0xff2a2d33, 0xff32363d, 0xff383c44, 0xff1f2226,
                0xff23262b, 0xff383c44, 0xff2c3036, 0xff4a4f58,
                0xffe6e8eb, 0xffa3a8b0, 0xff686d75,
                0xff15171a, 0xff9fd0ff,
                0xff464b54, 0xff545a64, 0xff4f8fe6,
                0xffe5463c, 0xff5a2c2a, 0xffe5463c, 0xff5a2c2a, 0xffe0b43a, 0xff5a4c28, 0xffe8873a, 0xff5a3f28,
                0xff4a5160, 0xff3a5f96, 0xff4f8fe6, 0xff6b2626, 0x334f8fe6, 0xff4f8fe6,
                0xffe89a3c, 0xff8fb8e0, 0xffd8c060, 0xffb07fd0, 0xff6fd0a8 },
              { ButtonLook::raised, 3.0f, FaderLook::rounded, KnobLook::flat, MeterLook::smooth, ClipLook::solid, "Segoe UI", KeyLook::themed },
              { false, true, false, false, true } });

            // Reaper: flat greys, teal accent, slim faders, the transport under the tracks.
            t.push_back ({ "Reaper", "Reaper's dark default: flat greys, teal accent, slim faders, smooth meters, the transport under the tracks",
              { 0xff333333, 0xff3c3c3c, 0xff404040, 0xff262626,
                0xff2b2b2b, 0xff383838, 0xff353535, 0xff505050,
                0xffd8d8d8, 0xff9c9c9c, 0xff686868,
                0xff1c1c1c, 0xffbfe6c4,
                0xff4e4e4e, 0xff5c5c5c, 0xff3aa9a0,
                0xffff3c3c, 0xff5e2a2a, 0xffe0c23a, 0xff5a5230, 0xffd64a4a, 0xff5a3030, 0xff5dbb63, 0xff2f4f32,
                0xff5e5e5e, 0xff4a6a8c, 0xff5dbb63, 0xff6b2626, 0x40a0c8ff, 0xff5f7fbf,
                0xffdca04c, 0xff8fb8e0, 0xffd8c060, 0xffb07fd0, 0xff6fd0c8 },
              { ButtonLook::flat, 1.0f, FaderLook::minimal, KnobLook::flat, MeterLook::smooth, ClipLook::dark, "Tahoma", KeyLook::themed },
              { false, true, false, false, false } });

            t.push_back ({ "Midnight", "Blue-black studio chrome with warm orange accents and raised buttons",
              { 0xff1e222a, 0xff252a33, 0xff2a303a, 0xff171a20,
                0xff12151b, 0xff232831, 0xff1c2027, 0xff343b47,
                0xffe4e8ef, 0xff9aa3b2, 0xff5f6877,
                0xff0b0d12, 0xff7fd4ff,
                0xff333a46, 0xff3d4553, 0xffe07a3a,
                0xffe5484d, 0xff562a2e, 0xfff0c040, 0xff5a4c2a, 0xffe58a4a, 0xff5a3f2c, 0xff5bb8e8, 0xff2c4a5c,
                0xff3f4757, 0xff3c5f99, 0xffe07a3a, 0xff6b2626, 0x3366a3ff, 0xff4fbf8f,
                0xffe89a3c, 0xff8fb8e0, 0xffd8c060, 0xffb07fd0, 0xff7fd4ff },
              { ButtonLook::raised, 4.0f, FaderLook::console, KnobLook::flat, MeterLook::smooth, ClipLook::pale, {} },
              {} });

            t.push_back ({ "ToneMatic Mono", "Black and white, like the AtiNAMatiC amp head: square, flat and minimal",
              { 0xff1a1a1a, 0xff141414, 0xff101010, 0xff0a0a0a,
                0xff0c0c0c, 0xff161616, 0xff1c1c1c, 0xff2e2e2e,
                0xfff2f2f2, 0xffa6a6a6, 0xff6a6a6a,
                0xff000000, 0xfff2f2f2,
                0xff2a2a2a, 0xff363636, 0xff6e6e6e,
                0xffd0392b, 0xff4a2a28, 0xffe8e8e8, 0xff4a4a4a, 0xff9a9a9a, 0xff3a3a3a, 0xffc8c8c8, 0xff3a3a3a,
                0xff3a3a3a, 0xff5a5a5a, 0xfff2f2f2, 0xff5a2020, 0x33ffffff, 0xffcfcfcf,
                0xffe0e0e0, 0xffb0b0b0, 0xffd0d0d0, 0xffc0c0c0, 0xfff2f2f2 },
              { ButtonLook::flat, 0.0f, FaderLook::minimal, KnobLook::flat, MeterLook::led, ClipLook::dark, {}, KeyLook::themed },
              {} });

            // The dark palette of SoundCraft (github.com/storytold/soundcraft,
            // crates/ui-egui/src/theme.rs, MIT OR Apache-2.0, (c) 2026 ArtCraft Team
            // and the SoundCraft contributors): deep graphite, a green LCD counter,
            // blue selection, green automation-read. Colour values only.
            t.push_back ({ "SoundCraft", "SoundCraft's deep graphite with a green LCD counter, compact headers and dark clips",
              { 0xff1e1e1e, 0xff252526, 0xff2c2c2d, 0xff1c1c1d,
                0xff242425, 0xff282829, 0xff343436, 0xff424246,
                0xffd6d6d6, 0xff969698, 0xff606062,
                0xff040404, 0xff68dc78,
                0xff3a3a3c, 0xff4e4e50, 0xff4084c4,
                0xffd6342e, 0xff3a3a3c, 0xffdec434, 0xff3a3a3c, 0xffe89428, 0xff3a3a3c, 0xff46aa5a, 0xff3a3a3c,
                0xff5c5c5c, 0xff426092, 0xff5cc46c, 0xff6b2626, 0x6e4a7ab0, 0xff60c86e,
                0xffdec434, 0xff3cc850, 0xff348058, 0xff2c6c8c, 0xfff0f0f0 },
              { ButtonLook::flat, 2.0f, FaderLook::console, KnobLook::console, MeterLook::led, ClipLook::dark, {} },
              { true, false, false, false, false } });

            return t;
        }();

        return themes;
    }

    juce::String defaultThemeName()   { return "SoundCraft"; }

    static const Theme& defaultTheme()
    {
        for (auto& t : builtIns())
            if (t.name == defaultThemeName())
                return t;

        return builtIns().front();
    }

    //==============================================================================
    juce::File getThemesFolder()
    {
        return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
                 .getChildFile ("ToneMatic").getChildFile ("Themes");
    }

    juce::String fileExtension()   { return ".tonematic-theme"; }

    static std::vector<Theme>& userThemeList()
    {
        static std::vector<Theme> list;
        static bool loaded = false;

        if (! loaded)
        {
            loaded = true;
            reloadUserThemes();
        }

        return list;
    }

    void reloadUserThemes()
    {
        auto& list = userThemeList();   // (on first use, that reads the folder by calling this)
        list.clear();

        for (auto& f : getThemesFolder().findChildFiles (juce::File::findFiles, false, "*" + fileExtension()))
            if (auto t = readFromFile (f))
            {
                // A user theme can't take a built-in one's name.
                bool clash = false;

                for (auto& b : builtIns())
                    clash = clash || b.name == t->name;

                if (clash)
                    t->name << " (mine)";

                list.push_back (*t);
            }

        std::sort (list.begin(), list.end(), [] (auto& a, auto& b) { return a.name.compareNatural (b.name) < 0; });
    }

    const std::vector<Theme>& userThemes()   { return userThemeList(); }

    std::vector<Theme> all()
    {
        auto list = builtIns();

        for (auto& t : userThemes())
            list.push_back (t);

        return list;
    }

    const Theme* find (const juce::String& name)
    {
        for (auto& t : builtIns())
            if (t.name == name)
                return &t;

        for (auto& t : userThemes())
            if (t.name == name)
                return &t;

        return nullptr;
    }

    juce::String uniqueName (const juce::String& wanted)
    {
        auto base = wanted.trim().isNotEmpty() ? wanted.trim() : juce::String ("My Theme");
        auto name = base;

        for (int n = 2; find (name) != nullptr; ++n)
            name = base + " " + juce::String (n);

        return name;
    }

    //==============================================================================
    static juce::String colourToString (juce::uint32 c)   { return juce::String::toHexString ((juce::int64) c).paddedLeft ('0', 8); }

    juce::ValueTree toValueTree (const Theme& t)
    {
        juce::ValueTree v ("TONEMATIC_THEME");
        v.setProperty ("name", t.name, nullptr);
        v.setProperty ("description", t.description, nullptr);
        v.setProperty ("version", 1, nullptr);

        juce::ValueTree colours ("COLOURS");

        for (auto& f : colourFields)
            colours.setProperty (f.id, colourToString (t.palette.*(f.member)), nullptr);

        juce::ValueTree elements ("ELEMENTS");
        elements.setProperty ("buttons", buttonLooks[(int) t.elements.buttons], nullptr);
        elements.setProperty ("cornerRadius", t.elements.cornerRadius, nullptr);
        elements.setProperty ("fader", faderLooks[(int) t.elements.fader], nullptr);
        elements.setProperty ("knobs", knobLooks[(int) t.elements.knobs], nullptr);
        elements.setProperty ("meters", meterLooks[(int) t.elements.meters], nullptr);
        elements.setProperty ("clips", clipLooks[(int) t.elements.clips], nullptr);
        elements.setProperty ("font", t.elements.font, nullptr);
        elements.setProperty ("keys", keyLooks[(int) t.elements.keys], nullptr);

        juce::ValueTree layout ("LAYOUT");
        layout.setProperty ("compactHeaders", t.layout.compactHeaders, nullptr);
        layout.setProperty ("transportAtBottom", t.layout.transportAtBottom, nullptr);
        layout.setProperty ("tracksListRight", t.layout.tracksListRight, nullptr);
        layout.setProperty ("mixerInsertsFirst", t.layout.mixerInsertsFirst, nullptr);
        layout.setProperty ("muteSoloFirst", t.layout.muteSoloFirst, nullptr);

        v.appendChild (colours, nullptr);
        v.appendChild (elements, nullptr);
        v.appendChild (layout, nullptr);
        return v;
    }

    Theme fromValueTree (const juce::ValueTree& v)
    {
        Theme t = defaultTheme();
        t.file = juce::File();
        t.name = v.getProperty ("name", "Untitled").toString();
        t.description = v.getProperty ("description").toString();

        auto colours = v.getChildWithName ("COLOURS");

        for (auto& f : colourFields)
            if (colours.hasProperty (f.id))
                t.palette.*(f.member) = (juce::uint32) colours[f.id].toString().getHexValue64();

        auto choice = [] (const juce::ValueTree& tree, const char* id, const juce::StringArray& names, auto current)
        {
            const int i = names.indexOf (tree[id].toString(), true);
            return i >= 0 ? (decltype (current)) i : current;
        };

        auto e = v.getChildWithName ("ELEMENTS");
        t.elements.buttons = choice (e, "buttons", buttonLooks, t.elements.buttons);
        t.elements.cornerRadius = juce::jlimit (0.0f, 10.0f, (float) e.getProperty ("cornerRadius", t.elements.cornerRadius));
        t.elements.fader = choice (e, "fader", faderLooks, t.elements.fader);
        t.elements.knobs = choice (e, "knobs", knobLooks, t.elements.knobs);
        t.elements.meters = choice (e, "meters", meterLooks, t.elements.meters);
        t.elements.clips = choice (e, "clips", clipLooks, t.elements.clips);
        t.elements.font = e.getProperty ("font", t.elements.font).toString();
        t.elements.keys = choice (e, "keys", keyLooks, t.elements.keys);

        auto l = v.getChildWithName ("LAYOUT");
        t.layout.compactHeaders = l.getProperty ("compactHeaders", t.layout.compactHeaders);
        t.layout.transportAtBottom = l.getProperty ("transportAtBottom", t.layout.transportAtBottom);
        t.layout.tracksListRight = l.getProperty ("tracksListRight", t.layout.tracksListRight);
        t.layout.mixerInsertsFirst = l.getProperty ("mixerInsertsFirst", t.layout.mixerInsertsFirst);
        t.layout.muteSoloFirst = l.getProperty ("muteSoloFirst", t.layout.muteSoloFirst);
        return t;
    }

    bool writeToFile (const Theme& t, const juce::File& file)
    {
        if (auto xml = toValueTree (t).createXml())
            return file.getParentDirectory().createDirectory() && xml->writeTo (file);

        return false;
    }

    std::optional<Theme> readFromFile (const juce::File& file)
    {
        auto xml = juce::XmlDocument::parse (file);

        if (xml == nullptr || ! xml->hasTagName ("TONEMATIC_THEME"))
            return std::nullopt;

        auto t = fromValueTree (juce::ValueTree::fromXml (*xml));
        t.file = file;
        return t;
    }

    bool saveUserTheme (Theme& t)
    {
        if (t.isBuiltIn())
            t.file = getThemesFolder().getNonexistentChildFile (juce::File::createLegalFileName (t.name), fileExtension(), false);

        const bool ok = writeToFile (t, t.file);
        reloadUserThemes();
        return ok;
    }

    bool deleteUserTheme (const Theme& t)
    {
        const bool ok = ! t.isBuiltIn() && t.file.deleteFile();
        reloadUserThemes();
        return ok;
    }

    //==============================================================================
    juce::String& currentName()
    {
        static juce::String name (defaultThemeName());
        return name;
    }

    void apply (const Theme& theme)
    {
        currentName() = theme.name;
        const auto& p = theme.palette;
        using C = juce::Colour;

        PT::windowBg = C (p.windowBg);           PT::panelBg = C (p.panelBg);
        PT::headerBg = C (p.headerBg);           PT::recessedBg = C (p.recessedBg);
        PT::timelineBg = C (p.timelineBg);       PT::rulerBg = C (p.rulerBg);
        PT::gridLine = C (p.gridLine);           PT::barLine = C (p.barLine);
        PT::textPrimary = C (p.textPrimary);     PT::textSecondary = C (p.textSecondary);
        PT::textDimmed = C (p.textDimmed);
        PT::counterBg = C (p.counterBg);         PT::counterText = C (p.counterText);
        PT::buttonFace = C (p.buttonFace);       PT::buttonFaceLit = C (p.buttonFaceLit);
        PT::toolSelected = C (p.toolSelected);
        PT::recordLit = C (p.recordLit);         PT::recordDim = C (p.recordDim);
        PT::soloLit = C (p.soloLit);             PT::soloDim = C (p.soloDim);
        PT::muteLit = C (p.muteLit);             PT::muteDim = C (p.muteDim);
        PT::monitorLit = C (p.monitorLit);       PT::monitorDim = C (p.monitorDim);
        PT::insertActive = C (p.insertActive);   PT::insertBypassed = C (p.insertBypassed);
        PT::fxLit = C (p.fxLit);                 PT::clipOffline = C (p.clipOffline);
        PT::selectionFill = C (p.selectionFill); PT::loopRange = C (p.loopRange);
        PT::markerColour = C (p.markerColour);   PT::meterColour = C (p.meterColour);
        PT::tempoColour = C (p.tempoColour);     PT::chordColour = C (p.chordColour);
        PT::automationLine = C (p.automationLine);

        const auto& e = theme.elements;
        PT::buttonLook = e.buttons;
        PT::cornerRadius = e.cornerRadius;
        PT::faderLook = e.fader;
        PT::knobLook = e.knobs;
        PT::meterLook = e.meters;
        PT::clipLook = e.clips;
        PT::fontName = e.font;
        PT::keyLook = e.keys;

        const auto& l = theme.layout;
        PT::compactHeaders = l.compactHeaders;
        PT::transportAtBottom = l.transportAtBottom;
        PT::tracksListRight = l.tracksListRight;
        PT::mixerInsertsFirst = l.mixerInsertsFirst;
        PT::muteSoloFirst = l.muteSoloFirst;
    }

    void apply (const juce::String& name)
    {
        const auto* theme = find (name);
        apply (theme != nullptr ? *theme : defaultTheme());
    }

    static juce::File getSettingFile()
    {
        return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
                 .getChildFile ("ToneMatic").getChildFile ("theme.txt");
    }

    void loadSaved()
    {
        auto saved = getSettingFile().loadFileAsString().trim();
        apply (saved.isNotEmpty() ? saved : defaultThemeName());
    }

    void save (const juce::String& name)
    {
        getSettingFile().getParentDirectory().createDirectory();
        getSettingFile().replaceWithText (name);
    }
}
