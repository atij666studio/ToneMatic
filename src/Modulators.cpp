#include "Modulators.h"
#include "ParamKnob.h"
#include "pt/PTColours.h"

namespace Modulators
{
namespace
{
    const juce::Colour modAccent (0xff6fb6e0);

    juce::Identifier typeOf (Kind k)
    {
        switch (k)
        {
            case Kind::step:      return te::IDs::STEP;
            case Kind::envelope:  return te::IDs::ENVELOPEFOLLOWER;
            case Kind::random:    return te::IDs::RANDOM;
            default:              return te::IDs::LFO;
        }
    }

    juce::String shortType (te::Modifier& m)
    {
        if (dynamic_cast<te::LFOModifier*> (&m) != nullptr)               return "LFO";
        if (dynamic_cast<te::StepModifier*> (&m) != nullptr)              return "Step";
        if (dynamic_cast<te::EnvelopeFollowerModifier*> (&m) != nullptr)  return "Envelope";
        if (dynamic_cast<te::RandomModifier*> (&m) != nullptr)            return "Random";
        return "Modulator";
    }

    // Every automatable parameter of every track's plugins (and the master's).
    juce::Array<te::AutomatableParameter*> allParameters (te::Edit& edit)
    {
        juce::Array<te::AutomatableParameter*> params;

        for (auto* t : te::getAllTracks (edit))
            for (auto* p : t->pluginList)
                for (auto* param : p->getAutomatableParameters())
                    params.add (param);

        for (auto* p : edit.getMasterPluginList())
            for (auto* param : p->getAutomatableParameters())
                params.add (param);

        return params;
    }

    te::AutomatableParameter::ModifierAssignment* assignmentOf (te::Modifier& m, te::AutomatableParameter& param)
    {
        for (auto* a : param.getAssignments())
            if (a->isForModifierSource (m))
                return a;

        return nullptr;
    }
}

te::Modifier* add (te::Track& track, Kind kind)
{
    auto* list = track.getModifierList();

    if (list == nullptr)
        return nullptr;

    track.edit.getUndoManager().beginNewTransaction ("Add Modulator");
    auto m = list->insertModifier (juce::ValueTree (typeOf (kind)), -1, nullptr);

    // Musical defaults: the LFO and the steps in time with the song.
    if (auto* lfo = dynamic_cast<te::LFOModifier*> (m.get()))
    {
        lfo->syncTypeParam->setParameter (1.0f, juce::sendNotification);   // (transport sync)
        lfo->depthParam->setParameter (1.0f, juce::sendNotification);
    }

    track.edit.restartPlayback();
    return m.get();
}

void remove (te::Track& track, te::Modifier& m)
{
    track.edit.getUndoManager().beginNewTransaction ("Remove Modulator");

    for (auto* param : targetsOf (track.edit, m))
        param->removeModifier (m);

    m.remove();
    track.edit.restartPlayback();
}

juce::String nameOf (te::Track& track, te::Modifier& m)
{
    int index = 0;

    if (auto* list = track.getModifierList())
        for (auto other : list->getModifiers())
        {
            if (shortType (*other) == shortType (m))
                ++index;

            if (other == &m)
                break;
        }

    return shortType (m) + " " + juce::String (index);
}

juce::Array<te::AutomatableParameter*> targetsOf (te::Edit& edit, te::Modifier& m)
{
    juce::Array<te::AutomatableParameter*> result;

    for (auto* param : allParameters (edit))
        if (assignmentOf (m, *param) != nullptr)
            result.add (param);

    return result;
}

void assign (te::Modifier& m, te::AutomatableParameter& param, float amount)
{
    if (assignmentOf (m, param) != nullptr)
        return;

    param.getEdit().getUndoManager().beginNewTransaction ("Modulate " + param.getParameterName());
    param.addModifier (m, juce::jlimit (-1.0f, 1.0f, amount));
    param.getEdit().restartPlayback();
}

void unassign (te::Modifier& m, te::AutomatableParameter& param)
{
    if (auto* a = assignmentOf (m, param))
    {
        param.getEdit().getUndoManager().beginNewTransaction ("Stop Modulating " + param.getParameterName());
        param.removeModifier (*a);
        param.getEdit().restartPlayback();
    }
}

float amountOf (te::Modifier& m, te::AutomatableParameter& param)
{
    auto* a = assignmentOf (m, param);
    return a != nullptr ? (float) a->value : 0.0f;
}

void setAmount (te::Modifier& m, te::AutomatableParameter& param, float amount)
{
    if (auto* a = assignmentOf (m, param))
        a->value = juce::jlimit (-1.0f, 1.0f, amount);
}

//==============================================================================
namespace
{
    // The step modulator's steps as bars to draw.
    struct StepGrid : public juce::Component
    {
        te::StepModifier::Ptr step;

