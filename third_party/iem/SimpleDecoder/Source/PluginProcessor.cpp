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

#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <Presets.h>

const juce::StringArray SimpleDecoderAudioProcessor::weightsStrings =
    juce::StringArray ("basic", "maxrE", "inphase");

//==============================================================================
SimpleDecoderAudioProcessor::SimpleDecoderAudioProcessor() :
    AudioProcessorBase (
#ifndef JucePlugin_PreferredChannelConfigurations
        BusesProperties()
    #if ! JucePlugin_IsMidiEffect
        #if ! JucePlugin_IsSynth
            .withInput ("Input",
                        ((juce::PluginHostType::getPluginLoadedAs()
                          == juce::AudioProcessor::wrapperType_VST3)
                             ? juce::AudioChannelSet::ambisonic (1)
                             : juce::AudioChannelSet::ambisonic (7)),
                        true)
        #endif
            .withOutput ("Output",
                         ((juce::PluginHostType::getPluginLoadedAs()
                           == juce::AudioProcessor::wrapperType_VST3)
                              ? juce::AudioChannelSet::ambisonic (1)
                              : juce::AudioChannelSet::ambisonic (7)),
                         true)
    #endif
            ,
#endif
        createParameterLayout())
{
    // get pointers to the parameters
    inputOrderSetting = parameters.getRawParameterValue ("inputOrderSetting");
    useSN3D = parameters.getRawParameterValue ("useSN3D");

    lowPassFrequency = parameters.getRawParameterValue ("lowPassFrequency");
    lowPassGain = parameters.getRawParameterValue ("lowPassGain");
    highPassFrequency = parameters.getRawParameterValue ("highPassFrequency");

    swMode = parameters.getRawParameterValue ("swMode");
    swChannel = parameters.getRawParameterValue ("swChannel");
    weights = parameters.getRawParameterValue ("weights");
    swWeights = parameters.getRawParameterValue ("swWeights");
    swOrderSetting = parameters.getRawParameterValue ("swOrderSetting");

    // add listeners to parameter changes

    parameters.addParameterListener ("inputOrderSetting", this);
    parameters.addParameterListener ("useSN3D", this);

    parameters.addParameterListener ("lowPassFrequency", this);
    parameters.addParameterListener ("lowPassQ", this);
    parameters.addParameterListener ("lowPassGain", this);
    parameters.addParameterListener ("highPassFrequency", this);
    parameters.addParameterListener ("highPassQ", this);

    parameters.addParameterListener ("swMode", this);
    parameters.addParameterListener ("weights", this);

    // global settings for all plug-in instances
    juce::PropertiesFile::Options options;
    options.applicationName = "Decoder";
    options.filenameSuffix = "settings";
    options.folderName = "IEM";
    options.osxLibrarySubFolder = "Preferences";

    properties.reset (new juce::PropertiesFile (options));
    lastDir = juce::File (properties->getValue ("presetFolder"));
}

SimpleDecoderAudioProcessor::~SimpleDecoderAudioProcessor()
{
}

void SimpleDecoderAudioProcessor::setLastDir (juce::File newLastDir)
{
    lastDir = newLastDir;
    const juce::var v (lastDir.getFullPathName());
    properties->setValue ("presetFolder", v);
}

//==============================================================================
int SimpleDecoderAudioProcessor::getNumPrograms()
{
    return 16;
}

int SimpleDecoderAudioProcessor::getCurrentProgram()
{
    return 0;
}

