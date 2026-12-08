#include "ThemeEditor.h"
#include "Themes.h"
#include "MainComponent.h"

namespace ThemeEditor
{
    namespace
    {
        //==============================================================================
        // A colour well: click to pick, in a call-out with a colour selector.
        class Swatch : public juce::Component,
                       public juce::SettableTooltipClient,
                       private juce::ChangeListener
        {
        public:
            Swatch (const Themes::ColourField& f, std::function<juce::Colour()> getter, std::function<void (juce::Colour)> setter)
                : field (f), get (std::move (getter)), set (std::move (setter))
            {
                setTooltip (juce::String (field.label) + " -- click to change");
                setMouseCursor (juce::MouseCursor::PointingHandCursor);
            }

            void paint (juce::Graphics& g) override
            {
                auto r = getLocalBounds().toFloat();
                auto well = r.removeFromLeft (34.0f).reduced (2.0f, 3.0f);

                // A checkerboard under it, so see-through colours read as such.
                g.setColour (juce::Colours::white);
                g.fillRect (well);
                g.setColour (juce::Colours::lightgrey);

                for (int y = 0; y < (int) well.getHeight(); y += 5)
                    for (int x = ((y / 5) % 2) * 5; x < (int) well.getWidth(); x += 10)
                        g.fillRect (well.getX() + (float) x, well.getY() + (float) y, 5.0f, 5.0f);

                g.setColour (get());
                g.fillRect (well);
                g.setColour (PT::textDimmed);
                g.drawRect (well, 1.0f);

                g.setColour (isMouseOver() ? PT::textPrimary : PT::textSecondary);
                g.setFont (juce::FontOptions (12.5f));
                g.drawText (field.label, r.withTrimmedLeft (6.0f), juce::Justification::centredLeft, true);
            }

            void mouseEnter (const juce::MouseEvent&) override   { repaint(); }
            void mouseExit (const juce::MouseEvent&) override    { repaint(); }

            void mouseUp (const juce::MouseEvent& e) override
            {
                if (! e.mouseWasClicked())
                    return;

                auto selector = std::make_unique<juce::ColourSelector> (juce::ColourSelector::showColourAtTop
                                                                        | juce::ColourSelector::editableColour
                                                                        | juce::ColourSelector::showSliders
                                                                        | juce::ColourSelector::showColourspace
                                                                        | juce::ColourSelector::showAlphaChannel);
                selector->setName (field.label);
                selector->setCurrentColour (get(), juce::dontSendNotification);
                selector->setColour (juce::ColourSelector::backgroundColourId, PT::panelBg);
                selector->setColour (juce::ColourSelector::labelTextColourId, PT::textPrimary);
                selector->addChangeListener (this);
                selector->setSize (300, 340);
                juce::CallOutBox::launchAsynchronously (std::move (selector), getScreenBounds(), nullptr);
            }

        private:
            const Themes::ColourField& field;
            std::function<juce::Colour()> get;
            std::function<void (juce::Colour)> set;

            void changeListenerCallback (juce::ChangeBroadcaster* source) override
            {
                if (auto* cs = dynamic_cast<juce::ColourSelector*> (source))
                {
                    set (cs->getCurrentColour());
                    repaint();
                }
            }
        };

