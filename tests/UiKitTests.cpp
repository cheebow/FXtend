// The editor on the CheebowAudioKit common UI (docs/KIT.md): FXtend's look and
// the way its controls respond stay what they were before the Kit.
#include "PluginTestSupport.h"
#include "PluginEditor.h"

#include <catch2/catch_test_macros.hpp>

#include <CoreFoundation/CoreFoundation.h>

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

TEST_CASE ("The Kit theme holds FXtend's colours, typeface and corners", "[ui]")
{
    const auto& theme = fxui::kitTheme();
    CHECK (theme.background == fxui::Colours::background);
    CHECK (theme.panel == fxui::Colours::panel);
    CHECK (theme.panelRaised == fxui::Colours::control);
    CHECK (theme.outline == fxui::Colours::outline);
    CHECK (theme.text == fxui::Colours::text);
    CHECK (theme.textSecondary == fxui::Colours::dimText);
    CHECK (theme.bad == fxui::Colours::danger);
    CHECK (theme.meterLow == fxui::meterGreen);
    CHECK (theme.meterMid == fxui::Colours::warning);
    CHECK (theme.meterHigh == fxui::Colours::danger);
    CHECK (juce::exactlyEqual (theme.panelRadius, 9.0f));

    // The same face as FXtend always used: Avenir Next, Medium and Demi Bold, 6 % larger.
    for (const bool bold : { false, true })
    {
        const auto kit = fxui::font (13.0f, bold);
        const juce::Font before (juce::FontOptions().withName ("Avenir Next").withStyle (bold ? "Demi Bold" : "Medium").withHeight (13.0f * 1.06f));
        CHECK (kit.getTypefaceName() == before.getTypefaceName());
        CHECK (kit.getTypefaceStyle() == before.getTypefaceStyle());
        CHECK (juce::exactlyEqual (kit.getHeight(), before.getHeight()));
    }

    const auto& scale = fxui::meterScale();
    CHECK (juce::exactlyEqual (scale.minDb, -60.0f));
    CHECK (juce::exactlyEqual (scale.decay, 0.86f));
    CHECK (scale.limitLevel <= 0.0f);       // no LIMIT mark: FXtend has its clip light
}

TEST_CASE ("The look keeps FXtend's colours and follows the FX type", "[ui]")
{
    fxui::Theme look;
    juce::LookAndFeel_V4 juceDefaults;     // (getPopupMenuFont is not const)

    CHECK (look.findColour (juce::TextButton::textColourOffId) == fxui::Colours::text);
    CHECK (look.findColour (juce::TextButton::textColourOnId) == fxui::Colours::background);
    CHECK (look.findColour (juce::PopupMenu::headerTextColourId) == fxui::Colours::dimText);
    CHECK (look.findColour (juce::TextEditor::backgroundColourId) == fxui::Colours::control);
    CHECK (look.findColour (juce::CaretComponent::caretColourId) == fxui::Colours::text);

    // Colours FXtend never set stay JUCE's (text being typed, tooltips, scroll bars)
    for (const int id : { (int) juce::Label::backgroundWhenEditingColourId, (int) juce::Label::outlineWhenEditingColourId, (int) juce::TooltipWindow::backgroundColourId,
                          (int) juce::ScrollBar::thumbColourId, (int) juce::ToggleButton::tickColourId, (int) juce::Slider::trackColourId })
        CHECK (look.findColour (id) == juceDefaults.findColour (id));

    // The confirmation dialogs are drawn in FXtend's colours
    CHECK (look.findColour (juce::AlertWindow::backgroundColourId) == fxui::Colours::panel);

    const auto riser = fxui::getAccent (FxType::riser);
    look.setAccent (riser);
    CHECK (look.getAccent() == riser);
    CHECK (look.findColour (juce::TextButton::buttonOnColourId) == riser);
    CHECK (look.findColour (juce::PopupMenu::highlightedBackgroundColourId) == riser);
    CHECK (look.findColour (juce::TextEditor::focusedOutlineColourId) == riser);
    CHECK (look.findColour (juce::TextButton::textColourOffId) == fxui::Colours::text);       // FXtend's again after the change
    CHECK (look.findColour (juce::Label::backgroundWhenEditingColourId) == juceDefaults.findColour (juce::Label::backgroundWhenEditingColourId));
    CHECK (juce::exactlyEqual (look.getPopupMenuFont().getHeight(), juceDefaults.getPopupMenuFont().getHeight()));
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
