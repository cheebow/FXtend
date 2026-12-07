// LEGACY-010 and LEGACY-011: what the host hands back as saved state.
//
//  - A state that is damaged or incomplete changes nothing: not the
//    parameters, not the curves, not the samples assigned to the slots.
//  - Every state an earlier version saved still restores, to the same values.
//  - Curve points come back as exactly the floats that were saved.
//  - States are restored and saved from any thread, also at the same time.
#include "FileTestSupport.h"
#include "NumberText.h"
#include "engine/FxTemplates.h"
#include "preset/FactoryPresets.h"
#include "preset/PresetSerializer.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <cfloat>
#include <clocale>
#include <cmath>
#include <limits>
#include <random>
#include <thread>

using namespace fxtend;
using namespace fxtest;

// Values are compared exactly on purpose: these tests are about getting the very same number back.
JUCE_BEGIN_IGNORE_WARNINGS_GCC_LIKE ("-Wfloat-equal")

namespace
{
    using Xml = std::unique_ptr<juce::XmlElement>;

    Xml stateXml (FXtendAudioProcessor& processor)
    {
        juce::MemoryBlock state;
        processor.getStateInformation (state);
        auto xml = juce::AudioProcessor::getXmlFromBinary (state.getData(), (int) state.getSize());
        REQUIRE (xml != nullptr);
        return xml;
    }

    juce::MemoryBlock toBinary (const juce::XmlElement& xml)
    {
        juce::MemoryBlock state;
        juce::AudioProcessor::copyXmlToBinary (xml, state);
        return state;
    }

    void restore (FXtendAudioProcessor& processor, const juce::XmlElement& xml)
    {
        const auto state = toBinary (xml);
        processor.setStateInformation (state.getData(), (int) state.getSize());
    }

    juce::XmlElement* parameterElement (juce::XmlElement& xml, const juce::String& id)
    {
        for (auto* child : xml.getChildWithTagNameIterator ("PARAM"))
            if (child->getStringAttribute ("id") == id)
                return child;

        return nullptr;
    }

    /** A sound nobody would mistake for a default: a preset, hand-drawn curves,
        moved parameters and two samples. */
    void makeDistinctSound (FXtendAudioProcessor& processor, const juce::File& sampleFile)
    {
        REQUIRE (processor.loadPreset (processor.getPresetManager().indexOf ("Whoosh 02 Wide Resonant")).wasOk());

        Patch patch = processor.getCurrentPatch();
        patch.synth[0].ampPoints = { 0.9f, 0.1f, 0.8f, 0.2f };
        patch.synth[1].pitchPoints = { 0.25f, 0.5f, 0.125f, 0.75f };
        patch.synth[3].cutoffPoints = { 1.0f, 0.0f, 1.0f, 0.0f };
        patch.macros = { 0.15f, 0.35f, 0.65f, 0.85f };

        // (Not Stretch: that is rendered in the background, and a test that
        // compares audio would depend on when it is ready.)
        patch.samples[1].enabled = 1.0f;
        patch.samples[1].mode = (float) (int) SampleMode::resample;
        patch.samples[3].enabled = 1.0f;
        patch.samples[3].mode = (float) (int) SampleMode::oneShot;
        processor.setCurrentPatch (patch);
        setParameter (processor, ParamIDs::lengthValue, 3.0f);

        REQUIRE (processor.loadSample (1, sampleFile).wasOk());
        REQUIRE (processor.loadSample (3, sampleFile).wasOk());
    }

    /** Plays one note without preparing again, as a host that is already running does. */
    std::vector<float> playOn (FXtendAudioProcessor& processor, FakePlayHead& playHead, int blockSize, int numBlocks)
    {
        std::vector<float> output;
        juce::AudioBuffer<float> buffer (2, blockSize);
        processor.setPlayHead (&playHead);

        for (int block = 0; block < numBlocks; ++block)
        {
            juce::MidiBuffer midi;

            if (block == 0)
                midi.addEvent (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100), 0);

            buffer.clear();
            processor.processBlock (buffer, midi);

            for (int channel = 0; channel < 2; ++channel)
                output.insert (output.end(), buffer.getReadPointer (channel), buffer.getReadPointer (channel) + blockSize);

            playHead.ppq += blockSize * playHead.bpm / (60.0 * 48000.0);
        }

        processor.setPlayHead (nullptr);
        return output;
    }

    /** describeSound without the exact bits of the parameters. JUCE leaves a
        parameter alone when the restored value is within a rounding error of
        the one it has, so the last bit of a restored parameter depends on
        what was loaded before - in every version. What is displayed, the
        curves, the samples and the name do not. */
    juce::String describeLoosely (FXtendAudioProcessor& processor)
    {
        juce::StringArray lines;

        for (const auto& line : juce::StringArray::fromLines (describeSound (processor)))
            lines.add (line.contains (" = ") ? line.upToFirstOccurrenceOf (" = ", true, false) + line.fromFirstOccurrenceOf (" = ", false, false).substring (9)
                                             : line);

        return lines.joinIntoString ("\n");
    }

    juce::File fixtureFolder()
    {
        return juce::File (FXTEND_TEST_FIXTURES_DIR);
    }
}

