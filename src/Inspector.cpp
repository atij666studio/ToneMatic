#include "Inspector.h"
#include "TimeFormat.h"
#include "TransportBar.h"
#include "MidiEditor.h"
#include "StereoPan.h"
#include "SongKey.h"
#include "pt/PTColours.h"

namespace
{
    constexpr int headerHeight = 24, sectionHeight = 24, rowHeight = 26;

    int counterFormat()   { return TransportBar::counterFormat; }

    // "-6", "-6 dB", "250 ms", "+3.5 st": the number in it.
    bool readNumber (const juce::String& text, double& value)
    {
        auto t = text.trim().retainCharacters ("-+0123456789.");

        if (t.isEmpty() || t == "-" || t == "+" || t == ".")
            return false;

        value = t.getDoubleValue();
        return std::isfinite (value);
    }
}

//==============================================================================
// One row: a caption, then a typed value, a slider, a toggle or a button.
struct Inspector::Field : public juce::Component
{
    enum class Kind { text, slider, toggle, button };

    Field (Kind k, const juce::String& name) : kind (k)
    {
        caption.setText (name, juce::dontSendNotification);
        caption.setFont (juce::FontOptions (12.5f));
        caption.setColour (juce::Label::textColourId, PT::textSecondary);
        caption.setInterceptsMouseClicks (false, false);
        addAndMakeVisible (caption);

        switch (kind)
        {
            case Kind::text:
                value.setEditable (true, true, false);   // click to type; Enter applies, Esc cancels
                value.setFont (juce::FontOptions (13.0f, juce::Font::bold));
                value.setColour (juce::Label::textColourId, PT::counterText);
                value.setColour (juce::Label::backgroundColourId, PT::counterBg);
                value.setColour (juce::Label::outlineColourId, PT::barLine.withAlpha (0.5f));
                value.setColour (juce::Label::textWhenEditingColourId, PT::textPrimary);
                value.setColour (juce::Label::backgroundWhenEditingColourId, PT::recessedBg);
                value.onTextChange = [this]
                {
                    if (setText)
                        setText (value.getText());

                    refresh();
                };
                addAndMakeVisible (value);
                break;

            case Kind::slider:
                slider.setSliderStyle (juce::Slider::LinearBar);
                slider.setTextBoxStyle (juce::Slider::TextBoxLeft, false, 0, 0);
                slider.setColour (juce::Slider::trackColourId, PT::toolSelected.withAlpha (0.55f));
                slider.setColour (juce::Slider::backgroundColourId, PT::counterBg);
                slider.setColour (juce::Slider::textBoxTextColourId, PT::textPrimary);
                slider.setColour (juce::Slider::textBoxOutlineColourId, PT::barLine.withAlpha (0.5f));
                slider.onDragStart = [this] { dragging = true; if (onDragStart) onDragStart(); };
                slider.onDragEnd = [this] { dragging = false; };
                slider.onValueChange = [this] { if (setNumber && ! updating) setNumber (slider.getValue()); };
                addAndMakeVisible (slider);
                break;

            case Kind::toggle:
                toggle.setColour (juce::ToggleButton::textColourId, PT::textPrimary);
                toggle.setColour (juce::ToggleButton::tickColourId, PT::toolSelected);
                toggle.onClick = [this] { if (setBool && ! updating) setBool (toggle.getToggleState()); };
                addAndMakeVisible (toggle);
                break;

            case Kind::button:
                button.setButtonText (name);
                button.onClick = [this] { if (onPress) onPress(); };
                caption.setVisible (false);
                addAndMakeVisible (button);
                break;
        }
    }