        //==============================================================================
        class Content : public juce::Component,
                        private juce::ListBoxModel,
                        private juce::Timer
        {
        public:
            explicit Content (MainComponent& m) : mc (m)
            {
                const auto* current = Themes::find (Themes::currentName());
                working = current != nullptr ? *current : Themes::builtIns().front();
                startedWith = working.name;

                addAndMakeVisible (list);
                list.setModel (this);
                list.setRowHeight (24);
                list.setColour (juce::ListBox::backgroundColourId, PT::recessedBg);

                for (auto* b : { &duplicateButton, &deleteButton, &importButton, &exportButton, &folderButton, &saveButton, &revertButton })
                    addAndMakeVisible (b);

                duplicateButton.setTooltip ("A copy of this theme to make your own");
                deleteButton.setTooltip ("Delete this theme (only your own -- the built-in ones stay)");
                importButton.setTooltip ("Add a .tonematic-theme file someone shared");
                exportButton.setTooltip ("Save this theme as a .tonematic-theme file, to share or keep");
                folderButton.setTooltip ("Open the folder your themes are kept in");
                saveButton.setTooltip ("Keep the changes (a changed built-in theme is saved as a new one of yours)");
                revertButton.setTooltip ("Undo the changes since the last save");

                duplicateButton.onClick = [this] { duplicate(); };
                deleteButton.onClick = [this] { deleteTheme(); };
                importButton.onClick = [this] { importTheme(); };
                exportButton.onClick = [this] { exportTheme(); };
                folderButton.onClick = []
                {
                    Themes::getThemesFolder().createDirectory();
                    Themes::getThemesFolder().startAsProcess();
                };
                saveButton.onClick = [this] { saveTheme(); };
                revertButton.onClick = [this] { revert(); };

                // Name and description.
                for (auto* l : { &nameLabel, &descriptionLabel, &elementsTitle, &layoutTitle, &coloursTitle, &status })
                    addAndMakeVisible (l);

                for (auto* t : { &elementsTitle, &layoutTitle, &coloursTitle })
                {
                    t->setFont (juce::FontOptions (13.0f, juce::Font::bold));
                    t->setColour (juce::Label::textColourId, PT::textSecondary);
                }

                status.setColour (juce::Label::textColourId, PT::textSecondary);
                status.setFont (juce::FontOptions (12.0f));

                for (auto* e : { &nameEditor, &descriptionEditor })
                {
                    addAndMakeVisible (e);
                    e->onTextChange = [this, e]
                    {
                        if (loading)
                            return;

                        auto text = e->getText();
                        change ([this, e, text] { (e == &nameEditor ? working.name : working.description) = text; }, false);
                    };
                }

                // Elements.
                addChoice (buttonsBox, "Buttons", Themes::buttonLooks, [this] (int i) { working.elements.buttons = (PT::ButtonLook) i; });
                addChoice (faderBox, "Faders", Themes::faderLooks, [this] (int i) { working.elements.fader = (PT::FaderLook) i; });
                addChoice (knobBox, "Knobs", Themes::knobLooks, [this] (int i) { working.elements.knobs = (PT::KnobLook) i; });
                addChoice (meterBox, "Meters", Themes::meterLooks, [this] (int i) { working.elements.meters = (PT::MeterLook) i; });
                addChoice (clipBox, "Clips", Themes::clipLooks, [this] (int i) { working.elements.clips = (PT::ClipLook) i; });

                addChoice (keysBox, "Keys", Themes::keyLooks, [this] (int i) { working.elements.keys = (PT::KeyLook) i; });

                juce::StringArray fonts { "System default" };
                fonts.addArray (juce::Font::findAllTypefaceNames());
                addChoice (fontBox, "Font", fonts, [this] (int i) { working.elements.font = i <= 0 ? juce::String() : fontBox.getItemText (i); });

                addAndMakeVisible (cornerSlider);
                cornerSlider.setRange (0.0, 10.0, 0.5);
                cornerSlider.setTextBoxStyle (juce::Slider::TextBoxRight, false, 44, 20);
                cornerSlider.setTextValueSuffix (" px");
                cornerSlider.onValueChange = [this]
                {
                    if (! loading)
                        change ([this] { working.elements.cornerRadius = (float) cornerSlider.getValue(); });
                };
                choiceLabels.add (new juce::Label ({}, "Corners"));
                addAndMakeVisible (choiceLabels.getLast());

                // Layout.
                addToggle (compactToggle, "Compact track headers (name fields in the track's colour)", [this] (bool b) { working.layout.compactHeaders = b; });
                addToggle (transportToggle, "Transport along the bottom (Reaper, Cubase)", [this] (bool b) { working.layout.transportAtBottom = b; });
                addToggle (tracksRightToggle, "Tracks list on the right, Clips list on the left", [this] (bool b) { working.layout.tracksListRight = b; });
                addToggle (insertsFirstToggle, "Mixer: inserts at the top of each strip (Pro Tools)", [this] (bool b) { working.layout.mixerInsertsFirst = b; });
                addToggle (muteFirstToggle, "Track buttons M S R I (Logic, Cubase), not R I S M", [this] (bool b) { working.layout.muteSoloFirst = b; });

                // Colours.
                addAndMakeVisible (colourView);
                colourView.setViewedComponent (&colourGrid, false);
                colourView.setScrollBarsShown (true, false);

                for (int i = 0; i < Themes::numColourFields; ++i)
                {
                    auto& f = Themes::colourFields[i];
                    auto* s = swatches.add (new Swatch (f, [this, &f] { return juce::Colour (working.palette.*(f.member)); },
                                                        [this, &f] (juce::Colour c) { change ([this, &f, c] { working.palette.*(f.member) = c.getARGB(); }); }));
                    colourGrid.addAndMakeVisible (s);
                }

                load (working);
                setSize (900, 640);
            }

            ~Content() override
            {
                list.setModel (nullptr);
            }

            // Closing: unsaved changes are kept, dropped or the window stays.
            void requestClose (std::function<void()> closeWindow)
            {
                if (! dirty)
                {
                    closeWindow();
                    return;
                }

                juce::AlertWindow::showAsync (juce::MessageBoxOptions()
                                                  .withIconType (juce::MessageBoxIconType::QuestionIcon)
                                                  .withTitle ("Save the theme?")
                                                  .withMessage ("\"" + working.name + "\" has changes that aren't saved.")
                                                  .withButton ("Save")
                                                  .withButton ("Don't Save")
                                                  .withButton ("Cancel"),
                                              [this, closeWindow] (int result)
                                              {
                                                  if (result == 1)        { saveTheme(); closeWindow(); }
                                                  else if (result == 2)   { dirty = false; mc.applyTheme (startedWith); closeWindow(); }
                                              });
            }

            void paint (juce::Graphics& g) override
            {
                g.fillAll (PT::windowBg);
                g.setColour (PT::panelBg);
                g.fillRect (editorArea);
            }

            void resized() override
            {
                auto r = getLocalBounds().reduced (10);
                auto left = r.removeFromLeft (220);
                r.removeFromLeft (10);
                editorArea = r.expanded (6);

                auto leftButtons = left.removeFromBottom (3 * 28 + 4);
                list.setBounds (left.withTrimmedBottom (6));
                auto row = [&leftButtons] { return leftButtons.removeFromTop (28).reduced (0, 2); };
                auto r1 = row(), r2 = row(), r3 = row();
                duplicateButton.setBounds (r1.removeFromLeft (r1.getWidth() / 2).withTrimmedRight (2));
                deleteButton.setBounds (r1.withTrimmedLeft (2));
                importButton.setBounds (r2.removeFromLeft (r2.getWidth() / 2).withTrimmedRight (2));
                exportButton.setBounds (r2.withTrimmedLeft (2));
                folderButton.setBounds (r3);

                auto bottom = r.removeFromBottom (30);
                saveButton.setBounds (bottom.removeFromRight (100).reduced (0, 2));
                bottom.removeFromRight (6);
                revertButton.setBounds (bottom.removeFromRight (100).reduced (0, 2));
                status.setBounds (bottom);
                r.removeFromBottom (6);

                auto line = [&r] (int h) { auto l = r.removeFromTop (h); r.removeFromTop (4); return l; };
                auto nameRow = line (24);
                nameLabel.setBounds (nameRow.removeFromLeft (90));
                nameEditor.setBounds (nameRow);
                auto descRow = line (24);
                descriptionLabel.setBounds (descRow.removeFromLeft (90));
                descriptionEditor.setBounds (descRow);
                r.removeFromTop (6);

                // Elements (two columns of choices) beside Layout.
                auto upper = r.removeFromTop (8 * 26 + 24);
                auto elements = upper.removeFromLeft (upper.getWidth() / 2 - 6);
                upper.removeFromLeft (12);
                auto layout = upper;

                elementsTitle.setBounds (elements.removeFromTop (22));
                // (choiceLabels: buttons, faders, knobs, meters, clips, keys, font, then corners)
                juce::Component* controls[] = { &buttonsBox, &cornerSlider, &keysBox, &faderBox, &knobBox, &meterBox, &clipBox, &fontBox };
                juce::Label* labels[] = { choiceLabels[0], choiceLabels[7], choiceLabels[5], choiceLabels[1], choiceLabels[2], choiceLabels[3], choiceLabels[4], choiceLabels[6] };
                const int h = elements.getHeight() / 8;

                for (int i = 0; i < 8; ++i)
                {
                    auto cell = elements.removeFromTop (h).reduced (0, 2);
                    labels[i]->setBounds (cell.removeFromLeft (70));
                    controls[i]->setBounds (cell);
                }

                layoutTitle.setBounds (layout.removeFromTop (22));

                for (auto* t : { &compactToggle, &transportToggle, &tracksRightToggle, &insertsFirstToggle, &muteFirstToggle })
                    t->setBounds (layout.removeFromTop (28));

                r.removeFromTop (8);
                coloursTitle.setBounds (r.removeFromTop (22));
                colourView.setBounds (r);

                const int columns = 3, cellW = (r.getWidth() - colourView.getScrollBarThickness()) / columns, cellH = 26;
                const int rows = (swatches.size() + columns - 1) / columns;
                colourGrid.setSize (cellW * columns, rows * cellH);

                for (int i = 0; i < swatches.size(); ++i)
                    swatches[i]->setBounds ((i / rows) * cellW, (i % rows) * cellH, cellW - 6, cellH);
            }

        private:
            MainComponent& mc;
            Themes::Theme working;
            juce::String startedWith;
            bool dirty = false, loading = false;
            std::unique_ptr<juce::FileChooser> chooser;

            juce::ListBox list;
            std::vector<Themes::Theme> shown;
            juce::TextButton duplicateButton { "Duplicate" }, deleteButton { "Delete" }, importButton { "Import..." },
                             exportButton { "Export..." }, folderButton { "Open Themes Folder" },
                             saveButton { "Save" }, revertButton { "Revert" };
            juce::Label nameLabel { {}, "Name" }, descriptionLabel { {}, "Description" },
                        elementsTitle { {}, "ELEMENTS" }, layoutTitle { {}, "LAYOUT" }, coloursTitle { {}, "COLOURS" }, status;
            juce::TextEditor nameEditor, descriptionEditor;
            juce::ComboBox buttonsBox, faderBox, knobBox, meterBox, clipBox, keysBox, fontBox;
            juce::Slider cornerSlider { juce::Slider::LinearHorizontal, juce::Slider::TextBoxRight };
            juce::OwnedArray<juce::Label> choiceLabels;
            juce::ToggleButton compactToggle, transportToggle, tracksRightToggle, insertsFirstToggle, muteFirstToggle;
            juce::Viewport colourView;
            juce::Component colourGrid;
            juce::OwnedArray<Swatch> swatches;
            juce::Rectangle<int> editorArea;

            void addChoice (juce::ComboBox& box, const juce::String& label, const juce::StringArray& items, std::function<void (int)> onPick)
            {
                addAndMakeVisible (box);
                box.addItemList (items, 1);
                box.onChange = [this, &box, onPick]
                {
                    if (! loading)
                        change ([&box, onPick] { onPick (box.getSelectedItemIndex()); });
                };
                choiceLabels.add (new juce::Label ({}, label));
                addAndMakeVisible (choiceLabels.getLast());
            }

            void addToggle (juce::ToggleButton& t, const juce::String& text, std::function<void (bool)> onSet)
            {
                addAndMakeVisible (t);
                t.setButtonText (text);
                t.onClick = [this, &t, onSet]
                {
                    if (! loading)
                        change ([&t, onSet] { onSet (t.getToggleState()); });
                };
            }

            bool isSavedBuiltIn() const
            {
                const auto* t = Themes::find (working.name);
                return t != nullptr && t->isBuiltIn();
            }

            // Every edit: a built-in theme becomes a copy of yours first, then
            // the change, shown on the whole app a moment later.
            void change (std::function<void()> edit, bool showLive = true)
            {
                if (isSavedBuiltIn())
                {
                    working.description = "Based on " + working.name + ". " + working.description;
                    working.name = Themes::uniqueName (working.name + " (mine)");
                    working.file = juce::File();
                    edit();
                    load (working);   // (the new name in the field)
                }
                else
                {
                    edit();
                }

                dirty = true;
                updateStatus();
                list.repaint();

                if (showLive)
                    startTimer (150);
            }

            void timerCallback() override
            {
                stopTimer();
                mc.applyTheme (working, false);
            }

            void load (const Themes::Theme& t)
            {
                const juce::ScopedValueSetter<bool> guard (loading, true);
                working = t;
                nameEditor.setText (t.name, false);
                descriptionEditor.setText (t.description, false);
                buttonsBox.setSelectedItemIndex ((int) t.elements.buttons, juce::dontSendNotification);
                faderBox.setSelectedItemIndex ((int) t.elements.fader, juce::dontSendNotification);
                knobBox.setSelectedItemIndex ((int) t.elements.knobs, juce::dontSendNotification);
                meterBox.setSelectedItemIndex ((int) t.elements.meters, juce::dontSendNotification);
                clipBox.setSelectedItemIndex ((int) t.elements.clips, juce::dontSendNotification);
                keysBox.setSelectedItemIndex ((int) t.elements.keys, juce::dontSendNotification);
                cornerSlider.setValue (t.elements.cornerRadius, juce::dontSendNotification);

                int font = 0;

                for (int i = 1; i < fontBox.getNumItems(); ++i)
                    if (fontBox.getItemText (i) == t.elements.font)
                        font = i;

                fontBox.setSelectedItemIndex (font, juce::dontSendNotification);

                compactToggle.setToggleState (t.layout.compactHeaders, juce::dontSendNotification);
                transportToggle.setToggleState (t.layout.transportAtBottom, juce::dontSendNotification);
                tracksRightToggle.setToggleState (t.layout.tracksListRight, juce::dontSendNotification);
                insertsFirstToggle.setToggleState (t.layout.mixerInsertsFirst, juce::dontSendNotification);
                muteFirstToggle.setToggleState (t.layout.muteSoloFirst, juce::dontSendNotification);

                for (auto* s : swatches)
                    s->repaint();

                refreshList();
                updateStatus();
            }

            void updateStatus()
            {
                const auto* saved = Themes::find (working.name);
                deleteButton.setEnabled (saved != nullptr && ! saved->isBuiltIn());
                saveButton.setEnabled (dirty);
                revertButton.setEnabled (dirty);

                status.setText (dirty ? (saved == nullptr ? "A new theme -- Save to keep it." : "Changed -- Save to keep it.")
                                      : saved != nullptr && saved->isBuiltIn() ? "Built in: any change makes a copy of your own."
                                                                               : "Saved in your Themes folder.",
                                juce::dontSendNotification);
            }

            void refreshList()
            {
                shown = Themes::all();

                if (Themes::find (working.name) == nullptr)
                    shown.push_back (working);   // (the unsaved new one, in the list too)

                list.updateContent();

                for (int i = 0; i < (int) shown.size(); ++i)
                    if (shown[(size_t) i].name == working.name)
                        list.selectRow (i, false, true);

                list.repaint();
            }

            // Leaves unsaved changes only after asking.
            void whenChangesSettled (std::function<void()> then)
            {
                if (! dirty)
                {
                    then();
                    return;
                }

                juce::AlertWindow::showAsync (juce::MessageBoxOptions()
                                                  .withIconType (juce::MessageBoxIconType::QuestionIcon)
                                                  .withTitle ("Save the theme?")
                                                  .withMessage ("\"" + working.name + "\" has changes that aren't saved.")
                                                  .withButton ("Save")
                                                  .withButton ("Don't Save")
                                                  .withButton ("Cancel"),
                                              [this, then] (int result)
                                              {
                                                  if (result == 1)        { saveTheme(); then(); }
                                                  else if (result == 2)   { dirty = false; then(); }
                                                  else                    refreshList();
                                              });
            }

            void choose (const juce::String& name)
            {
                if (const auto* t = Themes::find (name))
                {
                    dirty = false;
                    load (*t);
                    mc.applyTheme (t->name);
                    startedWith = t->name;
                }
            }

            void duplicate()
            {
                whenChangesSettled ([this]
                {
                    auto copy = working;
                    copy.description = "Based on " + working.name + ". " + working.description;
                    copy.name = Themes::uniqueName (working.name + " (mine)");
                    copy.file = juce::File();
                    Themes::saveUserTheme (copy);
                    choose (copy.name);
                });
            }

            void deleteTheme()
            {
                const auto* t = Themes::find (working.name);

                if (t == nullptr || t->isBuiltIn())
                    return;

                const auto theme = *t;
                juce::AlertWindow::showAsync (juce::MessageBoxOptions()
                                                  .withIconType (juce::MessageBoxIconType::WarningIcon)
                                                  .withTitle ("Delete \"" + theme.name + "\"?")
                                                  .withMessage ("Its file goes too. This can't be undone.")
                                                  .withButton ("Delete")
                                                  .withButton ("Cancel"),
                                              [this, theme] (int result)
                                              {
                                                  if (result != 1)
                                                      return;

                                                  Themes::deleteUserTheme (theme);
                                                  choose (Themes::defaultThemeName());
                                              });
            }

            void importTheme()
            {
                whenChangesSettled ([this]
                {
                    chooser = std::make_unique<juce::FileChooser> ("Import a theme", juce::File::getSpecialLocation (juce::File::userHomeDirectory),
                                                                   "*" + Themes::fileExtension());
                    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                                          [this] (const juce::FileChooser& fc)
                    {
                        auto file = fc.getResult();

                        if (file == juce::File())
                            return;

                        auto theme = Themes::readFromFile (file);

                        if (! theme)
                        {
                            status.setText ("That isn't a ToneMatic theme file.", juce::dontSendNotification);
                            return;
                        }

                        theme->name = Themes::uniqueName (theme->name);
                        theme->file = juce::File();
                        Themes::saveUserTheme (*theme);
                        choose (theme->name);
                    });
                });
            }