TEST_CASE ("A damaged or incomplete state changes nothing at all", "[statesafety]")
{
    juce::ScopedJuceInitialiser_GUI gui;
    TempStorage storage;
    const auto sampleFile = storage.root.getChildFile ("source/tone.wav");
    writeSineFile (sampleFile, 1.0, 440.0);

    // `twin` is set up the same way and left alone: what the other must still
    // be, and sound like, after everything below.
    FXtendAudioProcessor processor (storage.root), twin (storage.root);
    makeDistinctSound (processor, sampleFile);
    makeDistinctSound (twin, sampleFile);

    // Another sound's state, to be damaged in every way below.
    FXtendAudioProcessor other (storage.root);
    REQUIRE (other.loadPreset (other.getPresetManager().indexOf ("Impact 09 Cinematic")).wasOk());
    REQUIRE (other.loadSample (0, sampleFile).wasOk());
    REQUIRE (other.loadSample (1, sampleFile).wasOk());

    struct Damage
    {
        const char* name;
        std::function<void (juce::XmlElement&)> apply;
    };

    const auto extraOf = [] (juce::XmlElement& xml) { auto* extra = xml.getChildByName ("Extra"); REQUIRE (extra != nullptr); return extra; };
    const auto firstSample = [&] (juce::XmlElement& xml) { auto* sample = extraOf (xml)->getChildByName ("Sample"); REQUIRE (sample != nullptr); return sample; };
    const auto setValue = [] (const char* id, const char* value)
    {
        return [id, value] (juce::XmlElement& xml) { auto* p = parameterElement (xml, id); REQUIRE (p != nullptr); p->setAttribute ("value", value); };
    };
    const auto setCurve = [extraOf] (const char* value)
    {
        return [extraOf, value] (juce::XmlElement& xml) { extraOf (xml)->setAttribute ("s2_pitchPoints", value); };
    };

    std::vector<Damage> damages {
        { "the curves and sample references are gone (the case that used to reset them)",
          [extraOf] (juce::XmlElement& xml) { xml.removeChildElement (extraOf (xml), true); } },
        { "they are there twice", [extraOf] (juce::XmlElement& xml) { xml.addChildElement (new juce::XmlElement (*extraOf (xml))); } },
        { "one curve is missing", [extraOf] (juce::XmlElement& xml) { extraOf (xml)->removeAttribute ("s3_ampPoints"); } },
        { "a curve has too few values", setCurve ("0.1 0.2 0.3") },
        { "a curve has too many values", setCurve ("0.1 0.2 0.3 0.4 0.5") },
        { "a curve is empty", setCurve ("") },
        { "a curve value is a word", setCurve ("0.1 loud 0.3 0.4") },
        { "a curve value has something after the number", setCurve ("0.1 0.2x 0.3 0.4") },
        { "a curve value uses a comma", setCurve ("0,1 0.2 0.3 0.4") },
        { "a curve has two spaces in a row", setCurve ("0.1  0.2 0.3 0.4") },
        { "a curve value is nan", setCurve ("0.1 nan 0.3 0.4") },
        { "a curve value is inf", setCurve ("0.1 inf 0.3 0.4") },
        { "a curve value is hexadecimal", setCurve ("0.1 0x1p-2 0.3 0.4") },
        { "a curve value is beyond any double", setCurve ("0.1 1e999 0.3 0.4") },
        { "a curve value has an exponent that overflows an int", setCurve ("0.1 1e4294967296 0.3 0.4") },
        { "a curve value is zero with an absurd exponent", setCurve ("0.1 0e4294967296 0.3 0.4") },
        { "a parameter value is a word", setValue ("macro2", "loud") },
        { "a parameter value has something after the number", setValue ("macro2", "0.5abc") },
        { "a parameter value is empty", setValue ("macro2", "") },
        { "a parameter value is infinity", setValue ("macro2", "inf") },
        { "a parameter value is beyond any float", setValue ("macro2", "1e39") },
        { "a parameter value has an exponent that overflows an int", setValue ("macro2", "1e4294967296") },
        { "a parameter value has a negative exponent that overflows an int", setValue ("macro2", "1e-4294967296") },
        { "a parameter is missing", [] (juce::XmlElement& xml) { xml.removeChildElement (parameterElement (xml, "m_reverbMix"), true); } },
        { "every parameter is missing", [] (juce::XmlElement& xml) { xml.deleteAllChildElementsWithTagName ("PARAM"); } },
        { "a parameter is there twice",
          [] (juce::XmlElement& xml) { auto* copy = new juce::XmlElement (*parameterElement (xml, "macro1")); copy->setAttribute ("value", "0.99"); xml.addChildElement (copy); } },
        { "two samples claim the same slot", [firstSample] (juce::XmlElement& xml) { firstSample (xml)->setAttribute ("slot", "1"); } },
        { "a sample slot is a word", [firstSample] (juce::XmlElement& xml) { firstSample (xml)->setAttribute ("slot", "first"); } },
        { "a sample slot is a fraction", [firstSample] (juce::XmlElement& xml) { firstSample (xml)->setAttribute ("slot", "0.5"); } },
        { "a sample slot does not exist", [firstSample] (juce::XmlElement& xml) { firstSample (xml)->setAttribute ("slot", "7"); } },
        { "a sample slot is negative", [firstSample] (juce::XmlElement& xml) { firstSample (xml)->setAttribute ("slot", "-1"); } },
        { "a sample slot is missing", [firstSample] (juce::XmlElement& xml) { firstSample (xml)->removeAttribute ("slot"); } },
        { "a sample has no id", [firstSample] (juce::XmlElement& xml) { firstSample (xml)->setAttribute ("id", ""); } },
        { "it is another plugin's state", [] (juce::XmlElement& xml) { xml.setTagName ("SomebodyElse"); } },

        // R-2: the APVTS takes any child with a parameter's id for that
        // parameter - the curve element too, which comes last and so would win.
        { "the curve element poses as a parameter",
          [extraOf] (juce::XmlElement& xml) { extraOf (xml)->setAttribute ("id", "masterGain"); extraOf (xml)->setAttribute ("value", "6.0"); } },
        { "the curve element poses as a parameter with an absurd exponent",
          [extraOf] (juce::XmlElement& xml) { extraOf (xml)->setAttribute ("id", "macro1"); extraOf (xml)->setAttribute ("value", "1e99999999999"); } },
        { "the curve element poses as a parameter that is not a number",
          [extraOf] (juce::XmlElement& xml) { extraOf (xml)->setAttribute ("id", "macro2"); extraOf (xml)->setAttribute ("value", "nan"); } },
        { "an element of another kind poses as a parameter with a value that is not a number",
          [] (juce::XmlElement& xml) { auto* added = xml.createNewChildElement ("Whatever"); added->setAttribute ("id", "macro3"); added->setAttribute ("value", "loud"); } },
    };

    const auto before = describeSound (processor);
    REQUIRE (describeSound (twin) == before);
    FakePlayHead playHead;
    REQUIRE (playNote (processor, playHead, 512, 24000).left == playNote (twin, playHead, 512, 24000).left);

    for (const auto& damage : damages)
    {
        INFO (damage.name);

        auto xml = stateXml (other);
        damage.apply (*xml);
        restore (processor, *xml);

        REQUIRE (describeSound (processor) == before);
        REQUIRE (processor.getSampleInfo (1).loaded);
        REQUIRE (processor.getSampleInfo (3).loaded);

        // The user is told, once.
        REQUIRE (processor.takeStateRejection().contains ("current sound was kept"));
        REQUIRE (processor.takeStateRejection().isEmpty());
    }

    // Data that is not a state at all: nothing, cut short, random.
    {
        const auto good = toBinary (*stateXml (other));
        processor.setStateInformation (nullptr, 0);
        processor.setStateInformation (good.getData(), (int) good.getSize() / 2);
        processor.setStateInformation (good.getData(), 9);

        juce::Random random (1234);
        juce::MemoryBlock noise (4096);

        for (int round = 0; round < 50; ++round)
        {
            for (size_t i = 0; i < noise.getSize(); ++i)
                noise[i] = (char) random.nextInt (256);

            // Half of them with the real header in front of the noise.
            if (round % 2 == 0)
                noise.copyFrom (good.getData(), 0, 8);

            processor.setStateInformation (noise.getData(), (int) noise.getSize());
        }

        REQUIRE (describeSound (processor) == before);
        REQUIRE (processor.takeStateRejection().contains ("current sound was kept"));
    }

    // And it plays exactly what the instance that was left alone plays.
    const auto played = playNote (processor, playHead, 512, 24000);
    REQUIRE (played.lastAudible > 0);
    REQUIRE (played.left == playNote (twin, playHead, 512, 24000).left);

    // The undamaged state does restore: the damage was what was refused.
    restore (processor, *stateXml (other));
    REQUIRE (describeLoosely (processor) == describeLoosely (other));
    REQUIRE (processor.takeStateRejection().isEmpty());
}