    void refresh()
    {
        const juce::ScopedValueSetter<bool> svs (updating, true);

        switch (kind)
        {
            case Kind::text:
                if (! value.isBeingEdited() && getText)
                    value.setText (getText(), juce::dontSendNotification);
                break;
            case Kind::slider:
                if (! dragging && getNumber)
                    slider.setValue (getNumber(), juce::dontSendNotification);
                break;
            case Kind::toggle:
                if (getBool)
                    toggle.setToggleState (getBool(), juce::dontSendNotification);
                break;
            case Kind::button:
                break;
        }
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (8, 2);

        if (kind == Kind::button)
        {
            button.setBounds (r);
            return;
        }

        caption.setBounds (r.removeFromLeft (64));
        value.setBounds (r);
        slider.setBounds (r);
        toggle.setBounds (r);
    }

    bool shown() const   { return visibleWhen == nullptr || visibleWhen(); }

    const Kind kind;
    juce::Label caption, value;
    juce::Slider slider;
    juce::ToggleButton toggle;
    juce::TextButton button;
    bool dragging = false, updating = false;

    std::function<juce::String()> getText;
    std::function<void (const juce::String&)> setText;
    std::function<double()> getNumber;
    std::function<void (double)> setNumber;
    std::function<bool()> getBool;
    std::function<void (bool)> setBool;
    std::function<void()> onPress, onDragStart;
    std::function<bool()> visibleWhen;
};

//==============================================================================
struct Inspector::Section
{
    juce::String title;
    std::function<bool()> visibleWhen;
    std::function<juce::String()> subtitle;
    juce::Array<Field*> rows;
    juce::Rectangle<int> headerBounds;   // in the content, where it was last laid out

    bool shown() const   { return visibleWhen == nullptr || visibleWhen(); }

    Field* find (const juce::String& caption) const
    {
        for (auto* f : rows)
            if (f->caption.getText() == caption)
                return f;

        return nullptr;
    }
};