void SimpleDecoderAudioProcessor::setCurrentProgram (int index)
{
    juce::String preset;
    switch (index)
    {
        case 0:
            return;
        case 1:
            preset = juce::String (Presets::CUBE_json, Presets::CUBE_jsonSize);
            break;
        case 2:
            preset =
                juce::String (Presets::Produktionsstudio_json, Presets::Produktionsstudio_jsonSize);
            break;
        case 3:
            preset = juce::String (Presets::MSDecoder_json, Presets::MSDecoder_jsonSize);
            break;
        case 4:
            preset = juce::String (Presets::Quadraphonic_json, Presets::Quadraphonic_jsonSize);
            break;
        case 5:
            preset = juce::String (Presets::_5point1_json, Presets::_5point1_jsonSize);
            break;
        case 6:
            preset = juce::String (Presets::_7point1_json, Presets::_7point1_jsonSize);
            break;
        case 7:
            preset = juce::String (Presets::_5point1point4_json, Presets::_5point1point4_jsonSize);
            break;
        case 8:
            preset = juce::String (Presets::_7point1point4_json, Presets::_7point1point4_jsonSize);
            break;
        case 9:
            preset = juce::String (Presets::Cube_8ch_json, Presets::Cube_8ch_jsonSize);
            break;
        case 10:
            preset = juce::String (Presets::_22_2_NHK_json, Presets::_22_2_NHK_jsonSize);
            break;
        case 11:
            preset = juce::String (Presets::t_design_12ch_json, Presets::t_design_12ch_jsonSize);
            break;
        case 12:
            preset = juce::String (Presets::t_design_24ch_json, Presets::t_design_24ch_jsonSize);
            break;
        case 13:
            preset = juce::String (Presets::t_design_36ch_json, Presets::t_design_36ch_jsonSize);
            break;
        case 14:
            preset = juce::String (Presets::t_design_48ch_json, Presets::t_design_48ch_jsonSize);
            break;
        case 15:
            preset = juce::String (Presets::t_design_60ch_json, Presets::t_design_60ch_jsonSize);
            break;

        default:
            preset = "";
            break;
    }

    loadConfigFromString (preset);
}

const juce::String SimpleDecoderAudioProcessor::getProgramName (int index)
{
    switch (index)
    {
        case 0:
            return "---";
        case 1:
            return "IEM CUBE";
        case 2:
            return "IEM Produktionsstudio";
        case 3:
            return "Stereo";
        case 4:
            return "Quadraphonic";
        case 5:
            return "5.1";
        case 6:
            return "7.1";
        case 7:
            return "5.1.4";
        case 8:
            return "7.1.4";
        case 9:
            return "8ch Cube";
        case 10:
            return "22.2 NHK";
        case 11:
            return "t-design (12 channels)";
        case 12:
            return "t-design (24 channels)";
        case 13:
            return "t-design (36 channels)";
        case 14:
            return "t-design (48 channels)";
        case 15:
            return "t-design (60 channels)";

        default:
            return {};
    }
}

void SimpleDecoderAudioProcessor::changeProgramName (int index, const juce::String& newName)
{
}

//==============================================================================
void SimpleDecoderAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    checkInputAndOutput (this, *inputOrderSetting, 0, true);

    // holds the low-passed ambisonic signals and the decoded subwoofer array signals
    swBuffer.setSize (juce::jmax (numberOfInputChannels, numberOfOutputChannels), samplesPerBlock);
    swBuffer.clear();

    juce::dsp::ProcessSpec specs;
    specs.sampleRate = sampleRate;
    specs.maximumBlockSize = samplesPerBlock;
    specs.numChannels = 64;
    decoder.prepare (specs);
    decoder.setInputNormalization (*useSN3D >= 0.5f ? ReferenceCountedDecoder::Normalization::sn3d
                                                    : ReferenceCountedDecoder::Normalization::n3d);
    swDecoder.prepare (specs);
    swDecoder.setInputNormalization (*useSN3D >= 0.5f
                                         ? ReferenceCountedDecoder::Normalization::sn3d
                                         : ReferenceCountedDecoder::Normalization::n3d);

    ReferenceCountedDecoder::Ptr currentDecoder = decoder.getCurrentDecoder();
    if (currentDecoder != nullptr)
    {
        // calculate mean omni-signal-gain
        juce::dsp::Matrix<float>& decoderMatrix = currentDecoder->getMatrix();
        const int nLsps = (int) decoderMatrix.getNumRows();
        float sumGains = 0.0f;
        for (int i = 0; i < nLsps; ++i)
            sumGains += decoderMatrix (i, 0);

        omniGain = sumGains / nLsps;
    }

    // prepare filters
    filterParameters[0].type = FilterType::LinkwitzRileyLowPass;
    filterParameters[0].frequency = *lowPassFrequency;
    filterParameters[1].type = FilterType::LinkwitzRileyHighPass;
    filterParameters[1].frequency = *highPassFrequency;
    for (int ch = 0; ch < 2; ++ch)
    {
        filterParameters[ch].linearGain = 1.0f;
        filterParameters[ch].q = 0.707f;
        filterParameters[ch].enabled = true;

        MCFilter[ch].prepare (specs, &filterParameters[ch]);
        MCFilter[ch].updateGuiCoefficients();
    }
    repaintFV = true;

    masterGain.setRampDurationSeconds (0.1f);
    masterGain.prepare ({ sampleRate, static_cast<juce::uint32> (samplesPerBlock), 1 });

    decoder.setInputNormalization (*useSN3D >= 0.5f ? ReferenceCountedDecoder::Normalization::sn3d
                                                    : ReferenceCountedDecoder::Normalization::n3d);
}

