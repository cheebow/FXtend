#include "Parameters.h"
#include "NumberText.h"

#include <cheebow/audio/plugin/CheckedParameter.h>

using namespace fxtend;

namespace
{
    constexpr int parameterVersion = 1;

    // The Audio Unit wrapper lists parameters by this hint first (then by a
    // hash of the ID), so parameters added later get a higher hint than every
    // parameter a released version had, and keep those in the places they had.
    //  - 2: each sample slot's Align and Anchor, both added after 0.1.4 and
    //    first released together in 0.1.5. The last version released (0.1.4)
    //    had neither, so the two kinds may share a hint.
    // Fixed here, never derived from tags or the build. A parameter added
    // after 0.1.5 needs 3.
    constexpr int alignParameterVersion = 2;
    constexpr int anchorParameterVersion = 2;

    juce::ParameterID pid (const juce::String& id, int version = parameterVersion)      { return { id, version }; }

    /** The version hint of a sample field that came after the release, or 0 for
        one that was there from the start. Later ones go after all the others. */
    int laterVersionOf (const SampleField& field)
    {
        const juce::String id (field.id);

        if (id == "align")
            return alignParameterVersion;

        if (id == "anchor")
            return anchorParameterVersion;

        return 0;
    }

    bool comesAfterRelease (const SampleField& field)
    {
        return laterVersionOf (field) != 0;
    }

    juce::StringArray splitChoices (const char* choices)
    {
        return juce::StringArray::fromTokens (choices, "|", "");
    }

    juce::NormalisableRange<float> makeRange (float min, float max, float centre)
    {
        juce::NormalisableRange<float> range (min, max);

        if (centre > min && centre < max)
            range.setSkewForCentre (centre);

        return range;
    }

    juce::String formatValue (float value, int)
    {
        const float magnitude = std::abs (value);
        return juce::String (value, magnitude >= 100.0f ? 0 : (magnitude >= 10.0f ? 1 : 2));
    }

    juce::AudioParameterFloatAttributes floatAttributes (const juce::String& unit)
    {
        return juce::AudioParameterFloatAttributes().withLabel (unit).withStringFromValueFunction (formatValue);
    }

    /** juce::AudioParameterFloat and ...Int turn any text into a number:
        "loud" is 0 and "12abc" is 12, the parameter moves there and the host
        records it as automation. These two take text for a value only when
        all of it is one (see parseParameterText). A host asking for the value
        of other text gets the current value back - the plugin formats have no
        way of saying "that is not a value" - so applying the answer changes
        nothing. Everything else about the parameters is JUCE's. */
    using CheckedFloatParameter = cheebow::audio::plugin::CheckedFloatParameter;
    using CheckedIntParameter = cheebow::audio::plugin::CheckedIntParameter;

    void setParameter (juce::AudioProcessorValueTreeState& state, const juce::String& id, float value)
    {
        if (auto* parameter = state.getParameter (id))
        {
            const float normalised = parameter->convertTo0to1 (value);

            if (std::abs (parameter->getValue() - normalised) > 1.0e-7f)
            {
                parameter->beginChangeGesture();
                parameter->setValueNotifyingHost (normalised);
                parameter->endChangeGesture();
            }
        }
    }
}

std::optional<float> parseParameterText (const juce::RangedAudioParameter& parameter, const juce::String& text)
{
    const auto value = parseValueText (text.toStdString(), parameter.getLabel().toStdString());

    if (! value.has_value())
        return std::nullopt;

    // A number outside the range means its nearest end, as it always has.
    const auto& range = parameter.getNormalisableRange();
    return range.snapToLegalValue (juce::jlimit (range.start, range.end, *value));
}

void useCheckedTextEntry (juce::Slider& slider, juce::RangedAudioParameter& parameter)
{
    // The slider compares what this returns with the value it has, and does
    // nothing at all when they are the same.
    slider.valueFromTextFunction = [&slider, &parameter] (const juce::String& text)
    {
        const auto value = parseParameterText (parameter, text);
        return value.has_value() ? (double) *value : slider.getValue();
    };
}

void useCheckedTextEntry (juce::Slider& slider, juce::AudioProcessorValueTreeState& state, const juce::String& parameterId)
{
    if (auto* parameter = state.getParameter (parameterId))
        useCheckedTextEntry (slider, *parameter);
}

juce::String ParamIDs::macro (int index)
{
    return "macro" + juce::String (index + 1);
}

juce::String ParamIDs::synthLayer (int layer, const LayerField& field)
{
    return "s" + juce::String (layer + 1) + "_" + field.id;
}

juce::String ParamIDs::sampleLayer (int slot, const SampleField& field)
{
    return "p" + juce::String (slot + 1) + "_" + field.id;
}

juce::String ParamIDs::master (const MasterField& field)
{
    return juce::String ("m_") + field.id;
}