        void paint (juce::Graphics& g) override
        {
            g.fillAll (PT::recessedBg);

            if (step == nullptr)
                return;

            const int n = juce::jlimit (1, (int) te::StepModifier::maxNumSteps, juce::roundToInt (step->numSteps.get()));
            const float w = (float) getWidth() / (float) n;

            for (int i = 0; i < n; ++i)
            {
                const float v = step->getStep (i);
                const float h = v * (float) getHeight();
                g.setColour (modAccent.withAlpha (0.85f));
                g.fillRect (juce::Rectangle<float> (i * w + 1.0f, (float) getHeight() - h, w - 2.0f, h));
            }
        }

        void mouseDown (const juce::MouseEvent& e) override   { set (e); }
        void mouseDrag (const juce::MouseEvent& e) override   { set (e); }

        void set (const juce::MouseEvent& e)
        {
            if (step == nullptr)
                return;

            const int n = juce::jlimit (1, (int) te::StepModifier::maxNumSteps, juce::roundToInt (step->numSteps.get()));
            const int i = juce::jlimit (0, n - 1, (int) (e.position.x / juce::jmax (1.0f, (float) getWidth()) * (float) n));
            step->setStep (i, juce::jlimit (0.0f, 1.0f, 1.0f - e.position.y / juce::jmax (1.0f, (float) getHeight())));
            repaint();
        }
    };

    class Content : public juce::Component, private juce::Timer, private juce::ListBoxModel
    {
    public:
        Content (te::Edit& e, std::function<te::Track*()> selected) : edit (e), selectedTrack (std::move (selected))
        {
            addAndMakeVisible (title);
            title.setFont (juce::FontOptions (14.0f, juce::Font::bold));

            for (auto [button, kind] : { std::pair { &addLfo, Kind::lfo }, std::pair { &addStep, Kind::step },
                                         std::pair { &addEnvelope, Kind::envelope }, std::pair { &addRandom, Kind::random } })
            {
                addAndMakeVisible (*button);
                button->onClick = [this, k = kind]
                {
                    if (auto* t = track())
                        if (auto* m = add (*t, k))
                        {
                            current = m;
                            rebuild();
                        }
                };
            }

            addAndMakeVisible (list);
            list.setModel (this);
            list.setRowHeight (24);
            list.setColour (juce::ListBox::backgroundColourId, PT::recessedBg);

            addAndMakeVisible (removeButton);
            removeButton.onClick = [this]
            {
                if (auto* t = track(); t != nullptr && current != nullptr)
                {
                    remove (*t, *current);
                    current = nullptr;
                    rebuild();
                }
            };

            addAndMakeVisible (addTarget);
            addTarget.onClick = [this] { showTargetMenu(); };
            addChildComponent (steps);
            setSize (820, 470);
            rebuild();
            startTimerHz (8);
        }

        void resized() override
        {
            auto r = getLocalBounds().reduced (10);
            title.setBounds (r.removeFromTop (24));
            r.removeFromTop (6);
            auto left = r.removeFromLeft (200);
            auto buttons = left.removeFromBottom (58);
            auto row1 = buttons.removeFromTop (28), row2 = buttons.withTrimmedTop (2);
            addLfo.setBounds (row1.removeFromLeft (row1.getWidth() / 2).reduced (1));
            addStep.setBounds (row1.reduced (1));
            addEnvelope.setBounds (row2.removeFromLeft (row2.getWidth() / 2).reduced (1));
            addRandom.setBounds (row2.reduced (1));
            left.removeFromBottom (6);
            list.setBounds (left);

            r.removeFromLeft (12);
            auto top = r.removeFromTop (28);
            removeButton.setBounds (top.removeFromRight (90));
            knobArea = r.removeFromTop (130);
            const int w = knobs.isEmpty() ? 0 : juce::jmin (100, knobArea.getWidth() / knobs.size());
            auto k = knobArea;

            for (auto* knob : knobs)
                knob->setBounds (k.removeFromLeft (w).reduced (2));

            r.removeFromTop (6);
            steps.setVisible (dynamic_cast<te::StepModifier*> (current.get()) != nullptr);

            if (steps.isVisible())
            {
                steps.setBounds (r.removeFromTop (80));
                r.removeFromTop (6);
            }

            auto targetsTop = r.removeFromTop (24);
            addTarget.setBounds (targetsTop.removeFromRight (130));
            targetsLabelArea = targetsTop;

            for (auto* row : targetRows)
            {
                row->setBounds (r.removeFromTop (26));
                r.removeFromTop (2);
            }
        }