//==============================================================================
Inspector::Inspector (te::Edit& e, AtijEdit::State& s) : edit (e), state (s)
{
    viewport.setViewedComponent (&content, false);
    viewport.setScrollBarsShown (true, false);
    viewport.setScrollBarThickness (8);
    addAndMakeVisible (viewport);

    auto add = [this] (Section& section, Field::Kind kind, const juce::String& name) -> Field&
    {
        auto* f = fields.add (new Field (kind, name));
        section.rows.add (f);
        content.addChildComponent (f);
        return *f;
    };

    auto undoable = [this] (const juce::String& name) { edit.getUndoManager().beginNewTransaction (name); };
    auto onAudio = [this] { return dynamic_cast<te::AudioClipBase*> (selectedClip()) != nullptr; };

    // A position typed in the counter's format, or why not.
    auto parsePosition = [this] (const juce::String& text, double& seconds)
    {
        return TimeFormat::parsePosition (edit, text, counterFormat(), seconds) && seconds >= 0.0;
    };

    //------------------------------------------------------------------ Selection
    selection = std::make_unique<Section>();
    selection->title = "SELECTION";
    selection->visibleWhen = [this] { return ! state.timeSelection.isEmpty(); };

    auto setSelection = [this] (double start, double end)
    {
        if (end <= start)
            return;

        state.timeSelection = te::TimeRange (te::TimePosition::fromSeconds (start), te::TimePosition::fromSeconds (end));
        changed();
    };

    {
        auto& f = add (*selection, Field::Kind::text, "Start");
        f.getText = [this] { return TimeFormat::position (edit, state.timeSelection.getStart().inSeconds(), counterFormat()); };
        f.setText = [this, parsePosition, setSelection] (const juce::String& t)
        {
            double s = 0.0;

            if (! parsePosition (t, s))
                return;

            // Start moves; End stays, unless that would leave nothing (then the length stays).
            auto end = state.timeSelection.getEnd().inSeconds();
            setSelection (s, end > s ? end : s + state.timeSelection.getLength().inSeconds());
        };
    }
    {
        auto& f = add (*selection, Field::Kind::text, "End");
        f.getText = [this] { return TimeFormat::position (edit, state.timeSelection.getEnd().inSeconds(), counterFormat()); };
        f.setText = [this, parsePosition, setSelection] (const juce::String& t)
        {
            double s = 0.0;

            if (parsePosition (t, s))
                setSelection (state.timeSelection.getStart().inSeconds(), s);
        };
    }
    {
        auto& f = add (*selection, Field::Kind::text, "Length");
        f.getText = [this]
        {
            return TimeFormat::length (edit, state.timeSelection.getStart().inSeconds(), state.timeSelection.getLength().inSeconds(), counterFormat());
        };
        f.setText = [this, setSelection] (const juce::String& t)
        {
            const auto start = state.timeSelection.getStart().inSeconds();
            double length = 0.0;

            if (TimeFormat::parseLength (edit, start, t, counterFormat(), length) && length > 0.0)
                setSelection (start, start + length);
        };
    }

    //------------------------------------------------------------------ Session
    // Nothing selected: the session itself (Logic's Project settings), rather
    // than an empty panel -- tempo and time signature typed in here too.
    session = std::make_unique<Section>();
    session->title = "SESSION";
    session->visibleWhen = [this] { return state.timeSelection.isEmpty() && selectedTrack() == nullptr && selectedClip() == nullptr; };

    {
        auto& f = add (*session, Field::Kind::text, "Tempo");
        f.getText = [this] { return juce::String (edit.tempoSequence.getTempo (0)->getBpm(), 2) + " bpm"; };
        f.setText = [this, undoable] (const juce::String& t)
        {
            double bpm = 0.0;

            if (readNumber (t, bpm) && bpm >= 20.0 && bpm <= 999.0)
            {
                undoable ("Tempo");
                edit.tempoSequence.getTempo (0)->setBpm (bpm);
                changed();
            }
        };
    }
    {
        auto& f = add (*session, Field::Kind::text, "Meter");
        f.getText = [this] { return edit.tempoSequence.getTimeSig (0)->getStringTimeSig(); };
        f.setText = [this, undoable] (const juce::String& t)
        {
            const auto num = t.upToFirstOccurrenceOf ("/", false, false).trim().getIntValue();
            const auto den = t.fromFirstOccurrenceOf ("/", false, false).trim().getIntValue();

            if (num >= 1 && num <= 32 && (den == 2 || den == 4 || den == 8 || den == 16))
            {
                undoable ("Time Signature");
                edit.tempoSequence.getTimeSig (0)->setStringTimeSig (juce::String (num) + "/" + juce::String (den));
                changed();
            }
        };
    }

    // Read-only rows: plain text, not a field to type in.
    auto addInfo = [&add, this] (const juce::String& caption, std::function<juce::String()> text)
    {
        auto& f = add (*session, Field::Kind::text, caption);
        f.getText = std::move (text);
        f.value.setEditable (false, false, false);
        f.value.setColour (juce::Label::backgroundColourId, juce::Colours::transparentBlack);
        f.value.setColour (juce::Label::outlineColourId, juce::Colours::transparentBlack);
        f.value.setColour (juce::Label::textColourId, PT::textPrimary);
        f.value.setFont (juce::FontOptions (12.5f));
    };

    addInfo ("Key", [this] { return SongKey::get (edit).isSet() ? SongKey::get (edit).getName() : juce::String ("not set"); });
    addInfo ("Length", [this] { return TimeFormat::length (edit, 0.0, edit.getLength().inSeconds(), counterFormat()); });
    addInfo ("Rate", [this]
    {
        const auto rate = edit.engine.getDeviceManager().getSampleRate();
        return rate > 0.0 ? juce::String (rate / 1000.0, 1) + " kHz" : juce::String ("no device");
    });
    addInfo ("Tracks", [this] { return juce::String (te::getAudioTracks (edit).size()); });

    //------------------------------------------------------------------ Track
    track = std::make_unique<Section>();
    track->title = "TRACK";
    track->visibleWhen = [this] { return selectedTrack() != nullptr; };
    track->subtitle = [this] { auto* t = selectedTrack(); return t != nullptr ? t->getName() : juce::String(); };

    {
        auto& f = add (*track, Field::Kind::text, "Name");
        f.getText = [this] { return selectedTrack()->getName(); };
        f.setText = [this, undoable] (const juce::String& t)
        {
            if (t.trim().isNotEmpty() && t.trim() != selectedTrack()->getName())
            {
                undoable ("Rename Track");
                selectedTrack()->setName (t.trim());
                changed();
            }
        };
    }
    {
        auto& f = add (*track, Field::Kind::slider, "Volume");
        f.slider.setRange (-60.0, 12.0, 0.1);
        f.slider.setSkewFactorFromMidPoint (-12.0);
        f.slider.setDoubleClickReturnValue (true, 0.0);
        f.slider.setTextValueSuffix (" dB");
        f.getNumber = [this] { auto vp = selectedTrack()->getVolumePlugin(); return vp != nullptr ? (double) vp->getVolumeDb() : 0.0; };
        f.onDragStart = [undoable] { undoable ("Track Volume"); };
        f.setNumber = [this] (double v) { if (auto vp = selectedTrack()->getVolumePlugin()) vp->setVolumeDb ((float) v); };
    }
    {
        auto& f = add (*track, Field::Kind::slider, "Pan");
        f.slider.setRange (-100.0, 100.0, 1.0);
        f.slider.setDoubleClickReturnValue (true, 0.0);
        f.slider.textFromValueFunction = [] (double v)
        {
            const int p = juce::roundToInt (v);
            return p == 0 ? juce::String ("C") : p < 0 ? "L" + juce::String (-p) : "R" + juce::String (p);
        };
        f.slider.valueFromTextFunction = [] (const juce::String& t)
        {
            auto s = t.trim().toUpperCase();
            const double n = s.retainCharacters ("0123456789.").getDoubleValue();
            return s.startsWith ("L") || s.startsWith ("-") ? -n : n;
        };
        f.slider.updateText();
        f.getNumber = [this] { auto vp = selectedTrack()->getVolumePlugin(); return vp != nullptr ? vp->getPan() * 100.0 : 0.0; };
        f.onDragStart = [undoable] { undoable ("Track Pan"); };
        f.setNumber = [this] (double v) { if (auto vp = selectedTrack()->getVolumePlugin()) vp->setPan ((float) (v / 100.0)); };
    }
    {
        auto& f = add (*track, Field::Kind::slider, "Width");
        f.visibleWhen = [this] { return StereoPan::getMode (*selectedTrack()) == StereoPan::Mode::width; };
        f.slider.setRange (0.0, 200.0, 1.0);
        f.slider.setDoubleClickReturnValue (true, 100.0);
        f.slider.setTextValueSuffix ("%");
        f.getNumber = [this] { return StereoPan::getWidth (*selectedTrack()) * 100.0; };
        f.onDragStart = [undoable] { undoable ("Stereo Width"); };
        f.setNumber = [this] (double v) { StereoPan::setWidth (*selectedTrack(), (float) (v / 100.0), false); };
    }
    {
        auto& f = add (*track, Field::Kind::text, "Stereo");
        f.visibleWhen = [this] { return StereoPan::getMode (*selectedTrack()) == StereoPan::Mode::dualPan; };
        f.value.setEditable (false, false, false);
        f.getText = [this] { return "Dual Pan " + StereoPan::describe (*selectedTrack()); };
    }
    {
        auto& f = add (*track, Field::Kind::toggle, "Mute");
        f.getBool = [this] { return selectedTrack()->isMuted (false); };
        f.setBool = [this, undoable] (bool on) { undoable ("Mute Track"); selectedTrack()->setMute (on); changed(); };
    }
    {
        auto& f = add (*track, Field::Kind::toggle, "Solo");
        f.getBool = [this] { return selectedTrack()->isSolo (false); };
        f.setBool = [this, undoable] (bool on) { undoable ("Solo Track"); selectedTrack()->setSolo (on); changed(); };
    }

    //------------------------------------------------------------------ Clip
    clip = std::make_unique<Section>();
    clip->title = "CLIP";
    clip->visibleWhen = [this] { return selectedClip() != nullptr; };

    {
        auto& f = add (*clip, Field::Kind::text, "Name");
        f.getText = [this] { return selectedClip()->getName(); };
        f.setText = [this, undoable] (const juce::String& t)
        {
            if (t.trim().isNotEmpty() && t.trim() != selectedClip()->getName())
            {
                undoable ("Rename Clip");
                selectedClip()->setName (t.trim());
                changed();
            }
        };
    }
    {
        auto& f = add (*clip, Field::Kind::text, "Start");
        f.getText = [this] { return TimeFormat::position (edit, selectedClip()->getPosition().getStart().inSeconds(), counterFormat()); };
        f.setText = [this, parsePosition, undoable] (const juce::String& t)
        {
            double s = 0.0;

            if (parsePosition (t, s))
            {
                undoable ("Move Clip");
                selectedClip()->setStart (te::TimePosition::fromSeconds (s), false, true);
                changed();
            }
        };
    }
    {
        auto& f = add (*clip, Field::Kind::text, "End");
        f.getText = [this] { return TimeFormat::position (edit, selectedClip()->getPosition().getEnd().inSeconds(), counterFormat()); };
        f.setText = [this, parsePosition, undoable] (const juce::String& t)
        {
            double s = 0.0;
            auto* c = selectedClip();

            if (parsePosition (t, s) && s > c->getPosition().getStart().inSeconds())
            {
                undoable ("Resize Clip");
                c->setLength (te::TimeDuration::fromSeconds (s - c->getPosition().getStart().inSeconds()), true);
                changed();
            }
        };
    }
    {
        auto& f = add (*clip, Field::Kind::text, "Length");
        f.getText = [this]
        {
            auto pos = selectedClip()->getPosition();
            return TimeFormat::length (edit, pos.getStart().inSeconds(), pos.getLength().inSeconds(), counterFormat());
        };
        f.setText = [this, undoable] (const juce::String& t)
        {
            auto* c = selectedClip();
            double length = 0.0;

            if (TimeFormat::parseLength (edit, c->getPosition().getStart().inSeconds(), t, counterFormat(), length) && length > 0.0)
            {
                undoable ("Resize Clip");
                c->setLength (te::TimeDuration::fromSeconds (length), true);
                changed();
            }
        };
    }
    {
        auto& f = add (*clip, Field::Kind::toggle, "Mute");
        f.getBool = [this] { return selectedClip()->isMuted(); };
        f.setBool = [this, undoable] (bool on) { undoable ("Mute Clip"); selectedClip()->setMuted (on); changed(); };
    }
    {
        auto& f = add (*clip, Field::Kind::slider, "Gain");
        f.visibleWhen = onAudio;
        f.slider.setRange (-36.0, 24.0, 0.1);
        f.slider.setDoubleClickReturnValue (true, 0.0);
        f.slider.setTextValueSuffix (" dB");
        f.getNumber = [this] { return (double) dynamic_cast<te::AudioClipBase*> (selectedClip())->getGainDB(); };
        f.onDragStart = [undoable] { undoable ("Clip Gain"); };
        f.setNumber = [this] (double v) { dynamic_cast<te::AudioClipBase*> (selectedClip())->setGainDB ((float) v); changed(); };
    }
    {
        auto& f = add (*clip, Field::Kind::slider, "Pitch");
        f.visibleWhen = onAudio;
        f.slider.setRange (-24.0, 24.0, 0.01);
        f.slider.setDoubleClickReturnValue (true, 0.0);
        f.slider.setTextValueSuffix (" st");
        f.getNumber = [this] { return (double) dynamic_cast<te::AudioClipBase*> (selectedClip())->getPitchChange(); };
        f.onDragStart = [undoable] { undoable ("Clip Pitch"); };
        f.setNumber = [this] (double v) { dynamic_cast<te::AudioClipBase*> (selectedClip())->setPitchChange ((float) v); };
    }

    auto fadeField = [&] (const juce::String& name, bool in)
    {
        auto& f = add (*clip, Field::Kind::text, name);
        f.visibleWhen = onAudio;
        f.getText = [this, in]
        {
            auto* a = dynamic_cast<te::AudioClipBase*> (selectedClip());
            return juce::String (juce::roundToInt ((in ? a->getFadeIn() : a->getFadeOut()).inSeconds() * 1000.0)) + " ms";
        };
        f.setText = [this, in, undoable] (const juce::String& t)
        {
            double ms = 0.0;

            if (! readNumber (t, ms))
                return;

            auto* a = dynamic_cast<te::AudioClipBase*> (selectedClip());
            const auto length = te::TimeDuration::fromSeconds (juce::jlimit (0.0, a->getPosition().getLength().inSeconds(), ms / 1000.0));
            undoable (in ? "Fade In" : "Fade Out");

            if (in) a->setFadeIn (length);
            else    a->setFadeOut (length);

            changed();
        };
    };
    fadeField ("Fade In", true);
    fadeField ("Fade Out", false);

    {
        auto& f = add (*clip, Field::Kind::toggle, "Reverse");
        f.visibleWhen = onAudio;
        f.getBool = [this] { return dynamic_cast<te::AudioClipBase*> (selectedClip())->getIsReversed(); };
        f.setBool = [this, undoable] (bool on)
        {
            undoable (on ? "Reverse Clip" : "Unreverse Clip");
            dynamic_cast<te::AudioClipBase*> (selectedClip())->setIsReversed (on);
            changed();
        };
    }
    {
        auto& f = add (*clip, Field::Kind::text, "Notes");
        f.visibleWhen = [this] { return dynamic_cast<te::MidiClip*> (selectedClip()) != nullptr; };
        f.value.setEditable (false, false, false);
        f.getText = [this] { return juce::String (dynamic_cast<te::MidiClip*> (selectedClip())->getSequence().getNotes().size()); };
    }
    {
        auto& f = add (*clip, Field::Kind::button, "Edit Notes...");
        f.visibleWhen = [this] { return dynamic_cast<te::MidiClip*> (selectedClip()) != nullptr; };
        f.onPress = [this] { if (auto* mc = dynamic_cast<te::MidiClip*> (selectedClip())) MidiEditor::open (*mc); };
    }

    refresh (true);
    startTimerHz (6);
}

