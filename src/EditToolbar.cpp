#include "StartupProfile.h"
#include "EditToolbar.h"
#include "ToolbarLayout.h"
#include "pt/PTColours.h"
#include "ui/HardwareStyle.h"

namespace
{
    // Reading order for the 2x2 grid: top-left, top-right, bottom-left,
    // bottom-right -- matches AtijEdit::Mode's declaration order.
    constexpr const char* editModeNames[] = { "Shuffle", "Spot", "Slip", "Grid" };
    constexpr const char* editToolNames[]  = { "Zoom", "Trim", "Select", "Grab", "Scrub" };

    constexpr const char* editModeTips[] =
    {
        "Shuffle: clips stay butted together -- deleting or trimming one slides the clips after it (F1)",
        "Spot: click a clip to type exactly where it should start (F3)",
        "Slip: clips move and trim freely",
        "Grid: clip moves and trims snap to the Grid value",
    };

    constexpr const char* editToolTips[] =
    {
        "Zoom: click to zoom in, Alt+click to zoom out",
        "Trim: drag inside a clip to trim its nearest edge",
        "Select: click to place the playhead, drag to select a time range",
        "Grab: drag a clip to move it, drag its edge to trim it",
        "Scrub: drag along a track to hear the audio under the mouse (F9)",
    };

    bool isImplemented (AtijEdit::Mode)  { return true; }
    bool isImplemented (AtijEdit::Tool)  { return true; }

    constexpr int interfaceButtonWidth = 58;
}

EditToolbar::EditToolbar (AtijEdit::State& s)
    : state (s)
{
    for (int i = 0; i < 4; ++i)
    {
        auto* b = editModeButtons.add (new juce::TextButton (editModeNames[i]));
        addAndMakeVisible (b);
        auto mode = (AtijEdit::Mode) i;
        b->setTooltip (editModeTips[i]);
        b->setEnabled (isImplemented (mode));
        b->onClick = [this, mode] { selectEditMode (mode); };
    }

    for (int i = 0; i < 5; ++i)
    {
        auto* b = editToolButtons.add (new juce::TextButton (editToolNames[i]));
        addAndMakeVisible (b);
        auto tool = (AtijEdit::Tool) i;
        b->setTooltip (editToolTips[i]);
        b->setEnabled (isImplemented (tool));
        b->onClick = [this, tool] { selectEditTool (tool); };
    }

    addAndMakeVisible (smartButton);
    smartButton.setTooltip ("Smart Tool (F10): Trim, Select and Grab at once -- clip edges trim, top corners fade, "
                            "the upper half of a clip selects a range, the lower half moves it");
    smartButton.onClick = [this]
    {
        state.smartTool = ! state.smartTool;

        if (state.smartTool && state.tool != AtijEdit::Tool::trim && state.tool != AtijEdit::Tool::select)
            state.tool = AtijEdit::Tool::grab;

        updateButtonStates();
    };
    smartButton.setLookAndFeel (&keysLook);
    smartButton.getProperties().set ("ledColour", (juce::int64) 0xffffb02e);

    for (auto* b : editModeButtons)
    {
        b->setLookAndFeel (&keysLook);
        b->getProperties().set ("ledColour", (juce::int64) 0xff4bea6a);
    }

    for (auto* b : editToolButtons)
    {
        b->setLookAndFeel (&keysLook);
        b->getProperties().set ("ledColour", (juce::int64) 0xff5aa8ff);
    }

    for (auto* l : { &gridLabel, &nudgeLabel })
    {
        addAndMakeVisible (l);
        l->setColour (juce::Label::textColourId, PT::textSecondary);
        l->setJustificationType (juce::Justification::centredRight);
        l->setFont (juce::Font (juce::FontOptions (13.0f)));
    }

    for (auto* b : { &gridValue, &nudgeValue })
    {
        addAndMakeVisible (b);
        b->setColour (juce::TextButton::buttonColourId, PT::recessedBg);
        b->setColour (juce::TextButton::textColourOffId, PT::textPrimary);
    }

    gridValue.setTooltip ("Grid size -- clip moves/trims snap to this in Grid mode");
    nudgeValue.setTooltip ("Nudge amount -- + / - move the selected clip by this much");
    gridValue.onClick  = [this] { showGridMenu (false); };
    nudgeValue.onClick = [this] { showGridMenu (true); };

    addAndMakeVisible (interfaceButton);
    interfaceButton.onAvailabilityChanged = [this]
    {
        if (auto* parent = getParentComponent())
            parent->resized();   // (it shares a row: the preferred width changed)

        resized();
    };

    updateButtonStates();
}

