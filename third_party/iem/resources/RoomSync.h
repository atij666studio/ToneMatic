/*
 ==============================================================================
 This file is part of the IEM plug-in suite.
 Author: Felix Holzmüller
 Copyright (c) 2026 - Institute of Electronic Music and Acoustics (IEM)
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

#include <atomic>

/**
 Synchronizes room settings (room dimensions, listener position and reflection properties)
 between all plug-in instances set to the same synchronization channel, e.g. several
 RoomEncoders and CoordinateConverters.

 The settings are stored in a memory-mapped file, so they are shared across different plug-in
 binaries (which don't share any static data) and even across host processes. As instances can't
 reliably tell whether others are still alive (e.g. after a crash), every synchronized instance
 periodically refreshes a time stamp of its groups. Groups which haven't been refreshed for a
 while are considered orphaned.

 An instance joining a channel takes over the channel's settings, or publishes its own ones if
 nobody else is synchronized to that channel. Afterwards, the instance publishes its parameter
 changes immediately and takes over the channel's settings periodically.
 */
class RoomSync : private juce::AudioProcessorValueTreeState::Listener, private juce::Timer
{
public:
    static constexpr int numChannels = 4;

    enum Group
    {
        roomDimensions,
        listenerPosition,
        reflectionProperties,
        numGroups
    };

    /**
     @param channelParameterID  parameter selecting the channel: 0 disables the synchronization,
                                1 to numChannels select the respective channel
     */
    RoomSync (juce::AudioProcessorValueTreeState& state, const juce::String& channelParameterID) :
        parameters (state), channel (parameters.getRawParameterValue (channelParameterID))
    {
        jassert (channel != nullptr);
        startTimer (50);
    }

    ~RoomSync() override
    {
        stopTimer();

        for (auto& settings : groups)
            for (auto& id : settings.parameterIDs)
                parameters.removeParameterListener (id, this);
    }

    /**
     Adds a group of parameters, which are synchronized as long as the given toggle parameter is
     on. All plug-ins have to use the same parameters in the same order for a group.
     */
    void addGroup (Group group,
                   const juce::String& enableParameterID,
                   const juce::StringArray& parameterIDs)
    {
        jassert (parameterIDs.size() <= maxNumValues);

        auto& settings = groups[group];
        settings.enabled = parameters.getRawParameterValue (enableParameterID);
        jassert (settings.enabled != nullptr);

        for (auto& id : parameterIDs)
        {
            auto* parameter = parameters.getParameter (id);
            jassert (parameter != nullptr);

            settings.parameterIDs.add (id);
            settings.parameters.add (parameter);
            settings.values.add (parameters.getRawParameterValue (id));
            parameters.addParameterListener (id, this);
        }
    }

private:
    static constexpr int maxNumValues = 12;
    static constexpr juce::int64 orphanedAfterMs = 1000;

    struct SharedGroup
    {
        std::atomic<juce::int64> lastRefresh; // milliseconds since epoch
        std::atomic<float> values[maxNumValues];
    };

    struct SharedData
    {
        SharedGroup groups[numChannels][numGroups];
    };

    static_assert (std::atomic<float>::is_always_lock_free
                       && std::atomic<juce::int64>::is_always_lock_free,
                   "Atomics in shared memory have to be lock-free.");

    /**
     Maps the shared file once per plug-in binary. If that fails, it falls back to memory which is
     only shared between the instances of this binary.
     */
    struct SharedMemory
    {
        SharedMemory()
        {
            const auto file = getFile();
            const auto size = static_cast<juce::int64> (sizeof (SharedData));

            if (file.getParentDirectory().createDirectory().wasOk() && file.getSize() < size)
            {
                // appends to the file, so data of instances already using it isn't overwritten
                juce::FileOutputStream stream (file);
                if (stream.openedOk() && stream.getPosition() < size)
                    stream.writeRepeatedByte (0, static_cast<size_t> (size - stream.getPosition()));
            }

            mappedFile =
                std::make_unique<juce::MemoryMappedFile> (file,
                                                          juce::Range<juce::int64> (0, size),
                                                          juce::MemoryMappedFile::readWrite);

            if (mappedFile->getData() != nullptr && mappedFile->getSize() == sizeof (SharedData))
            {
                data = static_cast<SharedData*> (mappedFile->getData());
            }
            else
            {
                DBG ("RoomSync: couldn't map " << file.getFullPathName()
                                               << ", synchronizing only within this plug-in.");
                mappedFile.reset();
                fallback = std::make_unique<SharedData>();
                data = fallback.get();
            }
        }

