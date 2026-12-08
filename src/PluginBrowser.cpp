#include "PluginBrowser.h"
#include "PluginHosting.h"
#include "pt/PTColours.h"

namespace
{
    enum class View { category, maker, collection, format };

    constexpr const char* expandedKey   = "pluginBrowserExpanded";   // "1100": Type, Vendor, Collection, Format folders open?
    constexpr const char* favouritesKey = "pluginBrowserFavourites";
    constexpr const char* recentKey     = "pluginBrowserRecent";
    constexpr const char* keepOpenKey   = "pluginBrowserKeepOpen";
    constexpr const char* lastStateKey  = "pluginBrowserLast";     // + "Fx" / "Inst": group, search, selected plugin
    constexpr const char* windowKey     = "pluginBrowserWindow";   // + "Fx" / "Inst": where the window was
    constexpr int maxRecent = 25;

    const juce::String allGroup = "All Plugins", favouritesGroup = "Favourites", recentGroup = "Recent", hiddenGroup = "Hidden";
    constexpr const char* hiddenKey  = "pluginBrowserHidden";    // plugins hidden from every list but Hidden
    constexpr const char* foldersKey = "pluginBrowserFolders";   // your own folders: <FOLDERS><F name><P key/>...</F></FOLDERS>
    const juce::String userPrefix = "folder:";                     // currentGroup for one of your folders
    const juce::String dragPrefix = "tonematicPlugins:";           // a drag's description: the plugins' keys, one per line

    // A menu-bar title: flat until hovered, like a window's menu bar.
    struct MenuTitle : public juce::Button
    {
        explicit MenuTitle (const juce::String& name) : juce::Button (name)   {}

        void paintButton (juce::Graphics& g, bool over, bool down) override
        {
            if (over || down)
            {
                g.setColour (juce::Colours::white.withAlpha (down ? 0.16f : 0.09f));
                g.fillRoundedRectangle (getLocalBounds().toFloat().reduced (0.0f, 2.0f), 3.0f);
            }

            g.setColour (PT::textPrimary);
            g.setFont (juce::FontOptions (13.0f));
            g.drawText (getName(), getLocalBounds(), juce::Justification::centred, false);
        }
    };