TEST_CASE ("What is not damage is still accepted, as before", "[statesafety]")
{
    juce::ScopedJuceInitialiser_GUI gui;
    TempStorage storage;
    FXtendAudioProcessor source (storage.root), processor (storage.root);
    REQUIRE (source.loadPreset (source.getPresetManager().indexOf ("Riser 02 Tonal")).wasOk());
    setParameter (source, ParamIDs::stoppedNotes, (float) (int) StoppedNotes::off);

    SECTION ("A parameter a later version added is not in older projects: it gets its default")
    {
        auto xml = stateXml (source);
        xml->removeChildElement (parameterElement (*xml, ParamIDs::stoppedNotes), true);

        setParameter (processor, ParamIDs::stoppedNotes, (float) (int) StoppedNotes::full);
        restore (processor, *xml);

        REQUIRE (processor.takeStateRejection().isEmpty());
        REQUIRE (processor.getCurrentPresetName() == "Riser 02 Tonal");
        REQUIRE (processor.getCurrentSettings().stoppedNotes == StoppedNotes::gate);        // the default in a host
        REQUIRE (processor.getCurrentPatch().fxType == source.getCurrentPatch().fxType);
    }

    SECTION ("A sample slot's Align, added after 0.1.3, is not in older projects: it gets its default")
    {
        const auto* alignField = &getSampleLayerFields()[0];

        for (const auto& field : getSampleLayerFields())
            if (juce::String (field.id) == "align")
                alignField = &field;

        auto xml = stateXml (source);

        for (int slot = 0; slot < numSampleLayers; ++slot)
            xml->removeChildElement (parameterElement (*xml, ParamIDs::sampleLayer (slot, *alignField)), true);

        setParameter (processor, ParamIDs::sampleLayer (2, *alignField), 1.0f);
        restore (processor, *xml);

        REQUIRE (processor.takeStateRejection().isEmpty());
        REQUIRE (processor.getCurrentPresetName() == "Riser 02 Tonal");
        REQUIRE_FALSE (processor.getCurrentPatch().samples[2].isEndAligned());
    }

    SECTION ("A sample slot's Anchor, added in 0.1.5, is not in older projects: it gets its default")
    {
        const auto* anchorField = &getSampleLayerFields()[0];

        for (const auto& field : getSampleLayerFields())
            if (juce::String (field.id) == "anchor")
                anchorField = &field;

        // A project from a build with Align but without Anchor, and one from
        // before both: neither is refused, and every Anchor is at the end.
        for (const bool withoutAlign : { false, true })
        {
            INFO ("without Align too: " << (int) withoutAlign);
            auto xml = stateXml (source);

            for (int slot = 0; slot < numSampleLayers; ++slot)
            {
                xml->removeChildElement (parameterElement (*xml, ParamIDs::sampleLayer (slot, *anchorField)), true);

                if (withoutAlign)
                    for (const auto& field : getSampleLayerFields())
                        if (juce::String (field.id) == "align")
                            xml->removeChildElement (parameterElement (*xml, ParamIDs::sampleLayer (slot, field)), true);
            }

            setParameter (processor, ParamIDs::sampleLayer (1, *anchorField), 0.25f);
            restore (processor, *xml);

            REQUIRE (processor.takeStateRejection().isEmpty());
            REQUIRE (processor.getCurrentPresetName() == "Riser 02 Tonal");

            for (const auto& params : processor.getCurrentPatch().samples)
                REQUIRE (params.anchor == 1.0f);
        }
    }

    SECTION ("A parameter saved without a value means its default (0.1.3 saves the one it added like this)")
    {
        auto xml = stateXml (source);
        parameterElement (*xml, ParamIDs::stoppedNotes)->removeAttribute ("value");

        setParameter (processor, ParamIDs::stoppedNotes, (float) (int) StoppedNotes::off);
        restore (processor, *xml);

        REQUIRE (processor.takeStateRejection() == juce::String());
        REQUIRE (processor.getCurrentPresetName() == "Riser 02 Tonal");
        REQUIRE (processor.getCurrentSettings().stoppedNotes == StoppedNotes::gate);        // the default in a host
    }

    SECTION ("The curve element may carry an id that is no parameter's (a later version's business)")
    {
        auto xml = stateXml (source);
        xml->getChildByName ("Extra")->setAttribute ("id", "notAParameter");
        restore (processor, *xml);
        REQUIRE (processor.takeStateRejection() == juce::String());
        REQUIRE (describeLoosely (processor) == describeLoosely (source));
    }

    SECTION ("Things a newer version might add are ignored")
    {
        auto xml = stateXml (source);
        auto* unknownParameter = xml->createNewChildElement ("PARAM");
        unknownParameter->setAttribute ("id", "somethingNew");
        unknownParameter->setAttribute ("value", "not even a number");
        xml->createNewChildElement ("Future")->setAttribute ("anything", "at all");
        xml->getChildByName ("Extra")->setAttribute ("newSetting", "x");
        xml->getChildByName ("Extra")->createNewChildElement ("NewThing");

        restore (processor, *xml);
        REQUIRE (processor.takeStateRejection().isEmpty());
        REQUIRE (describeSound (processor) == describeSound (source));
    }

    SECTION ("Numbers outside a parameter's range are numbers: they mean the nearest end")
    {
        auto xml = stateXml (source);
        parameterElement (*xml, "macro1")->setAttribute ("value", "999");
        parameterElement (*xml, "macro2")->setAttribute ("value", "-3.5e2");
        parameterElement (*xml, "macro3")->setAttribute ("value", "+0.25");
        xml->getChildByName ("Extra")->setAttribute ("s1_ampPoints", "-1 0.5 2 1e-3");

        restore (processor, *xml);
        REQUIRE (processor.takeStateRejection().isEmpty());

        const auto patch = processor.getCurrentPatch();
        REQUIRE (patch.macros[0] == 1.0f);
        REQUIRE (patch.macros[1] == 0.0f);
        REQUIRE (patch.macros[2] == 0.25f);
        REQUIRE (patch.synth[0].ampPoints == CurvePoints { 0.0f, 0.5f, 1.0f, 0.001f });
    }

    SECTION ("A sample that cannot be found is kept as a reference and shown as missing")
    {
        auto xml = stateXml (source);
        auto* sample = xml->getChildByName ("Extra")->createNewChildElement ("Sample");
        sample->setAttribute ("slot", "2");
        sample->setAttribute ("id", juce::String::repeatedString ("ab", 32));
        sample->setAttribute ("fileName", juce::String::repeatedString ("ab", 32) + ".wav");
        sample->setAttribute ("name", "gone.wav");
        sample->setAttribute ("originalPath", "/nowhere/gone.wav");

        restore (processor, *xml);
        REQUIRE (processor.takeStateRejection().isEmpty());
        REQUIRE (processor.getSampleInfo (2).missing);
        REQUIRE (processor.getSampleInfo (2).ref.name == "gone.wav");
    }
}

namespace
{
    // The 0.1.0 fixtures were recorded on arm64. Built for x86_64 (Intel Macs,
    // and Rosetta 2), two lines come out differently, and only these two are
    // allowed there; arm64 still has to match every bit and every character
    // (CheebowAudioKit docs/FXTEND_RELEASE_CANDIDATE_REPORT.md section 4.2,
    // docs/FXTEND_POSTINSTALL_REPORT.md section 1):
    //  - s2_baseHz: JUCE's range conversion rounds the normalised value one unit
    //    in the last place differently (3eb16cf3 instead of 3eb16cf4: 55.0 Hz
    //    either way).
    //  - s1_level: the same bits (0 dB), shown as "0.00" instead of "-0.00".
   #if defined (__x86_64__)
    constexpr bool allowKnownX86Rounding = true;
   #else
    constexpr bool allowKnownX86Rounding = false;
   #endif

    /** A line of describeSound() for a sample slot's Align or Anchor, which 0.1.0 did not have. */
    bool isAlignLine (const juce::String& line)
    {
        for (const auto& field : getSampleLayerFields())
            if (juce::String (field.id) == "align" || juce::String (field.id) == "anchor")
                for (int slot = 0; slot < numSampleLayers; ++slot)
                    if (line.startsWith (ParamIDs::sampleLayer (slot, field) + " "))
                        return true;

        return false;
    }

    /** Whether two describeSound() lines are s1_level with the same bits, one shown as "-0.00" and the other as "0.00". */
    bool isKnownX86ZeroSign (const juce::String& actual, const juce::String& expected)
    {
        const juce::String prefix = "s1_level = ";

        if (! actual.startsWith (prefix) || ! expected.startsWith (prefix))
            return false;

        const auto a = actual.substring (prefix.length());
        const auto e = expected.substring (prefix.length());

        if (a.length() < 10 || e.length() < 10 || a[8] != ' ' || e[8] != ' ' || a.substring (0, 8) != e.substring (0, 8))
            return false;

        const auto aText = a.substring (9), eText = e.substring (9);
        return (aText == "0.00" && eText == "-0.00") || (aText == "-0.00" && eText == "0.00");
    }

    /** Whether two describeSound() lines are s2_baseHz with float bits one apart and the same text. */
    bool isKnownX86Rounding (const juce::String& actual, const juce::String& expected)
    {
        const juce::String prefix = juce::String ("s2_baseHz") + " = ";

        if (! actual.startsWith (prefix) || ! expected.startsWith (prefix))
            return false;

        const auto a = actual.substring (prefix.length());
        const auto e = expected.substring (prefix.length());

        // "<8 hex digits> <text>": the text has to be the same, only the bits may move.
        if (a.length() < 10 || e.length() < 10 || a[8] != ' ' || e[8] != ' ' || a.substring (9) != e.substring (9))
            return false;

        const auto aHex = a.substring (0, 8), eHex = e.substring (0, 8);

        if (! aHex.containsOnly ("0123456789abcdef") || ! eHex.containsOnly ("0123456789abcdef"))
            return false;

        const auto aBits = (juce::int64) (juce::uint32) aHex.getHexValue32();
        const auto eBits = (juce::int64) (juce::uint32) eHex.getHexValue32();
        return std::abs (aBits - eBits) == 1;
    }

    /** Every line that differs, in order. Lines are compared exactly, except the
        two known x86_64 differences when allowRounding is set. */
    juce::StringArray soundDifferences (const juce::StringArray& actual, const juce::StringArray& expected, bool allowRounding)
    {
        juce::StringArray out;

        if (actual.size() != expected.size())
            out.add (juce::String (actual.size()) + " lines instead of " + juce::String (expected.size()));

        for (int line = 0; line < std::min (actual.size(), expected.size()); ++line)
            if (actual[line] != expected[line]
                && ! (allowRounding && (isKnownX86Rounding (actual[line], expected[line]) || isKnownX86ZeroSign (actual[line], expected[line]))))
                out.add ("line " + juce::String (line + 1) + ": \"" + actual[line] + "\" instead of \"" + expected[line] + "\"");

        return out;
    }
}