        static juce::File getFile()
        {
#if JUCE_WINDOWS
            const auto directory = juce::File::getSpecialLocation (juce::File::windowsLocalAppData);
#elif JUCE_MAC
            const auto directory =
                juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
                    .getChildFile ("Application Support");
#else
            const auto directory =
                juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory);
#endif
            // change the file name whenever the layout of SharedData changes
            return directory.getChildFile ("IEM").getChildFile ("RoomSync_v1.dat");
        }

        std::unique_ptr<juce::MemoryMappedFile> mappedFile;
        std::unique_ptr<SharedData> fallback;
        SharedData* data = nullptr;
    };

    struct GroupSettings
    {
        std::atomic<float>* enabled = nullptr;
        juce::StringArray parameterIDs;
        juce::Array<juce::RangedAudioParameter*> parameters;
        juce::Array<std::atomic<float>*> values;
        std::atomic<int> joinedChannel = -1;
    };

    static juce::int64 now() { return juce::Time::currentTimeMillis(); }

    int getChannel() const { return juce::roundToInt (channel->load()) - 1; }

    SharedGroup& getSharedGroup (int ch, int group) { return memory->data->groups[ch][group]; }

    void publish (int ch, int group)
    {
        auto& settings = groups[group];
        auto& shared = getSharedGroup (ch, group);

        for (int i = 0; i < settings.values.size(); ++i)
            shared.values[i] = settings.values[i]->load();

        shared.lastRefresh = now();
    }

    void takeOver (int ch, int group)
    {
        auto& settings = groups[group];
        auto& shared = getSharedGroup (ch, group);

        updatingParameters = true;

        for (int i = 0; i < settings.parameters.size(); ++i)
        {
            auto* parameter = settings.parameters[i];
            const auto& range = parameter->getNormalisableRange();
            const auto newValue = range.convertTo0to1 (range.snapToLegalValue (shared.values[i]));

            if (std::abs (parameter->getValue() - newValue) > 1.0e-6f)
                parameter->setValueNotifyingHost (newValue);
        }

        updatingParameters = false;
    }

    void parameterChanged (const juce::String& parameterID, float) override
    {
        // ignore the changes caused by taking over the channel's settings
        if (updatingParameters && juce::MessageManager::existsAndIsCurrentThread())
            return;

        const int ch = getChannel();
        if (ch < 0 || ch >= numChannels)
            return;

        for (int group = 0; group < numGroups; ++group)
        {
            auto& settings = groups[group];
            const int index = settings.parameterIDs.indexOf (parameterID);

            // only publish the changed value, so simultaneous changes of other values in the same
            // group made by other instances aren't overwritten
            if (index >= 0 && settings.joinedChannel == ch)
            {
                auto& shared = getSharedGroup (ch, group);
                shared.values[index] = settings.values[index]->load();
                shared.lastRefresh = now();
            }
        }
    }

    void timerCallback() override
    {
        const int ch = getChannel();

        for (int group = 0; group < numGroups; ++group)
        {
            auto& settings = groups[group];

            if (settings.enabled == nullptr || settings.enabled->load() < 0.5f || ch < 0
                || ch >= numChannels)
            {
                settings.joinedChannel = -1;
                continue;
            }

            auto& shared = getSharedGroup (ch, group);
            const bool alreadyJoined = settings.joinedChannel == ch;
            const bool orphaned = now() - shared.lastRefresh > orphanedAfterMs;

            if (alreadyJoined || ! orphaned)
                takeOver (ch, group);
            else
                publish (ch, group);

            shared.lastRefresh = now();
            settings.joinedChannel = ch;
        }
    }

    juce::AudioProcessorValueTreeState& parameters;
    std::atomic<float>* channel;

    GroupSettings groups[numGroups];
    std::atomic<bool> updatingParameters = false;

    juce::SharedResourcePointer<SharedMemory> memory;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (RoomSync)
};