EditToolbar::~EditToolbar()
{
    for (auto* b : editModeButtons) b->setLookAndFeel (nullptr);
    for (auto* b : editToolButtons) b->setLookAndFeel (nullptr);
    smartButton.setLookAndFeel (nullptr);
}

void EditToolbar::paint (juce::Graphics& g)
{
    TONEMATIC_PROFILE_SCOPE ("EditToolbar::paint");
    HardwareStyle::drawPanelStrip (g, getLocalBounds());
}

int EditToolbar::getPreferredWidth() const
{
    int w = 8;

    if (interfaceButton.isAvailable())  w += interfaceButtonWidth + 8;

    if (ToolbarLayout::isShown ("editModes"))  w += 110 + 10;
    if (ToolbarLayout::isShown ("editTools"))  w += ((int) editToolButtons.size() + 1) * 56 + 10;

    if (ToolbarLayout::isShown ("grid") || ToolbarLayout::isShown ("nudge"))
        w += 200;

    return w;
}

void EditToolbar::resized()
{
    auto r = getLocalBounds().reduced (4);
    const bool modes = ToolbarLayout::isShown ("editModes"), tools = ToolbarLayout::isShown ("editTools");
    const bool grid = ToolbarLayout::isShown ("grid"), nudge = ToolbarLayout::isShown ("nudge");

    interfaceButton.setVisible (interfaceButton.isAvailable());

    if (interfaceButton.isAvailable())
    {
        interfaceButton.setBounds (r.removeFromLeft (interfaceButtonWidth));
        r.removeFromLeft (8);
    }

    for (auto* b : editModeButtons)  b->setVisible (modes);
    for (auto* b : editToolButtons)  b->setVisible (tools);
    smartButton.setVisible (tools);

    gridLabel.setVisible (grid);
    gridValue.setVisible (grid);
    nudgeLabel.setVisible (nudge);
    nudgeValue.setVisible (nudge);

    if (modes)
    {
        auto modeArea = r.removeFromLeft (110);
        auto modeTop = modeArea.removeFromTop (modeArea.getHeight() / 2);
        editModeButtons[0]->setBounds (modeTop.removeFromLeft (modeTop.getWidth() / 2).reduced (1));
        editModeButtons[1]->setBounds (modeTop.reduced (1));
        auto modeBottom = modeArea;
        editModeButtons[2]->setBounds (modeBottom.removeFromLeft (modeBottom.getWidth() / 2).reduced (1));
        editModeButtons[3]->setBounds (modeBottom.reduced (1));
        r.removeFromLeft (10);
    }

    if (tools)
    {
        auto toolsArea = r.removeFromLeft ((int) editToolButtons.size() * 56);

        for (auto* b : editToolButtons)
            b->setBounds (toolsArea.removeFromLeft (56).reduced (1));

        smartButton.setBounds (r.removeFromLeft (56).reduced (1));

        r.removeFromLeft (10);
    }

    // Grid above Nudge on the right; either one alone takes the middle.
    auto rightArea = r.removeFromRight (juce::jmin (260, r.getWidth()));
    const auto rows = (grid ? 1 : 0) + (nudge ? 1 : 0);

    if (rows == 1)
        rightArea = rightArea.withSizeKeepingCentre (rightArea.getWidth(), juce::jmin (rightArea.getHeight(), 22));

    if (grid)
    {
        auto gridRow = rows == 2 ? rightArea.removeFromTop (rightArea.getHeight() / 2) : rightArea;
        gridLabel.setBounds (gridRow.removeFromLeft (50));
        gridValue.setBounds (gridRow.reduced (2, 1));
    }

    if (nudge)
    {
        auto nudgeRow = rightArea;
        nudgeLabel.setBounds (nudgeRow.removeFromLeft (50));
        nudgeValue.setBounds (nudgeRow.reduced (2, 1));
    }
}