void SimpleDecoderAudioProcessor::releaseResources()
{
    // When playback stops, you can use this as an opportunity to free up any
    // spare memory, etc.
}

void SimpleDecoderAudioProcessor::processBlock (juce::AudioSampleBuffer& buffer,
                                                juce::MidiBuffer& midiMessages)
{
    checkInputAndOutput (this, *inputOrderSetting, 0, false);
    juce::ScopedNoDenormals noDenormals;

    const bool newDecoderWasAvailable = decoder.checkIfNewDecoderAvailable();
    ReferenceCountedDecoder::Ptr retainedDecoder = decoder.getCurrentDecoder();

    swDecoder.checkIfNewDecoderAvailable();
    ReferenceCountedDecoder::Ptr retainedSwDecoder = swDecoder.getCurrentDecoder();

    if (newDecoderWasAvailable && retainedDecoder != nullptr)
    {
        if (*swMode < 2.5f) // keep decoding to a subwoofer array untouched
        {
            if (retainedDecoder->getSettings().subwooferChannel != -1)
            {
                parameters.getParameter ("swChannel")
                    ->setValueNotifyingHost (
                        parameters.getParameterRange ("swChannel")
                            .convertTo0to1 (retainedDecoder->getSettings().subwooferChannel));
                parameters.getParameter ("swMode")->setValueNotifyingHost (
                    parameters.getParameterRange ("swMode").convertTo0to1 (1)); //discrete
            }
            else
                parameters.getParameter ("swMode")->setValueNotifyingHost (
                    parameters.getParameterRange ("swMode").convertTo0to1 (0)); // off
        }

        // calculate mean omni-signal-gain
        juce::dsp::Matrix<float>& decoderMatrix = retainedDecoder->getMatrix();
        const int nLsps = (int) decoderMatrix.getNumRows();
        float sumGains = 0.0f;
        for (int i = 0; i < nLsps; ++i)
            sumGains += decoderMatrix (i, 0);

        omniGain = sumGains / nLsps;
    }

    // ====== is a decoder loaded? stop processing if not ===========
    if (retainedDecoder == nullptr)
    {
        buffer.clear();
        return;
    }
    // ==============================================================

    const int L = buffer.getNumSamples();
    const int nChIn = juce::jmin (retainedDecoder->getNumInputChannels(),
                                  buffer.getNumChannels(),
                                  input.getNumberOfChannels());
    const int nChOut =
        juce::jmin (retainedDecoder->getNumOutputChannels(), buffer.getNumChannels());
    int nChOutTotal = nChOut; // including subwoofer channels outside of the main decoder
    const int swProcessing = *swMode;

    // the subwoofer array outputs stay muted without a valid subwoofer decoder
    const bool useSwDecoder =
        swProcessing == 3 && retainedSwDecoder != nullptr
        && (getOutputChannelMask (*retainedDecoder) & getOutputChannelMask (*retainedSwDecoder))
               == 0;

    // Extract subwoofer signals
    int nChSw = 0;
    if (swProcessing > 0)
    {
        // TOOD: Fix correction for different orders of subwoofer and broadband decoding
        float gain = juce::Decibels::decibelsToGain (lowPassGain->load());

        if (swProcessing == 3) // decoding to sub array, with a possibly reduced order
        {
            if (useSwDecoder)
            {
                // independent of the main decoder's order
                nChSw = juce::jmin (retainedSwDecoder->getNumInputChannels(),
                                    buffer.getNumChannels(),
                                    input.getNumberOfChannels());

                // setting 0 is auto (highest possible order), otherwise it's the order + 1
                const int swOrder = juce::roundToInt (swOrderSetting->load()) - 1;
                if (swOrder >= 0)
                    nChSw = juce::jmin (nChSw, juce::square (swOrder + 1));
            }
        }
        else // discrete subwoofer or virtual subwoofer
        {
            nChSw = 1;
            gain *= omniGain * std::sqrt (static_cast<float> (retainedDecoder->getOrder()) + 1);

            // subwoofer-mode discrete: correction for only one subwoofer instead of nChOut loudspeakers
            if (swProcessing == 1)
                gain *= std::sqrt ((float) nChOut);
        }

        if (nChSw > 0)
        {
            for (int ch = 0; ch < nChSw; ++ch)
                swBuffer.copyFrom (ch, 0, buffer, ch, 0, L);

            juce::dsp::AudioBlock<float> lowPassAudioBlock (swBuffer.getArrayOfWritePointers(),
                                                            nChSw,
                                                            L);
            lowPassAudioBlock.multiplyBy (gain);

            // low pass filtering
            juce::dsp::ProcessContextReplacing<float> lowPassContext (lowPassAudioBlock);
            MCFilter[0].process (lowPassContext);
        }

        // high pass filtering
        juce::dsp::AudioBlock<float> highPassAudioBlock =
            juce::dsp::AudioBlock<float> (buffer.getArrayOfWritePointers(),
                                          nChIn,
                                          buffer.getNumSamples());
        juce::dsp::ProcessContextReplacing<float> highPassContext (highPassAudioBlock);
        MCFilter[1].process (highPassContext);
    }

    // after extracting the subwoofer signals, which might use more input channels
    for (int ch = juce::jmax (nChIn, nChOut); ch < buffer.getNumChannels();
         ++ch) // clear all not needed channels
        buffer.clear (ch, 0, L);

    // update current weights setting
    auto settings = retainedDecoder->getSettings();
    settings.weights = ReferenceCountedDecoder::Weights (juce::roundToInt (weights->load()));
    retainedDecoder->setSettings (settings);

    // ambisonic decoding
    auto inputAudioBlock =
        juce::dsp::AudioBlock<float> (buffer.getArrayOfWritePointers(), nChIn, L);
    auto outputAudioBlock =
        juce::dsp::AudioBlock<float> (buffer.getArrayOfWritePointers(), nChOut, L);
    decoder.process (inputAudioBlock, outputAudioBlock);

    for (int ch = nChOut; ch < nChIn; ++ch) // clear all not needed channels
        buffer.clear (ch, 0, L);

    // =================== subwoofer processing ==================================
    if (swProcessing == 1)
    {
        const int swCh = ((int) *swChannel) - 1;
        if (swCh < buffer.getNumChannels())
        {
            buffer.copyFrom (swCh, 0, swBuffer, 0, 0, L);
            nChOutTotal = juce::jmax (nChOutTotal, swCh + 1);
        }
    }

    else if (swProcessing == 2) // virtual subwoofer
    {
        juce::Array<int>& rArray = decoder.getCurrentDecoder()->getRoutingArrayReference();
        for (int ch = rArray.size(); --ch >= 0;)
        {
            const int destCh = rArray.getUnchecked (ch);
            if (destCh < buffer.getNumChannels())
                buffer.addFrom (destCh, 0, swBuffer, 0, 0, buffer.getNumSamples());
        }
    }

    else if (useSwDecoder && nChSw > 0) // sub array
    {
        const int nChSwOut = juce::jmin (retainedSwDecoder->getNumOutputChannels(),
                                         buffer.getNumChannels(),
                                         swBuffer.getNumChannels());

        // update current weights setting
        auto swSettings = retainedSwDecoder->getSettings();
        swSettings.weights =
            ReferenceCountedDecoder::Weights (juce::roundToInt (swWeights->load()));
        retainedSwDecoder->setSettings (swSettings);

        // decoding in place, the AmbisonicDecoder takes care of buffering the input
        auto swInputBlock =
            juce::dsp::AudioBlock<float> (swBuffer.getArrayOfWritePointers(), nChSw, L);
        auto swOutputBlock =
            juce::dsp::AudioBlock<float> (swBuffer.getArrayOfWritePointers(), nChSwOut, L);
        swDecoder.process (swInputBlock, swOutputBlock);

        // no collisions with the main decoder, so these channels are still empty
        for (const int destCh : retainedSwDecoder->getRoutingArrayReference())
            if (juce::isPositiveAndBelow (destCh, nChSwOut))
                buffer.copyFrom (destCh, 0, swBuffer, destCh, 0, L);

        nChOutTotal = juce::jmax (nChOutTotal, nChSwOut);
    }
    // =================== Master Gain =========================================
    const float overallGainInDecibels = *parameters.getRawParameterValue ("overallGain");
    masterGain.setGainDecibels (overallGainInDecibels);
    juce::dsp::AudioBlock<float> ab (buffer.getArrayOfWritePointers(), nChOutTotal, L);
    juce::dsp::ProcessContextReplacing<float> masterContext (ab);
    masterGain.process (masterContext);
}

