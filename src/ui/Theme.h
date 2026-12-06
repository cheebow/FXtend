#pragma once

#include "../engine/Patch.h"

#include <cheebow/audio/ui/Meter.h>
#include <cheebow/audio/ui/Theme.h>
#include <cheebow/audio/ui/Widgets.h>
#include <juce_gui_basics/juce_gui_basics.h>

namespace fxui
{

/** The CheebowAudioKit common UI (docs/KIT.md). */
namespace kit = cheebow::audio::ui;

namespace Colours
{
    const juce::Colour background { 0xff14161b };
    const juce::Colour panel      { 0xff1c1f26 };
    const juce::Colour control    { 0xff2a2e38 };
    const juce::Colour outline    { 0xff3a3f4b };
    const juce::Colour text       { 0xffe6e9ef };
    const juce::Colour dimText    { 0xff8d94a3 };
    const juce::Colour warning    { 0xffffc857 };
    const juce::Colour danger     { 0xffff5c5c };
}

/** The meter's colour below -9 dB. */
const juce::Colour meterGreen { 0xff6fd08c };

/** FXtend's colours, typeface and corner radii as the Kit's theme (the accent
    is the default one; the editor's look changes it with the FX type). */
const kit::Theme& kitTheme();

/** How the knobs, faders and bars respond to the mouse: as juce::Slider does
    on its own (drag 250 px for the whole range, the right button drags too). */
const kit::Interaction& interaction();

/** The output meter: -60 dB at the bottom, yellow above -9 dB, red above -1 dB, falling by 0.86 a frame. */
const kit::MeterScale& meterScale();

/** A double-click returns the slider to the value its parameter attachment set
    (the parameter's default), exactly as juce::Slider does: one gesture, sent at
    once, and nothing when the slider is disabled or has no such value. */
void resetOnDoubleClickLikeJuce (kit::ValueSlider& slider);

/** Each FX type has its own accent so the current type is obvious at a glance. */
juce::Colour getAccent (fxtend::FxType type) noexcept;

/** FXtend's look on top of the Kit's: the glowing knobs, the faders and bars,
    the buttons with the FX-type pictures, and FXtend's colours. */
class Theme final : public kit::LookAndFeel
{
public:
    Theme();

    void setAccent (juce::Colour newAccent);
    juce::Colour getAccent() const noexcept { return theme().accent; }

    void drawRotarySlider (juce::Graphics&, int x, int y, int width, int height, float position,
                           float startAngle, float endAngle, juce::Slider&) override;

    void drawLinearSlider (juce::Graphics&, int x, int y, int width, int height, float position,
                           float minPosition, float maxPosition, juce::Slider::SliderStyle, juce::Slider&) override;

    void drawButtonBackground (juce::Graphics&, juce::Button&, const juce::Colour& backgroundColour,
                               bool highlighted, bool down) override;

    void drawToggleButton (juce::Graphics&, juce::ToggleButton&, bool highlighted, bool down) override;

    void drawComboBox (juce::Graphics&, int width, int height, bool down, int buttonX, int buttonY,
                       int buttonW, int buttonH, juce::ComboBox&) override;

    void drawButtonText (juce::Graphics&, juce::TextButton&, bool highlighted, bool down) override;

    juce::Label* createSliderTextBox (juce::Slider&) override;
    juce::Font getTextButtonFont (juce::TextButton&, int buttonHeight) override;
    juce::Font getComboBoxFont (juce::ComboBox&) override;
    juce::Font getLabelFont (juce::Label&) override;
    juce::Font getPopupMenuFont() override;

protected:
    void themeChanged() override;

private:
    void applyFxtendColours();
};

/** FXtend's typeface (kitTheme()). */
inline juce::Font font (float size, bool bold = false)
{
    return kitTheme().font (size, bold);
}

/** The soft card every section of the editor sits on. */
void paintPanel (juce::Graphics&, juce::Rectangle<float> bounds);

/** A small picture of what an FX type sounds like over time (its loudness
    shape), used on the type buttons. */
void drawTypeGlyph (juce::Graphics&, juce::Rectangle<float> area, fxtend::FxType type, juce::Colour colour);

} // namespace fxui
