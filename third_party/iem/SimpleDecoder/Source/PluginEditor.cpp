/*
 ==============================================================================
 This file is part of the IEM plug-in suite.
 Author: Daniel Rudrich, Felix Holzmüller
 Copyright (c) 2017/2026 - Institute of Electronic Music and Acoustics (IEM)
 https://iem.at

 The IEM plug-in suite is free software: you can redistribute it and/or modify
 it under the terms of the GNU General Public License as published by
 the Free Software Foundation, either version 3 of the License, or
 (at your option) any later version.

 The IEM plug-in suite is distributed in the hope that it will be useful,
 but WITHOUT ANY WARRANTY; without even the implied warranty of
 MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 GNU General Public License for more details.

 You should have received a copy of the GNU General Public License
 along with this software.  If not, see <https://www.gnu.org/licenses/>.
 ==============================================================================
 */

#include "PluginEditor.h"
#include "PluginProcessor.h"

//==============================================================================
SimpleDecoderAudioProcessorEditor::SimpleDecoderAudioProcessorEditor (
    SimpleDecoderAudioProcessor& p,
    juce::AudioProcessorValueTreeState& vts) :
    juce::AudioProcessorEditor (&p),
    processor (p),
    valueTreeState (vts),
    footer (p.getOSCParameterInterface()),
    dcSwInfoBox (vts, "swWeights", "swOrderSetting"),
    dcInfoBox (vts, "weights"),
    fv (20, 20000, -20, 10, 5)
{
    // ============== BEGIN: essentials ======================
    // set GUI size and lookAndFeel
    setResizeLimits (880, 315, 1260, 700); // use this to create a resizable GUI
    setResizable (true, true);
    setLookAndFeel (&globalLaF);

    // make title and footer visible, and set the PluginName
    addAndMakeVisible (&title);
    title.setTitle (juce::String ("Simple"), juce::String ("Decoder"));
    title.setFont (globalLaF.robotoBold, globalLaF.robotoLight);
    addAndMakeVisible (&footer);
    // ============= END: essentials ========================

    valueTreeState.addParameterListener ("swChannel", this);
    valueTreeState.addParameterListener ("swMode", this);

    // create the connection between title component's comboBoxes and parameters
    cbOrderSettingAttachment.reset (
        new ComboBoxAttachment (valueTreeState,
                                "inputOrderSetting",
                                *title.getInputWidgetPtr()->getOrderCbPointer()));
    cbNormalizationSettingAttachment.reset (
        new ComboBoxAttachment (valueTreeState,
                                "useSN3D",
                                *title.getInputWidgetPtr()->getNormCbPointer()));

    addAndMakeVisible (gcFilter);
    gcFilter.setText ("Frequency Bands");

    addAndMakeVisible (gcSw);
    gcSw.setText ("Subwoofer");

    addAndMakeVisible (gcConfiguration);
    gcConfiguration.setText ("Decoder Configuration");

    // ================= BEGIN: filter slider ================
    addAndMakeVisible (slLowPassFrequency);
    slLowPassFrequencyAttachment.reset (
        new SliderAttachment (valueTreeState, "lowPassFrequency", slLowPassFrequency));
    slLowPassFrequency.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
    slLowPassFrequency.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 50, 15);
    slLowPassFrequency.setColour (juce::Slider::rotarySliderOutlineColourId,
                                  juce::Colours::orangered);
    addAndMakeVisible (lbLowPassFrequency);
    lbLowPassFrequency.setText ("Frequency");

    addAndMakeVisible (slLowPassGain);
    slLowPassGainAttachment.reset (
        new SliderAttachment (valueTreeState, "lowPassGain", slLowPassGain));
    slLowPassGain.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
    slLowPassGain.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 50, 15);
    slLowPassGain.setColour (juce::Slider::rotarySliderOutlineColourId, juce::Colours::orangered);
    addAndMakeVisible (lbLowPassGain);
    lbLowPassGain.setText ("Gain");

    addAndMakeVisible (slHighPassFrequency);
    slHighPassFrequencyAttachment.reset (
        new SliderAttachment (valueTreeState, "highPassFrequency", slHighPassFrequency));
    slHighPassFrequency.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
    slHighPassFrequency.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 50, 15);
    slHighPassFrequency.setColour (juce::Slider::rotarySliderOutlineColourId, juce::Colours::cyan);
    addAndMakeVisible (lbHighPassFrequency);
    lbHighPassFrequency.setText ("Frequency");
    // ================= END: filter slider ==================

    // ================= BEGIN: Subwoofer mode =====================
    addAndMakeVisible (cbSwMode);
    cbSwMode.setName ("Subwoofer");
    cbSwMode.setJustificationType (juce::Justification::centred);
    cbSwMode.addItem ("none", 1);
    cbSwMode.addItem ("discrete", 2);
    cbSwMode.addItem ("virtual", 3);
    cbSwMode.addItem ("decode", 4);
    cbSwModeAttachment.reset (new ComboBoxAttachment (valueTreeState, "swMode", cbSwMode));

    addAndMakeVisible (lbSwMode);
    lbSwMode.setText ("Subwoofer mode");

    addAndMakeVisible (lbSwChannel);
    lbSwChannel.setText ("Subwoofer Channel");

    addAndMakeVisible (slSwChannel);
    slSwChannelAttachment.reset (new SliderAttachment (valueTreeState, "swChannel", slSwChannel));
    slSwChannel.setSliderStyle (juce::Slider::IncDecButtons);
    slSwChannel.setTextBoxStyle (juce::Slider::TextBoxLeft, false, 200, 20);

    addChildComponent (btLoadSwFile);
    btLoadSwFile.setButtonText ("Load configuration");
    btLoadSwFile.onClick = [&]() { loadPresetFile (true); };
    btLoadSwFile.setColour (juce::TextButton::buttonColourId, juce::Colours::orange);

    addChildComponent (lbSwDecoder);
    addChildComponent (dcSwInfoBox);
    addChildComponent (swAlert);

    updateSubwooferControls();
    // ================= END: Subwoofer mode =======================

    addAndMakeVisible (btLoadFile);
    btLoadFile.setButtonText ("Load configuration");
    btLoadFile.onClick = [&]() { loadPresetFile(); };
    btLoadFile.setColour (juce::TextButton::buttonColourId, juce::Colours::orange);

    dcInfoBox.setErrorMessage (processor.getMessageForEditor());

    addAndMakeVisible (dcInfoBox);
    dcInfoBox.setTextHeights (13, 19);
    dcInfoBox.setDecoderConfig (processor.getCurrentDecoderConfig());

    addAndMakeVisible (fv);
    fv.setParallel (true);

    auto coeffs = processor.getCoeffsForGui (0);
    if (coeffs != nullptr)
    {
        fv.addCoefficients (coeffs, juce::Colours::orangered, &slLowPassFrequency, &slLowPassGain);
    }

    coeffs = processor.getCoeffsForGui (1);
    if (coeffs != nullptr)
    {
        fv.addCoefficients (coeffs, juce::Colours::cyan, &slHighPassFrequency);
    }

    addAndMakeVisible (gcGain);
    gcGain.setText ("Overall Gain");

    addAndMakeVisible (slGain);
    slGainAttachment.reset (new SliderAttachment (valueTreeState, "overallGain", slGain));
    slGain.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
    slGain.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 50, 15);
    slGain.setColour (juce::Slider::rotarySliderOutlineColourId, globalLaF.ClWidgetColours[2]);

    tooltipWin.setLookAndFeel (&globalLaF);
    tooltipWin.setMillisecondsBeforeTipAppears (500);
    tooltipWin.setOpaque (false);

    // start timer after everything is set up properly
    updateFilterVisualizer();

    startTimer (20);
}