TEST_CASE ("The 0.1.0 state comparison allows only the known x86_64 differences", "[statesafety][compatibility]")
{
    const juce::String base = juce::String ("s2_baseHz") + " = ";
    const juce::StringArray expected { "preset name: Test", "masterGain = 3f2aaaab 0.00", base + "3eb16cf4 55.0", "curve 0/0: 00000000 3f800000",
                                       "s1_level = 3f000000 -0.00" };

    const auto with = [&] (int line, const juce::String& text)
    {
        auto copy = expected;
        copy.set (line, text);
        return copy;
    };

    // The same lines: nothing, in both modes.
    REQUIRE (soundDifferences (expected, expected, false).isEmpty());
    REQUIRE (soundDifferences (expected, expected, true).isEmpty());

    // The observed x86_64 difference: allowed only in the x86_64 mode, in either direction.
    REQUIRE (soundDifferences (with (2, base + "3eb16cf3 55.0"), expected, true).isEmpty());
    REQUIRE (soundDifferences (with (2, base + "3eb16cf5 55.0"), expected, true).isEmpty());
    REQUIRE (soundDifferences (with (2, base + "3eb16cf3 55.0"), expected, false).size() == 1);

    // Out of range, or anything else about the line: found.
    REQUIRE (soundDifferences (with (2, base + "3eb16cf2 55.0"), expected, true).size() == 1);
    REQUIRE (soundDifferences (with (2, base + "3eb16d04 55.0"), expected, true).size() == 1);
    REQUIRE (soundDifferences (with (2, base + "3eb16cf3 55.1"), expected, true).size() == 1);
    REQUIRE (soundDifferences (with (2, base + "3eb16cf3 55.0 "), expected, true).size() == 1);
    REQUIRE (soundDifferences (with (2, base + "3EB16CF3 55.0"), expected, true).size() == 1);
    REQUIRE (soundDifferences (with (2, base + "3eb16cf 55.0"), expected, true).size() == 1);

    // One unit in the last place of any other parameter, or of a curve point: found.
    REQUIRE (soundDifferences (with (1, "masterGain = 3f2aaaac 0.00"), expected, true).size() == 1);
    REQUIRE (soundDifferences (with (3, "curve 0/0: 00000000 3f800001"), expected, true).size() == 1);
    REQUIRE (soundDifferences (with (2, juce::String ("s2_baseHz") + "x = 3eb16cf3 55.0"), expected, true).size() == 1);

    // A missing or added line: found, and the lines still compared are reported too.
    auto shorter = expected;
    shorter.remove (shorter.size() - 1);
    REQUIRE (soundDifferences (shorter, expected, true).size() == 1);
    auto longer = expected;
    longer.add ("sample 0: id= file= name= loaded=0 missing=0");
    REQUIRE (soundDifferences (longer, expected, true).size() == 1);
    REQUIRE (soundDifferences (with (1, "masterGain = 3f2aaaac 0.00"), longer, true).size() == 2);

    // s1_level: only the sign of a zero, with the same bits, and only in the x86_64 mode.
    REQUIRE (soundDifferences (with (4, "s1_level = 3f000000 0.00"), expected, true).isEmpty());
    REQUIRE (soundDifferences (with (4, "s1_level = 3f000000 0.00"), expected, false).size() == 1);
    REQUIRE (soundDifferences (with (4, "s1_level = 3f000001 0.00"), expected, true).size() == 1);
    REQUIRE (soundDifferences (with (4, "s1_level = 3f000001 -0.00"), expected, true).size() == 1);
    REQUIRE (soundDifferences (with (4, "s1_level = 3f000000 0.01"), expected, true).size() == 1);
    REQUIRE (soundDifferences (with (4, "s1_level = 3f000000 -0.01"), expected, true).size() == 1);
    REQUIRE (soundDifferences (with (4, "s1_level = 3f000000 +0.00"), expected, true).size() == 1);
    REQUIRE (soundDifferences (with (4, "s2_level = 3f000000 0.00"), with (4, "s2_level = 3f000000 -0.00"), true).size() == 1);
    REQUIRE (soundDifferences (with (1, "masterGain = 3f2aaaab -0.00"), expected, true).size() == 1);

    // Several differences are all reported, not only the first.
    auto several = with (1, "masterGain = 3f2aaaac 0.00");
    several.set (3, "curve 0/0: 00000000 3f800001");
    REQUIRE (soundDifferences (several, expected, true).size() == 2);
}

TEST_CASE ("States saved by FXtend 0.1.0 restore to exactly what 0.1.0 made of them", "[statesafety][compatibility]")
{
    juce::ScopedJuceInitialiser_GUI gui;
    const auto folder = fixtureFolder().getChildFile ("v0.1.0");
    REQUIRE (folder.isDirectory());

    TempStorage storage;

    // The sample the last fixture refers to: the same 3 s sine, which the
    // managed folder knows by the hash of its contents.
    const auto tone = storage.root.getChildFile ("source/tone.wav");
    writeSineFile (tone, 3.0, 440.0);

    {
        FXtendAudioProcessor importer (storage.root);
        REQUIRE (importer.loadSample (0, tone).wasOk());
        REQUIRE (importer.getSampleInfo (0).ref.id == "6bdd73806f42b948779f36dc62ac087161cd76c50d396d4fc5afb6dbcb01af6e");
    }

    for (int number = 0; number < 5; ++number)
    {
        INFO ("state-" << number);
        juce::MemoryBlock state;
        REQUIRE (folder.getChildFile ("state-" + juce::String (number) + ".bin").loadFileAsData (state));
        const auto expected = juce::StringArray::fromLines (folder.getChildFile ("state-" + juce::String (number) + ".txt").loadFileAsString().trimEnd());
        REQUIRE (expected.size() > 250);

        FXtendAudioProcessor processor (storage.root);
        const auto stoppedBefore = processor.getCurrentSettings().stoppedNotes;
        processor.setStateInformation (state.getData(), (int) state.getSize());
        REQUIRE (processor.takeStateRejection().isEmpty());

        // Line by line what 0.1.0 itself restored: the same bits in every
        // parameter and curve point, the same samples. The lines 0.1.0 does
        // not have are the parameters that did not exist yet.
        auto actual = juce::StringArray::fromLines (describeSound (processor).trimEnd());

        for (int line = actual.size(); --line >= 0;)
            if (actual[line].startsWith (juce::String (ParamIDs::stoppedNotes) + " ") || isAlignLine (actual[line]))
                actual.remove (line);

        for (const auto& params : processor.getCurrentPatch().samples)
        {
            REQUIRE_FALSE (params.isEndAligned());          // added later: Start, as 0.1.0 played them
            REQUIRE (params.anchor == 1.0f);                // added later: the end of the file, no anchor
        }

        // Every line, also after a difference, so that a failure lists them all.
        const auto differences = soundDifferences (actual, expected, allowKnownX86Rounding);
        INFO (differences.joinIntoString ("\n"));
        REQUIRE (differences.isEmpty());

        REQUIRE (processor.getCurrentSettings().stoppedNotes == stoppedBefore);

        // Saved by this version and restored again, it is still the same sound.
        juce::MemoryBlock resaved;
        processor.getStateInformation (resaved);
        FXtendAudioProcessor again (storage.root);
        again.setStateInformation (resaved.getData(), (int) resaved.getSize());
        REQUIRE (again.takeStateRejection() == juce::String());

        const auto first = juce::StringArray::fromLines (describeSound (processor));
        const auto second = juce::StringArray::fromLines (describeSound (again));

        // (Parameters pass through JUCE's own text form, which can move a
        // value by one unit in the last place: unchanged from every version.
        // Curves and samples are FXtend's and come back exactly.)
        for (int line = 0; line < first.size(); ++line)
            if (first[line].startsWith ("curve") || first[line].startsWith ("sample") || first[line].startsWith ("preset"))
                REQUIRE (second[line] == first[line]);
    }
}