Inspector::~Inspector()
{
    stopTimer();
}

te::AudioTrack* Inspector::selectedTrack() const
{
    if (state.selectedTrackID.isValid())
        for (auto* t : te::getAudioTracks (edit))
            if (t->itemID == state.selectedTrackID)
                return t;

    // No track picked, but a clip is: its track.
    if (auto* c = selectedClip())
        return dynamic_cast<te::AudioTrack*> (c->getTrack());

    return nullptr;
}

te::Clip* Inspector::selectedClip() const
{
    return AtijEdit::findSelectedClip (edit, state);
}

void Inspector::changed()
{
    if (onChanged)
        onChanged();
}

juce::String Inspector::signature() const
{
    // Which rows are shown (and the track name in the header): a change re-lays out.
    juce::String s;

    for (auto* section : { selection.get(), track.get(), clip.get(), session.get() })
    {
        s << (section->shown() ? "1" : "0");

        if (section->shown())
        {
            if (section->subtitle)
                s << section->subtitle();

            for (auto* f : section->rows)
                s << (f->shown() ? "1" : "0");
        }
    }

    return s;
}

void Inspector::timerCallback()
{
    refresh (false);
}

void Inspector::refresh (bool force)
{
    auto sig = signature();

    if (force || sig != shownSignature)
    {
        shownSignature = sig;
        layoutContent();
        repaint();
    }

    for (auto* section : { selection.get(), track.get(), clip.get(), session.get() })
        if (section->shown())
            for (auto* f : section->rows)
                if (f->isVisible())
                    f->refresh();
}