    //==============================================================================
    class BrowserComponent : public juce::Component,
                             public juce::DragAndDropContainer,   // (plugins dragged onto tracks and mixer strips)
                             private juce::TextEditor::Listener,
                             private juce::KeyListener,
                             private juce::ChangeListener
    {
    public:
        friend juce::String PluginBrowser::runTest (te::Edit&);   // (--batch plugin-browser)
        BrowserComponent (te::Edit& e, bool withInstruments, std::function<void (te::Plugin::Ptr)> chosen,
                          std::function<void()> closeWindow)
            : edit (&e), onChosen (std::move (chosen)), onClose (std::move (closeWindow)),
              stateKey (juce::String (lastStateKey) + (withInstruments ? "Inst" : "Fx")), instruments (withInstruments), engine (e.engine)
        {
            catalogue = PluginHosting::getCatalogue (e.engine, withInstruments);

            auto& settings = getSettings();
            favourites = juce::StringArray::fromLines (settings.getValue (favouritesKey));
            favourites.removeEmptyStrings();
            recent = juce::StringArray::fromLines (settings.getValue (recentKey));
            recent.removeEmptyStrings();
            hidden = juce::StringArray::fromLines (settings.getValue (hiddenKey));
            hidden.removeEmptyStrings();
            loadFolders();
            auto open = settings.getValue (expandedKey, "1100");
            for (int v = 0; v < 4; ++v)
                expanded[v] = v < open.length() && open[v] != '0';

            addAndMakeVisible (searchBox);
            searchBox.setTextToShowWhenEmpty ("Search plugins (name, maker, type)...", PT::textDimmed);
            searchBox.addListener (this);
            searchBox.addKeyListener (this);
            searchBox.setSelectAllWhenFocused (true);

            groupList.setModel (&groupModel);
            pluginList.setModel (&pluginModel);
            pluginList.setMultipleSelectionEnabled (true);   // Ctrl/Shift-click several, insert them all (as in Reaper)
            pluginList.addMouseListener (this, true);         // (and drag down the names to pick a run, as in Explorer)

            for (auto* list : { &groupList, &pluginList })
            {
                addAndMakeVisible (list);
                list->setRowHeight (22);
                list->setColour (juce::ListBox::backgroundColourId, PT::recessedBg);
                list->setColour (juce::ListBox::outlineColourId, PT::headerBg);
                list->setOutlineThickness (1);
            }

            addAndMakeVisible (descriptionLabel);
            descriptionLabel.setColour (juce::Label::textColourId, PT::textSecondary);
            descriptionLabel.setJustificationType (juce::Justification::topLeft);
            descriptionLabel.setMinimumHorizontalScale (1.0f);

            addAndMakeVisible (favouriteButton);
            favouriteButton.onClick = [this] { toggleFavourite(); };
            favouriteButton.setTooltip ("Add the selected plugin to Favourites, or take it out (F)");

            addAndMakeVisible (keepOpenButton);
            keepOpenButton.setToggleState (getSettings().getBoolValue (keepOpenKey, false), juce::dontSendNotification);
            keepOpenButton.onClick = [this] { getSettings().setValue (keepOpenKey, keepOpenButton.getToggleState()); };
            keepOpenButton.setTooltip ("Leave the browser open after inserting, to add several plugins in a row");

            addAndMakeVisible (insertButton);
            insertButton.setColour (juce::TextButton::buttonColourId, PT::toolSelected);
            insertButton.onClick = [this] { insertSelected(); };

            addAndMakeVisible (fxMenu);
            addAndMakeVisible (optionsMenu);
            addAndMakeVisible (clearFilterButton);
            fxMenu.onClick = [this] { showFxMenu(); };
            optionsMenu.onClick = [this] { showOptions(); };
            clearFilterButton.onClick = [this] { searchBox.clear(); rebuildPlugins(); searchBox.grabKeyboardFocus(); };
            loadOptions();
            engine.getPluginManager().knownPluginList.addChangeListener (this);

            restoreLastState();
            setSize (760, 520);
        }

        ~BrowserComponent() override
        {
            saveLastState();
            engine.getPluginManager().knownPluginList.removeChangeListener (this);
            pluginList.removeMouseListener (this);
            searchBox.removeKeyListener (this);
            groupList.setModel (nullptr);
            pluginList.setModel (nullptr);
        }

        void retarget (te::Edit& e, std::function<void (te::Plugin::Ptr)> chosen)
        {
            edit = &e;
            onChosen = std::move (chosen);
        }

        void focusSearch()   { searchBox.grabKeyboardFocus(); }

        void paint (juce::Graphics& g) override
        {
            g.fillAll (PT::panelBg);
            g.setColour (PT::headerBg);
            g.fillRect (getLocalBounds().removeFromTop (24));
        }

        void resized() override
        {
            auto menuBar = getLocalBounds().removeFromTop (24).reduced (4, 0);
            fxMenu.setBounds (menuBar.removeFromLeft (34));
            optionsMenu.setBounds (menuBar.removeFromLeft (64));

            auto r = getLocalBounds().withTrimmedTop (24).reduced (8);
            auto searchRow = r.removeFromTop (28);
            clearFilterButton.setBounds (searchRow.removeFromRight (86));
            searchRow.removeFromRight (6);
            searchBox.setBounds (searchRow);
            r.removeFromTop (8);

            auto bottom = r.removeFromBottom (28);
            insertButton.setBounds (bottom.removeFromRight (90));
            bottom.removeFromRight (8);
            keepOpenButton.setBounds (bottom.removeFromRight (100));
            favouriteButton.setBounds (bottom.removeFromLeft (120));
            r.removeFromBottom (6);
            descriptionLabel.setBounds (r.removeFromBottom (36));
            r.removeFromBottom (6);

            // Folders beside the plugins, or over them (Options > Vertical Pane Configuration).
            if (verticalPanes)
            {
                groupList.setBounds (r.removeFromTop (juce::jmax (120, r.getHeight() * 2 / 5)));
                r.removeFromTop (8);
            }
            else
            {
                groupList.setBounds (r.removeFromLeft (210));
                r.removeFromLeft (8);
            }

            pluginList.setBounds (r);
        }

        bool keyPressed (const juce::KeyPress& key) override
        {
            if (key == juce::KeyPress::escapeKey)
            {
                onClose();
                return true;
            }

            if (key == juce::KeyPress::returnKey)
            {
                insertSelected();
                return true;
            }

            if (key == juce::KeyPress ('f') && ! searchBox.hasKeyboardFocus (false))
            {
                toggleFavourite();
                return true;
            }

            if (key == juce::KeyPress (juce::KeyPress::F2Key))   { renameSelected(); return true; }
            if (key == juce::KeyPress (juce::KeyPress::F5Key))   { PluginHosting::showPluginScanner (engine); return true; }
            return false;
        }

    private:
        te::Edit* edit;
        std::function<void (te::Plugin::Ptr)> onChosen;
        std::function<void()> onClose;

        juce::Array<PluginHosting::CatalogueEntry> catalogue;
        juce::StringArray favourites, recent, hidden;

        // Your own folders (Reaper's, Studio One's): a name and the plugins in it, in order made.
        std::vector<std::pair<juce::String, juce::StringArray>> folders;

        void loadFolders()
        {
            folders.clear();

            if (auto v = juce::ValueTree::fromXml (getSettings().getValue (foldersKey)); v.isValid())
                for (auto f : v)
                {
                    juce::StringArray keys;

                    for (auto p : f)
                        keys.add (p["key"].toString());

                    folders.push_back ({ f["name"].toString(), keys });
                }
        }

        void saveFolders()
        {
            juce::ValueTree v ("FOLDERS");

            for (auto& [name, keys] : folders)
            {
                juce::ValueTree f ("F", { { "name", name } });

                for (auto& k : keys)
                    f.appendChild (juce::ValueTree ("P", { { "key", k } }), nullptr);

                v.appendChild (f, nullptr);
            }

            getSettings().setValue (foldersKey, v.toXmlString (juce::XmlElement::TextFormat().singleLine()));
        }

        juce::StringArray* folderKeys (const juce::String& name)
        {
            for (auto& [n, keys] : folders)
                if (n == name)
                    return &keys;

            return nullptr;
        }

        bool inUserFolder() const   { return currentGroup.startsWith (userPrefix); }
        juce::String currentFolderName() const   { return currentGroup.fromFirstOccurrenceOf (userPrefix, false, false); }

        void addSelectedToFolder (const juce::String& name)
        {
            auto* keys = folderKeys (name);

            if (keys == nullptr)
            {
                folders.push_back ({ name, {} });
                keys = &folders.back().second;
            }

            for (auto& k : selectedKeys())
                keys->addIfNotAlreadyThere (k);

            saveFolders();
            rebuildGroups();
        }

        void removeSelectedFromFolder()
        {
            if (auto* keys = folderKeys (currentFolderName()))
            {
                for (auto& k : selectedKeys())
                    keys->removeString (k);

                saveFolders();
                rebuildGroups();
            }
        }

        void askFolderName (const juce::String& title, const juce::String& initial, std::function<void (juce::String)> done)
        {
            auto* w = new juce::AlertWindow (title, "Folder name:", juce::MessageBoxIconType::NoIcon);
            w->addTextEditor ("name", initial);
            w->addButton ("OK", 1, juce::KeyPress (juce::KeyPress::returnKey));
            w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
            juce::Component::SafePointer<BrowserComponent> sp (this);

            w->enterModalState (true, juce::ModalCallbackFunction::create ([w, sp, done] (int ok)
            {
                auto name = w->getTextEditorContents ("name").trim();

                if (ok == 1 && sp != nullptr && name.isNotEmpty())
                    done (name);
            }), true);
        }

        void setHidden (bool hide)
        {
            for (auto& k : selectedKeys())
            {
                if (hide) hidden.addIfNotAlreadyThere (k);
                else      hidden.removeString (k);
            }

            getSettings().setValue (hiddenKey, hidden.joinIntoString ("\n"));
            rebuildGroups();
        }
        // The left list, Reaper style: All / Favourites / Recent, then a
        // folder each for Type, Vendor and Collection, opened and closed by clicking.
        struct GroupRow
        {
            enum Kind { special, folder, group, user } kind;
            View view;
            juce::String name;
            int count;
        };

        juce::Array<GroupRow> rows;
        bool expanded[4] = { true, true, false, false };
        View currentView = View::category;
        juce::String currentGroup = allGroup;   // allGroup / favouritesGroup / recentGroup, or a group of currentView
        bool selectingProgrammatically = false;
        juce::Array<int> shown;        // indexes into catalogue, the right list

        juce::TextEditor searchBox;
        juce::ListBox groupList { "Groups" }, pluginList { "Plugins" };
        juce::Label descriptionLabel;
        juce::TextButton favouriteButton { "Favourite" };
        juce::ToggleButton keepOpenButton { "Keep open" };
        juce::TextButton insertButton { "Insert" };
        MenuTitle fxMenu { "FX" }, optionsMenu { "Options" };
        juce::TextButton clearFilterButton { "Clear filter" };

        // Options (Reaper's FX browser): what the left pane lists, how plugins are shown, duplicates
        // across formats, the layout, and what the search box and folders do.
        bool showFavouritesFolder = true, showRecentFolder = true, showFolder[4] = { true, true, true, true };
        bool showFormatPrefix = false, showDetails = true, verticalPanes = false;
        bool searchAll = true, clearSearchOnFolderChange = false, clearSearchOnClose = false, clearFolderOnClose = false;
        int duplicates = 0;   // 0 all, 1 prefer VST3, 2 prefer CLAP, 3 prefer LV2
        std::map<juce::String, juce::String> aliases;   // key -> the name you gave it (FX > Rename)

        static constexpr const char* optionsKey = "pluginBrowserOptions";
        static constexpr const char* aliasesKey = "pluginBrowserAliases";

        void loadOptions()
        {
            auto v = juce::ValueTree::fromXml (getSettings().getValue (optionsKey));

            if (v.isValid())
            {
                showFavouritesFolder = v.getProperty ("favourites", true);
                showRecentFolder = v.getProperty ("recent", true);

                for (int i = 0; i < 4; ++i)
                    showFolder[i] = v.getProperty ("folder" + juce::String (i), true);

                showFormatPrefix = v.getProperty ("formatPrefix", false);
                showDetails = v.getProperty ("details", true);
                verticalPanes = v.getProperty ("vertical", false);
                searchAll = v.getProperty ("searchAll", true);
                clearSearchOnFolderChange = v.getProperty ("clearOnFolder", false);
                clearSearchOnClose = v.getProperty ("clearOnClose", false);
                clearFolderOnClose = v.getProperty ("folderOnClose", false);
                duplicates = v.getProperty ("duplicates", 0);
            }

            if (auto a = juce::ValueTree::fromXml (getSettings().getValue (aliasesKey)); a.isValid())
                for (auto child : a)
                    aliases[child["key"].toString()] = child["name"].toString();
        }

        void saveOptions()
        {
            juce::ValueTree v ("OPTIONS");
            v.setProperty ("favourites", showFavouritesFolder, nullptr);
            v.setProperty ("recent", showRecentFolder, nullptr);

            for (int i = 0; i < 4; ++i)
                v.setProperty ("folder" + juce::String (i), showFolder[i], nullptr);

            v.setProperty ("formatPrefix", showFormatPrefix, nullptr);
            v.setProperty ("details", showDetails, nullptr);
            v.setProperty ("vertical", verticalPanes, nullptr);
            v.setProperty ("searchAll", searchAll, nullptr);
            v.setProperty ("clearOnFolder", clearSearchOnFolderChange, nullptr);
            v.setProperty ("clearOnClose", clearSearchOnClose, nullptr);
            v.setProperty ("folderOnClose", clearFolderOnClose, nullptr);
            v.setProperty ("duplicates", duplicates, nullptr);
            getSettings().setValue (optionsKey, v.toXmlString (juce::XmlElement::TextFormat().singleLine()));

            juce::ValueTree a ("ALIASES");

            for (auto& [key, name] : aliases)
                a.appendChild (juce::ValueTree ("A", { { "key", key }, { "name", name } }), nullptr);

            getSettings().setValue (aliasesKey, a.toXmlString (juce::XmlElement::TextFormat().singleLine()));
        }

        juce::String shownName (const PluginHosting::CatalogueEntry& e) const
        {
            auto it = aliases.find (e.key);
            return it != aliases.end() ? it->second : e.name;
        }

        void renameSelected()
        {
            auto* e = selectedEntry();

            if (e == nullptr)
                return;

            const auto key = e->key, original = e->name;
            auto* w = new juce::AlertWindow ("Rename FX", "How \"" + original + "\" shows in the browser (empty: its own name):", juce::MessageBoxIconType::NoIcon);
            w->addTextEditor ("name", shownName (*e));
            w->addButton ("Rename", 1, juce::KeyPress (juce::KeyPress::returnKey));
            w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
            juce::Component::SafePointer<BrowserComponent> sp (this);

            w->enterModalState (true, juce::ModalCallbackFunction::create ([w, sp, key, original] (int ok)
            {
                if (ok != 1 || sp == nullptr)
                    return;

                auto name = w->getTextEditorContents ("name").trim();

                if (name.isEmpty() || name == original)
                    sp->aliases.erase (key);
                else
                    sp->aliases[key] = name;

                sp->saveOptions();
                sp->rebuildPlugins();
            }), true);
        }

        void showFxMenu (bool atMouse = false)
        {
            enum { renameId = 1, scanId, reloadId, closeId, hideId, unhideId, newFolderId, removeFromFolderId, renameFolderId, deleteFolderId,
                   folderBase = 1000 };
            juce::PopupMenu m;
            const bool any = selectedEntry() != nullptr;
            m.addItem (juce::PopupMenu::Item ("Rename FX...").setID (renameId).setEnabled (any)
                         .setTicked (false));

            // Your folders.
            juce::PopupMenu add;

            for (int i = 0; i < (int) folders.size(); ++i)
                add.addItem (folderBase + i, folders[(size_t) i].first);

            if (! folders.empty())
                add.addSeparator();

            add.addItem (newFolderId, "New Folder...");
            m.addSubMenu ("Add to Folder", add, any);

            if (inUserFolder())
            {
                m.addItem (removeFromFolderId, "Remove from \"" + currentFolderName() + "\"", any);
                m.addItem (renameFolderId, "Rename Folder \"" + currentFolderName() + "\"...");
                m.addItem (deleteFolderId, "Delete Folder \"" + currentFolderName() + "\"");
            }

            // Hiding: gone from every list here but Hidden.
            if (currentGroup == hiddenGroup)
                m.addItem (unhideId, "Unhide", any);
            else
                m.addItem (hideId, "Hide (from every list but Hidden)", any);

            m.addSeparator();
            m.addItem (juce::PopupMenu::Item ("Scan for New Plugins (Plugin Manager)...").setID (scanId));
            m.addItem (reloadId, "Refresh the List");
            m.addSeparator();
            m.addItem (closeId, "Close");

            juce::Component::SafePointer<BrowserComponent> sp (this);
            m.showMenuAsync (atMouse ? juce::PopupMenu::Options() : juce::PopupMenu::Options().withTargetComponent (&fxMenu), [sp] (int r)
            {
                if (sp == nullptr)
                    return;

                if (r >= folderBase && r < folderBase + (int) sp->folders.size())
                    sp->addSelectedToFolder (sp->folders[(size_t) (r - folderBase)].first);
                else if (r == newFolderId)
                    sp->askFolderName ("New Folder", "My Plugins", [sp] (juce::String name) { if (sp != nullptr) sp->addSelectedToFolder (name); });
                else if (r == removeFromFolderId)
                    sp->removeSelectedFromFolder();
                else if (r == renameFolderId)
                    sp->askFolderName ("Rename Folder", sp->currentFolderName(), [sp] (juce::String name)
                    {
                        if (sp == nullptr) return;
                        for (auto& f : sp->folders) if (f.first == sp->currentFolderName()) f.first = name;
                        sp->currentGroup = userPrefix + name;
                        sp->saveFolders();
                        sp->rebuildGroups();
                    });
                else if (r == deleteFolderId)
                {
                    auto name = sp->currentFolderName();
                    sp->folders.erase (std::remove_if (sp->folders.begin(), sp->folders.end(), [&name] (auto& f) { return f.first == name; }), sp->folders.end());
                    sp->currentGroup = allGroup;
                    sp->saveFolders();
                    sp->rebuildGroups();
                }
                else if (r == hideId)    sp->setHidden (true);
                else if (r == unhideId)  sp->setHidden (false);
                else if (r == renameId)       sp->renameSelected();
                else if (r == scanId)    PluginHosting::showPluginScanner (sp->engine);
                else if (r == reloadId)  sp->reloadCatalogue();
                else if (r == closeId)   sp->onClose();
            });
        }
        const bool instruments;
        te::Engine& engine;
        int dragAnchorRow = -1, dragEndRow = -1;

        // Drag down (or up) the plugin names to pick a run of them, as in Explorer and Reaper.
        void mouseDown (const juce::MouseEvent& e) override
        {
            dragAnchorRow = dragEndRow = -1;

            if (e.eventComponent != &pluginList && pluginList.isParentOf (e.eventComponent) && ! e.mods.isShiftDown() && ! e.mods.isCommandDown()
                 && ! e.mods.isPopupMenu())
                dragAnchorRow = pluginList.getRowContainingPosition (e.getEventRelativeTo (&pluginList).getPosition().x,
                                                                     e.getEventRelativeTo (&pluginList).getPosition().y);
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (dragAnchorRow < 0)
                return;

            auto pos = e.getEventRelativeTo (&pluginList).getPosition();

            // Out of the list sideways: drag the picked plugins onto a track or mixer strip.
            if ((pos.x < 0 || pos.x > pluginList.getWidth()) && ! isDragAndDropActive())
            {
                auto keys = selectedKeys();

                if (! keys.isEmpty())
                {
                    juce::Image image (juce::Image::ARGB, 220, 24, true);
                    {
                        juce::Graphics g (image);
                        g.setColour (PT::toolSelected.withAlpha (0.85f));
                        g.fillRoundedRectangle (image.getBounds().toFloat(), 4.0f);
                        g.setColour (juce::Colours::white);
                        g.setFont (juce::FontOptions (13.0f, juce::Font::bold));
                        g.drawText (keys.size() > 1 ? juce::String (keys.size()) + " plugins" : shownName (*selectedEntry()),
                                    image.getBounds().reduced (8, 0), juce::Justification::centredLeft, true);
                    }

                    dragAnchorRow = dragEndRow = -1;
                    startDragging (dragPrefix + keys.joinIntoString ("\n"), &pluginList, juce::ScaledImage (image), true);
                }

                return;
            }

            pluginList.getViewport()->autoScroll (pos.x, pos.y, 24, 8);
            const auto onList = pos.withY (juce::jlimit (1, pluginList.getHeight() - 2, pos.y));
            int row = pluginList.getRowContainingPosition (onList.x, onList.y);

            if (row < 0)
                row = pos.y < 0 ? 0 : shown.size() - 1;

            if (row >= 0)
            {
                pluginList.selectRangeOfRows (dragAnchorRow, row, true);
                dragEndRow = row;
            }
        }

        void mouseUp (const juce::MouseEvent&) override
        {
            // (The list re-picks the pressed row alone as the button comes up; the run stands.)
            if (dragAnchorRow >= 0 && dragEndRow >= 0 && dragEndRow != dragAnchorRow)
                pluginList.selectRangeOfRows (dragAnchorRow, dragEndRow, true);

            dragAnchorRow = dragEndRow = -1;
        }

        // A scan found (or dropped) plugins: the lists show them at once.
        void changeListenerCallback (juce::ChangeBroadcaster*) override
        {
            juce::Component::SafePointer<BrowserComponent> sp (this);
            juce::MessageManager::callAsync ([sp]
            {
                if (sp != nullptr)
                    sp->reloadCatalogue();
            });
        }

        void reloadCatalogue()
        {
            catalogue = PluginHosting::getCatalogue (engine, instruments);
            rebuildGroups();
        }

        void showOptions()
        {
            enum { autoFloatId = 1, settingsId, favouritesId, recentId, folderBase = 10, prefixId = 20, detailsId, dupBase = 30, verticalId = 40,
                   searchAllId, clearOnFolderId, clearOnCloseId, folderOnCloseId, clearRecentId, clearFavouritesId };
            juce::PopupMenu m, left, list, dups;
            m.addItem (autoFloatId, "Auto-float New FX Windows", true, PluginHosting::getAutoFloatNewWindows (engine));
            m.addItem (settingsId, "FX Plug-ins Settings (scan, rescan)...");
            m.addSeparator();

            left.addItem (favouritesId, "Favourites", true, showFavouritesFolder);
            left.addItem (recentId, "Recent", true, showRecentFolder);

            for (int v = 0; v < 4; ++v)
                left.addItem (folderBase + v, folderName ((View) v), true, showFolder[v]);

            list.addItem (prefixId, "Format Before the Name  (VST3: ...)", true, showFormatPrefix);
            list.addItem (detailsId, "Type and Maker", true, showDetails);

            const char* dupNames[] = { "Show All", "Prefer VST3", "Prefer CLAP", "Prefer LV2" };

            for (int i = 0; i < 4; ++i)
                dups.addItem (dupBase + i, dupNames[i], true, duplicates == i);

            m.addSubMenu ("Show in Left Pane List", left);
            m.addSubMenu ("Show in FX List", list);
            m.addSubMenu ("Duplicate Plug-ins of Different Types", dups);
            m.addItem (verticalId, "Vertical Pane Configuration", true, verticalPanes);
            m.addSeparator();
            m.addItem (searchAllId, "Always Search All FX When Using Search Field", true, searchAll);
            m.addItem (clearOnFolderId, "Auto-clear Search Field on Folder Change", true, clearSearchOnFolderChange);
            m.addItem (clearOnCloseId, "Auto-clear Search Field on Close", true, clearSearchOnClose);
            m.addItem (folderOnCloseId, "Auto-clear Folder View on Close", true, clearFolderOnClose);
            m.addSeparator();
            m.addItem (clearRecentId, "Clear Recent", ! recent.isEmpty());
            m.addItem (clearFavouritesId, "Clear Favourites...", ! favourites.isEmpty());

            juce::Component::SafePointer<BrowserComponent> sp (this);
            m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&optionsMenu), [sp] (int r)
            {
                if (sp == nullptr || r == 0)
                    return;

                auto& b = *sp;

                if (r == autoFloatId)                         PluginHosting::setAutoFloatNewWindows (b.engine, ! PluginHosting::getAutoFloatNewWindows (b.engine));
                else if (r == settingsId)                     PluginHosting::showPluginScanner (b.engine);
                else if (r == favouritesId)                   b.showFavouritesFolder = ! b.showFavouritesFolder;
                else if (r == recentId)                       b.showRecentFolder = ! b.showRecentFolder;
                else if (r >= folderBase && r < folderBase + 4) b.showFolder[r - folderBase] = ! b.showFolder[r - folderBase];
                else if (r == prefixId)                       b.showFormatPrefix = ! b.showFormatPrefix;
                else if (r == detailsId)                      b.showDetails = ! b.showDetails;
                else if (r >= dupBase && r < dupBase + 4)     b.duplicates = r - dupBase;
                else if (r == verticalId)                     b.verticalPanes = ! b.verticalPanes;
                else if (r == searchAllId)                    b.searchAll = ! b.searchAll;
                else if (r == clearOnFolderId)                b.clearSearchOnFolderChange = ! b.clearSearchOnFolderChange;
                else if (r == clearOnCloseId)                 b.clearSearchOnClose = ! b.clearSearchOnClose;
                else if (r == folderOnCloseId)                b.clearFolderOnClose = ! b.clearFolderOnClose;
                else if (r == clearRecentId)
                {
                    b.recent.clear();
                    b.getSettings().setValue (recentKey, juce::String());
                }
                else if (r == clearFavouritesId)
                {
                    juce::AlertWindow::showOkCancelBox (juce::MessageBoxIconType::QuestionIcon, "Clear Favourites", "Take every plugin out of Favourites?",
                                                        "Clear", "Cancel", nullptr, juce::ModalCallbackFunction::create ([sp] (int ok)
                    {
                        if (ok == 1 && sp != nullptr)
                        {
                            sp->favourites.clear();
                            sp->getSettings().setValue (favouritesKey, juce::String());
                            sp->rebuildGroups();
                        }
                    }));
                }

                b.saveOptions();
                b.rebuildGroups();
                b.resized();
            });
        }

        juce::PropertiesFile& getSettings()   { return edit->engine.getPropertyStorage().getPropertiesFile(); }

        // The browser opens as it was last left: the same group, search and highlighted plugin.
        const juce::String stateKey;

        void saveLastState()
        {
            juce::ValueTree v ("LAST");
            v.setProperty ("view", (int) currentView, nullptr);
            v.setProperty ("group", clearFolderOnClose ? allGroup : currentGroup, nullptr);
            v.setProperty ("search", clearSearchOnClose ? juce::String() : searchBox.getText(), nullptr);
            v.setProperty ("selected", selectedKeys().joinIntoString ("\n"), nullptr);
            v.setProperty ("scroll", pluginList.getVerticalPosition(), nullptr);
            getSettings().setValue (stateKey, v.toXmlString (juce::XmlElement::TextFormat().singleLine()));
        }

        void restoreLastState()
        {
            auto v = juce::ValueTree::fromXml (getSettings().getValue (stateKey));

            if (v.isValid())
            {
                currentView = (View) juce::jlimit (0, 3, (int) v["view"]);
                currentGroup = v.getProperty ("group", allGroup).toString();
                searchBox.setText (v["search"].toString(), false);
                searchStartedInGroup = searchBox.getText().isNotEmpty();

                // A group in a closed folder: open the folder, so the group shows.
                if (currentGroup != allGroup && currentGroup != favouritesGroup && currentGroup != recentGroup)
                    expanded[(int) currentView] = true;
            }

            rebuildGroups();

            if (! v.isValid())
                return;

            auto keys = juce::StringArray::fromLines (v["selected"].toString());
            keys.removeEmptyStrings();
            juce::SparseSet<int> rowsToSelect;

            for (int i = 0; i < shown.size(); ++i)
                if (keys.contains (catalogue.getReference (shown[i]).key))
                    rowsToSelect.addRange ({ i, i + 1 });

            if (! rowsToSelect.isEmpty())
            {
                pluginList.setSelectedRows (rowsToSelect);
                pluginList.scrollToEnsureRowIsOnscreen (rowsToSelect[0]);
            }

            const double scroll = v["scroll"];
            juce::MessageManager::callAsync ([sp = juce::Component::SafePointer<BrowserComponent> (this), scroll]
            {
                if (sp != nullptr)
                    sp->pluginList.setVerticalPosition (scroll);
            });
            updateDetails();
        }

        static juce::String groupOf (const PluginHosting::CatalogueEntry& e, View v)
        {
            return v == View::category ? e.category : v == View::maker ? e.maker : v == View::collection ? e.collection
                                                                                 : e.format.isNotEmpty() ? e.format : juce::String ("Built-in");
        }

        static const char* folderName (View v)
        {
            return v == View::category ? "Type" : v == View::maker ? "Vendor" : v == View::collection ? "Collection" : "Format";
        }

        juce::String selectedGroup() const   { return currentGroup; }

        bool isSpecialGroup() const
        {
            return currentGroup == allGroup || currentGroup == favouritesGroup || currentGroup == recentGroup || currentGroup == hiddenGroup || inUserFolder();
        }

        int rowOfCurrentGroup() const
        {
            for (int i = 0; i < rows.size(); ++i)
                if (rows[i].kind != GroupRow::folder && rows[i].name == currentGroup
                     && (rows[i].kind == GroupRow::special || rows[i].kind == GroupRow::user || rows[i].view == currentView))
                    return i;

            return -1;
        }

        void rebuildGroups()
        {
            rows.clearQuick();

            rows.add ({ GroupRow::special, View::category, allGroup, catalogue.size() });

            if (showFavouritesFolder) rows.add ({ GroupRow::special, View::category, favouritesGroup, 0 });
            if (showRecentFolder)     rows.add ({ GroupRow::special, View::category, recentGroup, 0 });

            for (auto& [name, keys] : folders)
                rows.add ({ GroupRow::user, View::category, userPrefix + name, 0 });

            for (auto v : { View::category, View::maker, View::collection, View::format })
            {
                if (! showFolder[(int) v])
                    continue;

                std::map<juce::String, int> counts;

                for (auto& e : catalogue)
                    if (! hidden.contains (e.key))
                        ++counts[groupOf (e, v)];

                juce::StringArray names;

                for (auto& [name, n] : counts)
                    names.add (name);

                names.sortNatural();
                rows.add ({ GroupRow::folder, v, folderName (v), names.size() });

                if (expanded[(int) v])
                    for (auto& n : names)
                        rows.add ({ GroupRow::group, v, n, counts[n] });
            }

            if (! hidden.isEmpty())
                rows.add ({ GroupRow::special, View::category, hiddenGroup, 0 });

            updateSpecialCounts();

            // A group inside a folder that was just closed: back to All Plugins.
            if (rowOfCurrentGroup() < 0)
                currentGroup = allGroup;

            selectingProgrammatically = true;
            groupList.updateContent();
            groupList.selectRow (rowOfCurrentGroup());
            groupList.repaint();
            selectingProgrammatically = false;
            rebuildPlugins();
        }

        void groupRowSelected (int row)
        {
            if (selectingProgrammatically || ! juce::isPositiveAndBelow (row, rows.size()))
                return;

            auto r = rows[row];

            if (r.kind == GroupRow::folder)
            {
                expanded[(int) r.view] = ! expanded[(int) r.view];
                getSettings().setValue (expandedKey, juce::String (expanded[0] ? "1" : "0") + (expanded[1] ? "1" : "0") + (expanded[2] ? "1" : "0") + (expanded[3] ? "1" : "0"));

                // Not from inside the list's own selection callback.
                juce::MessageManager::callAsync ([sp = juce::Component::SafePointer<BrowserComponent> (this)]
                {
                    if (sp != nullptr)
                        sp->rebuildGroups();
                });
                return;
            }

            currentGroup = r.name;
            currentView = r.view;

            if (clearSearchOnFolderChange && searchBox.getText().isNotEmpty())
            {
                searchBox.clear();
                searchStartedInGroup = false;
            }

            rebuildPlugins();
        }

        void updateSpecialCounts()
        {
            auto present = [this] (const juce::StringArray& keys)
            {
                int n = 0;

                for (auto& e : catalogue)
                    n += keys.contains (e.key) ? 1 : 0;

                return n;
            };

            for (auto& r : rows)
            {
                if (r.kind == GroupRow::special)
                    r.count = r.name == favouritesGroup ? present (favourites) : r.name == recentGroup ? present (recent)
                            : r.name == hiddenGroup ? present (hidden) : catalogue.size() - present (hidden);
                else if (r.kind == GroupRow::user)
                    if (auto* keys = folderKeys (r.name.fromFirstOccurrenceOf (userPrefix, false, false)))
                        r.count = present (*keys);
            }
        }

        bool matchesSearch (const PluginHosting::CatalogueEntry& e, const juce::StringArray& words) const
        {
            auto haystack = shownName (e) + " " + e.name + " " + e.maker + " " + e.category + " " + e.collection + " " + e.format;

            for (auto& w : words)
                if (! haystack.containsIgnoreCase (w))
                    return false;

            return true;
        }

        void rebuildPlugins()
        {
            auto previousKey = selectedEntry() != nullptr ? selectedEntry()->key : juce::String();
            auto group = selectedGroup();
            auto words = juce::StringArray::fromTokens (searchBox.getText(), " ", {});
            words.removeEmptyStrings();

            shown.clearQuick();

            if (group == recentGroup)
            {
                // Most recent first, not alphabetical.
                for (auto& key : recent)
                    for (int i = 0; i < catalogue.size(); ++i)
                        if (catalogue.getReference (i).key == key && matchesSearch (catalogue.getReference (i), words))
                            shown.add (i);
            }
            else
            {
                const auto* folder = inUserFolder() ? folderKeys (currentFolderName()) : nullptr;

                for (int i = 0; i < catalogue.size(); ++i)
                {
                    auto& e = catalogue.getReference (i);

                    // Hidden plugins only show under Hidden.
                    if ((group == hiddenGroup) != hidden.contains (e.key))
                        continue;

                    if (folder != nullptr ? ! folder->contains (e.key)
                        : group == favouritesGroup ? ! favourites.contains (e.key)
                        : group != allGroup && group != hiddenGroup && groupOf (e, currentView) != group)
                        continue;

                    if (matchesSearch (e, words))
                        shown.add (i);
                }

                // The same plugin in several formats: only the preferred one (Options).
                if (duplicates > 0)
                {
                    const char* preferred[] = { "", "VST3", "CLAP", "LV2" };
                    auto rank = [&] (const juce::String& format) { return format.equalsIgnoreCase (preferred[duplicates]) ? 0 : format.equalsIgnoreCase ("VST3") ? 1 : 2; };
                    std::map<juce::String, int> best;

                    for (int i : shown)
                    {
                        auto& e = catalogue.getReference (i);
                        auto id = e.name.toLowerCase() + "|" + e.maker.toLowerCase();
                        auto it = best.find (id);

                        if (it == best.end() || rank (e.format) < rank (catalogue.getReference (it->second).format))
                            best[id] = i;
                    }

                    juce::Array<int> kept;

                    for (int i : shown)
                    {
                        auto& e = catalogue.getReference (i);

                        if (best[e.name.toLowerCase() + "|" + e.maker.toLowerCase()] == i)
                            kept.add (i);
                    }

                    shown = kept;
                }

                std::sort (shown.begin(), shown.end(), [this] (int a, int b)
                {
                    return shownName (catalogue.getReference (a)).compareNatural (shownName (catalogue.getReference (b))) < 0;
                });
            }

            pluginList.updateContent();
            pluginList.repaint();

            int row = 0;

            for (int i = 0; i < shown.size(); ++i)
                if (catalogue.getReference (shown[i]).key == previousKey)
                    row = i;

            if (shown.isEmpty())
                pluginList.deselectAllRows();
            else
                pluginList.selectRow (row);

            updateDetails();
        }

        const PluginHosting::CatalogueEntry* selectedEntry() const
        {
            auto row = pluginList.getSelectedRow();
            return juce::isPositiveAndBelow (row, shown.size()) ? &catalogue.getReference (shown[row]) : nullptr;
        }

        void updateDetails()
        {
            auto* e = selectedEntry();
            const int count = pluginList.getNumSelectedRows();
            insertButton.setEnabled (e != nullptr);
            insertButton.setButtonText (count > 1 ? "Insert " + juce::String (count) + " Plugins" : juce::String ("Insert"));
            favouriteButton.setEnabled (e != nullptr);

            if (e == nullptr)
            {
                descriptionLabel.setText (shown.isEmpty() ? "No plugins match." : "", juce::dontSendNotification);
                favouriteButton.setButtonText ("Favourite");
                return;
            }

            auto isFav = favourites.contains (e->key);
            favouriteButton.setButtonText (isFav ? juce::String (juce::CharPointer_UTF8 ("\xe2\x98\x85 Favourite"))
                                                 : juce::String (juce::CharPointer_UTF8 ("\xe2\x98\x86 Favourite")));

            auto line = e->name + "   --   " + e->maker + "  |  " + e->category + "  |  " + e->collection
                        + (e->format.isNotEmpty() && e->format != "Built-in" ? "  |  " + e->format : juce::String());
            descriptionLabel.setText (e->description.isNotEmpty() ? line + "\n" + e->description : line,
                                      juce::dontSendNotification);
        }

        void toggleFavourite()
        {
            if (auto* e = selectedEntry())
            {
                if (favourites.contains (e->key))
                    favourites.removeString (e->key);
                else
                    favourites.add (e->key);

                getSettings().setValue (favouritesKey, favourites.joinIntoString ("\n"));
                updateSpecialCounts();
                groupList.repaint();

                if (selectedGroup() == favouritesGroup)
                    rebuildPlugins();
                else
                {
                    pluginList.repaint();
                    updateDetails();
                }
            }
        }

        // The highlighted plugins, top to bottom.
        juce::StringArray selectedKeys() const
        {
            juce::StringArray keys;
            auto rows = pluginList.getSelectedRows();

            for (int i = 0; i < rows.size(); ++i)
                if (juce::isPositiveAndBelow (rows[i], shown.size()))
                    keys.add (catalogue.getReference (shown[rows[i]]).key);

            return keys;
        }

        void insertSelected()
        {
            auto keys = selectedKeys();

            if (keys.isEmpty())
                return;

            for (int i = keys.size(); --i >= 0;)
            {
                recent.removeString (keys[i]);
                recent.insert (0, keys[i]);
            }

            recent.removeRange (maxRecent, recent.size());
            getSettings().setValue (recentKey, recent.joinIntoString ("\n"));
            updateSpecialCounts();
            groupList.repaint();

            auto chosen = onChosen;
            auto close = keepOpenButton.getToggleState() ? std::function<void()>() : onClose;
            auto* e = edit;

            if (keys.size() > 1)
                e->getUndoManager().beginNewTransaction ("Insert Plugins");

            // In order, one after another; only the last one's window stays open.
            te::Plugin::Ptr previous;

            for (auto& key : keys)
            {
                auto plugin = PluginHosting::createFromCatalogue (*e, key);

                if (plugin == nullptr || ! chosen)
                    continue;

                chosen (plugin);

                if (previous != nullptr && previous->windowState != nullptr)
                    previous->windowState->closeWindowExplicitly();

                previous = plugin;
            }

            // After the plugin is placed: closing destroys this component.
            if (close)
                close();
        }

        // Down/Up from the search box move through the results without
        // leaving it, so typing can carry on.
        bool keyPressed (const juce::KeyPress& key, juce::Component*) override
        {
            if (key != juce::KeyPress::downKey && key != juce::KeyPress::upKey)
                return false;

            if (shown.isEmpty())
                return true;

            auto row = pluginList.getSelectedRow() + (key == juce::KeyPress::downKey ? 1 : -1);
            row = juce::jlimit (0, shown.size() - 1, row);
            pluginList.selectRow (row);
            return true;
        }

        void textEditorTextChanged (juce::TextEditor&) override
        {
            // Typing searches everything; pick a group afterwards to narrow it.
            if (searchAll && searchBox.getText().isNotEmpty() && currentGroup != allGroup && ! searchStartedInGroup)
            {
                currentGroup = allGroup;
                selectingProgrammatically = true;
                groupList.selectRow (0);
                selectingProgrammatically = false;
            }

            searchStartedInGroup = searchBox.getText().isNotEmpty();
            rebuildPlugins();
        }

        void textEditorReturnKeyPressed (juce::TextEditor&) override   { insertSelected(); }
        void textEditorEscapeKeyPressed (juce::TextEditor&) override
        {
            if (searchBox.getText().isEmpty())
                return onClose();

            searchBox.clear();
            rebuildPlugins();
        }

        bool searchStartedInGroup = false;

        // The two lists' models, so each knows which list it draws.
        struct GroupModel : juce::ListBoxModel
        {
            BrowserComponent& b;
            explicit GroupModel (BrowserComponent& o) : b (o) {}

            int getNumRows() override   { return b.rows.size(); }

            void paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool selected) override
            {
                if (! juce::isPositiveAndBelow (row, b.rows.size()))
                    return;

                const auto& r = b.rows.getReference (row);
                const bool folder = r.kind == GroupRow::folder;

                if (folder)
                    g.fillAll (PT::headerBg);
                else if (selected)
                    g.fillAll (PT::toolSelected);

                auto name = r.kind == GroupRow::user ? r.name.fromFirstOccurrenceOf (userPrefix, false, false) : r.name;
                int indent = r.kind == GroupRow::user ? 16 : 8;

                if (r.kind == GroupRow::special && r.name == favouritesGroup)
                    name = juce::String (juce::CharPointer_UTF8 ("\xe2\x98\x85 ")) + name;

                if (folder)
                {
                    juce::Path arrow;
                    const float cx = 12.0f, cy = (float) h * 0.5f;

                    if (b.expanded[(int) r.view]) arrow.addTriangle (cx - 4.0f, cy - 2.5f, cx + 4.0f, cy - 2.5f, cx, cy + 3.5f);
                    else                          arrow.addTriangle (cx - 2.5f, cy - 4.0f, cx - 2.5f, cy + 4.0f, cx + 3.5f, cy);

                    g.setColour (PT::textSecondary);
                    g.fillPath (arrow);
                    indent = 22;
                }
                else if (r.kind == GroupRow::group)
                {
                    indent = 24;
                }

                g.setColour (r.kind == GroupRow::group ? PT::textSecondary.brighter (selected ? 0.5f : 0.0f) : PT::textPrimary);
                g.setFont (juce::FontOptions (13.0f, r.kind == GroupRow::group ? juce::Font::plain : juce::Font::bold));
                g.drawText (name, indent, 0, w - indent - 46, h, juce::Justification::centredLeft, true);

                g.setColour (PT::textDimmed.brighter (selected ? 0.6f : 0.0f));
                g.setFont (juce::FontOptions (11.0f));
                g.drawText (juce::String (r.count), w - 46, 0, 40, h, juce::Justification::centredRight);
            }

            void selectedRowsChanged (int row) override   { b.groupRowSelected (row); }
        };

        struct PluginModel : juce::ListBoxModel
        {
            BrowserComponent& b;
            explicit PluginModel (BrowserComponent& o) : b (o) {}

            int getNumRows() override   { return b.shown.size(); }

            void paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool selected) override
            {
                if (! juce::isPositiveAndBelow (row, b.shown.size()))
                    return;

                auto& e = b.catalogue.getReference (b.shown[row]);

                if (selected)
                    g.fillAll (PT::toolSelected);

                const int starWidth = 18;

                if (b.favourites.contains (e.key))
                {
                    g.setColour (PT::soloLit);
                    g.setFont (juce::FontOptions (12.0f));
                    g.drawText (juce::String (juce::CharPointer_UTF8 ("\xe2\x98\x85")), 2, 0, starWidth, h, juce::Justification::centred);
                }

                // What the current view doesn't already say: the maker
                // when sorted by type, the type otherwise.
                auto detail = ! b.showDetails                 ? juce::String()
                            : b.isSpecialGroup()              ? e.category + "  |  " + e.maker
                            : b.currentView == View::category ? e.maker
                            : b.currentView == View::maker    ? e.category
                                                              : e.category + "  |  " + e.maker;

                g.setColour (PT::textDimmed.brighter (selected ? 0.7f : 0.0f));
                g.setFont (juce::FontOptions (11.0f));
                auto detailWidth = detail.isEmpty() ? 0 : juce::jmin (w / 2, 260);
                g.drawText (detail, w - detailWidth - 6, 0, detailWidth, h, juce::Justification::centredRight, true);

                g.setColour (PT::textPrimary);
                g.setFont (juce::FontOptions (13.0f));
                const auto format = e.format.isNotEmpty() ? e.format : juce::String ("Built-in");
                g.drawText ((b.showFormatPrefix ? format + ": " : juce::String()) + b.shownName (e), starWidth + 2, 0, w - detailWidth - starWidth - 12, h,
                            juce::Justification::centredLeft, true);
            }

            void selectedRowsChanged (int) override   { b.updateDetails(); }
            void listBoxItemDoubleClicked (int, const juce::MouseEvent&) override   { b.insertSelected(); }

            void listBoxItemClicked (int row, const juce::MouseEvent& e) override
            {
                // Right-click: the FX menu, for the row under the mouse (and any others picked with it).
                if (e.mods.isPopupMenu())
                {
                    if (! b.pluginList.isRowSelected (row))
                        b.pluginList.selectRow (row);

                    b.showFxMenu (true);
                }
            }
            void returnKeyPressed (int) override   { b.insertSelected(); }
        };

        GroupModel groupModel { *this };
        PluginModel pluginModel { *this };
    };

    //==============================================================================
    class BrowserWindow : public juce::DocumentWindow
    {
    public:
        BrowserWindow (te::Edit& edit, const juce::String& title, bool withInstruments,
                       std::function<void (te::Plugin::Ptr)> onChosen)
            : juce::DocumentWindow ("Plugins -- " + title, PT::panelBg, juce::DocumentWindow::closeButton),
              instruments (withInstruments), settingsFile (edit.engine.getPropertyStorage().getPropertiesFile())
        {
            auto content = std::make_unique<BrowserComponent> (edit, withInstruments, std::move (onChosen),
                                                               [] { juce::MessageManager::callAsync ([] { PluginBrowser::close(); }); });
            browser = content.get();
            setUsingNativeTitleBar (true);
            setContentOwned (content.release(), true);
            setResizable (true, false);
            setResizeLimits (520, 340, 2000, 1400);
            setAlwaysOnTop (true);
            centreWithSize (getWidth(), getHeight());
            restoreWindowStateFromString (settings().getValue (windowStateKey()));
            setVisible (true);
            browser->focusSearch();
        }

        ~BrowserWindow() override
        {
            settings().setValue (windowStateKey(), getWindowStateAsString());
        }

        void closeButtonPressed() override
        {
            juce::MessageManager::callAsync ([] { PluginBrowser::close(); });
        }

        BrowserComponent* browser = nullptr;
        bool instruments;

    private:
        juce::PropertiesFile& settingsFile;
        juce::PropertiesFile& settings()   { return settingsFile; }
        juce::String windowStateKey() const   { return juce::String (windowKey) + (instruments ? "Inst" : "Fx"); }
    };

    std::unique_ptr<BrowserWindow>& currentWindow()
    {
        static std::unique_ptr<BrowserWindow> w;
        return w;
    }
}

