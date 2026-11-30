// LEGACY-004: text typed for a value is a value only when all of it is one.
// Anything else leaves the parameter where it is, and the host hears nothing
// about it: no change, no automation gesture.
#include "PluginTestSupport.h"
#include "NumberText.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

using namespace fxtend;
using namespace fxtest;

// Values are compared exactly on purpose: these tests are about getting the very same number back.
JUCE_BEGIN_IGNORE_WARNINGS_GCC_LIKE ("-Wfloat-equal")

namespace
{
    /** Counts everything a host is told about parameters. */
    struct HostEar final : juce::AudioProcessorListener
    {
        void audioProcessorParameterChanged (juce::AudioProcessor*, int, float) override                        { ++changes; }
        void audioProcessorChanged (juce::AudioProcessor*, const ChangeDetails&) override                      {}
        void audioProcessorParameterChangeGestureBegin (juce::AudioProcessor*, int) override                    { ++gestureBegins; }
        void audioProcessorParameterChangeGestureEnd (juce::AudioProcessor*, int) override                      { ++gestureEnds; }

        int total() const noexcept      { return changes + gestureBegins + gestureEnds; }
        void reset() noexcept           { changes = gestureBegins = gestureEnds = 0; }

        int changes = 0, gestureBegins = 0, gestureEnds = 0;
    };

    std::vector<float> allValues (FXtendAudioProcessor& processor)
    {
        std::vector<float> values;

        for (auto* parameter : processor.getParameters().processor.getParameters())
            values.push_back (parameter->getValue());

        return values;
    }

    template <typename Type>
    void collect (juce::Component& parent, std::vector<Type*>& found)
    {
        for (auto* child : parent.getChildren())
        {
            if (auto* match = dynamic_cast<Type*> (child))
                found.push_back (match);

            collect (*child, found);
        }
    }

    /** The value box of a slider. */
    juce::Label* valueBoxOf (juce::Slider& slider)
    {
        for (auto* child : slider.getChildren())
            if (auto* label = dynamic_cast<juce::Label*> (child))
                return label;

        return nullptr;
    }

    /** What the user does: types into the value box and presses Return. */
    void type (juce::Label& box, const juce::String& text)
    {
        box.setText (text, juce::sendNotificationSync);
    }

    const char* const notValues[] = { "abc", "", " ", "12abc", "abc12", "1,5", "1.2.3", "nan", "inf", "-inf", "--3", "3-", "5 volts",
                                      "1e999", "1e4294967296", "0x10", "ten", "1 2", "+", "-", ".", "dB", "1/2" };
}

TEST_CASE ("Typed values: a number, optionally with the unit, and nothing else", "[numberinput]")
{
    REQUIRE (*parseValueText ("-6", "dB") == -6.0f);
    REQUIRE (*parseValueText ("-6 dB", "dB") == -6.0f);
    REQUIRE (*parseValueText ("-6dB", "dB") == -6.0f);
    REQUIRE (*parseValueText ("  -6.5   db  ", "dB") == -6.5f);
    REQUIRE (*parseValueText ("+3", "dB") == 3.0f);
    REQUIRE (*parseValueText ("120 BPM", "BPM") == 120.0f);
    REQUIRE (*parseValueText ("120bpm", "BPM") == 120.0f);
    REQUIRE (*parseValueText (".5", "") == 0.5f);
    REQUIRE (*parseValueText ("5.", "") == 5.0f);
    REQUIRE (*parseValueText ("1e2", "Hz") == 100.0f);
    REQUIRE (*parseValueText ("2e3 Hz", "Hz") == 2000.0f);
    REQUIRE (*parseValueText ("12 st", "st") == 12.0f);

    for (const char* text : notValues)
    {
        INFO ("\"" << text << "\"");
        REQUIRE_FALSE (parseValueText (text, "dB").has_value());
    }

    // Another unit than the parameter's is not this parameter's value.
    REQUIRE_FALSE (parseValueText ("100 Hz", "dB").has_value());
    REQUIRE_FALSE (parseValueText ("100 ms", "").has_value());
    REQUIRE_FALSE (parseValueText ("100 dBs", "dB").has_value());
    REQUIRE_FALSE (parseValueText ("1e39", "dB").has_value());        // no float
}

