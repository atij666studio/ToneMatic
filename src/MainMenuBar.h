#pragma once

#include <JuceHeader.h>

class MainComponent;

// The menu bar, laid out like Pro Tools' own (File Edit View Track Clip
// Event ... Options Window Help), with a Transport menu as in Logic and
// Reaper. Nearly every item is an action from the Actions list, so it runs
// the same code as its shortcut and shows the shortcut as it's currently
// bound. On macOS this becomes the native top-of-screen menu bar (via
// setMacMainMenu); on Windows/Linux it's embedded in the window itself
// (via DocumentWindow::setMenuBar) -- see Main.cpp.
class MainMenuBar : public juce::MenuBarModel
{
public:
    explicit MainMenuBar (MainComponent& owner);

    juce::StringArray getMenuBarNames() override;
    juce::PopupMenu getMenuForIndex (int topLevelMenuIndex, const juce::String& menuName) override;
    void menuItemSelected (int menuItemID, int topLevelMenuIndex) override;

private:
    MainComponent& mainComponent;

    // Menu item ids for actions: actionIdBase + the action's index here.
    // Only ever grows, so an id stays valid whichever menu was built last.
    juce::StringArray actionIds;

    void addAction (juce::PopupMenu&, const juce::String& actionId, bool enabled = true, bool ticked = false,
                    const juce::String& label = {});

    // The items that aren't actions.
    enum MenuIDs
    {
        fileClearRecent = 1,
        fileSaveTemplate,
        fileRecentBase = 500,        // .. 509
        countInBase = 600,           // .. 604: Transport > Count-in
        groupsBase = 2000,           // .. 2999: MainComponent::getGroupsMenu
        sessionTemplateBase = 3000,  // .. 3499
        trackTemplateBase = 3500,    // .. 3999
        actionIdBase = 10000
    };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MainMenuBar)
};