void Inspector::layoutContent()
{
    const int width = juce::jmax (100, viewport.getWidth() - viewport.getScrollBarThickness());
    int y = 0;

    for (auto* section : { selection.get(), track.get(), clip.get(), session.get() })
    {
        const bool on = section->shown();
        section->headerBounds = {};

        if (on)
        {
            section->headerBounds = { 0, y, width, sectionHeight };
            y += sectionHeight + 2;
        }

        for (auto* f : section->rows)
        {
            const bool show = on && f->shown();
            f->setVisible (show);

            if (show)
            {
                f->setBounds (0, y, width, rowHeight);
                y += rowHeight;
            }
        }

        if (on)
            y += 6;
    }

    if (y == 0)
        y = 60;   // (room for the hint)

    content.setSize (width, y);
    content.repaint();
}

void Inspector::paint (juce::Graphics& g)
{
    g.fillAll (PT::panelBg);
    auto r = getLocalBounds();
    auto header = r.removeFromTop (headerHeight);
    g.setColour (PT::textSecondary);
    g.setFont (juce::FontOptions (12.5f, juce::Font::bold));
    g.drawText ("INSPECTOR", header.withTrimmedLeft (10), juce::Justification::centredLeft);
    g.setColour (PT::barLine.withAlpha (0.6f));
    g.drawHorizontalLine (header.getBottom() - 1, 0.0f, (float) getWidth());
    g.drawVerticalLine (getWidth() - 1, 0.0f, (float) getHeight());

    // The close cross, as on the Tracks and Clips lists.
    auto b = juce::Rectangle<float> ((float) getWidth() - 22.0f, 4.0f, 16.0f, 16.0f).reduced (4.0f);
    g.setColour (PT::textDimmed);
    g.drawLine ({ b.getTopLeft(), b.getBottomRight() }, 1.4f);
    g.drawLine ({ b.getTopRight(), b.getBottomLeft() }, 1.4f);

    // Section headers (drawn here, under the content, which is transparent).
    const auto offset = viewport.getBounds().getPosition() - viewport.getViewPosition();
    bool any = false;

    for (auto* section : { selection.get(), track.get(), clip.get(), session.get() })
    {
        if (section->headerBounds.isEmpty())
            continue;

        any = true;
        auto hb = section->headerBounds + offset;

        if (! hb.intersects (viewport.getBounds()))
            continue;

        juce::Graphics::ScopedSaveState save (g);
        g.reduceClipRegion (viewport.getBounds());
        g.setColour (PT::headerBg);
        g.fillRect (hb.reduced (0, 1));
        g.setColour (PT::textPrimary);
        g.setFont (juce::FontOptions (12.0f, juce::Font::bold));
        auto text = hb.withTrimmedLeft (10).withTrimmedRight (6);
        g.drawText (section->title, text, juce::Justification::centredLeft);

        if (section->subtitle)
        {
            g.setColour (PT::textSecondary);
            g.setFont (juce::FontOptions (12.0f));
            g.drawText (section->subtitle(), text.withTrimmedLeft (60), juce::Justification::centredRight, true);
        }
    }

    if (! any)
    {
        g.setColour (PT::textDimmed);
        g.setFont (juce::FontOptions (12.5f));
        g.drawFittedText ("Click a track or a clip to see and change it here.\nDrag with the Select tool for a time selection.",
                          r.reduced (12, 10).removeFromTop (60), juce::Justification::topLeft, 4);
    }
}