//==============================================================================
bool SimpleDecoderAudioProcessor::hasEditor() const
{
    return true; // (change this to false if you choose to not supply an editor)
}

juce::AudioProcessorEditor* SimpleDecoderAudioProcessor::createEditor()
{
    return new SimpleDecoderAudioProcessorEditor (*this, parameters);
}

//==============================================================================
void SimpleDecoderAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = parameters.copyState();

    state.setProperty ("configString", juce::var (lastConfigString), nullptr);
    state.setProperty ("swConfigString", juce::var (lastSwConfigString), nullptr);

    auto oscConfig = state.getOrCreateChildWithName ("OSCConfig", nullptr);
    oscConfig.copyPropertiesFrom (oscParameterInterface.getConfig(), nullptr);

    std::unique_ptr<juce::XmlElement> xml (state.createXml());
    xml->setTagName (
        juce::String (JucePlugin_Name)); // converts old "Decoder" state to "SimpleDecoder" state
    copyXmlToBinary (*xml, destData);
}

void SimpleDecoderAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    // You should use this method to restore your parameters from this memory block,
    // whose contents will have been created by the getStateInformation() call.
    std::unique_ptr<juce::XmlElement> xmlState (getXmlFromBinary (data, sizeInBytes));
    if (xmlState != nullptr)
        if (xmlState->hasTagName (parameters.state.getType())
            || xmlState->hasTagName ("Decoder")) // compatibility for old "Decoder" state tagName
            parameters.state = juce::ValueTree::fromXml (*xmlState);

    auto* weightsParam = parameters.getParameter ("weights");
    const auto savedWeights = weightsParam->getValue();
    auto* swModeParam = parameters.getParameter ("swMode");
    const auto savedSwMode = swModeParam->getValue();
    auto* swChannelParam = parameters.getParameter ("swChannel");
    const auto savedSwChannel = swChannelParam->getValue();
    auto* swWeightsParam = parameters.getParameter ("swWeights");
    const auto savedSwWeights = swWeightsParam->getValue();
    auto* swOrderParam = parameters.getParameter ("swOrderSetting");
    const auto savedSwOrder = swOrderParam->getValue();

    if (parameters.state.hasProperty ("lastOpenedPresetFile"))
    {
        juce::Value val = parameters.state.getPropertyAsValue ("lastOpenedPresetFile", nullptr);
        if (val.getValue().toString() != "")
        {
            const juce::File f (val.getValue().toString());
            loadConfiguration (f);
            weightsParam->setValueNotifyingHost (savedWeights);
        }
        parameters.state.removeProperty ("lastOpenedPresetFile", nullptr);
    }
    else if (parameters.state.hasProperty ("configString"))
    {
        juce::var configString = parameters.state.getProperty ("configString");
        if (configString.isString())
            loadConfigFromString (configString);
    }

    const juce::String swConfigString = parameters.state.getProperty ("swConfigString").toString();
    if (swConfigString.isNotEmpty())
        loadConfigFromString (swConfigString, true);
    else
    {
        swDecoder.setDecoder (nullptr);
        swDecoderConfig = nullptr;
        lastSwConfigString = "";
    }

    weightsParam->setValueNotifyingHost (savedWeights);
    swModeParam->setValueNotifyingHost (savedSwMode);
    swChannelParam->setValueNotifyingHost (savedSwChannel);
    swWeightsParam->setValueNotifyingHost (savedSwWeights);
    swOrderParam->setValueNotifyingHost (savedSwOrder);

    if (parameters.state.hasProperty ("OSCPort")) // legacy
    {
        oscParameterInterface.getOSCReceiver().connect (
            parameters.state.getProperty ("OSCPort", juce::var (-1)));
        parameters.state.removeProperty ("OSCPort", nullptr);
    }

    auto oscConfig = parameters.state.getChildWithName ("OSCConfig");
    if (oscConfig.isValid())
        oscParameterInterface.setConfig (oscConfig);
}

