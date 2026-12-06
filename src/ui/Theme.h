#pragma once

#include "../engine/Patch.h"

#include <cheebow/audio/ui/Meter.h>
#include <cheebow/audio/ui/Theme.h>
#include <cheebow/audio/ui/Widgets.h>
#include <juce_gui_basics/juce_gui_basics.h>

namespace fxui
{

/** The CheebowAudioKit common UI (development/KIT.md). */
namespace kit = cheebow::audio::ui;

namespace Colours
{
    // The CHEEBOW series colours (the Kit's theme), so FXtend sits with FMLUME, POLYBRISK and SONOVEIL.
    const juce::Colour background { 0xff12131c };
    const juce::Colour panel      { 0xff1b1d2b };
    const juce::Colour control    { 0xff262940 };
    const juce::Colour outline    { 0xff34385a };
    const juce::Colour text       { 0xffe8e9f3 };
    const juce::Colour dimText    { 0xff9a9db8 };
    const juce::Colour warning    { 0xffffd23c };
    const juce::Colour danger     { 0xffff5470 };
}

/** The meter's colour below -9 dB (the series'). */
const juce::Colour meterGreen { 0xff5fe0a0 };

/** The series theme with FXtend's accent (the default one; the editor's look
    changes it with the FX type). */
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

/** The other end of the type's gradient (knob arcs, the name, the page underline). */
juce::Colour getAccentPartner (juce::Colour accent) noexcept;

/** The series look (the Kit's) with FXtend's accent per FX type, the value
    bars of the settings and the FX-type pictures on the type buttons. */
class Theme final : public kit::LookAndFeel
{
public:
    Theme();

    void setAccent (juce::Colour newAccent);
    juce::Colour getAccent() const noexcept { return theme().accent; }

    void drawLinearSlider (juce::Graphics&, int x, int y, int width, int height, float position,
                           float minPosition, float maxPosition, juce::Slider::SliderStyle, juce::Slider&) override;
    void drawButtonText (juce::Graphics&, juce::TextButton&, bool highlighted, bool down) override;
    juce::Label* createSliderTextBox (juce::Slider&) override;
};

/** The series typeface (kitTheme()). */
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