TEST_CASE ("Curve points are saved so that exactly the same floats come back", "[statesafety][curves]")
{
    juce::ScopedJuceInitialiser_GUI gui;
    TempStorage storage;

    // In [0, 1], where curve points live: ordinary values, the ends, values
    // that nine decimal places lose (1e-10 used to come back as 0), the
    // smallest floats there are, and neighbours of round numbers.
    std::vector<float> values { 0.0f, 1.0f, 0.5f, 0.25f, 0.1f, 1.0f / 3.0f, 2.0f / 3.0f, 0.123456789f, 0.999999f,
                                1.0e-10f, 1.0e-7f, 3.3e-9f, 1.0e-20f, 1.0e-38f, FLT_MIN, 1.0e-45f, 1.17e-39f,
                                std::nextafter (0.0f, 1.0f), std::nextafter (1.0f, 0.0f), std::nextafter (0.5f, 1.0f),
                                std::nextafter (0.1f, 0.0f), 0.000123f, 0.007f, 1.0e-5f, 9.99999e-5f };

    std::mt19937 random (20261130);

    for (int i = 0; i < 400; ++i)
    {
        // Every magnitude, not only the ones near 1.
        const float mantissa = std::uniform_real_distribution<float> (0.5f, 1.0f) (random);
        values.push_back (std::ldexp (mantissa, -std::uniform_int_distribution<int> (0, 148) (random)));
    }

    while (values.size() % 4 != 0)
        values.push_back (0.0f);

    const auto roundTrip = [&]
    {
        for (size_t start = 0; start < values.size(); start += 12)
        {
            FXtendAudioProcessor processor (storage.root);
            Patch patch = processor.getCurrentPatch();

            const auto fill = [&] (CurvePoints& points, size_t from)
            {
                for (size_t i = 0; i < 4; ++i)
                    points[i] = values[(from + i) % values.size()];
            };

            fill (patch.synth[0].ampPoints, start);
            fill (patch.synth[1].pitchPoints, start + 4);
            fill (patch.synth[3].cutoffPoints, start + 8);
            processor.setCurrentPatch (patch);

            const auto xml = stateXml (processor);

            // The saved text is values separated by single spaces, as ever,
            // with '.' for the decimal point whatever the locale is.
            const auto text = xml->getChildByName ("Extra")->getStringAttribute ("s1_ampPoints");
            INFO (text);
            REQUIRE_FALSE (text.containsChar (','));
            const auto tokens = juce::StringArray::fromTokens (text, " ", "");
            REQUIRE (tokens.size() == 4);

            for (int i = 0; i < 4; ++i)
            {
                // How every earlier version reads a value: it gets the same float.
                REQUIRE (exact (tokens[i].getFloatValue()) == exact (patch.synth[0].ampPoints[(size_t) i]));
                REQUIRE (parseDecimalFloat (tokens[i].toStdString()).has_value());
            }

            FXtendAudioProcessor restored (storage.root);
            restore (restored, *xml);
            const auto back = restored.getCurrentPatch();

            for (size_t i = 0; i < 4; ++i)
            {
                REQUIRE (exact (back.synth[0].ampPoints[i]) == exact (patch.synth[0].ampPoints[i]));
                REQUIRE (exact (back.synth[1].pitchPoints[i]) == exact (patch.synth[1].pitchPoints[i]));
                REQUIRE (exact (back.synth[3].cutoffPoints[i]) == exact (patch.synth[3].cutoffPoints[i]));
            }
        }
    };

    SECTION ("In the C locale")
    {
        roundTrip();
    }

    SECTION ("In a locale that writes 0,5 for a half")
    {
        const std::string previous = std::setlocale (LC_ALL, nullptr);
        const char* german = std::setlocale (LC_ALL, "de_DE.UTF-8");

        if (german == nullptr)
        {
            WARN ("the locale de_DE.UTF-8 is not installed: not checked");
        }
        else
        {
            char buffer[32];
            std::snprintf (buffer, sizeof (buffer), "%.1f", 0.5);
            REQUIRE (std::string (buffer) == "0,5");        // the locale is in effect
            roundTrip();
        }

        std::setlocale (LC_ALL, previous.c_str());
    }

    SECTION ("The old form - nine decimal places - reads as it always did")
    {
        FXtendAudioProcessor processor (storage.root);
        auto xml = stateXml (processor);
        xml->getChildByName ("Extra")->setAttribute ("s1_ampPoints", "0.000000000 0.123456791 0.500000000 1.000000000");
        xml->getChildByName ("Extra")->setAttribute ("s2_pitchPoints", "1.000000000 0.750000000 0.333333313 0.000000000");
        restore (processor, *xml);

        REQUIRE (processor.takeStateRejection().isEmpty());
        const auto patch = processor.getCurrentPatch();
        REQUIRE (exact (patch.synth[0].ampPoints[1]) == exact (0.123456789f));
        REQUIRE (exact (patch.synth[1].pitchPoints[2]) == exact (0.3333333f));
    }
}

TEST_CASE ("Numbers are read whole or not at all", "[statesafety][numbers]")
{
    for (const char* text : { "0", "1", "-1", "+1", "0.5", ".5", "5.", "1e3", "1E3", "1e+3", "1e-3", "1.5e-10", "007", "1e0003", "3.576278686523438e-7" })
    {
        INFO (text);
        REQUIRE (parseDecimal (text).has_value());
    }

    REQUIRE (*parseDecimal ("1.5e-10") == 1.5e-10);
    REQUIRE (*parseDecimal ("-0.25") == -0.25);
    REQUIRE (*parseDecimalFloat ("3.576278686523438e-7") == 3.576278686523438e-7f);

    for (const char* text : { "", " ", "abc", "1abc", "abc1", "1 ", " 1", "1,5", "1.2.3", "--1", "+-1", "1e", "1e+", "e3", ".", "-", "+",
                              "nan", "NaN", "inf", "-inf", "infinity", "0x10", "1e999", "-1e999", "1e4294967296", "1e-4294967296",
                              "0e4294967296", "1e99999", "1_000", "1'000", "\xef\xbc\x91" /* a full-width 1 */ })
    {
        INFO ("\"" << text << "\"");
        REQUIRE_FALSE (parseDecimal (text).has_value());
    }

    REQUIRE_FALSE (parseDecimalFloat ("1e39").has_value());         // a double, but no float
    REQUIRE (parseDecimal ("1e39").has_value());

    REQUIRE (*parseInteger ("3") == 3);
    REQUIRE (*parseInteger ("-1") == -1);
    REQUIRE (*parseInteger ("+2147483647") == 2147483647);

    for (const char* text : { "", "3.0", "1e2", "2147483648", "-2147483649", "99999999999999999999", "3 ", "three", "-" })
        REQUIRE_FALSE (parseInteger (text).has_value());
}

TEST_CASE ("States restored and saved from several threads are always one whole sound", "[statesafety][threads]")
{
    juce::ScopedJuceInitialiser_GUI gui;
    TempStorage storage;
    const auto sampleFile = storage.root.getChildFile ("source/tone.wav");
    writeSineFile (sampleFile, 0.25, 440.0);

    // Two sounds that differ in everything: parameters, curves, samples, name.
    juce::MemoryBlock stateA, stateB;
    juce::String soundA, soundB;

    {
        FXtendAudioProcessor a (storage.root), b (storage.root);
        makeDistinctSound (a, sampleFile);
        REQUIRE (b.loadPreset (b.getPresetManager().indexOf ("Sub Drop 04 808 Dive")).wasOk());
        a.getStateInformation (stateA);
        b.getStateInformation (stateB);

        // What each state restores to (parameters settle on re-reading).
        FXtendAudioProcessor fromA (storage.root), fromB (storage.root);
        fromA.setStateInformation (stateA.getData(), (int) stateA.getSize());
        fromB.setStateInformation (stateB.getData(), (int) stateB.getSize());
        soundA = describeLoosely (fromA);
        soundB = describeLoosely (fromB);
        REQUIRE (soundA != soundB);
    }

    FXtendAudioProcessor processor (storage.root);
    processor.setPlayConfigDetails (0, 2, 48000.0, 256);
    processor.prepareToPlay (48000.0, 256);

    // An audio thread runs throughout, as in a host.
    std::atomic<bool> stopAudio { false };

    struct Joined
    {
        ~Joined() { stop = true; if (thread.joinable()) thread.join(); }
        std::atomic<bool>& stop;
        std::thread thread;
    };

    Joined audio { stopAudio, std::thread ([&]
    {
        juce::AudioBuffer<float> buffer (2, 256);
        juce::MidiBuffer midi;
        int block = 0;

        while (! stopAudio.load())
        {
            midi.clear();

            if (++block % 20 == 0)
                midi.addEvent (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100), 0);

            processor.processBlock (buffer, midi);
        }
    }) };

    SECTION ("Two host threads restore different states at the same moment")
    {
        int wonByA = 0, wonByB = 0;

        for (int round = 0; round < 40; ++round)
        {
            std::atomic<bool> go { false };

            std::thread first ([&] { while (! go.load()) std::this_thread::yield(); processor.setStateInformation (stateA.getData(), (int) stateA.getSize()); });
            std::thread second ([&] { while (! go.load()) std::this_thread::yield(); processor.setStateInformation (stateB.getData(), (int) stateB.getSize()); });
            go = true;
            first.join();
            second.join();

            // All of one or all of the other: never A's parameters with B's curves or samples.
            const auto now = describeLoosely (processor);
            const bool isA = now == soundA, isB = now == soundB;
            INFO ("round " << round);
            REQUIRE ((isA || isB));
            (isA ? wonByA : wonByB)++;

            // And what the host would save now is that same sound.
            juce::MemoryBlock saved;
            processor.getStateInformation (saved);
            FXtendAudioProcessor check (storage.root);
            check.setStateInformation (saved.getData(), (int) saved.getSize());
            REQUIRE (describeLoosely (check) == now);
        }

        WARN ("restored last: A " << wonByA << " times, B " << wonByB << " times");
    }

    SECTION ("A host thread saves while another restores, and damaged states arrive in between")
    {
        std::atomic<bool> stop { false };
        std::atomic<int> saves { 0 }, mixed { 0 };

        processor.setStateInformation (stateA.getData(), (int) stateA.getSize());

        // Each saved state is checked on an instance only the saving thread uses.
        FXtendAudioProcessor check (storage.root);

        Joined saver { stop, std::thread ([&]
        {
            while (! stop.load())
            {
                juce::MemoryBlock saved;
                processor.getStateInformation (saved);
                check.setStateInformation (saved.getData(), (int) saved.getSize());
                const auto sound = describeLoosely (check);

                if (sound != soundA && sound != soundB)
                    ++mixed;

                ++saves;
            }
        }) };

        for (int round = 0; round < 60; ++round)
        {
            const auto& state = round % 2 == 0 ? stateB : stateA;
            processor.setStateInformation (state.getData(), (int) state.getSize());

            // A state cut short: refused, and what is loaded stays loaded.
            processor.setStateInformation (stateA.getData(), (int) stateA.getSize() / 3);
            REQUIRE (describeLoosely (processor) == (round % 2 == 0 ? soundB : soundA));
        }

        while (saves.load() < 5)
            std::this_thread::yield();

        stop = true;
        saver.thread.join();

        REQUIRE (mixed.load() == 0);
        REQUIRE (saves.load() >= 5);
    }

}