            void exportTheme()
            {
                chooser = std::make_unique<juce::FileChooser> ("Export the theme",
                                                               juce::File::getSpecialLocation (juce::File::userDocumentsDirectory)
                                                                   .getChildFile (juce::File::createLegalFileName (working.name) + Themes::fileExtension()),
                                                               "*" + Themes::fileExtension());
                chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting,
                                      [this] (const juce::FileChooser& fc)
                {
                    auto file = fc.getResult();

                    if (file != juce::File())
                        status.setText (Themes::writeToFile (working, file.withFileExtension (Themes::fileExtension()))
                                            ? "Exported to " + file.getFileName() : "Couldn't write " + file.getFullPathName(),
                                        juce::dontSendNotification);
                });
            }

            void saveTheme()
            {
                // A name another theme already has: this one gets a number.
                if (const auto* other = Themes::find (working.name); other != nullptr && other->file != working.file)
                    working.name = Themes::uniqueName (working.name);

                if (! Themes::saveUserTheme (working))
                {
                    status.setText ("Couldn't save to " + Themes::getThemesFolder().getFullPathName(), juce::dontSendNotification);
                    return;
                }

                dirty = false;
                choose (working.name);
            }

            void revert()
            {
                dirty = false;
                choose (Themes::find (working.name) != nullptr ? working.name : startedWith);
            }

