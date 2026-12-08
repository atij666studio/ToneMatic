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

#pragma once
#include "ReferenceCountedDecoder.h"
#include "ambisonicTools.h"

//==============================================================================
/*
 */
class DecoderInfoBox : public juce::Component
{
    static constexpr int spacing = 5;

public:
    /** Creates an info box with a weights selector and, if an order parameter is given, an Ambisonic order selector. */
    DecoderInfoBox (juce::AudioProcessorValueTreeState& parameters,
                    const juce::String& weightsParameterID,
                    const juce::String& orderParameterID = {})
    {
        addAndMakeVisible (cbWeights);
        cbWeights.setJustificationType (juce::Justification::centred);
        cbWeights.addItemList ({ "basic", "maxrE", "inPhase" }, 1);
        cbWeightsAttachment.reset (
            new juce::AudioProcessorValueTreeState::ComboBoxAttachment (parameters,
                                                                        weightsParameterID,
                                                                        cbWeights));

        if (orderParameterID.isNotEmpty())
        {
            addAndMakeVisible (cbOrder);
            cbOrder.setJustificationType (juce::Justification::centred);
            cbOrder.addItem ("Auto", 1);
            for (int order = 0; order <= 7; ++order)
                cbOrder.addItem (getOrderString (order), order + 2);
            cbOrderAttachment.reset (
                new juce::AudioProcessorValueTreeState::ComboBoxAttachment (parameters,
                                                                            orderParameterID,
                                                                            cbOrder));
        }
    }

    ~DecoderInfoBox() {}

    void setDecoderConfig (ReferenceCountedDecoder::Ptr newDecoderConfig)
    {
        decoder = newDecoderConfig;
        cbWeights.setVisible (decoder != nullptr);
        cbOrder.setVisible (decoder != nullptr && cbOrderAttachment != nullptr);
        updateOrderSelector();

        resized();
        repaint();
    }

    /** Sets the Ambisonic order of the input signal, which limits the selectable decoding order. */
    void setAvailableInputOrder (int newInputOrder)
    {
        if (availableInputOrder != newInputOrder)
        {
            availableInputOrder = newInputOrder;
            updateOrderSelector();
        }
    }

    /** Sets the text heights of the attribute names and their values, which also define the row heights. */
    void setTextHeights (int newAttributeHeight, int newValueHeight)
    {
        attributeHeight = newAttributeHeight;
        valueHeight = newValueHeight;

        resized();
        repaint();
    }

    const int getMaxAttributeWidth()
    {
        auto font = juce::FontOptions (getLookAndFeel().getTypefaceForFont (
                                           juce::FontOptions (attributeHeight, 2)))
                        .withHeight (attributeHeight);

        juce::AttributedString text ("LOUDSPEAKERS:");
        text.setFont (font);

        juce::TextLayout layout;
        layout.createLayout (text, 999);

        return static_cast<int> (std::ceil (layout.getWidth()));
    }

    void resized() override
    {
        auto retainedDecoder = decoder;
        juce::Rectangle<int> bounds = getLocalBounds();
        arr.clear();

        if (retainedDecoder != nullptr)
        {
            const auto maxAttWidth = getMaxAttributeWidth();
            const int valueStart = maxAttWidth + spacing;
            const int valueWidth = juce::jmax (bounds.getWidth() - valueStart, 0);

            auto font = juce::FontOptions (getLookAndFeel().getTypefaceForFont (
                                               juce::FontOptions (valueHeight, 2)))
                            .withHeight (valueHeight);

            arr.addFittedText (font,
                               retainedDecoder->getDescription(),
                               valueStart,
                               valueHeight + 1,
                               valueWidth,
                               3 * valueHeight,
                               juce::Justification::topLeft,
                               4,
                               0.8f);

            const int descriptionEnd =
                arr.getBoundingBox (juce::jmax (0, arr.getNumGlyphs() - 1), 1, true).getBottom();

            cbOrder.setBounds (valueStart, descriptionEnd + 1, 80, valueHeight);
            cbWeights.setBounds (valueStart, descriptionEnd + 3 * valueHeight + 2, 80, valueHeight);
        }
    }