TEST_CASE ("A state restored from a host thread plays right at once, without the message thread", "[statesafety][render]")
{
    // Nothing here runs a message loop: this is the "message thread", and it
    // only waits. Hosts restore a project and start a bounce in just this way.
    juce::ScopedJuceInitialiser_GUI gui;
    TempStorage storage;
    const auto sampleFile = storage.root.getChildFile ("source/tone.wav");
    writeSineFile (sampleFile, 1.0, 440.0);

    for (const char* presetName : { "Riser 01 Classic Noise", "Impact 09 Cinematic", "Sub Drop 04 808 Dive", "Whoosh 02 Wide Resonant" })
    {
        for (const bool withSamples : { false, true })
        {
            juce::MemoryBlock state;

            {
                FXtendAudioProcessor source (storage.root);
                REQUIRE (source.loadPreset (source.getPresetManager().indexOf (presetName)).wasOk());

                if (withSamples)
                {
                    Patch patch = source.getCurrentPatch();
                    patch.synth[0].ampPoints = { 0.2f, 0.9f, 0.1f, 0.7f };
                    patch.samples[0].enabled = 1.0f;
                    patch.samples[0].mode = (float) (int) SampleMode::resample;
                    patch.samples[2].enabled = 1.0f;
                    patch.samples[2].mode = (float) (int) SampleMode::oneShot;
                    source.setCurrentPatch (patch);
                    REQUIRE (source.loadSample (0, sampleFile).wasOk());
                    REQUIRE (source.loadSample (2, sampleFile).wasOk());
                }

                source.getStateInformation (state);
            }

            for (const int blockSize : { 64, 512 })
            {
                INFO (presetName << (withSamples ? " with samples" : "") << ", block " << blockSize);
                const int numBlocks = 48000 / blockSize;

                // Every instance has the same other sound loaded and is prepared with it.
                const auto prepared = [&] (FXtendAudioProcessor& processor)
                {
                    REQUIRE (processor.loadPreset (processor.getPresetManager().indexOf ("Long Clap 01 Classic")).wasOk());
                    processor.setPlayConfigDetails (0, 2, 48000.0, blockSize);
                    processor.prepareToPlay (48000.0, blockSize);
                };

                // The case: the state arrives on a thread of the host's, and
                // the audio starts straight away.
                FXtendAudioProcessor fromHostThread (storage.root);
                prepared (fromHostThread);
                std::thread host ([&] { fromHostThread.setStateInformation (state.getData(), (int) state.getSize()); });
                host.join();
                FakePlayHead hostHead;
                const auto actual = playOn (fromHostThread, hostHead, blockSize, numBlocks);

                // The same, restored on this thread.
                FXtendAudioProcessor fromThisThread (storage.root);
                prepared (fromThisThread);
                fromThisThread.setStateInformation (state.getData(), (int) state.getSize());
                FakePlayHead thisHead;
                const auto expected = playOn (fromThisThread, thisHead, blockSize, numBlocks);

                // Parameters, curves and samples are all in place, and the
                // very first block is the restored sound: bit for bit what the
                // other route gives.
                REQUIRE (describeSound (fromHostThread) == describeSound (fromThisThread));
                REQUIRE (*std::max_element (expected.begin(), expected.end()) > 0.01f);
                REQUIRE (actual == expected);

                for (int slot : { 0, 2 })
                    REQUIRE (fromHostThread.getSampleInfo (slot).loaded == withSamples);

                // And it is what a state that was there before the host
                // prepared plays: the same voices, and (tests/RestoreLevelTests.cpp)
                // the master section starting at the restored sound's levels.
                FXtendAudioProcessor early (storage.root);
                REQUIRE (early.loadPreset (early.getPresetManager().indexOf ("Long Clap 01 Classic")).wasOk());
                early.setStateInformation (state.getData(), (int) state.getSize());
                early.setPlayConfigDetails (0, 2, 48000.0, blockSize);
                early.prepareToPlay (48000.0, blockSize);
                FakePlayHead earlyHead;

                REQUIRE (describeSound (early) == describeSound (fromHostThread));
                REQUIRE (actual == playOn (early, earlyHead, blockSize, numBlocks));
            }
        }
    }
}

TEST_CASE ("A project in which an old version saved a parameter as \"nan\" still opens", "[statesafety][compatibility]")
{
    // R-3. Up to 0.1.3, "nan" typed into a value box made the parameter NaN,
    // and it was saved as value="nan". The fixture is such a state, made by
    // a build of the baseline source (see tests/fixtures/baseline-nan).
    juce::ScopedJuceInitialiser_GUI gui;
    TempStorage storage;
    juce::MemoryBlock state;
    REQUIRE (fixtureFolder().getChildFile ("baseline-nan/state-nan.bin").loadFileAsData (state));

    const auto xml = juce::AudioProcessor::getXmlFromBinary (state.getData(), (int) state.getSize());
    REQUIRE (xml != nullptr);
    REQUIRE (parameterElement (*xml, "macro1")->getStringAttribute ("value") == "nan");
    REQUIRE (parameterElement (*xml, "manualBpm")->getStringAttribute ("value") == "nan");

    FXtendAudioProcessor processor (storage.root);
    REQUIRE (processor.loadPreset (processor.getPresetManager().indexOf ("Impact 09 Cinematic")).wasOk());
    setParameter (processor, ParamIDs::macro (0), 0.9f);
    processor.setStateInformation (state.getData(), (int) state.getSize());

    // Restored - the sound of the project, not the one that was loaded...
    REQUIRE (processor.getCurrentPresetName() == "Whoosh 02 Wide Resonant");

    // ...the user is told what was done about the two values...
    const auto notice = processor.takeStateRejection();
    REQUIRE (notice.contains ("macro1"));
    REQUIRE (notice.contains ("manualBpm"));
    REQUIRE (notice.contains ("everything else was restored"));
    REQUIRE_FALSE (notice.contains ("current sound was kept"));

    // ...which are at their defaults, and no parameter is NaN any more...
    REQUIRE (processor.getCurrentPatch().macros[0] == 0.5f);
    REQUIRE (processor.getCurrentSettings().manualBpm == 120.0);

    int compared = 0;

    for (auto* parameter : processor.getParameters().processor.getParameters())
    {
        auto* ranged = dynamic_cast<juce::RangedAudioParameter*> (parameter);
        REQUIRE (std::isfinite (ranged->getValue()));

        // ...and every other parameter has the value the state gives it.
        const auto* element = parameterElement (*xml, ranged->paramID);

        if (element != nullptr && element->hasAttribute ("value") && element->getStringAttribute ("value") != "nan")
        {
            INFO (ranged->paramID);
            const float saved = (float) element->getDoubleAttribute ("value");
            const float now = ranged->convertFrom0to1 (ranged->getValue());
            REQUIRE (now == Catch::Approx (saved).margin (1.0e-3 * std::max (1.0f, std::abs (saved))));
            ++compared;
        }
    }

    REQUIRE (compared > 250);

    // Saved again, it is an ordinary state: nothing to repair, nothing refused.
    juce::MemoryBlock resaved;
    processor.getStateInformation (resaved);
    FXtendAudioProcessor again (storage.root);
    again.setStateInformation (resaved.getData(), (int) resaved.getSize());
    REQUIRE (again.takeStateRejection() == juce::String());
    REQUIRE (describeLoosely (again) == describeLoosely (processor));
}

