#include "PresetSerializer.h"
#include "../NumberText.h"
#include "../engine/LayerFields.h"

#include <cmath>

namespace fxtend::PresetSerializer
{

namespace
{
    constexpr const char* fxTypeIds[numFxTypes] = { "impact", "riser", "downlifter", "sweep", "clap", "subDrop" };

    juce::var pointsToVar (const CurvePoints& points)
    {
        juce::Array<juce::var> values;

        for (float point : points)
            values.add ((double) point);

        return values;
    }

    /** A JSON number that is a number: not a string that happens to read as
        one ("nan" would become NaN and pass every range check), not infinite. */
    bool isFiniteNumber (const juce::var& value) noexcept
    {
        return (value.isInt() || value.isInt64() || value.isDouble()) && std::isfinite ((double) value);
    }

    /** A curve is taken whole or not at all: the wrong number of values, or
        one that is not a finite number, leaves the curve at its default, as a
        missing curve does. */
    void pointsFromVar (const juce::var& data, CurvePoints& points)
    {
        const auto* values = data.getArray();

        if (values == nullptr || values->size() != (int) points.size())
            return;

        CurvePoints read {};

        for (size_t i = 0; i < points.size(); ++i)
        {
            const auto& value = values->getReference ((int) i);

            if (! isFiniteNumber (value))
                return;

            read[i] = juce::jlimit (0.0f, 1.0f, (float) (double) value);
        }

        points = read;
    }

    float readNumber (const juce::var& object, const juce::Identifier& key, float fallback, float min, float max)
    {
        const auto& value = object[key];

        if (value.isBool())
            return (bool) value ? 1.0f : 0.0f;

        if (value.isInt() || value.isInt64() || value.isDouble())
        {
            const auto number = (float) (double) value;
            return std::isfinite (number) ? juce::jlimit (min, max, number) : fallback;
        }

        return fallback;
    }
}

const char* getFxTypeId (FxType type) noexcept
{
    return fxTypeIds[juce::jlimit (0, numFxTypes - 1, (int) type)];
}

juce::var sampleRefToVar (const SampleRef& ref)
{
    auto* object = new juce::DynamicObject();
    object->setProperty ("id", ref.id);
    object->setProperty ("fileName", ref.fileName);
    object->setProperty ("name", ref.name);
    object->setProperty ("originalPath", ref.originalPath);
    return juce::var (object);
}

SampleRef sampleRefFromVar (const juce::var& data)
{
    SampleRef ref;

    if (data.isObject())
    {
        ref.id = data["id"].toString();
        ref.fileName = data["fileName"].toString();
        ref.name = data["name"].toString();
        ref.originalPath = data["originalPath"].toString();
    }

    return ref;
}

namespace
{
    template <typename Params, typename FieldType>
    void writeFields (juce::DynamicObject& object, const Params& params, std::span<const FieldType> fields)
    {
        for (const auto& field : fields)
        {
            const float value = params.*(field.member);

            if (field.kind == FieldType::Kind::toggle)
                object.setProperty (field.id, value >= 0.5f);
            else if (field.kind == FieldType::Kind::continuous)
                object.setProperty (field.id, (double) value);
            else
                object.setProperty (field.id, juce::roundToInt (value));
        }
    }