SimpleDecoderAudioProcessorEditor::~SimpleDecoderAudioProcessorEditor()
{
    valueTreeState.removeParameterListener ("swChannel", this);
    valueTreeState.removeParameterListener ("swMode", this);
    juce::ModalComponentManager::getInstance()->cancelAllModalComponents();
    setLookAndFeel (nullptr);
}

//==============================================================================
void SimpleDecoderAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.fillAll (globalLaF.ClBackground);
}

void SimpleDecoderAudioProcessorEditor::resized()
{
    // ============ BEGIN: header and footer ============
    const int leftRightMargin = 30;
    const int headerHeight = 60;
    const int footerHeight = 25;

    juce::Rectangle<int> area (getLocalBounds());

    juce::Rectangle<int> footerArea (area.removeFromBottom (footerHeight));
    footer.setBounds (footerArea);

    area.removeFromLeft (leftRightMargin);
    area.removeFromRight (leftRightMargin);
    juce::Rectangle<int> headerArea = area.removeFromTop (headerHeight);
    title.setBounds (headerArea);
    area.removeFromTop (10);
    area.removeFromBottom (5);
    // =========== END: header and footer =================

    const int rotSliderHeight = 55;
    const int rotSliderSpacing = 10;
    const int labelHeight = 12;

    juce::Rectangle<int> swCol (area.removeFromRight (180));
    area.removeFromRight (20);
    juce::Rectangle<int> gainCol (area.removeFromRight (80));
    area.removeFromRight (20);
    juce::Rectangle<int> filterCol (area.removeFromRight (220));
    area.removeFromRight (20);
    juce::Rectangle<int> decoderCol (area);

    { //====================== CONFIGURATION GROUP ==================================
        juce::Rectangle<int> configArea (decoderCol);
        juce::Rectangle<int> buttonArea = configArea;

        gcConfiguration.setBounds (configArea);
        configArea.removeFromTop (25);

        buttonArea = configArea.removeFromTop (21).removeFromLeft (130);
        btLoadFile.setBounds (buttonArea);

        configArea.removeFromTop (5);

        dcInfoBox.setBounds (configArea);
    }

    { //====================== Subwoofer GROUP ==================================
        auto swArea = swCol;
        gcSw.setBounds (swArea);
        swArea.removeFromTop (25);

        cbSwMode.setBounds (swArea.removeFromTop (18));
        lbSwMode.setBounds (swArea.removeFromTop (labelHeight));

        swArea.removeFromTop (8);

        // channel selection and subwoofer array decoder share the same space
        const auto buttonRow = swArea.removeFromTop (20);
        slSwChannel.setBounds (buttonRow);
        btLoadSwFile.setBounds (buttonRow);

        // the info box is only visible when decoding to a subwoofer array, so it can use the label row
        dcSwInfoBox.setBounds (swArea.withTrimmedTop (5));

        const auto labelRow = swArea.removeFromTop (labelHeight);
        lbSwChannel.setBounds (labelRow);
        lbSwDecoder.setBounds (labelRow);
    }

    { //====================== Gain GROUP ==================================
        // auto gainArea = gainCol.removeFromRight (85);
        gcGain.setBounds (gainCol);
        gainCol.removeFromTop (25);
        slGain.setBounds (gainCol.removeFromTop (60));

        // subwoofer warning sign
        gainCol.removeFromTop (10);
        swAlert.setBounds (gainCol.removeFromTop (40).withSizeKeepingCentre (40, 40));
    }

    { //====================== FILTER GROUP ==================================
        juce::Rectangle<int> filterArea (filterCol);
        gcFilter.setBounds (filterArea);
        filterArea.removeFromTop (25);

        const int rotSliderWidth = 50;

        fv.setBounds (filterArea.removeFromTop (130));

        juce::Rectangle<int> sliderRow (filterArea.removeFromTop (rotSliderHeight - 10));

        slLowPassGain.setBounds (sliderRow.removeFromLeft (rotSliderWidth));
        sliderRow.removeFromLeft (rotSliderSpacing);
        slLowPassFrequency.setBounds (sliderRow.removeFromLeft (rotSliderWidth));
        slHighPassFrequency.setBounds (sliderRow.removeFromRight (rotSliderWidth));

        sliderRow = filterArea.removeFromTop (labelHeight);

        lbLowPassGain.setBounds (sliderRow.removeFromLeft (rotSliderWidth));
        sliderRow.removeFromLeft (rotSliderSpacing);
        lbLowPassFrequency.setBounds (sliderRow.removeFromLeft (rotSliderWidth));
        lbHighPassFrequency.setBounds (sliderRow.removeFromRight (rotSliderWidth));
    }
}

