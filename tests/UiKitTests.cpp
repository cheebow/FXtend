// The editor on the CheebowAudioKit common UI (development/KIT.md): the CHEEBOW series
// design with FXtend's accent per FX type, and controls that respond as they always have.
#include "PluginTestSupport.h"
#include "PluginEditor.h"

#include <catch2/catch_test_macros.hpp>

#include <CoreFoundation/CoreFoundation.h>

#include <set>

using namespace fxtend;
using namespace fxtest;

namespace
{
    struct HostEar final : juce::AudioProcessorListener
    {
        void audioProcessorParameterChanged (juce::AudioProcessor*, int index, float) override                  { ++changes; last = index; }
        void audioProcessorChanged (juce::AudioProcessor*, const ChangeDetails&) override                      {}
        void audioProcessorParameterChangeGestureBegin (juce::AudioProcessor*, int) override                    { ++gestureBegins; }
        void audioProcessorParameterChangeGestureEnd (juce::AudioProcessor*, int) override                      { ++gestureEnds; }

        void reset() noexcept   { changes = gestureBegins = gestureEnds = 0; last = -1; }

        int changes = 0, gestureBegins = 0, gestureEnds = 0, last = -1;
    };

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

    juce::MouseEvent mouseAt (juce::Component& c, juce::Point<float> position, juce::ModifierKeys mods, juce::Point<float> down, int clicks, bool dragged)
    {
        const auto now = juce::Time::getCurrentTime();
        return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), position, mods, juce::MouseInputSource::defaultPressure,
                                 juce::MouseInputSource::defaultOrientation, juce::MouseInputSource::defaultRotation, juce::MouseInputSource::defaultTiltX,
                                 juce::MouseInputSource::defaultTiltY, &c, &c, now, down, now, clicks, dragged);
    }

    void doubleClick (juce::Component& c)
    {
        const auto at = c.getLocalBounds().toFloat().getCentre();
        const juce::ModifierKeys left (juce::ModifierKeys::leftButtonModifier);
        c.mouseDown (mouseAt (c, at, left, at, 1, false));
        c.mouseUp (mouseAt (c, at, {}, at, 1, false));
        c.mouseDown (mouseAt (c, at, left, at, 2, false));
        c.mouseDoubleClick (mouseAt (c, at, left, at, 2, false));
        c.mouseUp (mouseAt (c, at, {}, at, 2, false));
    }
}

TEST_CASE ("FXtend uses the series theme with its own accents", "[ui]")
{
    const auto& theme = fxui::kitTheme();
    const auto series = fxui::kit::Theme::series ("FXtend", fxui::getAccent (FxType::riser), fxui::getAccentPartner (fxui::getAccent (FxType::riser)));

    // The colours FXtend's own views draw with are the series'
    CHECK (fxui::Colours::background == series.background);
    CHECK (fxui::Colours::panel == series.panel);
    CHECK (fxui::Colours::control == series.panelRaised);
    CHECK (fxui::Colours::outline == series.outline);
    CHECK (fxui::Colours::text == series.text);
    CHECK (fxui::Colours::dimText == series.textSecondary);
    CHECK (fxui::Colours::warning == series.warn);
    CHECK (fxui::Colours::danger == series.bad);
    CHECK (fxui::meterGreen == series.meterLow);

    // and so is the rest of the theme: corners, typeface
    CHECK (theme.background == series.background);
    CHECK (juce::exactlyEqual (theme.panelRadius, series.panelRadius));
    CHECK (juce::exactlyEqual (theme.controlRadius, series.controlRadius));
    CHECK (theme.typefaceName == series.typefaceName);
    CHECK (theme.productName == "FXtend");

    // Every FX type keeps its colour, and runs into a partner of its own
    std::set<juce::uint32> accents, partners;
    for (int i = 0; i < numFxTypes; ++i)
    {
        const auto accent = fxui::getAccent ((FxType) i);
        const auto partner = fxui::getAccentPartner (accent);
        CHECK (partner != accent);
        accents.insert (accent.getARGB());
        partners.insert (partner.getARGB());
    }
    CHECK (accents.size() == (size_t) numFxTypes);
    CHECK (partners.size() == (size_t) numFxTypes);

    const auto& scale = fxui::meterScale();
    CHECK (juce::exactlyEqual (scale.minDb, -60.0f));
    CHECK (juce::exactlyEqual (scale.decay, 0.86f));
    CHECK (scale.limitLevel <= 0.0f);       // no LIMIT mark: FXtend has its clip light
}

TEST_CASE ("The look follows the FX type", "[ui]")
{
    fxui::Theme look;
    const fxui::kit::LookAndFeel seriesLook (fxui::kitTheme());

    // The series colours for everything the Kit sets
    for (const int id : { (int) juce::TextButton::textColourOffId, (int) juce::ComboBox::backgroundColourId, (int) juce::PopupMenu::backgroundColourId,
                          (int) juce::AlertWindow::backgroundColourId, (int) juce::TextEditor::backgroundColourId })
        CHECK (look.findColour (id) == seriesLook.findColour (id));

    for (int i = 0; i < numFxTypes; ++i)
    {
        const auto accent = fxui::getAccent ((FxType) i);
        look.setAccent (accent);
        CHECK (look.getAccent() == accent);
        CHECK (look.theme().accentGradientStart == accent);
        CHECK (look.theme().accentPartner == fxui::getAccentPartner (accent));
        CHECK (look.findColour (juce::TextButton::buttonOnColourId) == accent);
        CHECK (look.findColour (juce::Slider::rotarySliderFillColourId) == accent);
        CHECK (look.findColour (juce::PopupMenu::highlightedBackgroundColourId) == accent);
        CHECK (look.findColour (juce::TextButton::textColourOffId) == seriesLook.findColour (juce::TextButton::textColourOffId));     // only the accent changes
        CHECK (look.findColour (juce::ResizableWindow::backgroundColourId) == fxui::Colours::background);
    }
}