TEST_CASE ("A host asking for the value of text that is not a value gets the current value back", "[numberinput]")
{
    juce::ScopedJuceInitialiser_GUI gui;
    TempStorage storage;
    FXtendAudioProcessor processor (storage.root);
    auto& state = processor.getParameters();

    // A continuous parameter with a unit, one without, a stepped one and a whole-number one.
    for (const auto& id : { juce::String (ParamIDs::masterGain), ParamIDs::macro (0), juce::String (ParamIDs::lengthValue), juce::String (ParamIDs::manualBpm) })
    {
        INFO (id);
        auto* parameter = state.getParameter (id);
        REQUIRE (parameter != nullptr);

        const auto& range = parameter->getNormalisableRange();
        const float somewhere = range.snapToLegalValue (range.start + 0.3f * (range.end - range.start));
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (somewhere));
        const float current = parameter->getValue();

        for (const char* text : notValues)
        {
            INFO ("\"" << text << "\"");
            REQUIRE (parameter->getValueForText (text) == current);
        }

        // What the parameter displays reads back as itself, with and without the unit.
        const auto shown = parameter->getText (current, 64);
        REQUIRE (parameter->getValueForText (shown) == Catch::Approx (current).margin (0.01));

        if (parameter->getLabel().isNotEmpty())
        {
            REQUIRE (parameter->getValueForText (shown + " " + parameter->getLabel()) == parameter->getValueForText (shown));
            REQUIRE (parameter->getValueForText (shown + parameter->getLabel().toLowerCase()) == parameter->getValueForText (shown));
        }

        // Numbers beyond the range mean its ends, as before.
        REQUIRE (parameter->getValueForText ("1e30") == 1.0f);
        REQUIRE (parameter->getValueForText ("-1e30") == 0.0f);
    }

    // Whole-number parameters take numbers, never words.
    int wholeNumberParameters = 0;
    for (auto* parameter : state.processor.getParameters())
    {
        if (auto* whole = dynamic_cast<juce::AudioParameterInt*> (parameter))
        {
            // (Through the base class, as a host's wrapper calls it.)
            juce::AudioProcessorParameter& asHostSeesIt = *whole;
            const float current = asHostSeesIt.getValue();
            REQUIRE (asHostSeesIt.getValueForText ("several") == current);
            REQUIRE (asHostSeesIt.getValueForText ("") == current);
            REQUIRE (asHostSeesIt.getValueForText (juce::String (whole->getRange().getEnd())) == 1.0f);
            ++wholeNumberParameters;
        }
    }

    REQUIRE (wholeNumberParameters > 0);
}