void EditToolbar::mouseDown (const juce::MouseEvent& e)
{
    if (e.mods.isPopupMenu())
        ToolbarLayout::showMenu();
}

void EditToolbar::selectEditMode (AtijEdit::Mode mode)
{
    state.mode = mode;
    updateButtonStates();
}

void EditToolbar::selectEditTool (AtijEdit::Tool tool)
{
    state.tool = tool;
    state.smartTool = false;   // (one tool on its own, as in PT)
    updateButtonStates();
}

void EditToolbar::showGridMenu (bool forNudge)
{
    juce::PopupMenu menu;
    auto current = forNudge ? state.nudgeIndex : state.gridIndex;

    for (int i = 0; i < (int) std::size (AtijEdit::gridOptions); ++i)
        menu.addItem (i + 1, AtijEdit::gridOptions[i].name, true, i == current);

    auto& target = forNudge ? nudgeValue : gridValue;

    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&target),
                        [this, forNudge, sp = juce::Component::SafePointer<EditToolbar> (this)] (int result)
    {
        if (sp == nullptr || result == 0)
            return;

        (forNudge ? state.nudgeIndex : state.gridIndex) = result - 1;
        updateButtonStates();
    });
}

void EditToolbar::updateButtonStates()
{
    for (int i = 0; i < editModeButtons.size(); ++i)
    {
        const bool on = (AtijEdit::Mode) i == state.mode;

        if (PT::compactHeaders)
        {
            // SoundCraft style: green mode buttons (mode_on / mode_off).
            editModeButtons[i]->setColour (juce::TextButton::buttonColourId, on ? juce::Colour (0xff5cc46c) : juce::Colour (0xff142416));
            editModeButtons[i]->setColour (juce::TextButton::textColourOffId, on ? juce::Colour (0xff0a1e0c) : juce::Colour (0xff62c470));
        }
        else
        {
            editModeButtons[i]->setColour (juce::TextButton::buttonColourId, on ? PT::toolSelected : PT::buttonFace);
            editModeButtons[i]->removeColour (juce::TextButton::textColourOffId);
        }
    }

    for (int i = 0; i < editToolButtons.size(); ++i)
        editToolButtons[i]->setColour (juce::TextButton::buttonColourId,
                                        (AtijEdit::Tool) i == state.tool ? PT::toolSelected : PT::buttonFace);

    // The hardware keys' LEDs: the mode in green, the tool in blue.
    for (int i = 0; i < editModeButtons.size(); ++i)
    {
        editModeButtons[i]->getProperties().set ("lit", (AtijEdit::Mode) i == state.mode);
        editModeButtons[i]->repaint();
    }

    for (int i = 0; i < editToolButtons.size(); ++i)
    {
        const auto t = (AtijEdit::Tool) i;
        const bool inSmart = state.smartTool && (t == AtijEdit::Tool::trim || t == AtijEdit::Tool::select || t == AtijEdit::Tool::grab);
        editToolButtons[i]->getProperties().set ("lit", t == state.tool || inSmart);
        editToolButtons[i]->repaint();
    }

    smartButton.getProperties().set ("lit", state.smartTool);
    smartButton.repaint();

    gridValue.setButtonText (AtijEdit::gridOptions[state.gridIndex].name);
    nudgeValue.setButtonText (AtijEdit::gridOptions[state.nudgeIndex].name);
}