    template <typename Params, typename FieldType>
    void readFields (const juce::var& object, Params& params, std::span<const FieldType> fields)
    {
        for (const auto& field : fields)
            params.*(field.member) = readNumber (object, field.id, getDefaultValue (field), field.min, field.max);
    }
}

juce::var toVar (const PresetData& preset)
{
    auto* root = new juce::DynamicObject();
    juce::var result (root);

    root->setProperty ("format", formatName);
    root->setProperty ("version", currentVersion);
    root->setProperty ("name", preset.name);
    root->setProperty ("fxType", getFxTypeId (preset.patch.fxType));
    root->setProperty ("tailMode", preset.patch.tailMode == TailMode::natural ? "natural" : "strict");
    root->setProperty ("masterGainDb", (double) preset.patch.masterGainDb);

    juce::Array<juce::var> macros;

    for (float macro : preset.patch.macros)
        macros.add ((double) macro);

    root->setProperty ("macros", macros);

    juce::Array<juce::var> layers;

    for (const auto& layer : preset.patch.synth)
    {
        auto* object = new juce::DynamicObject();
        writeFields (*object, layer, getSynthLayerFields());

        object->setProperty ("ampPoints", pointsToVar (layer.ampPoints));
        object->setProperty ("pitchPoints", pointsToVar (layer.pitchPoints));
        object->setProperty ("cutoffPoints", pointsToVar (layer.cutoffPoints));
        layers.add (juce::var (object));
    }

    root->setProperty ("synth", layers);

    juce::Array<juce::var> samples;

    for (size_t slot = 0; slot < preset.patch.samples.size(); ++slot)
    {
        auto* object = new juce::DynamicObject();
        writeFields (*object, preset.patch.samples[slot], getSampleLayerFields());

        if (! preset.sampleRefs[slot].isEmpty())
            object->setProperty ("file", sampleRefToVar (preset.sampleRefs[slot]));

        samples.add (juce::var (object));
    }

    root->setProperty ("samples", samples);

    auto* master = new juce::DynamicObject();
    writeFields (*master, preset.patch.master, getMasterFields());

    root->setProperty ("master", juce::var (master));
    return result;
}

juce::String toJson (const PresetData& preset)
{
    return juce::JSON::toString (toVar (preset));
}

juce::MemoryBlock toFileBytes (const PresetData& preset)
{
    juce::MemoryOutputStream stream;
    stream.writeText (toJson (preset), false, false, "\r\n");
    return stream.getMemoryBlock();
}

juce::Result fromVar (const juce::var& data, PresetData& preset)
{
    if (! data.isObject() || data["format"].toString() != formatName)
        return juce::Result::fail ("This is not an FXtend preset.");

    if ((int) data["version"] > currentVersion)
        return juce::Result::fail ("This preset was made with a newer version of FXtend.");

    PresetData loaded;
    loaded.name = data["name"].toString();

    const auto typeId = data["fxType"].toString();

    for (int i = 0; i < numFxTypes; ++i)
        if (typeId == fxTypeIds[i])
            loaded.patch.fxType = (FxType) i;

    loaded.patch.tailMode = data["tailMode"].toString() == "natural" ? TailMode::natural : TailMode::strict;
    loaded.patch.masterGainDb = readNumber (data, "masterGainDb", 0.0f, -24.0f, 12.0f);

    if (const auto* macros = data["macros"].getArray())
        for (int i = 0; i < juce::jmin (numMacros, macros->size()); ++i)
            if (isFiniteNumber (macros->getReference (i)))      // anything else keeps the default, like a missing value
                loaded.patch.macros[(size_t) i] = juce::jlimit (0.0f, 1.0f, (float) (double) macros->getReference (i));

    if (const auto* layers = data["synth"].getArray())
    {
        for (int i = 0; i < juce::jmin (numSynthLayers, layers->size()); ++i)
        {
            const auto& object = layers->getReference (i);
            auto& layer = loaded.patch.synth[(size_t) i];

            if (! object.isObject())
                continue;

            readFields (object, layer, getSynthLayerFields());

            pointsFromVar (object["ampPoints"], layer.ampPoints);
            pointsFromVar (object["pitchPoints"], layer.pitchPoints);
            pointsFromVar (object["cutoffPoints"], layer.cutoffPoints);
        }
    }

    if (const auto* samples = data["samples"].getArray())
    {
        for (int i = 0; i < juce::jmin (numSampleLayers, samples->size()); ++i)
        {
            const auto& object = samples->getReference (i);

            if (! object.isObject())
                continue;

            readFields (object, loaded.patch.samples[(size_t) i], getSampleLayerFields());

            loaded.sampleRefs[(size_t) i] = sampleRefFromVar (object["file"]);
        }
    }

    if (const auto& master = data["master"]; master.isObject())
        readFields (master, loaded.patch.master, getMasterFields());

    preset = loaded;
    return juce::Result::ok();
}

juce::Result fromJson (const juce::String& json, PresetData& preset)
{
    // Numbers the JSON parser would overflow on are refused before it sees
    // them (see jsonHasUnsafeNumber). No preset FXtend writes has one.
    if (jsonHasUnsafeNumber (json.toStdString()))
        return juce::Result::fail ("The preset file could not be read: it contains a number that is out of range.");

    juce::var data;
    const auto result = juce::JSON::parse (json, data);

    if (result.failed())
        return juce::Result::fail ("The preset file could not be read: " + result.getErrorMessage());

    return fromVar (data, preset);
}

} // namespace fxtend::PresetSerializer