TEST_CASE ("Typing something that is not a value into any value box changes nothing and tells the host nothing", "[numberinput][editor]")
{
    juce::ScopedJuceInitialiser_GUI gui;
    TempStorage storage;
    FXtendAudioProcessor processor (storage.root);
    REQUIRE (processor.loadPreset (processor.getPresetManager().indexOf ("Impact 09 Cinematic")).wasOk());

    std::unique_ptr<juce::AudioProcessorEditor> editor (processor.createEditor());
    REQUIRE (editor != nullptr);

    std::vector<juce::Slider*> sliders;
    collect (*editor, sliders);
    REQUIRE (sliders.size() > 40);          // knobs, faders and every bar of the Advanced page

    HostEar host;
    processor.addListener (&host);

    int boxes = 0;

    for (auto* slider : sliders)
    {
        auto* box = valueBoxOf (*slider);

        if (box == nullptr)
            continue;

        ++boxes;
        const auto shown = box->getText();
        const auto before = allValues (processor);
        const double sliderBefore = slider->getValue();

        for (const char* text : notValues)
        {
            INFO ("\"" << text << "\" typed into the box showing " << shown);
            host.reset();
            type (*box, text);

            REQUIRE (host.total() == 0);                    // no change, no gesture
            REQUIRE (allValues (processor) == before);      // nowhere
            REQUIRE (slider->getValue() == sliderBefore);
            REQUIRE (box->getText() == shown);              // and the box shows the value again
        }

        // A real value still works, with one gesture around it...
        // (Somewhere else than it is: two controls can show the same parameter.)
        const double span = slider->getMaximum() - slider->getMinimum();
        const double first = slider->getMinimum() + 0.37 * span;
        const double target = std::abs (slider->getValue() - first) > 0.05 * span ? first : slider->getMinimum() + 0.61 * span;
        const auto targetText = juce::String (target, 3);
        INFO ("typing " << targetText << " into the box showing " << shown);

        host.reset();
        type (*box, targetText);
        REQUIRE (host.gestureBegins == 1);
        REQUIRE (host.gestureEnds == 1);
        REQUIRE (host.changes >= 1);
        const double reached = slider->getValue();
        REQUIRE (std::abs (reached - target) <= 0.51 * std::max (slider->getInterval(), 0.002 * (slider->getMaximum() - slider->getMinimum())));

        // ...and so does the text the box itself shows, unit included.
        const auto displayed = box->getText();
        host.reset();
        type (*box, displayed);
        type (*box, displayed.toLowerCase());
        REQUIRE (host.gestureBegins == host.gestureEnds);
        REQUIRE (std::abs (slider->getValue() - reached) <= 0.01 * (slider->getMaximum() - slider->getMinimum()));

        // Rubbish after that leaves it at the value just typed.
        const auto after = allValues (processor);
        host.reset();
        type (*box, "what");
        REQUIRE (host.total() == 0);
        REQUIRE (allValues (processor) == after);
    }

    REQUIRE (boxes > 40);
    processor.removeListener (&host);
}

TEST_CASE ("The length box takes a number or a fraction, all of it, and nothing else", "[numberinput][editor]")
{
    juce::ScopedJuceInitialiser_GUI gui;
    TempStorage storage;
    FXtendAudioProcessor processor (storage.root);

    std::unique_ptr<juce::AudioProcessorEditor> editor (processor.createEditor());
    REQUIRE (editor != nullptr);

    std::vector<juce::ComboBox*> boxes;
    collect (*editor, boxes);

    juce::ComboBox* lengthBox = nullptr;

    for (auto* box : boxes)
        if (box->isTextEditable())
            lengthBox = box;

    REQUIRE (lengthBox != nullptr);

    HostEar host;
    processor.addListener (&host);
    const auto lengthNow = [&] { return processor.getCurrentSettings().lengthValue; };

    lengthBox->setText ("3", juce::sendNotificationSync);
    REQUIRE (lengthNow() == Catch::Approx (3.0));
    lengthBox->setText ("1/2", juce::sendNotificationSync);
    REQUIRE (lengthNow() == Catch::Approx (0.5));
    lengthBox->setText (" 0.25 ", juce::sendNotificationSync);
    REQUIRE (lengthNow() == Catch::Approx (0.25));
    lengthBox->setText ("3 / 4", juce::sendNotificationSync);
    REQUIRE (lengthNow() == Catch::Approx (0.75));
    lengthBox->setText ("8", juce::sendNotificationSync);
    REQUIRE (lengthNow() == Catch::Approx (8.0));

    for (const char* text : { "abc", "", "1/2x", "x/2", "1/", "/2", "1/0", "0/2", "1.2.3", "1/2/3", "-4", "4 bars", "1e2", "nan", "0", "2,5",
                              "999999999999999999999999999999999999999999999999999999999999", "1/0.000000000000000000000000000000000000000000000001" })
    {
        INFO ("\"" << text << "\"");
        host.reset();
        lengthBox->setText (text, juce::sendNotificationSync);

        REQUIRE (host.total() == 0);
        REQUIRE (lengthNow() == Catch::Approx (8.0));
    }

    processor.removeListener (&host);
}

JUCE_END_IGNORE_WARNINGS_GCC_LIKE