//==============================================================================
void SimpleDecoderAudioProcessor::parameterChanged (const juce::String& parameterID, float newValue)
{
    if (parameterID == "inputOrderSetting")
        userChangedIOSettings = true;
    else if (parameterID == "highPassFrequency")
    {
        filterParameters[1].frequency = *highPassFrequency;
        MCFilter[1].updateFilterParams (filterParameters[1], 0, true);
        repaintFV = true;
    }
    else if (parameterID == "lowPassFrequency")
    {
        filterParameters[0].frequency = *lowPassFrequency;
        MCFilter[0].updateFilterParams (filterParameters[0], 0, true);
        repaintFV = true;
    }
    else if (parameterID == "lowPassGain")
    {
        filterParameters[0].linearGain = juce::Decibels::decibelsToGain (lowPassGain->load());
        MCFilter[0].updateFilterParams (filterParameters[0], 0, true);
        repaintFV = true;
    }
    else if (parameterID == "useSN3D")
    {
        const auto normalization = *useSN3D >= 0.5f ? ReferenceCountedDecoder::Normalization::sn3d
                                                    : ReferenceCountedDecoder::Normalization::n3d;
        decoder.setInputNormalization (normalization);
        swDecoder.setInputNormalization (normalization);
    }
}

void SimpleDecoderAudioProcessor::updateBuffers()
{
    DBG ("IOHelper:  input size: " << input.getSize());
    DBG ("IOHelper: output size: " << output.getSize());
}