TEST_CASE ("A \"nan\" parameter is repaired; curves and samples of that state are restored with it", "[statesafety][compatibility]")
{
    juce::ScopedJuceInitialiser_GUI gui;
    TempStorage storage;
    const auto sampleFile = storage.root.getChildFile ("source/tone.wav");
    writeSineFile (sampleFile, 1.0, 440.0);

    FXtendAudioProcessor source (storage.root), processor (storage.root);
    makeDistinctSound (source, sampleFile);

    for (const char* text : { "nan", "NaN", "-nan", " nan " })
    {
        INFO ("\"" << text << "\"");
        auto xml = stateXml (source);
        parameterElement (*xml, "s2_level")->setAttribute ("value", text);

        REQUIRE (processor.loadPreset (processor.getPresetManager().indexOf ("Impact 01 Deep")).wasOk());
        restore (processor, *xml);

        REQUIRE (processor.takeStateRejection().contains ("s2_level"));
        const auto patch = processor.getCurrentPatch();
        REQUIRE (patch.synth[1].levelDb == Patch().synth[1].levelDb);                   // the default
        REQUIRE (patch.synth[0].ampPoints == source.getCurrentPatch().synth[0].ampPoints);
        REQUIRE (patch.macros == source.getCurrentPatch().macros);
        REQUIRE (processor.getSampleInfo (1).loaded);
        REQUIRE (processor.getSampleInfo (3).loaded);
    }

    // Only "nan", and only as a parameter's value. Everything else that is
    // not a number is still damage, and in a curve "nan" is damage too.
    const auto before = describeSound (processor);

    for (const char* text : { "inf", "-inf", "nanx", "n/a", "none", "" })
    {
        INFO ("\"" << text << "\"");
        auto xml = stateXml (source);
        parameterElement (*xml, "s2_level")->setAttribute ("value", text);
        REQUIRE (source.loadPreset (source.getPresetManager().indexOf ("Riser 02 Tonal")).wasOk());     // (another sound than the one loaded)
        xml = stateXml (source);
        parameterElement (*xml, "s2_level")->setAttribute ("value", text);
        restore (processor, *xml);
        REQUIRE (processor.takeStateRejection().contains ("current sound was kept"));
        REQUIRE (describeSound (processor) == before);
    }

    auto xml = stateXml (source);
    xml->getChildByName ("Extra")->setAttribute ("s1_ampPoints", "0 nan 0.5 1");
    restore (processor, *xml);
    REQUIRE (processor.takeStateRejection().contains ("current sound was kept"));
    REQUIRE (describeSound (processor) == before);
}

TEST_CASE ("JSON with numbers a parser would overflow on is recognised before it is parsed", "[statesafety][numbers]")
{
    // N-5.
    for (const char* json : { R"({"a": 1})", R"({"a": -0.5, "b": [1e3, 1E-7, 2.5e+10]})", R"({"a": 123456789012345678})", R"({"a": 0.123456789012345678901234567890})",
                              R"({"a": 1e0000000000308})", R"({"id": "6bdd73806f42b948779f36dc62ac087161cd76c50d396d4fc5afb6dbcb01af6e"})",
                              R"({"name": "1e99999999999 and 99999999999999999999"})", R"({"name": "a \" quote 1e99999 inside"})", R"({"a": 3.576278686523438e-7})",
                              R"({"a": 000000000000000000000001})" })
    {
        INFO (json);
        REQUIRE_FALSE (jsonHasUnsafeNumber (json));
    }

    for (const char* json : { R"({"a": 1e99999999999})", R"({"a": 1E+12345})", R"({"a": 1.5e-99999})", R"({"a": 0e4294967296})", R"({"a": 99999999999999999999})",
                              R"({"a": -1234567890123456789})", R"([1, 2, 12345678901234567890123.5])", R"({"name": "fine", "a": 1e4294967296})",
                              R"({"a": "text", "b": [0, 1e100000]})" })
    {
        INFO (json);
        REQUIRE (jsonHasUnsafeNumber (json));
    }
}

TEST_CASE ("JSON strings end with the kind of quote that opened them, so no number hides behind a quote", "[statesafety][numbers]")
{
    // JUCE's JSON parser reads '...' as a string too. A double quote inside
    // single quotes does not open a string: what follows is outside one.
    for (const char* json : { R"({ "name": '"', "x": 1e99999999999 })", R"({ 'name': 'a " b', "x": 12345678901234567890 })",
                              R"({ "name": "it's", "x": 1e99999 })",                       // a single quote inside double quotes
                              R"({ "a": 'it\'s "x"', "x": -1E+123456 })",                    // an escaped single quote
                              R"({ "a": "say \"hi\" 'x", 'b': '\\', "x": 99999999999999999999 })", R"(['"', '"', 1e55555])" })
    {
        INFO (json);
        REQUIRE (jsonHasUnsafeNumber (json));
    }

    // What is inside a string is not a number, whichever quote it has.
    for (const char* json : { R"({ "name": '1e99999999999', "id": '12345678901234567890123' })", R"({ "name": '" 1e99999999999 "', "v": 1 })",
                              R"({ "name": "' 1e99999999999 '", "v": 1 })", R"({ "name": 'a \' 12345678901234567890 \\', "v": 1.5e10 })",
                              R"({ "a": "x\\", "b": '"', "c": "'", "d": 123456789012345678 })" })
    {
        INFO (json);
        REQUIRE_FALSE (jsonHasUnsafeNumber (json));
    }
}