void PluginBrowser::show (te::Edit& edit, const juce::String& title, bool withInstruments,
                          std::function<void (te::Plugin::Ptr)> onChosen)
{
    auto& w = currentWindow();

    // Reuse the open window when it lists the same kind of plugins.
    if (w != nullptr && w->instruments == withInstruments)
    {
        w->setName ("Plugins -- " + title);
        w->browser->retarget (edit, std::move (onChosen));
        w->toFront (true);
        w->browser->focusSearch();
        return;
    }

    w = std::make_unique<BrowserWindow> (edit, title, withInstruments, std::move (onChosen));
}

void PluginBrowser::close()
{
    currentWindow().reset();
}

//==============================================================================
juce::StringArray PluginBrowser::getDraggedPlugins (const juce::DragAndDropTarget::SourceDetails& details)
{
    auto text = details.description.toString();

    if (! text.startsWith (dragPrefix))
        return {};

    auto keys = juce::StringArray::fromLines (text.fromFirstOccurrenceOf (dragPrefix, false, false));
    keys.removeEmptyStrings();
    return keys;
}

int PluginBrowser::insertDragged (te::Track& track, const juce::StringArray& keys)
{
    // In order, after the track's other inserts, before its fader -- one undo step;
    // only the last one's window opens.
    track.edit.getUndoManager().beginNewTransaction (keys.size() > 1 ? "Insert Plugins" : "Insert Plugin");
    te::Plugin::Ptr previous;
    int inserted = 0;

    for (auto& key : keys)
    {
        auto plugin = PluginHosting::createFromCatalogue (track.edit, key);

        if (plugin == nullptr)
            continue;

        PluginHosting::insertPreFader (track, plugin);
        ++inserted;

        if (previous != nullptr && previous->windowState != nullptr)
            previous->windowState->closeWindowExplicitly();

        previous = plugin;
    }

    return inserted;
}