TEST_CASE ("The value fields draw at every value and state", "[ui]")
{
    juce::ScopedJuceInitialiser_GUI gui;
    fxui::Theme look;
    juce::Image image (juce::Image::ARGB, 200, 30, true);
    juce::Graphics g (image);

    for (const double minimum : { 0.0, -1.0 })      // from the start, and from the middle
    {
        fxui::kit::ValueSlider field;
        field.setLookAndFeel (&look);
        field.setSliderStyle (juce::Slider::LinearBar);
        field.setRange (minimum, 1.0);
        field.setBounds (0, 0, 200, 30);

        for (const bool enabled : { true, false })
        {
            field.setEnabled (enabled);
            for (const double value : { minimum, 0.0, 0.5, 1.0 })
            {
                field.setValue (value, juce::dontSendNotification);
                field.paintEntireComponent (g, false);
            }
        }
        field.setLookAndFeel (nullptr);
    }
    SUCCEED ("drawn");
}

TEST_CASE ("Knobs, faders and bars respond as juce::Slider does", "[ui]")
{
    juce::ScopedJuceInitialiser_GUI gui;
    TempStorage storage;
    FXtendAudioProcessor processor (storage.root);
    processor.prepareToPlay (48000.0, 512);
    std::unique_ptr<juce::AudioProcessorEditor> editor (processor.createEditor());

    std::vector<fxui::kit::ValueSlider*> sliders;
    collect (*editor, sliders);
    REQUIRE (sliders.size() > 10);

    for (auto* slider : sliders)
    {
        CHECK_FALSE (slider->getWantsKeyboardFocus());
        CHECK (slider->getMouseDragSensitivity() == 250);
        CHECK (slider->interaction().rightClickDrags);
        CHECK_FALSE (slider->interaction().contextMenu);
        CHECK_FALSE (slider->interaction().altClickResets);
        CHECK (slider->interaction().fineDragPixels == 250);
    }

    // A double-click returns a knob to its parameter's default in one gesture.
    HostEar ear;
    processor.addListener (&ear);
    fxui::kit::ValueSlider* gainSlider = nullptr;
    juce::AudioProcessorParameter* gain = nullptr;

    for (auto* slider : sliders)
    {
        if (! slider->isDoubleClickReturnEnabled())
            continue;

        ear.reset();
        slider->setValue (slider->proportionOfLengthToValue (0.1), juce::sendNotificationSync);

        if (ear.last >= 0)
        {
            gainSlider = slider;
            gain = static_cast<juce::AudioProcessor&> (processor).getParameters()[ear.last];
            break;
        }
    }

    REQUIRE (gainSlider != nullptr);
    REQUIRE (gain != nullptr);
    REQUIRE_FALSE (juce::approximatelyEqual (gain->getValue(), gain->getDefaultValue()));
    ear.reset();
    doubleClick (*gainSlider);
    CHECK (juce::approximatelyEqual (gain->getValue(), gain->getDefaultValue()));
    CHECK (ear.gestureBegins == ear.gestureEnds);
    CHECK (ear.changes == 1);

    // ... and does nothing while the knob is disabled.
    gainSlider->setValue (gainSlider->proportionOfLengthToValue (0.1), juce::sendNotificationSync);
    const auto before = gain->getValue();
    gainSlider->setEnabled (false);
    ear.reset();
    doubleClick (*gainSlider);
    CHECK (juce::exactlyEqual (gain->getValue(), before));
    CHECK (ear.changes == 0);
    gainSlider->setEnabled (true);
    processor.removeListener (&ear);
}

TEST_CASE ("The page buttons switch pages and keep their widths", "[ui]")
{
    juce::ScopedJuceInitialiser_GUI gui;
    TempStorage storage;
    FXtendAudioProcessor processor (storage.root);
    std::unique_ptr<juce::AudioProcessorEditor> editor (processor.createEditor());

    std::vector<fxui::kit::SegmentedControl*> controls;
    collect (*editor, controls);
    REQUIRE (controls.size() == 1);
    auto& pages = *controls.front();
    REQUIRE (pages.size() == 4);

    const int widths[] = { 72, 58, 58, 84 };      // as wide as each name needs, as before the Kit

    for (int i = 0; i < 4; ++i)
        CHECK (pages.button (i).getWidth() == widths[i]);

    CHECK (pages.getSelectedIndex() == 1);         // Main
    CHECK (pages.button (1).getToggleState());

    std::vector<fxui::MixerView*> mixers;
    collect (*editor, mixers);
    REQUIRE (mixers.size() == 1);
    pages.button (2).triggerClick();
    CFRunLoopRunInMode (kCFRunLoopDefaultMode, 0.1, false);      // the click arrives as a message
    CHECK (mixers.front()->isVisible());
    CHECK (pages.button (2).getToggleState());
    CHECK_FALSE (pages.button (1).getToggleState());
}