void SimpleDecoderAudioProcessor::loadConfiguration (const juce::File& presetFile,
                                                     bool loadSwDecoder)
{
    if (! presetFile.exists())
    {
        messageForEditor = "File '" + presetFile.getFullPathName() + "' does not exist!";
        messageChanged = true;
        return;
    }

    const juce::String jsonString = presetFile.loadFileAsString();

    loadConfigFromString (jsonString, loadSwDecoder);
}

void SimpleDecoderAudioProcessor::loadConfigFromString (juce::String configString,
                                                        bool loadSwDecoder)
{
    if (configString.isEmpty())
        return;

    juce::var parsedJson;
    juce::Result result = juce::JSON::parse (configString, parsedJson);

    if (result.failed())
    {
        messageForEditor = result.getErrorMessage();
        messageChanged = true;
        return;
    }

    ReferenceCountedDecoder::Ptr tempDecoder = nullptr;

    result = ConfigurationHelper::parseVarForDecoder (parsedJson, &tempDecoder);
    if (result.failed() || tempDecoder == nullptr)
    {
        messageForEditor = result.getErrorMessage();
        messageChanged = true;
        return;
    }

    messageForEditor = "";
    tempDecoder->removeAppliedWeights();

    if (loadSwDecoder)
    {
        parameters.getParameterAsValue ("swWeights")
            .setValue (static_cast<int> (tempDecoder->getSettings().weights));
        parameters.getParameterAsValue ("swOrderSetting").setValue (0); // auto

        swDecoder.setDecoder (tempDecoder);
        swDecoderConfig = tempDecoder;
        lastSwConfigString = configString;
    }
    else
    {
        parameters.getParameterAsValue ("weights").setValue (
            static_cast<int> (tempDecoder->getSettings().weights));

        decoder.setDecoder (tempDecoder);
        decoderConfig = tempDecoder;
        lastConfigString = configString;

        if (*swMode < 2.5f) // keep decoding to a subwoofer array untouched
        {
            if (decoderConfig->getSettings().subwooferChannel != -1)
            {
                parameters.getParameter ("swMode")->setValueNotifyingHost (
                    parameters.getParameterRange ("swMode").convertTo0to1 (1));
                parameters.getParameter ("swChannel")
                    ->setValueNotifyingHost (
                        parameters.getParameterRange ("swChannel")
                            .convertTo0to1 (decoderConfig->getSettings().subwooferChannel));
            }
            else
                parameters.getParameter ("swMode")->setValueNotifyingHost (
                    parameters.getParameterRange ("swMode").convertTo0to1 (0));
        }

        updateDecoderInfo = true;
    }

    messageChanged = true;
}