namespace
{
    template <typename FieldType>
    std::unique_ptr<juce::RangedAudioParameter> makeFieldParameter (const juce::String& id, const juce::String& name, const FieldType& field,
                                                                    int version = parameterVersion)
    {
        using Kind = typename FieldType::Kind;
        const float defaultValue = getDefaultValue (field);

        switch (field.kind)
        {
            case Kind::toggle:
                return std::make_unique<juce::AudioParameterBool> (pid (id, version), name, defaultValue >= 0.5f);

            case Kind::choice:
                return std::make_unique<juce::AudioParameterChoice> (pid (id, version), name, splitChoices (field.choices), juce::roundToInt (defaultValue));

            case Kind::integer:
                return std::make_unique<CheckedIntParameter> (parseParameterText, pid (id, version), name, juce::roundToInt (field.min),
                                                              juce::roundToInt (field.max), juce::roundToInt (defaultValue));

            case Kind::continuous:
                break;
        }

        return std::make_unique<CheckedFloatParameter> (parseParameterText, pid (id, version), name, makeRange (field.min, field.max, field.centre),
                                                        defaultValue, floatAttributes (field.unit));
    }
}

juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout()
{
    using Float = CheckedFloatParameter;
    using Choice = juce::AudioParameterChoice;

    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    layout.add (std::make_unique<Choice> (pid (ParamIDs::fxType), "FX Type", splitChoices (fxTypeChoices), (int) FxType::riser));
    layout.add (std::make_unique<Choice> (pid (ParamIDs::lengthUnit), "Length Unit", splitChoices (lengthUnitChoices), 0));
    layout.add (std::make_unique<Float> (parseParameterText, pid (ParamIDs::lengthValue), "Length",
                                         juce::NormalisableRange<float> (0.25f, 32.0f, 0.25f), 4.0f, floatAttributes ({})));
    layout.add (std::make_unique<Choice> (pid (ParamIDs::tailMode), "Tail Mode", splitChoices (tailModeChoices), 0));
    layout.add (std::make_unique<Choice> (pid (ParamIDs::retrigger), "Retrigger", splitChoices (retriggerChoices), 0));
    layout.add (std::make_unique<Float> (parseParameterText, pid (ParamIDs::manualBpm), "Manual BPM",
                                         juce::NormalisableRange<float> (40.0f, 240.0f, 0.1f), 120.0f,
                                         floatAttributes ("BPM")));
    layout.add (std::make_unique<Float> (parseParameterText, pid (ParamIDs::masterGain), "Master Gain",
                                         juce::NormalisableRange<float> (-24.0f, 12.0f, 0.1f), 0.0f,
                                         floatAttributes ("dB")));

    for (int i = 0; i < numMacros; ++i)
        layout.add (std::make_unique<Float> (parseParameterText, pid (ParamIDs::macro (i)), "Macro " + juce::String (i + 1),
                                             juce::NormalisableRange<float> (0.0f, 1.0f), 0.5f, floatAttributes ({})));

    for (int layer = 0; layer < numSynthLayers; ++layer)
    {
        auto group = std::make_unique<juce::AudioProcessorParameterGroup> ("synth" + juce::String (layer + 1),
                                                                           "Synth " + juce::String (layer + 1), " | ");
        const juce::String prefix = "S" + juce::String (layer + 1) + " ";

        for (const auto& field : getSynthLayerFields())
            group->addChild (makeFieldParameter (ParamIDs::synthLayer (layer, field), prefix + field.name, field));

        layout.add (std::move (group));
    }

    for (int slot = 0; slot < numSampleLayers; ++slot)
    {
        auto group = std::make_unique<juce::AudioProcessorParameterGroup> ("sample" + juce::String (slot + 1),
                                                                           "Sample " + juce::String (slot + 1), " | ");
        const juce::String prefix = "P" + juce::String (slot + 1) + " ";

        for (const auto& field : getSampleLayerFields())
            if (! comesAfterRelease (field))
                group->addChild (makeFieldParameter (ParamIDs::sampleLayer (slot, field), prefix + field.name, field));

        layout.add (std::move (group));
    }

    auto masterGroup = std::make_unique<juce::AudioProcessorParameterGroup> ("master", "Master", " | ");

    for (const auto& field : getMasterFields())
        masterGroup->addChild (makeFieldParameter (ParamIDs::master (field), juce::String ("Master ") + field.name, field));

    layout.add (std::move (masterGroup));

    // Added after the first release, so it goes last: hosts that number
    // parameters by position keep the numbers they have saved.
    // The standalone app has no transport and is always "stopped", so there a
    // key press plays the whole FX; in a host the default is Gate.
    const auto stoppedDefault = juce::JUCEApplicationBase::isStandaloneApp() ? StoppedNotes::full : StoppedNotes::gate;
    layout.add (std::make_unique<Choice> (pid (ParamIDs::stoppedNotes), "Notes While Stopped",
                                          splitChoices (stoppedNotesChoices), (int) stoppedDefault));

    // Added after 0.1.4: each sample slot's Align, then each slot's Anchor
    // (P1..P4 Align, then P1..P4 Anchor). Last again, and with a higher
    // version hint, so that every parameter a released version had keeps its
    // position, in VST3 and in the Audio Unit parameter list.
    for (const auto* id : { "align", "anchor" })
        for (int slot = 0; slot < numSampleLayers; ++slot)
            for (const auto& field : getSampleLayerFields())
                if (juce::String (field.id) == id)
                    layout.add (makeFieldParameter (ParamIDs::sampleLayer (slot, field), "P" + juce::String (slot + 1) + " " + field.name,
                                                    field, laterVersionOf (field)));

    return layout;
}