            // ListBoxModel
            int getNumRows() override   { return (int) shown.size(); }

            void paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool selected) override
            {
                if (! juce::isPositiveAndBelow (row, (int) shown.size()))
                    return;

                auto& t = shown[(size_t) row];

                if (selected)
                {
                    g.setColour (PT::toolSelected);
                    g.fillRect (0, 0, w, h);
                }

                // A little preview: its window, panel and accent colours.
                auto r = juce::Rectangle<int> (0, 0, w, h).reduced (6, 4);
                auto chips = r.removeFromLeft (30);

                for (auto c : { t.palette.windowBg, t.palette.panelBg, t.palette.toolSelected })
                {
                    g.setColour (juce::Colour (c));
                    g.fillRect (chips.removeFromLeft (10));
                }

                g.setColour (juce::Colours::black.withAlpha (0.5f));
                g.drawRect (r.withX (r.getX() - 30).withWidth (30), 1);

                g.setColour (selected ? juce::Colours::white : PT::textPrimary);
                g.setFont (juce::FontOptions (13.0f));
                const bool unsaved = Themes::find (t.name) == nullptr || (t.name == working.name && dirty);
                g.drawText (t.name + (unsaved ? " *" : ""), r.withTrimmedLeft (8), juce::Justification::centredLeft, true);

                if (t.isBuiltIn() && Themes::find (t.name) != nullptr)
                {
                    g.setColour (selected ? juce::Colours::white.withAlpha (0.7f) : PT::textDimmed);
                    g.setFont (juce::FontOptions (10.5f));
                    g.drawText ("built in", r, juce::Justification::centredRight, false);
                }
            }

            void listBoxItemClicked (int row, const juce::MouseEvent&) override
            {
                if (! juce::isPositiveAndBelow (row, (int) shown.size()) || shown[(size_t) row].name == working.name)
                    return;

                const auto name = shown[(size_t) row].name;
                whenChangesSettled ([this, name] { choose (name); });
            }

            juce::String getTooltipForRow (int row) override
            {
                return juce::isPositiveAndBelow (row, (int) shown.size()) ? shown[(size_t) row].description : juce::String();
            }
        };

        //==============================================================================
        class Window : public juce::DocumentWindow
        {
        public:
            explicit Window (MainComponent& mc)
                : DocumentWindow ("Theme Editor", PT::windowBg, juce::DocumentWindow::closeButton)
            {
                setUsingNativeTitleBar (true);
                content = new Content (mc);
                setContentOwned (content, true);
                setResizable (true, false);
                setResizeLimits (760, 560, 1600, 1200);
                centreWithSize (getWidth(), getHeight());
                setVisible (true);
            }

            void closeButtonPressed() override
            {
                content->requestClose ([] { juce::MessageManager::callAsync ([] { ThemeEditor::close(); }); });
            }

        private:
            Content* content = nullptr;
        };

        std::unique_ptr<Window>& window()
        {
            static std::unique_ptr<Window> w;
            return w;
        }
    }

    void show (MainComponent& mc)
    {
        if (window() == nullptr)
            window() = std::make_unique<Window> (mc);

        window()->toFront (true);
    }

    void close()
    {
        window().reset();
    }
}