juce::uint64
    SimpleDecoderAudioProcessor::getOutputChannelMask (ReferenceCountedDecoder& decoderToCheck)
{
    juce::uint64 mask = 0;
    for (const int ch : decoderToCheck.getRoutingArrayReference())
        if (juce::isPositiveAndBelow (ch, 64))
            mask |= juce::uint64 (1) << ch;

    return mask;
}

juce::String SimpleDecoderAudioProcessor::getSubwooferWarning()
{
    ReferenceCountedDecoder::Ptr retainedDecoder = decoderConfig;
    ReferenceCountedDecoder::Ptr retainedSwDecoder = swDecoderConfig;
    const int mode = juce::roundToInt (swMode->load());

    if (mode == 1) // discrete subwoofer
    {
        const int channel = juce::roundToInt (swChannel->load());
        if (retainedDecoder != nullptr
            && retainedDecoder->getRoutingArrayReference().contains (channel - 1))
            return "Channel " + juce::String (channel)
                   + " already used by the main decoder.\nIts loudspeaker signal is replaced by the subwoofer signal.";

        return {};
    }

    if (mode != 3) // no subwoofer array decoding
        return {};

    if (retainedDecoder == nullptr || retainedSwDecoder == nullptr)
        return {};

    const auto collisions =
        getOutputChannelMask (*retainedDecoder) & getOutputChannelMask (*retainedSwDecoder);
    if (collisions == 0)
        return {};

    juce::StringArray channels;
    for (int ch = 0; ch < 64; ++ch)
        if ((collisions >> ch) & 1)
            channels.add (juce::String (ch + 1));

    return "Channel(s) " + channels.joinIntoString (", ")
           + " already used by the main decoder.\nSubwoofer outputs are muted.";
}

//==============================================================================
const bool
    SimpleDecoderAudioProcessor::processNotYetConsumedOSCMessage (const juce::OSCMessage& message)
{
    if (message.getAddressPattern().toString().equalsIgnoreCase (
            "/" + juce::String (JucePlugin_Name) + "/loadFile")
        && message.size() >= 1)
    {
        if (message[0].isString())
        {
            juce::File fileToLoad (message[0].getString());
            loadConfiguration (fileToLoad);
            return true;
        }
    }

    return false;
}