    void paint (juce::Graphics& g) override
    {
        auto retainedDecoder = decoder;
        juce::Rectangle<int> bounds = getLocalBounds();
        const int width = bounds.getWidth();

        g.setColour (juce::Colours::white);
        auto currentFont =
            juce::FontOptions (getLookAndFeel().getTypefaceForFont (juce::FontOptions (12.0f, 2)));
        g.setFont (currentFont); // regular font

        if (errorText.isNotEmpty())
        {
            auto options =
                juce::MessageBoxOptions::makeOptionsOk (juce::MessageBoxIconType::WarningIcon,
                                                        "Error",
                                                        errorText);
            messageBox = juce::AlertWindow::showScopedAsync (options, nullptr);

            errorText.clear();
        }
        if (retainedDecoder == nullptr)
        {
            g.setFont (valueHeight);
            g.drawText ("No configuration loaded.",
                        20,
                        1,
                        width,
                        valueHeight,
                        juce::Justification::bottomLeft);
            g.drawMultiLineText (errorText, 20, 30, width - 20);
        }
        else
        {
            g.setFont (attributeHeight);

            const int maxAttributeWidth = getMaxAttributeWidth();
            const int resStart = maxAttributeWidth + spacing;
            const int resWidth = juce::jmax (width - resStart, 0);

            g.drawText ("NAME:",
                        0,
                        0,
                        maxAttributeWidth,
                        valueHeight,
                        juce::Justification::bottomRight);
            g.drawText ("DESCRIPTION:",
                        0,
                        valueHeight,
                        maxAttributeWidth,
                        valueHeight,
                        juce::Justification::bottomRight);

            auto currentFont = juce::FontOptions (
                getLookAndFeel().getTypefaceForFont (juce::FontOptions (valueHeight, 1)));
            g.setFont (currentFont);
            g.setFont (valueHeight);

            g.drawText (retainedDecoder->getName(),
                        resStart,
                        1,
                        resWidth,
                        valueHeight,
                        juce::Justification::bottomLeft);

            juce::String descriptionText = retainedDecoder->getDescription();

            arr.draw (g);
            const int descEnd =
                arr.getBoundingBox (juce::jmax (0, arr.getNumGlyphs() - 1), 1, true).getBottom();

            currentFont = juce::FontOptions (
                getLookAndFeel().getTypefaceForFont (juce::FontOptions (attributeHeight, 2)));
            g.setFont (currentFont);
            g.setFont (attributeHeight);

            g.drawText ("ORDER:",
                        0,
                        descEnd,
                        maxAttributeWidth,
                        valueHeight,
                        juce::Justification::bottomRight);
            g.drawText ("LOUDSPEAKERS:",
                        0,
                        descEnd + valueHeight,
                        maxAttributeWidth,
                        valueHeight,
                        juce::Justification::bottomRight);
            g.drawText ("CHANNELS:",
                        0,
                        descEnd + 2 * valueHeight,
                        maxAttributeWidth,
                        valueHeight,
                        juce::Justification::bottomRight);
            g.drawText ("WEIGHTS:",
                        0,
                        descEnd + 3 * valueHeight,
                        maxAttributeWidth,
                        valueHeight,
                        juce::Justification::bottomRight);

            g.setFont (valueHeight);
            if (cbOrderAttachment == nullptr) // order is not selectable, just display it
                g.drawText (getOrderString (retainedDecoder->getOrder()),
                            resStart,
                            descEnd + 1,
                            resWidth,
                            valueHeight,
                            juce::Justification::bottomLeft);
            g.drawText (juce::String (retainedDecoder->getMatrix().getNumRows()),
                        resStart,
                        descEnd + valueHeight + 1,
                        resWidth,
                        valueHeight,
                        juce::Justification::bottomLeft);
            g.drawFittedText (getChannelNumbersString (*retainedDecoder),
                              resStart,
                              descEnd + 2 * valueHeight + 1,
                              resWidth,
                              valueHeight,
                              juce::Justification::bottomLeft,
                              1);
        }
    }

    void setErrorMessage (juce::String errorMessage)
    {
        errorText = errorMessage;
        repaint();
    }

private:
    /** Shows the order chosen in auto mode and disables orders higher than the input and the decoder provide. */
    void updateOrderSelector()
    {
        auto retainedDecoder = decoder;
        if (cbOrderAttachment == nullptr || retainedDecoder == nullptr)
            return;

        const int maxOrder = juce::jmin (retainedDecoder->getOrder(), availableInputOrder);

        // has to be queried before changing the item texts, as the ComboBox only reports
        // a selection if the displayed text matches the selected item's text
        const int selectedId = cbOrder.getSelectedId();

        cbOrder.changeItemText (1,
                                maxOrder >= 0 ? "Auto (" + getOrderString (maxOrder) + ")"
                                              : "(Auto)");
        for (int order = 0; order <= 7; ++order)
            cbOrder.setItemEnabled (order + 2, order <= maxOrder);

        // changing an item's text doesn't update the displayed text of the selected item
        if (selectedId != 0)
            cbOrder.setSelectedId (selectedId, juce::dontSendNotification);
    }

    /** Returns the output channel numbers of the loudspeakers, with three or more consecutive channels shortened to a range, e.g. '1-4, 7, 9'. */
    static juce::String getChannelNumbersString (ReferenceCountedDecoder& decoderToDescribe)
    {
        auto& routing = decoderToDescribe.getRoutingArrayReference();
        juce::StringArray channels;

        for (int start = 0; start < routing.size();)
        {
            int end = start;
            while (end + 1 < routing.size() && routing[end + 1] == routing[end] + 1)
                ++end;

            if (end - start >= 2)
                channels.add (juce::String (routing[start] + 1) + "-"
                              + juce::String (routing[end] + 1));
            else
                for (int i = start; i <= end; ++i)
                    channels.add (juce::String (routing[i] + 1));

            start = end + 1;
        }

        return channels.joinIntoString (", ");
    }

    int attributeHeight = 12;
    int valueHeight = 17;

    juce::ComboBox cbWeights;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> cbWeightsAttachment;

    juce::ComboBox cbOrder;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> cbOrderAttachment;
    int availableInputOrder = 7;

    juce::String errorText { "" };
    ReferenceCountedDecoder::Ptr decoder { nullptr };

    juce::GlyphArrangement arr;

    juce::ScopedMessageBox messageBox;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (DecoderInfoBox)
};