void Inspector::resized()
{
    viewport.setBounds (getLocalBounds().withTrimmedTop (headerHeight).withTrimmedRight (1));
    layoutContent();
}

void Inspector::mouseDown (const juce::MouseEvent& e)
{
    if (juce::Rectangle<int> (getWidth() - 22, 4, 16, 16).contains (e.getPosition()) && onClose)
        onClose();
}

juce::String Inspector::runTest()
{
    juce::String report;
    auto line = [&report] (const juce::String& s) { report << s << juce::newLine; };

    // A field, typed into as a user would (Label's text change, then the value it shows).
    auto type = [this] (Section& section, const juce::String& caption, const juce::String& text) -> juce::String
    {
        refresh (true);
        auto* f = section.find (caption);

        if (f == nullptr || ! f->isVisible())
            return "(not shown)";

        f->value.setText (text, juce::dontSendNotification);
        f->value.onTextChange();   // (what Enter does after typing: Label calls it later, from its async update)
        refresh (false);
        return f->value.getText();
    };

    auto savedFormat = TransportBar::counterFormat;
    TransportBar::counterFormat = TimeFormat::barsBeats;

    // The first audio clip, and its track.
    te::AudioClipBase* audio = nullptr;

    for (auto* t : te::getAudioTracks (edit))
        for (auto* c : t->getClips())
            if (audio == nullptr)
                audio = dynamic_cast<te::AudioClipBase*> (c);

    if (audio == nullptr)
        return "no audio clip in the session";

    state.selectOnlyTrack (audio->getTrack()->itemID);
    state.selectedClipID = audio->itemID;
    refresh (true);
    line ("shown: " + juce::String (selection->shown() ? "selection " : "") + (track->shown() ? "track " : "") + (clip->shown() ? "clip" : ""));

    juce::String shown;   // (typed first, then reported: the order inside one expression isn't fixed)
    auto& ts = edit.tempoSequence;
    auto barTime = [&ts] (int bar) { te::tempo::BarsAndBeats bb; bb.bars = bar - 1; return ts.toTime (bb).inSeconds(); };

    shown = type (*clip, "Start", "3|1|000");
    line ("clip Start -> 3|1|000: shows " + shown
          + ", clip at " + juce::String (audio->getPosition().getStart().inSeconds(), 4) + " s (bar 3 is " + juce::String (barTime (3), 4) + " s)");
    shown = type (*clip, "Length", "1|0|000");
    line ("clip Length -> 1|0|000: shows " + shown
          + ", clip ends at " + juce::String (audio->getPosition().getEnd().inSeconds(), 4) + " s (bar 4 is " + juce::String (barTime (4), 4) + " s)");
    shown = type (*clip, "Fade In", "250");
    line ("clip Fade In -> 250: shows " + shown + ", fade " + juce::String (audio->getFadeIn().inSeconds(), 3) + " s");
    shown = type (*clip, "Start", "hello");
    line ("clip Start -> garbage: shows " + shown + ", clip at " + juce::String (audio->getPosition().getStart().inSeconds(), 4) + " s");
    shown = type (*track, "Name", "Renamed");
    line ("track Name -> Renamed: shows " + shown + ", track " + audio->getTrack()->getName());

    if (auto* gain = clip->find ("Gain"))
    {
        gain->slider.setValue (-6.0, juce::sendNotificationSync);
        line ("clip Gain slider -> -6: clip gain " + juce::String (audio->getGainDB(), 2) + " dB");
    }

    state.timeSelection = te::TimeRange (te::TimePosition::fromSeconds (barTime (2)), te::TimePosition::fromSeconds (barTime (3)));
    shown = type (*selection, "Length", "2|0|000");
    line ("selection Length -> 2|0|000: shows " + shown
          + ", ends at " + juce::String (state.timeSelection.getEnd().inSeconds(), 4) + " s (bar 4 is " + juce::String (barTime (4), 4) + " s)");
    shown = type (*selection, "Start", "1|3|000");
    line ("selection Start -> 1|3|000: shows " + shown
          + ", " + juce::String (state.timeSelection.getStart().inSeconds(), 4) + " - " + juce::String (state.timeSelection.getEnd().inSeconds(), 4) + " s");

    TransportBar::counterFormat = TimeFormat::minSecs;
    shown = type (*clip, "Start", "0:05.5");
    line ("in min:sec, clip Start -> 0:05.5: shows " + shown + ", clip at " + juce::String (audio->getPosition().getStart().inSeconds(), 4) + " s");
    TransportBar::counterFormat = savedFormat;

    line ("undo steps: " + juce::String (edit.getUndoManager().getNumActionsInCurrentTransaction()) + " in the last; can undo: "
          + (edit.getUndoManager().canUndo() ? "yes" : "no"));
    return report;
}