TEST_CASE ("Presets with values that are not numbers load without NaN, and the sound can be saved and restored", "[statesafety][preset][numbers]")
{
    // R-4. A preset (or package) edited by hand, or damaged.
    juce::ScopedJuceInitialiser_GUI gui;
    TempStorage storage;
    const auto folder = storage.root.getChildFile ("Presets");
    REQUIRE (folder.createDirectory().wasOk());

    PresetData original;
    original.patch = makeTemplate (FxType::riser);
    original.patch.synth[0].ampPoints = { 0.9f, 0.1f, 0.8f, 0.2f };
    original.patch.synth[1].pitchPoints = { 0.25f, 0.5f, 0.125f, 0.75f };
    original.patch.macros = { 0.15f, 0.35f, 0.65f, 0.85f };
    const auto json = PresetSerializer::toJson (original);

    const auto withCurve = [&] (const juce::String& values)
    {
        // The first "ampPoints" in the file is layer 1's.
        const int start = json.indexOf ("\"ampPoints\"");
        const int open = json.indexOf (start, "[");
        const int close = json.indexOf (open, "]");
        return json.substring (0, open) + values + json.substring (close + 1);
    };

    const auto withMacros = [&] (const juce::String& values)
    {
        const int start = json.indexOf ("\"macros\"");
        const int open = json.indexOf (start, "[");
        const int close = json.indexOf (open, "]");
        return json.substring (0, open) + values + json.substring (close + 1);
    };

    SECTION ("Curves: taken whole, with finite numbers, or left at the default")
    {
        for (const char* values : { R"(["nan", 0.1, 0.8, 0.2])", R"([0.9, "inf", 0.8, 0.2])", R"([0.9, 0.1, "0.8", 0.2])", R"([0.9, null, 0.8, 0.2])",
                                    R"([0.9, 0.1, true, 0.2])", R"([0.9, 0.1, [0.8], 0.2])", R"([0.9, 0.1, 0.8])", R"("0.9 0.1 0.8 0.2")" })
        {
            INFO (values);
            PresetData loaded;
            REQUIRE (PresetSerializer::fromJson (withCurve (values), loaded).wasOk());
            REQUIRE (loaded.patch.synth[0].ampPoints == defaultCurvePoints);
            REQUIRE (loaded.patch.synth[1].pitchPoints == original.patch.synth[1].pitchPoints);     // the others are untouched
        }

        // Numbers outside 0..1 are numbers: clamped, as before.
        PresetData loaded;
        REQUIRE (PresetSerializer::fromJson (withCurve ("[-1, 0.5, 2, 1e-3]"), loaded).wasOk());
        REQUIRE (loaded.patch.synth[0].ampPoints == CurvePoints { 0.0f, 0.5f, 1.0f, 0.001f });
    }

    SECTION ("Macros: a value that is not a finite number keeps its default")
    {
        PresetData loaded;
        REQUIRE (PresetSerializer::fromJson (withMacros (R"(["nan", 0.35, "inf", null])"), loaded).wasOk());
        REQUIRE (loaded.patch.macros == std::array<float, numMacros> { 0.5f, 0.35f, 0.5f, 0.5f });
    }

    SECTION ("Numbers the parser cannot read safely: the preset is refused, whole")
    {
        for (const auto& bad : { withMacros ("[1e99999999999, 0.35, 0.65, 0.85]"), withMacros ("[0e4294967296, 0.35, 0.65, 0.85]"),
                                 withCurve ("[0.9, 0.1, 99999999999999999999, 0.2]"),
                                 json.replace ("\"masterGainDb\":", "\"masterGainDb\": 1e123456, \"was\":") })
        {
            PresetData loaded;
            loaded.name = "untouched";
            const auto result = PresetSerializer::fromJson (bad, loaded);
            REQUIRE (result.failed());
            REQUIRE (result.getErrorMessage().contains ("out of range"));
            REQUIRE (loaded.name == "untouched");
        }

        // Hidden behind a single-quoted string with a double quote in it: refused all the same.
        for (const auto& bad : { json.replace ("\"masterGainDb\":", "\"note\": '\"', \"masterGainDb\": 1e123456, \"was\":"),
                                 json.replace ("\"masterGainDb\":", "\"note\": 'it\\'s \"', \"big\": 99999999999999999999, \"masterGainDb\":") })
        {
            PresetData loaded;
            loaded.name = "untouched";
            const auto result = PresetSerializer::fromJson (bad, loaded);
            REQUIRE (result.failed());
            REQUIRE (result.getErrorMessage().contains ("out of range"));
            REQUIRE (loaded.name == "untouched");
        }

        // An ordinary preset with such a string in it is read as ever.
        {
            PresetData loaded;
            REQUIRE (PresetSerializer::fromJson (json.replace ("\"masterGainDb\":", "\"note\": 'a \" b', \"masterGainDb\":"), loaded).wasOk());
            REQUIRE (loaded.patch.macros == original.patch.macros);
            REQUIRE (loaded.patch.synth[0].ampPoints == original.patch.synth[0].ampPoints);
        }

        // A file like that in the preset folder is simply not a preset: not listed, not loaded.
        REQUIRE (folder.getChildFile ("Bad.fxpreset").replaceWithText (withMacros ("[1e99999999999, 0.35, 0.65, 0.85]")));
        PresetManager manager (folder);
        REQUIRE (manager.indexOf ("Bad") == -1);
    }

    SECTION ("An ordinary preset, as every version writes it, is read as before")
    {
        PresetData loaded;
        REQUIRE (PresetSerializer::fromJson (json, loaded).wasOk());
        REQUIRE (loaded.patch.synth[0].ampPoints == original.patch.synth[0].ampPoints);
        REQUIRE (loaded.patch.macros == original.patch.macros);
        REQUIRE (PresetSerializer::toJson (loaded) == json);

        for (const auto& preset : getFactoryPresets())
            REQUIRE_FALSE (jsonHasUnsafeNumber (PresetSerializer::toJson (preset).toStdString()));
    }

    SECTION ("Loaded in the plugin, such a preset gives a sound that is saved and restored like any other")
    {
        REQUIRE (folder.getChildFile ("Odd.fxpreset").replaceWithText (withMacros (R"(["nan", 0.35, "inf", 0.85])")
                                                                           .replace ("[0.9", "[\"nan\"")));
        FXtendAudioProcessor processor (storage.root);
        REQUIRE (processor.loadPreset (processor.getPresetManager().indexOf ("Odd")).wasOk());

        for (auto* parameter : processor.getParameters().processor.getParameters())
            REQUIRE (std::isfinite (parameter->getValue()));

        const auto patch = processor.getCurrentPatch();

        for (const auto& layer : patch.synth)
            for (const auto* points : { &layer.ampPoints, &layer.pitchPoints, &layer.cutoffPoints })
                for (float point : *points)
                    REQUIRE (std::isfinite (point));

        juce::MemoryBlock state;
        processor.getStateInformation (state);
        FXtendAudioProcessor restored (storage.root);
        REQUIRE (restored.loadPreset (restored.getPresetManager().indexOf ("Impact 01 Deep")).wasOk());
        restored.setStateInformation (state.getData(), (int) state.getSize());
        REQUIRE (restored.takeStateRejection() == juce::String());
        REQUIRE (describeLoosely (restored) == describeLoosely (processor));
    }

    SECTION ("A curve point that is not finite is never written into a state")
    {
        // (Cannot come from a preset any more; set directly here.)
        FXtendAudioProcessor processor (storage.root);
        Patch patch = processor.getCurrentPatch();
        patch.synth[0].ampPoints = { 0.25f, std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity(), 1.0f };
        processor.setCurrentPatch (patch);

        const auto xml = stateXml (processor);
        const auto text = xml->getChildByName ("Extra")->getStringAttribute ("s1_ampPoints");
        REQUIRE (text == "0.25 0 0 1");

        FXtendAudioProcessor restored (storage.root);
        restore (restored, *xml);
        REQUIRE (restored.takeStateRejection() == juce::String());
        REQUIRE (restored.getCurrentPatch().synth[0].ampPoints == CurvePoints { 0.25f, 0.0f, 0.0f, 1.0f });
    }
}

JUCE_END_IGNORE_WARNINGS_GCC_LIKE

TEST_CASE ("Parameters added after a release come after all the parameters that release had", "[statesafety][compatibility]")
{
    // Hosts that number parameters by position (VST3 indices, the Audio Unit
    // parameter list) must find every earlier parameter where it was.
    juce::ScopedJuceInitialiser_GUI gui;
    TempStorage storage;
    FXtendAudioProcessor processor (storage.root);

    // The order 0.1.0 had, from the parameter lines of its fixture...
    juce::StringArray released;

    for (const auto& line : juce::StringArray::fromLines (fixtureFolder().getChildFile ("v0.1.0/state-0.txt").loadFileAsString()))
        if (line.contains (" = ") && ! line.startsWith ("preset name") && ! line.startsWith ("curve") && ! line.startsWith ("sample"))
            released.add (line.upToFirstOccurrenceOf (" = ", false, false));

    REQUIRE (released.size() == 264 - 1);       // all but Notes While Stopped (0.1.3)

    // ...then Notes While Stopped (0.1.3), then the four Align and the four
    // Anchor (0.1.5, both version hint 2: 0.1.4, the last release before
    // them, had neither).
    juce::StringArray expected (released);
    expected.add (ParamIDs::stoppedNotes);

    for (int slot = 0; slot < numSampleLayers; ++slot)
        expected.add ("p" + juce::String (slot + 1) + "_align");

    for (int slot = 0; slot < numSampleLayers; ++slot)
        expected.add ("p" + juce::String (slot + 1) + "_anchor");

    juce::StringArray actual;

    for (auto* parameter : static_cast<juce::AudioProcessor&> (processor).getParameters())
    {
        auto* withId = dynamic_cast<juce::AudioProcessorParameterWithID*> (parameter);
        REQUIRE (withId != nullptr);
        actual.add (withId->paramID);

        INFO (withId->paramID);
        const bool addedIn015 = withId->paramID.endsWith ("_align") || withId->paramID.endsWith ("_anchor");
        REQUIRE (parameter->getVersionHint() == (addedIn015 ? 2 : 1));
    }

    REQUIRE (actual == expected);
}
