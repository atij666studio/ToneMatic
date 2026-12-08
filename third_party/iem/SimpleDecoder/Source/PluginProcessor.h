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

#pragma once

#include "../../resources/AmbisonicDecoder.h"
#include "../../resources/AudioProcessorBase.h"
#include <JuceHeader.h>

#define CONFIGURATIONHELPER_ENABLE_DECODER_METHODS 1
#include "../../resources/ConfigurationHelper.h"

#include "../../resources/FilterVisualizerHelper.h"
#include "../../resources/ReferenceCountedDecoder.h"

#include "../../resources/MultiChannelFilter.h"

#define ProcessorClass SimpleDecoderAudioProcessor

using namespace juce::dsp;
//==============================================================================
class SimpleDecoderAudioProcessor
    : public AudioProcessorBase<IOTypes::Ambisonics<>, IOTypes::AudioChannels<>>
{
public:
    constexpr static int numberOfInputChannels = 64;
    constexpr static int numberOfOutputChannels = 64;
    static const juce::StringArray weightsStrings;

    //==============================================================================
    SimpleDecoderAudioProcessor();
    ~SimpleDecoderAudioProcessor() override;

    //==============================================================================
    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;

    void processBlock (juce::AudioSampleBuffer&, juce::MidiBuffer&) override;

    //==============================================================================
    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override;

    //==============================================================================
    int getNumPrograms() override;
    int getCurrentProgram() override;
    void setCurrentProgram (int index) override;
    const juce::String getProgramName (int index) override;
    void changeProgramName (int index, const juce::String& newName) override;

    //==============================================================================
    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    //==============================================================================
    void parameterChanged (const juce::String& parameterID, float newValue) override;
    void updateBuffers() override; // use this to implement a buffer update method

    //======= Parameters ===========================================================
    std::vector<std::unique_ptr<juce::RangedAudioParameter>> createParameterLayout();

    //======= OSC ==================================================================
    inline const bool processNotYetConsumedOSCMessage (const juce::OSCMessage& message) override;

    //==============================================================================
    juce::File getLastDir() { return lastDir; }
    void setLastDir (juce::File newLastDir);
    void loadConfiguration (const juce::File& presetFile, bool loadSwDecoder = false);

    juce::Atomic<bool> updateDecoderInfo = true;
    juce::Atomic<bool> messageChanged { true };
    juce::String getMessageForEditor() { return messageForEditor; }

    ReferenceCountedDecoder::Ptr getCurrentDecoderConfig() { return decoderConfig; }
    ReferenceCountedDecoder::Ptr getCurrentSwDecoderConfig() { return swDecoderConfig; }

    /** Returns a description of a misconfiguration of the current subwoofer mode (discrete channel or subwoofer array decoder), or an empty string if it's valid. */
    juce::String getSubwooferWarning();
    juce::ReferenceCountedObjectPtr<juce::dsp::IIR::Coefficients<double>>
        getCoeffsForGui (const int band)
    {
        return MCFilter[band].getCoefficientsForGui (0);
    }

    void updateGuiCoefficients (int band) { MCFilter[band].updateGuiCoefficients(); }

    // FV repaint flag
    juce::Atomic<bool> repaintFV = true;

private:
    //==============================================================================
    void loadConfigFromString (juce::String string, bool loadSwDecoder = false);

    /** Returns a bit mask of the output channels (0...63) the decoder is routed to. */
    static juce::uint64 getOutputChannelMask (ReferenceCountedDecoder& decoderToCheck);

    // list of used audio parameters
    std::atomic<float>* inputOrderSetting;
    std::atomic<float>* useSN3D;
    std::atomic<float>* lowPassFrequency;
    std::atomic<float>* lowPassGain;
    std::atomic<float>* highPassFrequency;

    std::atomic<float>* swMode;
    std::atomic<float>* swChannel;
    std::atomic<float>* weights;
    std::atomic<float>* swWeights;
    std::atomic<float>* swOrderSetting;

    // =========================================

    float omniGain = 0.0f;

    juce::File lastDir;

    juce::String lastConfigString, lastSwConfigString;

    std::unique_ptr<juce::PropertiesFile> properties;

    juce::AudioBuffer<float> swBuffer;

    MultiChannelFilter<1, numberOfInputChannels> MCFilter[2];
    FilterParameters filterParameters[2];

    juce::dsp::Gain<float> masterGain;

    AmbisonicDecoder decoder, swDecoder;

    ReferenceCountedDecoder::Ptr decoderConfig { nullptr }, swDecoderConfig { nullptr };
    juce::String messageForEditor { "" };
    //==============================================================================
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SimpleDecoderAudioProcessor)
};