void SimpleDecoderAudioProcessorEditor::timerCallback()
{
    // === update titleBar widgets according to available input/output channel counts
    title.setMaxSize (processor.getMaxSize());
    // ==========================================

    dcSwInfoBox.setAvailableInputOrder (processor.input.getOrder());

    if (processor.messageChanged.get())
    {
        dcInfoBox.setErrorMessage (processor.getMessageForEditor());
        processor.messageChanged = false;
    }

    if (processor.updateDecoderInfo.get())
    {
        dcInfoBox.setDecoderConfig (processor.getCurrentDecoderConfig());
        processor.updateDecoderInfo = false;
    }

    ReferenceCountedDecoder::Ptr currentDecoder = processor.getCurrentDecoderConfig();
    if (lastDecoder != currentDecoder)
    {
        lastDecoder = currentDecoder;
        title.getInputWidgetPtr()->setMaxOrder (
            currentDecoder != nullptr ? currentDecoder->getOrder() : 0);
        updateChannelsInWidget = true;
        subwooferControlsChanged = true; // channel collisions with the subwoofer might change
    }

    ReferenceCountedDecoder::Ptr currentSwDecoder = processor.getCurrentSwDecoderConfig();
    if (lastSwDecoder != currentSwDecoder)
    {
        lastSwDecoder = currentSwDecoder;
        updateChannelsInWidget = true;
        subwooferControlsChanged = true;
    }

    if (updateChannelsInWidget)
    {
        title.getOutputWidgetPtr()->setSizeIfUnselectable (getNumberOfNeededOutputChannels());
        updateChannelsInWidget = false;
    }

    if (processor.repaintFV.get())
    {
        processor.repaintFV = false;
        updateFilterVisualizer();
    }

    if (subwooferControlsChanged)
    {
        updateSubwooferControls();
        subwooferControlsChanged = false;
    }
}