        void paint (juce::Graphics& g) override
        {
            g.fillAll (PT::panelBg);
            g.setColour (PT::textSecondary);
            g.setFont (juce::FontOptions (12.0f, juce::Font::bold));

            if (current != nullptr)
                g.drawText ("MOVES " + juce::String (targetRows.size()) + " PARAMETER" + (targetRows.size() == 1 ? "" : "S"), targetsLabelArea, juce::Justification::centredLeft);
            else if (track() != nullptr)
                g.drawText ("Add a modulator on the left, then the parameters it moves.", targetsLabelArea.withY (knobArea.getY()), juce::Justification::centredLeft);
        }

    private:
        te::Edit& edit;
        std::function<te::Track*()> selectedTrack;
        juce::Label title;
        juce::TextButton addLfo { "+ LFO" }, addStep { "+ Step" }, addEnvelope { "+ Envelope" }, addRandom { "+ Random" },
                         removeButton { "Remove" }, addTarget { "+ Parameter..." };
        juce::ListBox list;
        juce::OwnedArray<ParamKnob> knobs;
        StepGrid steps;
        juce::Rectangle<int> knobArea, targetsLabelArea;
        te::Modifier::Ptr current;
        te::Track::Ptr shownTrack;
        juce::String signature;

        struct TargetRow : public juce::Component
        {
            juce::Label name;
            juce::Slider amount;
            juce::TextButton removeButton { "x" };

            TargetRow()
            {
                addAndMakeVisible (name);
                addAndMakeVisible (amount);
                addAndMakeVisible (removeButton);
                amount.setRange (-100.0, 100.0, 1.0);
                amount.setTextValueSuffix (" %");
                amount.setTextBoxStyle (juce::Slider::TextBoxRight, false, 60, 20);
            }

            void resized() override
            {
                auto r = getLocalBounds();
                removeButton.setBounds (r.removeFromRight (26).reduced (2));
                name.setBounds (r.removeFromLeft (r.getWidth() / 2));
                amount.setBounds (r);
            }
        };

        juce::OwnedArray<TargetRow> targetRows;

        te::Track* track() const   { return selectedTrack ? selectedTrack() : nullptr; }

        juce::ReferenceCountedArray<te::Modifier> modifiers() const
        {
            if (auto* t = track())
                if (auto* l = t->getModifierList())
                    return l->getModifiers();

            return {};
        }

        int getNumRows() override   { return modifiers().size(); }

        void paintListBoxItem (int row, juce::Graphics& g, int width, int height, bool selected) override
        {
            auto mods = modifiers();

            if (auto* m = mods[row].get(); m != nullptr && track() != nullptr)
            {
                g.fillAll (selected ? PT::toolSelected.withAlpha (0.5f) : juce::Colours::transparentBlack);
                g.setColour (PT::textPrimary);
                g.drawText (nameOf (*track(), *m) + "   (" + juce::String (targetsOf (edit, *m).size()) + ")", 8, 0, width - 8, height, juce::Justification::centredLeft);
            }
        }

        void selectedRowsChanged (int row) override
        {
            auto mods = modifiers();
            current = mods[row];
            rebuildDetail();
        }