juce::String PluginBrowser::dragDescriptionFor (const juce::StringArray& keys)
{
    return dragPrefix + keys.joinIntoString ("\n");
}

juce::String PluginBrowser::runTest (te::Edit& edit)
{
    juce::String report;
    auto line = [&report] (const juce::String& t) { report << t << juce::newLine; };
    auto& settings = edit.engine.getPropertyStorage().getPropertiesFile();

    // (The test's hidden plugins and folders mustn't stay in the app's settings.)
    const auto savedHidden = settings.getValue (hiddenKey), savedFolders = settings.getValue (foldersKey);
    const auto savedLastFx = settings.getValue (juce::String (lastStateKey) + "Fx");
    settings.setValue (hiddenKey, juce::String());
    settings.setValue (foldersKey, juce::String());

    {
        BrowserComponent b (edit, false, [] (te::Plugin::Ptr) {}, [] {});
        b.setSize (900, 600);
        b.currentGroup = allGroup;
        b.searchBox.clear();
        b.rebuildGroups();
        const int all = b.shown.size();
        line ("all plugins: " + juce::String (all));

        b.pluginList.selectRow (0);
        const auto first = b.selectedEntry() != nullptr ? b.shownName (*b.selectedEntry()) : juce::String ("(none)");
        b.setHidden (true);
        line ("hid \"" + first + "\": All shows " + juce::String (b.shown.size()) + " (expected " + juce::String (all - 1) + ")");

        b.currentGroup = hiddenGroup;
        b.rebuildPlugins();
        line ("Hidden shows " + juce::String (b.shown.size()) + ": " + (b.shown.isEmpty() ? juce::String() : b.shownName (b.catalogue.getReference (b.shown[0]))));
        b.pluginList.selectRow (0);
        b.setHidden (false);
        b.currentGroup = allGroup;
        b.rebuildPlugins();
        line ("unhid: All shows " + juce::String (b.shown.size()));

        // A folder of two plugins.
        b.pluginList.deselectAllRows();
        b.pluginList.selectRangeOfRows (2, 3, true);
        b.addSelectedToFolder ("Vocal Chain");
        b.currentGroup = userPrefix + juce::String ("Vocal Chain");
        b.rebuildPlugins();
        juce::StringArray names;
        for (int i : b.shown) names.add (b.shownName (b.catalogue.getReference (i)));
        line ("folder \"Vocal Chain\": " + juce::String (b.shown.size()) + " plugins (" + names.joinIntoString (", ") + ")");
        b.pluginList.selectRow (0);
        b.removeSelectedFromFolder();
        b.currentGroup = userPrefix + juce::String ("Vocal Chain");
        b.rebuildPlugins();
        line ("removed one: " + juce::String (b.shown.size()) + " left");
    }

    settings.setValue (hiddenKey, savedHidden);
    settings.setValue (foldersKey, savedFolders);
    settings.setValue (juce::String (lastStateKey) + "Fx", savedLastFx);

    // A drag onto a track: what the drop target reads, and what it inserts.
    auto catalogue = PluginHosting::getCatalogue (edit.engine, false);
    juce::StringArray keys;

    for (auto& e : catalogue)
        if (keys.size() < 2 && e.collection.containsIgnoreCase ("Airwindows"))   // (bundled: always there)
            keys.add (e.key);

    juce::Label dummy;
    juce::DragAndDropTarget::SourceDetails details (dragDescriptionFor (keys), &dummy, {});
    auto read = getDraggedPlugins (details);
    auto tracks = te::getAudioTracks (edit);

    if (tracks.isEmpty())
        return report + "no track";

    const int before = PluginHosting::getInserts (*tracks[0]).size();
    const int added = insertDragged (*tracks[0], read);
    line ("dragged " + juce::String (keys.size()) + " plugins, read back " + juce::String (read.size()) + "; inserted " + juce::String (added)
          + " on \"" + tracks[0]->getName() + "\": inserts " + juce::String (before) + " -> " + juce::String (PluginHosting::getInserts (*tracks[0]).size()));
    edit.getUndoManager().undo();
    line ("undo: inserts " + juce::String (PluginHosting::getInserts (*tracks[0]).size()));

    juce::DragAndDropTarget::SourceDetails other (juce::var ("something else"), &dummy, {});
    line ("another drag is ignored: " + juce::String (getDraggedPlugins (other).isEmpty() ? "yes" : "no"));
    return report;
}
