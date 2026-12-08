/*
 ==============================================================================
 This file is part of the IEM plug-in suite.
 Author: Daniel Rudrich
 Copyright (c) 2017 - Institute of Electronic Music and Acoustics (IEM)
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

//==============================================================================
CoordinateConverterAudioProcessor::CoordinateConverterAudioProcessor() :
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
    azimuth = parameters.getRawParameterValue ("azimuth");
    elevation = parameters.getRawParameterValue ("elevation");
    radius = parameters.getRawParameterValue ("radius");
    xPos = parameters.getRawParameterValue ("xPos");
    yPos = parameters.getRawParameterValue ("yPos");
    zPos = parameters.getRawParameterValue ("zPos");
    roomX = parameters.getRawParameterValue ("roomX");
    roomY = parameters.getRawParameterValue ("roomY");
    roomZ = parameters.getRawParameterValue ("roomZ");
    listenerX = parameters.getRawParameterValue ("listenerX");
    listenerY = parameters.getRawParameterValue ("listenerY");
    listenerZ = parameters.getRawParameterValue ("listenerZ");
    radiusRange = parameters.getRawParameterValue ("radiusRange");
    azimuthFlip = parameters.getRawParameterValue ("azimuthFlip");
    elevationFlip = parameters.getRawParameterValue ("elevationFlip");
    radiusFlip = parameters.getRawParameterValue ("radiusFlip");
    xFlip = parameters.getRawParameterValue ("xFlip");
    yFlip = parameters.getRawParameterValue ("yFlip");
    zFlip = parameters.getRawParameterValue ("zFlip");

    // add listeners to parameter changes
    parameters.addParameterListener ("azimuth", this);
    parameters.addParameterListener ("elevation", this);
    parameters.addParameterListener ("radius", this);
    parameters.addParameterListener ("xPos", this);
    parameters.addParameterListener ("yPos", this);
    parameters.addParameterListener ("zPos", this);
    parameters.addParameterListener ("roomX", this);
    parameters.addParameterListener ("roomY", this);
    parameters.addParameterListener ("roomZ", this);
    parameters.addParameterListener ("listenerX", this);
    parameters.addParameterListener ("listenerY", this);
    parameters.addParameterListener ("listenerZ", this);
    parameters.addParameterListener ("radiusRange", this);
    parameters.addParameterListener ("azimuthFlip", this);
    parameters.addParameterListener ("elevationFlip", this);
    parameters.addParameterListener ("radiusFlip", this);
    parameters.addParameterListener ("xFlip", this);
    parameters.addParameterListener ("yFlip", this);
    parameters.addParameterListener ("zFlip", this);

    // same parameters and order as in the RoomEncoder
    roomSync.addGroup (RoomSync::roomDimensions, "syncRoomSize", { "roomX", "roomY", "roomZ" });
    roomSync.addGroup (RoomSync::listenerPosition,
                       "syncListener",
                       { "listenerX", "listenerY", "listenerZ" });
}

CoordinateConverterAudioProcessor::~CoordinateConverterAudioProcessor()
{
}

//==============================================================================
int CoordinateConverterAudioProcessor::getNumPrograms()
{
    return 1; // NB: some hosts don't cope very well if you tell them there are 0 programs,
        // so this should be at least 1, even if you're not really implementing programs.
}

int CoordinateConverterAudioProcessor::getCurrentProgram()
{
    return 0;
}

void CoordinateConverterAudioProcessor::setCurrentProgram (int index)
{
}

const juce::String CoordinateConverterAudioProcessor::getProgramName (int index)
{
    return {};
}

void CoordinateConverterAudioProcessor::changeProgramName (int index, const juce::String& newName)
{
}

//==============================================================================
void CoordinateConverterAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
}

void CoordinateConverterAudioProcessor::releaseResources()
{
    // When playback stops, you can use this as an opportunity to free up any
    // spare memory, etc.
}

void CoordinateConverterAudioProcessor::processBlock (juce::AudioSampleBuffer& buffer,
                                                      juce::MidiBuffer& midiMessages)
{
    // nothing to do
}

//==============================================================================
bool CoordinateConverterAudioProcessor::hasEditor() const
{
    return true; // (change this to false if you choose to not supply an editor)
}

juce::AudioProcessorEditor* CoordinateConverterAudioProcessor::createEditor()
{
    return new CoordinateConverterAudioProcessorEditor (*this, parameters);
}

//==============================================================================
void CoordinateConverterAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = parameters.copyState();

    auto oscConfig = state.getOrCreateChildWithName ("OSCConfig", nullptr);
    oscConfig.copyPropertiesFrom (oscParameterInterface.getConfig(), nullptr);

    std::unique_ptr<juce::XmlElement> xml (state.createXml());
    copyXmlToBinary (*xml, destData);
}

void CoordinateConverterAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xmlState (getXmlFromBinary (data, sizeInBytes));
    if (xmlState.get() != nullptr)
        if (xmlState->hasTagName (parameters.state.getType()))
        {
            // Add compatibility layer for the former cartesian coordinates: they used to be
            // normalized to +/- x/y/zRange around the origin, and got shifted by the x/y/zReference.
            // Now, they are positions in meters within the room, like in the RoomEncoder.
            if (xmlState->getChildByAttribute ("id", "xRange") != nullptr
                && xmlState->getChildByAttribute ("id", "roomX") == nullptr)
                convertLegacyCartesianParameters (*xmlState);

            parameters.replaceState (juce::ValueTree::fromXml (*xmlState));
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
}

void CoordinateConverterAudioProcessor::convertLegacyCartesianParameters (juce::XmlElement& xml)
{
    auto getValue = [&xml] (const juce::String& id, float defaultValue)
    {
        if (auto* element = xml.getChildByAttribute ("id", id))
            return static_cast<float> (element->getDoubleAttribute ("value", defaultValue));
        return defaultValue;
    };

    auto setValue = [&xml] (const juce::String& id, float value)
    {
        auto* element = xml.getChildByAttribute ("id", id);
        if (element == nullptr)
        {
            element = xml.createNewChildElement ("PARAM");
            element->setAttribute ("id", id);
        }
        element->setAttribute ("value", value);
    };

    for (const juce::String axis : { "x", "y", "z" })
    {
        const auto upperAxis = axis.toUpperCase();
        const auto range = getValue (axis + "Range", 1.0f);

        const auto roomRange = parameters.getParameterRange ("room" + upperAxis);
        const auto roomSize = roomRange.getRange().clipValue (2.0f * range);
        setValue ("room" + upperAxis, roomSize);

        const auto position = getValue (axis + "Pos", 0.0f) * range;
        setValue (axis + "Pos", juce::jlimit (-0.5f * roomSize, 0.5f * roomSize, position));

        const auto listenerRange = parameters.getParameterRange ("listener" + upperAxis);
        setValue ("listener" + upperAxis,
                  listenerRange.getRange().clipValue (getValue (axis + "Reference", 0.0f)));

        xml.removeChildElement (xml.getChildByAttribute ("id", axis + "Range"), true);
        xml.removeChildElement (xml.getChildByAttribute ("id", axis + "Reference"), true);
    }
}

//==============================================================================
void CoordinateConverterAudioProcessor::parameterChanged (const juce::String& parameterID,
                                                          float newValue)
{
    DBG ("Parameter with ID " << parameterID << " has changed. New value: " << newValue);

    if (parameterID == "azimuth" || parameterID == "elevation" || parameterID == "radius")
    {
        repaintSphere = true;

        if (! updatingParams.get())
            updateCartesianCoordinates();
        return;
    }

    else if (parameterID == "xPos" || parameterID == "yPos" || parameterID == "zPos")
    {
        repaintPositionPlanes = true;

        if (! updatingParams.get())
            updateSphericalCoordinates();
        return;
    }

    else if (parameterID == "listenerX" || parameterID == "listenerY" || parameterID == "listenerZ"
             || parameterID == "roomX" || parameterID == "roomY" || parameterID == "roomZ"
             || parameterID == "radiusRange")
    {
        if (parameterID == "roomX" || parameterID == "roomY" || parameterID == "roomZ")
            updatePlaneDimensions = true;

        if (cartesianWasLastUpdated)
            updateCartesianCoordinates();
        else
            updateSphericalCoordinates();
        return;
    }

    else if (parameterID == "azimuthFlip")
        azimuthFlipFactor = newValue >= 0.5f ? -1.0f : 1.0f;
    else if (parameterID == "elevationFlip")
        elevationFlipFactor = newValue >= 0.5f ? -1.0f : 1.0f;
    else if (parameterID == "radiusFlip")
        radiusFlipFactor = newValue >= 0.5f ? -1.0f : 1.0f;
    else if (parameterID == "xFlip")
        xFlipFactor = newValue >= 0.5f ? -1.0f : 1.0f;
    else if (parameterID == "yFlip")
        yFlipFactor = newValue >= 0.5f ? -1.0f : 1.0f;
    else if (parameterID == "zFlip")
        zFlipFactor = newValue >= 0.5f ? -1.0f : 1.0f;

    if (cartesianWasLastUpdated)
        updateCartesianCoordinates();
    else
        updateSphericalCoordinates();
}

void CoordinateConverterAudioProcessor::updateCartesianCoordinates()
{
    updatingParams = true;

    auto cartesian = Conversions<float>::sphericalToCartesian (
        juce::degreesToRadians (azimuth->load()) * azimuthFlipFactor,
        juce::degreesToRadians (elevation->load()) * elevationFlipFactor,
        (0.5f - radiusFlipFactor * (0.5f - *radius)) * *radiusRange);

    cartesian += { *listenerX, *listenerY, *listenerZ };

    // keep the position within the room
    cartesian.x = juce::jlimit (-0.5f * *roomX, 0.5f * *roomX, cartesian.x) * xFlipFactor;
    cartesian.y = juce::jlimit (-0.5f * *roomY, 0.5f * *roomY, cartesian.y) * yFlipFactor;
    cartesian.z = juce::jlimit (-0.5f * *roomZ, 0.5f * *roomZ, cartesian.z) * zFlipFactor;

    parameters.getParameter ("xPos")->setValueNotifyingHost (
        parameters.getParameterRange ("xPos").convertTo0to1 (cartesian.x));
    parameters.getParameter ("yPos")->setValueNotifyingHost (
        parameters.getParameterRange ("yPos").convertTo0to1 (cartesian.y));
    parameters.getParameter ("zPos")->setValueNotifyingHost (
        parameters.getParameterRange ("zPos").convertTo0to1 (cartesian.z));
    repaintPositionPlanes = true;

    cartesianWasLastUpdated = true;
    updatingParams = false;
}

void CoordinateConverterAudioProcessor::updateSphericalCoordinates()
{
    updatingParams = true;

    auto cartesian =
        juce::Vector3D<float> (*xPos * xFlipFactor, *yPos * yFlipFactor, *zPos * zFlipFactor);

    cartesian -= { *listenerX, *listenerY, *listenerZ };
    auto spherical = Conversions<float>::cartesianToSpherical (cartesian);

    spherical.x /= *radiusRange; // radius component

    if (spherical.x >= 1.0f)
        spherical.x = 1.0f;

    spherical.x = 0.5f - radiusFlipFactor * (0.5 - spherical.x);
    spherical.y *= azimuthFlipFactor;
    spherical.z *= elevationFlipFactor;

    parameters.getParameter ("radius")->setValueNotifyingHost (
        parameters.getParameterRange ("radius").convertTo0to1 (spherical.x));
    parameters.getParameter ("azimuth")->setValueNotifyingHost (
        parameters.getParameterRange ("azimuth").convertTo0to1 (spherical.y));
    parameters.getParameter ("elevation")
        ->setValueNotifyingHost (
            parameters.getParameterRange ("elevation").convertTo0to1 (spherical.z));
    repaintPositionPlanes = true;

    cartesianWasLastUpdated = false;
    updatingParams = false;
}

void CoordinateConverterAudioProcessor::updateBuffers()
{
    DBG ("IOHelper:  input size: " << input.getSize());
    DBG ("IOHelper: output size: " << output.getSize());
}

//==============================================================================
std::vector<std::unique_ptr<juce::RangedAudioParameter>>
    CoordinateConverterAudioProcessor::createParameterLayout()
{
    // add your audio parameters here
    std::vector<std::unique_ptr<juce::RangedAudioParameter>> params;

    params.push_back (OSCParameterInterface::createParameterTheOldWay (
        "azimuth",
        "Azimuth Angle",
        juce::CharPointer_UTF8 (R"(°)"),
        juce::NormalisableRange<float> (-180.0f, 180.0f, 0.01f),
        0.0,
        [] (float value) { return juce::String (value, 2); },
        nullptr));

    params.push_back (OSCParameterInterface::createParameterTheOldWay (
        "elevation",
        "Elevation Angle",
        juce::CharPointer_UTF8 (R"(°)"),
        juce::NormalisableRange<float> (-180.0f, 180.0f, 0.01f),
        0.0,
        [] (float value) { return juce::String (value, 2); },
        nullptr));

    params.push_back (OSCParameterInterface::createParameterTheOldWay (
        "radius",
        "Radius",
        "",
        juce::NormalisableRange<float> (0.0f, 1.0f, 0.001f),
        1.0,
        [] (float value) { return juce::String (value, 3); },
        nullptr));

    // same coordinate definition and ranges as in the RoomEncoder
    params.push_back (OSCParameterInterface::createParameterTheOldWay (
        "xPos",
        "X Coordinate",
        "m",
        juce::NormalisableRange<float> (-15.0f, 15.0f, 0.001f),
        0.0f,
        [] (float value) { return juce::String (value, 3); },
        nullptr));

    params.push_back (OSCParameterInterface::createParameterTheOldWay (
        "yPos",
        "Y Coordinate",
        "m",
        juce::NormalisableRange<float> (-15.0f, 15.0f, 0.001f),
        -1.0f,
        [] (float value) { return juce::String (value, 3); },
        nullptr));

    params.push_back (OSCParameterInterface::createParameterTheOldWay (
        "zPos",
        "Z Coordinate",
        "m",
        juce::NormalisableRange<float> (-10.0f, 10.0f, 0.001f),
        -1.0f,
        [] (float value) { return juce::String (value, 3); },
        nullptr));

    params.push_back (OSCParameterInterface::createParameterTheOldWay (
        "roomX",
        "room size x",
        "m",
        juce::NormalisableRange<float> (1.0f, 30.0f, 0.01f),
        10.0f,
        [] (float value) { return juce::String (value, 2); },
        nullptr));

    params.push_back (OSCParameterInterface::createParameterTheOldWay (
        "roomY",
        "room size y",
        "m",
        juce::NormalisableRange<float> (1.0f, 30.0f, 0.01f),
        11.0f,
        [] (float value) { return juce::String (value, 2); },
        nullptr));

    params.push_back (OSCParameterInterface::createParameterTheOldWay (
        "roomZ",
        "room size z",
        "m",
        juce::NormalisableRange<float> (1.0f, 20.0f, 0.01f),
        7.0f,
        [] (float value) { return juce::String (value, 2); },
        nullptr));

    params.push_back (OSCParameterInterface::createParameterTheOldWay (
        "listenerX",
        "listener position x",
        "m",
        juce::NormalisableRange<float> (-15.0f, 15.0f, 0.001f),
        -1.0f,
        [] (float value) { return juce::String (value, 3); },
        nullptr));

    params.push_back (OSCParameterInterface::createParameterTheOldWay (
        "listenerY",
        "listener position y",
        "m",
        juce::NormalisableRange<float> (-15.0f, 15.0f, 0.001f),
        -1.0f,
        [] (float value) { return juce::String (value, 3); },
        nullptr));

    params.push_back (OSCParameterInterface::createParameterTheOldWay (
        "listenerZ",
        "listener position z",
        "m",
        juce::NormalisableRange<float> (-10.0f, 10.0f, 0.001f),
        -1.0f,
        [] (float value) { return juce::String (value, 3); },
        nullptr));

    params.push_back (OSCParameterInterface::createParameterTheOldWay (
        "radiusRange",
        "Radius juce::Range",
        "m",
        juce::NormalisableRange<float> (0.1f, 50.0f, 0.01f),
        1.0,
        [] (float value) { return juce::String (value, 2); },
        nullptr));

    params.push_back (OSCParameterInterface::createParameterTheOldWay (
        "azimuthFlip",
        "Invert Azimuth",
        "",
        juce::NormalisableRange<float> (0.0f, 1.0f, 1.0f),
        0.0,
        [] (float value) { return value >= 0.5f ? "ON" : "OFF"; },
        nullptr));

    params.push_back (OSCParameterInterface::createParameterTheOldWay (
        "elevationFlip",
        "Invert Elevation",
        "",
        juce::NormalisableRange<float> (0.0f, 1.0f, 1.0f),
        0.0,
        [] (float value) { return value >= 0.5f ? "ON" : "OFF"; },
        nullptr));

    params.push_back (OSCParameterInterface::createParameterTheOldWay (
        "radiusFlip",
        "Invert Radius Axis",
        "",
        juce::NormalisableRange<float> (0.0f, 1.0f, 1.0f),
        0.0,
        [] (float value) { return value >= 0.5f ? "ON" : "OFF"; },
        nullptr));

    params.push_back (OSCParameterInterface::createParameterTheOldWay (
        "xFlip",
        "Invert X Axis",
        "",
        juce::NormalisableRange<float> (0.0f, 1.0f, 1.0f),
        0.0,
        [] (float value) { return value >= 0.5f ? "ON" : "OFF"; },
        nullptr));

    params.push_back (OSCParameterInterface::createParameterTheOldWay (
        "yFlip",
        "Invert Y Axis",
        "",
        juce::NormalisableRange<float> (0.0f, 1.0f, 1.0f),
        0.0,
        [] (float value) { return value >= 0.5f ? "ON" : "OFF"; },
        nullptr));

    params.push_back (OSCParameterInterface::createParameterTheOldWay (
        "zFlip",
        "Invert Z Axis",
        "",
        juce::NormalisableRange<float> (0.0f, 1.0f, 1.0f),
        0.0,
        [] (float value) { return value >= 0.5f ? "ON" : "OFF"; },
        nullptr));

    params.push_back (OSCParameterInterface::createParameterTheOldWay (
        "syncChannel",
        "Synchronize to Channel",
        "",
        juce::NormalisableRange<float> (0.0f, 4.0f, 1.0f),
        0.0f,
        [] (float value)
        {
            if (value >= 0.5f && value < 1.5f)
                return "Channel 1";
            else if (value >= 1.5f && value < 2.5f)
                return "Channel 2";
            else if (value >= 2.5f && value < 3.5f)
                return "Channel 3";
            else if (value >= 3.5f)
                return "Channel 4";
            else
                return "None";
        },
        nullptr));

    params.push_back (OSCParameterInterface::createParameterTheOldWay (
        "syncRoomSize",
        "Synchronize Room Dimensions",
        "",
        juce::NormalisableRange<float> (0.0f, 1.0f, 1.0f),
        1.0f,
        [] (float value) { return value >= 0.5f ? "YES" : "NO"; },
        nullptr));

    params.push_back (OSCParameterInterface::createParameterTheOldWay (
        "syncListener",
        "Synchronize Listener Position",
        "",
        juce::NormalisableRange<float> (0.0f, 1.0f, 1.0f),
        1.0f,
        [] (float value) { return value >= 0.5f ? "YES" : "NO"; },
        nullptr));

    return params;
}

//==============================================================================
// This creates new instances of the plugin..
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new CoordinateConverterAudioProcessor();
}