ParameterReader::ParameterReader (juce::AudioProcessorValueTreeState& state)
{
    fxType = state.getRawParameterValue (ParamIDs::fxType);
    lengthUnit = state.getRawParameterValue (ParamIDs::lengthUnit);
    lengthValue = state.getRawParameterValue (ParamIDs::lengthValue);
    tailMode = state.getRawParameterValue (ParamIDs::tailMode);
    retrigger = state.getRawParameterValue (ParamIDs::retrigger);
    stoppedNotes = state.getRawParameterValue (ParamIDs::stoppedNotes);
    manualBpm = state.getRawParameterValue (ParamIDs::manualBpm);
    masterGain = state.getRawParameterValue (ParamIDs::masterGain);

    for (int i = 0; i < numMacros; ++i)
        macros[(size_t) i] = state.getRawParameterValue (ParamIDs::macro (i));

    for (int layer = 0; layer < numSynthLayers; ++layer)
        for (const auto& field : getSynthLayerFields())
            layers[(size_t) layer].push_back (state.getRawParameterValue (ParamIDs::synthLayer (layer, field)));

    for (int slot = 0; slot < numSampleLayers; ++slot)
        for (const auto& field : getSampleLayerFields())
            sampleValues[(size_t) slot].push_back (state.getRawParameterValue (ParamIDs::sampleLayer (slot, field)));

    for (const auto& field : getMasterFields())
        masterValues.push_back (state.getRawParameterValue (ParamIDs::master (field)));
}

TailMode ParameterReader::readTailMode() const noexcept
{
    return tailMode->load (std::memory_order_relaxed) >= 0.5f ? TailMode::natural : TailMode::strict;
}

void ParameterReader::read (Patch& patch, EngineSettings& settings) const noexcept
{
    const auto load = [] (const std::atomic<float>* value) { return value->load (std::memory_order_relaxed); };

    patch.fxType = (FxType) juce::jlimit (0, numFxTypes - 1, juce::roundToInt (load (fxType)));
    patch.tailMode = readTailMode();
    patch.masterGainDb = load (masterGain);

    for (size_t i = 0; i < macros.size(); ++i)
        patch.macros[i] = load (macros[i]);

    const auto fields = getSynthLayerFields();

    for (size_t layer = 0; layer < layers.size(); ++layer)
        for (size_t i = 0; i < fields.size(); ++i)
            patch.synth[layer].*(fields[i].member) = load (layers[layer][i]);

    const auto sampleFields = getSampleLayerFields();

    for (size_t slot = 0; slot < sampleValues.size(); ++slot)
        for (size_t i = 0; i < sampleFields.size(); ++i)
            patch.samples[slot].*(sampleFields[i].member) = load (sampleValues[slot][i]);

    const auto masterFields = getMasterFields();

    for (size_t i = 0; i < masterFields.size(); ++i)
        patch.master.*(masterFields[i].member) = load (masterValues[i]);

    settings.lengthUnit = (LengthUnit) juce::jlimit (0, 2, juce::roundToInt (load (lengthUnit)));
    settings.lengthValue = load (lengthValue);
    settings.retrigger = load (retrigger) >= 0.5f ? RetriggerMode::overlap : RetriggerMode::restart;
    settings.stoppedNotes = (StoppedNotes) juce::jlimit (0, 2, juce::roundToInt (load (stoppedNotes)));
    settings.manualBpm = load (manualBpm);
}

void applyPatchToParameters (juce::AudioProcessorValueTreeState& state, const Patch& patch)
{
    setParameter (state, ParamIDs::fxType, (float) (int) patch.fxType);
    setParameter (state, ParamIDs::tailMode, (float) (int) patch.tailMode);
    setParameter (state, ParamIDs::masterGain, patch.masterGainDb);

    for (int i = 0; i < numMacros; ++i)
        setParameter (state, ParamIDs::macro (i), patch.macros[(size_t) i]);

    for (int layer = 0; layer < numSynthLayers; ++layer)
        for (const auto& field : getSynthLayerFields())
            setParameter (state, ParamIDs::synthLayer (layer, field), patch.synth[(size_t) layer].*(field.member));

    for (int slot = 0; slot < numSampleLayers; ++slot)
        for (const auto& field : getSampleLayerFields())
            setParameter (state, ParamIDs::sampleLayer (slot, field), patch.samples[(size_t) slot].*(field.member));

    for (const auto& field : getMasterFields())
        setParameter (state, ParamIDs::master (field), patch.master.*(field.member));
}
