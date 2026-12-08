#include "Accessibility.h"

namespace Accessibility
{
namespace
{
    bool isControl (juce::AccessibilityRole role)
    {
        using R = juce::AccessibilityRole;

        switch (role)
        {
            case R::button: case R::toggleButton: case R::radioButton: case R::comboBox:
            case R::slider: case R::editableText: case R::list: case R::listItem: case R::tree: case R::table:
                return true;
            default:
                return false;
        }
    }

    void walk (juce::Component& c, juce::String& report, int& unnamed, int& controls)
    {
        if (! c.isVisible())
            return;

        if (auto* handler = c.getAccessibilityHandler(); handler != nullptr && isControl (handler->getRole()))
        {
            ++controls;

            if (handler->getTitle().trim().isEmpty())
            {
                ++unnamed;
                report << "  unnamed " << typeid (c).name() << " \"" << c.getName() << "\" at " << c.getScreenBounds().toString() << "\n";
            }
            else if (handler->getRole() == juce::AccessibilityRole::listItem)
            {
                report << "  item: " << handler->getTitle() << " -- " << handler->getDescription() << "\n";
            }
        }

        for (auto* child : c.getChildren())
            walk (*child, report, unnamed, controls);
    }
}

juce::String audit (juce::Component& root, int& unnamed, int& controls)
{
    juce::String report;
    unnamed = controls = 0;
    walk (root, report, unnamed, controls);
    return report;
}
}
