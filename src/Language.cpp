#include "Language.h"
#include "Translations.h"
#include <unordered_map>

namespace Language
{
namespace
{
    juce::File choiceFile()
    {
        return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
                 .getChildFile ("ToneMatic").getChildFile ("language.txt");
    }

    // name -> the translation file's text (built-in ones first, then the user's).
    std::vector<std::pair<juce::String, juce::String>> all()
    {
        std::vector<std::pair<juce::String, juce::String>> list;

        auto add = [&list] (const juce::String& text)
        {
            const juce::LocalisedStrings strings (text, false);
            const auto name = strings.getLanguageName().trim();

            if (name.isNotEmpty() && std::none_of (list.begin(), list.end(), [&name] (auto& l) { return l.first == name; }))
                list.emplace_back (name, text);
        };

        for (auto& text : Translations::builtIn())
            add (text);

        for (auto& f : getFolder().findChildFiles (juce::File::findFiles, false, "*.txt"))
            add (f.loadFileAsString());

        return list;
    }

    juce::String& currentName()
    {
        static juce::String name ("English");
        return name;
    }

    std::unordered_map<juce::String, juce::String>& shown()
    {
        static std::unordered_map<juce::String, juce::String> cache;
        return cache;
    }
}

juce::File getFolder()
{
    return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("ToneMatic").getChildFile ("Languages");
}

juce::StringArray available()
{
    juce::StringArray names ("English");

    for (auto& [name, text] : all())
        names.add (name);

    return names;
}

juce::String current()   { return currentName(); }

void apply (const juce::String& name)
{
    shown().clear();

    for (auto& [n, text] : all())
    {
        if (n == name)
        {
            juce::LocalisedStrings::setCurrentMappings (new juce::LocalisedStrings (text, false));
            currentName() = n;
            return;
        }
    }

    juce::LocalisedStrings::setCurrentMappings (nullptr);
    currentName() = "English";
}

void loadSaved()
{
    apply (choiceFile().loadFileAsString().trim());
}

void save (const juce::String& name)
{
    choiceFile().getParentDirectory().createDirectory();
    choiceFile().replaceWithText (name);
}

juce::String translate (const juce::String& text)
{
    if (text.isEmpty() || juce::LocalisedStrings::getCurrentMappings() == nullptr)
        return text;

    if (auto t = juce::translate (text); t != text)
        return t;

    if (text.endsWith ("..."))
        if (auto base = text.dropLastCharacters (3), t = juce::translate (base); t != base)
            return t + "...";

    if (const int bracket = text.indexOf (" ("); bracket > 0)
        if (auto head = text.substring (0, bracket), t = Language::translate (head); t != head)
            return t + text.substring (bracket);

    return text;
}

const juce::String& display (const juce::String& text)
{
    if (text.isEmpty() || juce::LocalisedStrings::getCurrentMappings() == nullptr)
        return text;

    auto& cache = shown();

    if (auto found = cache.find (text); found != cache.end())
        return found->second;

    return cache.emplace (text, Language::translate (text)).first->second;
}

void translateMenu (juce::PopupMenu& menu)
{
    if (juce::LocalisedStrings::getCurrentMappings() == nullptr)
        return;

    for (juce::PopupMenu::MenuItemIterator it (menu, true); it.next();)
        it.getItem().text = Language::translate (it.getItem().text);
}

void collectTexts (const juce::PopupMenu& menu, juce::StringArray& into)
{
    for (juce::PopupMenu::MenuItemIterator it (menu, true); it.next();)
        if (auto& text = it.getItem().text; text.isNotEmpty() && ! it.getItem().isSeparator)
            into.addIfNotAlreadyThere (text);
}
}