        void showTargetMenu()
        {
            if (current == nullptr)
                return;

            juce::PopupMenu menu;
            juce::Array<te::AutomatableParameter*> choices;

            for (auto* t : te::getAllTracks (edit))
            {
                juce::PopupMenu trackMenu;

                for (auto* p : t->pluginList)
                {
                    juce::PopupMenu pluginMenu;

                    for (auto* param : p->getAutomatableParameters())
                    {
                        choices.add (param);
                        pluginMenu.addItem (choices.size(), param->getParameterName(), true, assignmentOf (*current, *param) != nullptr);
                    }

                    if (pluginMenu.getNumItems() > 0)
                        trackMenu.addSubMenu (p->getName(), pluginMenu);
                }

                if (trackMenu.getNumItems() > 0)
                    menu.addSubMenu (t->getName(), trackMenu);
            }

            juce::Component::SafePointer<Content> safe (this);
            menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (addTarget), [safe, choices] (int r)
            {
                if (safe != nullptr && r > 0 && safe->current != nullptr)
                {
                    assign (*safe->current, *choices[r - 1], 0.5f);
                    safe->rebuildDetail();
                }
            });
        }

        // An empty list says how to start (once there's a track to add to).
        void paintOverChildren (juce::Graphics& g) override
        {
            if (track() != nullptr && modifiers().isEmpty())
            {
                g.setColour (PT::textDimmed);
                g.setFont (juce::FontOptions (12.5f));
                g.drawFittedText ("No modulators yet. Add one below, then + Parameter... to choose what it moves.",
                                  list.getBounds().reduced (10), juce::Justification::centred, 4);
            }
        }

        void rebuild()
        {
            shownTrack = track();
            title.setText (track() != nullptr ? "Modulators on " + track()->getName() : "Select a track", juce::dontSendNotification);
            list.updateContent();
            repaint();
            auto mods = modifiers();

            if (current == nullptr || ! mods.contains (current.get()))
                current = mods.getFirst();

            list.selectRow (mods.indexOf (current.get()), true, true);

            for (auto* b : { &addLfo, &addStep, &addEnvelope, &addRandom })
                b->setEnabled (track() != nullptr);

            rebuildDetail();
        }

        void rebuildDetail()
        {
            for (auto* k : knobs)
                removeChildComponent (k);

            knobs.clear();
            targetRows.clear();
            removeButton.setEnabled (current != nullptr);
            addTarget.setEnabled (current != nullptr);

            if (current != nullptr)
            {
                for (auto* param : current->getAutomatableParameters())
                    addAndMakeVisible (knobs.add (new ParamKnob (*param, param->getParameterName().toUpperCase(), modAccent)));

                steps.step = dynamic_cast<te::StepModifier*> (current.get());
                te::Modifier::Ptr m (current);

                for (auto* param : targetsOf (edit, *current))
                {
                    auto* row = targetRows.add (new TargetRow());
                    addAndMakeVisible (row);
                    const auto owner = param->getPlugin() != nullptr && param->getPlugin()->getOwnerTrack() != nullptr
                                         ? param->getPlugin()->getOwnerTrack()->getName() + " / " + param->getPlugin()->getName() : juce::String();
                    row->name.setText (owner + " / " + param->getParameterName(), juce::dontSendNotification);
                    row->amount.setValue (amountOf (*m, *param) * 100.0, juce::dontSendNotification);
                    te::AutomatableParameter::Ptr pp (param);
                    row->amount.onDragStart = [this] { edit.getUndoManager().beginNewTransaction ("Modulation Amount"); };
                    row->amount.onValueChange = [m, pp, row] { setAmount (*m, *pp, (float) row->amount.getValue() / 100.0f); };
                    row->removeButton.onClick = [this, m, pp] { unassign (*m, *pp); juce::MessageManager::callAsync ([this] { rebuildDetail(); }); };
                }
            }

            signature = currentSignature();
            resized();
            repaint();
        }

        juce::String currentSignature() const
        {
            juce::String s = track() != nullptr ? track()->itemID.toString() : juce::String();

            for (auto* m : modifiers())
                s << m->itemID.toString() << ":" << targetsOf (edit, *m).size() << ";";

            return s;
        }

        void timerCallback() override
        {
            if (track() != shownTrack.get() || currentSignature() != signature)
                rebuild();

            for (auto* k : knobs)
                k->refresh();

            steps.repaint();
        }
    };
}

Window::Window (te::Edit& edit, std::function<te::Track*()> selectedTrack)
    : juce::DocumentWindow ("Modulators", PT::panelBg, juce::DocumentWindow::closeButton)
{
    setUsingNativeTitleBar (true);
    setContentOwned (new Content (edit, std::move (selectedTrack)), true);
    setResizable (true, false);
    centreWithSize (getWidth(), getHeight());
}
}