//==============================================================================
std::vector<std::unique_ptr<juce::RangedAudioParameter>>
    SimpleDecoderAudioProcessor::createParameterLayout()
{
    // add your audio parameters here
    std::vector<std::unique_ptr<juce::RangedAudioParameter>> params;

    params.push_back (OSCParameterInterface::createParameterTheOldWay (
        "inputOrderSetting",
        "Ambisonic Order",
        "",
        juce::NormalisableRange<float> (0.0f, 8.0f, 1.0f),
        0.0f,
        [] (float value)
        {
            if (value >= 0.5f && value < 1.5f)
                return "0th";
            else if (value >= 1.5f && value < 2.5f)
                return "1st";
            else if (value >= 2.5f && value < 3.5f)
                return "2nd";
            else if (value >= 3.5f && value < 4.5f)
                return "3rd";
            else if (value >= 4.5f && value < 5.5f)
                return "4th";
            else if (value >= 5.5f && value < 6.5f)
                return "5th";
            else if (value >= 6.5f && value < 7.5f)
                return "6th";
            else if (value >= 7.5f)
                return "7th";
            else
                return "Auto";
        },
        nullptr));

    params.push_back (OSCParameterInterface::createParameterTheOldWay (
        "useSN3D",
        "Normalization",
        "",
        juce::NormalisableRange<float> (0.0f, 1.0f, 1.0f),
        1.0f,
        [] (float value)
        {
            if (value >= 0.5f)
                return "SN3D";
            else
                return "N3D";
        },
        nullptr));

    params.push_back (OSCParameterInterface::createParameterTheOldWay (
        "lowPassFrequency",
        "LowPass Cutoff Frequency",
        "Hz",
        juce::NormalisableRange<float> (20.f, 300.f, 1.0f),
        100.f,
        [] (float value) { return juce::String ((int) value); },
        nullptr));

    params.push_back (OSCParameterInterface::createParameterTheOldWay (
        "lowPassGain",
        "LowPass Gain",
        "dB",
        juce::NormalisableRange<float> (-20.0f, 10.0, 0.1f),
        0.0f,
        [] (float value) { return juce::String (value, 1); },
        nullptr));

    params.push_back (OSCParameterInterface::createParameterTheOldWay (
        "highPassFrequency",
        "HighPass Cutoff Frequency",
        "Hz",
        juce::NormalisableRange<float> (20.f, 300.f, 1.f),
        100.f,
        [] (float value) { return juce::String ((int) value); },
        nullptr));

    params.push_back (OSCParameterInterface::createParameterTheOldWay (
        "swMode",
        "Subwoofer Mode",
        "",
        juce::NormalisableRange<float> (0.0f, 3.0f, 1.0f),
        0.0f,
        [] (float value)
        {
            if (value < 0.5f)
                return "none";
            else if (value >= 0.5f && value < 1.5f)
                return "Discrete SW";
            else if (value >= 1.5f && value < 2.5f)
                return "Virtual SW";
            else
                return "Decode SW";
        },
        nullptr));

    params.push_back (OSCParameterInterface::createParameterTheOldWay (
        "swChannel",
        "SW Channel Number",
        "",
        juce::NormalisableRange<float> (1.0f, 64.0f, 1.0f),
        1.0f,
        [] (float value) { return juce::String ((int) value); },
        nullptr));

    params.push_back (std::make_unique<juce::AudioParameterChoice> ("weights",
                                                                    "Ambisonic Weights",
                                                                    weightsStrings,
                                                                    1));

    params.push_back (std::make_unique<juce::AudioParameterFloat> (
        "overallGain",
        "Overall Gain",
        juce::NormalisableRange<float> (-20.0f, 20.0f, 0.01f),
        0.0f,
        juce::AudioParameterFloatAttributes()
            .withLabel ("dB")
            .withCategory (juce::AudioProcessorParameter::outputGain)
            .withStringFromValueFunction ([] (float value, int maximumStringLength)
                                          { return juce::String (value, maximumStringLength); })));

    // appended to keep the indices of the existing parameters
    params.push_back (std::make_unique<juce::AudioParameterChoice> ("swWeights",
                                                                    "Subwoofer Ambisonic Weights",
                                                                    weightsStrings,
                                                                    1));

    params.push_back (std::make_unique<juce::AudioParameterChoice> (
        "swOrderSetting",
        "Subwoofer Ambisonic Order",
        juce::StringArray ("Auto", "0th", "1st", "2nd", "3rd", "4th", "5th", "6th", "7th"),
        0));

    return params;
}

//==============================================================================
// This creates new instances of the plugin..
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new SimpleDecoderAudioProcessor();
}