void SimpleDecoderAudioProcessorEditor::updateSubwooferControls()
{
    const int swMode = *valueTreeState.getRawParameterValue ("swMode");
    const bool isDiscrete = swMode == 1;
    const bool isDecoding = swMode == 3;

    slSwChannel.setVisible (isDiscrete);
    lbSwChannel.setVisible (isDiscrete);

    btLoadSwFile.setVisible (isDecoding);
    dcSwInfoBox.setVisible (isDecoding);

    ReferenceCountedDecoder::Ptr currentSwDecoder = processor.getCurrentSwDecoderConfig();
    lbSwDecoder.setText (currentSwDecoder != nullptr ? currentSwDecoder->getName() : "not loaded");
    dcSwInfoBox.setDecoderConfig (currentSwDecoder);

    const auto warning = processor.getSubwooferWarning();
    swAlert.setTooltip (warning);
    swAlert.setVisible (warning.isNotEmpty());
}

int SimpleDecoderAudioProcessorEditor::getNumberOfNeededOutputChannels()
{
    ReferenceCountedDecoder::Ptr currentDecoder = processor.getCurrentDecoderConfig();
    if (currentDecoder == nullptr)
        return 0;

    const int swMode = *valueTreeState.getRawParameterValue ("swMode");
    int neededChannels = currentDecoder->getNumOutputChannels();

    if (swMode == 1)
        neededChannels =
            juce::jmax (neededChannels, (int) *valueTreeState.getRawParameterValue ("swChannel"));
    else if (swMode == 3)
    {
        ReferenceCountedDecoder::Ptr currentSwDecoder = processor.getCurrentSwDecoderConfig();
        if (currentSwDecoder != nullptr)
            neededChannels = juce::jmax (neededChannels, currentSwDecoder->getNumOutputChannels());
    }

    return neededChannels;
}

void SimpleDecoderAudioProcessorEditor::updateFilterVisualizer()
{
    for (int i = 0; i < 2; ++i)
    {
        processor.updateGuiCoefficients (i);

        if (i == 0)
            fv.setSampleRate (processor.getSampleRate());

        auto coeffs = processor.getCoeffsForGui (i);
        if (coeffs != nullptr)
        {
            fv.replaceCoefficients (i, coeffs);
        }
    }
}

void SimpleDecoderAudioProcessorEditor::loadPresetFile (bool loadSwDecoder)
{
    juce::FileChooser myChooser (
        loadSwDecoder ? "Please select the subwoofer preset you want to load..."
                      : "Please select the preset you want to load...",
        processor.getLastDir().exists()
            ? processor.getLastDir()
            : juce::File::getSpecialLocation (juce::File::userHomeDirectory),
        "*.json");
    if (myChooser.browseForFileToOpen())
    {
        juce::File presetFile (myChooser.getResult());
        processor.setLastDir (presetFile.getParentDirectory());
        processor.loadConfiguration (presetFile, loadSwDecoder);

        dcInfoBox.setDecoderConfig (processor.getCurrentDecoderConfig());
    }
}

void SimpleDecoderAudioProcessorEditor::parameterChanged (const juce::String& parameterID,
                                                          float newValue)
{
    if (parameterID == "swChannel" || parameterID == "swMode")
    {
        updateChannelsInWidget = true;
        subwooferControlsChanged = true;
    }
}
