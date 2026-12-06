#include "Theme.h"

namespace fxui
{

juce::Colour getAccent (fxtend::FxType type) noexcept
{
    switch (type)
    {
        case fxtend::FxType::impact:       return juce::Colour (0xffff6b5e);
        case fxtend::FxType::riser:        return juce::Colour (0xffffa53d);
        case fxtend::FxType::downlifter:   return juce::Colour (0xff5eb1ff);
        case fxtend::FxType::sweep:        return juce::Colour (0xff4fd6c4);
        case fxtend::FxType::clap:         return juce::Colour (0xffd78bff);
        case fxtend::FxType::subDrop:      return juce::Colour (0xff8ee06b);
    }

    return juce::Colour (0xffffa53d);
}

juce::Colour getAccentPartner (juce::Colour accent) noexcept
{
    // Each type's colour runs into a neighbour, as the series accents do (POLYBRISK orange -> pink, FMLUME cyan -> violet)
    static const std::pair<juce::uint32, juce::uint32> pairs[] = { { 0xffff6b5e, 0xffffa53d }, { 0xffffa53d, 0xffffd36b }, { 0xff5eb1ff, 0xff8e8cff },
                                                                  { 0xff4fd6c4, 0xff5eb1ff }, { 0xffd78bff, 0xffff7eb6 }, { 0xff8ee06b, 0xff4fd6c4 } };
    for (const auto& [from, to] : pairs)
        if (accent.getARGB() == from)
            return juce::Colour (to);

    return accent.brighter (0.3f);
}

void paintPanel (juce::Graphics& g, juce::Rectangle<float> bounds)
{
    kit::paintPanel (g, bounds.toNearestInt(), kitTheme());       // the series panel
}

void drawTypeGlyph (juce::Graphics& g, juce::Rectangle<float> area, fxtend::FxType type, juce::Colour colour)
{
    using fxtend::FxType;
    g.setColour (colour);

    if (type == FxType::subDrop)
    {
        // A low tone sliding down: a wave that gets slower.
        juce::Path wave;

        for (int i = 0; i <= 48; ++i)
        {
            const float x = (float) i / 48.0f;
            const float y = std::sin (6.2831853f * (3.2f * x - 1.5f * x * x)) * (1.0f - 0.25f * x);
            const juce::Point<float> point (area.getX() + x * area.getWidth(), area.getCentreY() - y * area.getHeight() * 0.42f);

            if (i == 0)
                wave.startNewSubPath (point);
            else
                wave.lineTo (point);
        }

        g.strokePath (wave, juce::PathStrokeType (1.8f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        return;
    }

    // Loudness over time, drawn as bars mirrored around the middle.
    const auto loudness = [type] (float x)
    {
        switch (type)
        {
            case FxType::impact:        return std::exp (-3.6f * x);
            case FxType::riser:         return 0.1f + 0.9f * x * x;
            case FxType::downlifter:    return 0.1f + 0.9f * (1.0f - x) * (1.0f - x);
            case FxType::sweep:         return 0.12f + 0.88f * std::sin (3.1415927f * x) * std::sin (3.1415927f * x);
            case FxType::clap:          return x < 0.5f ? (((int) (x * 12.0f)) % 2 == 0 ? 1.0f : 0.12f) : 0.75f * std::exp (-5.0f * (x - 0.5f));
            case FxType::subDrop:       break;
        }

        return 0.5f;
    };

    const int bars = 9;
    const float step = area.getWidth() / (float) bars;

    for (int i = 0; i < bars; ++i)
    {
        const float height = juce::jmax (2.0f, loudness ((float) i / (float) (bars - 1)) * area.getHeight());
        g.fillRoundedRectangle (area.getX() + (float) i * step, area.getCentreY() - height * 0.5f, step * 0.62f, height, step * 0.3f);
    }
}

const kit::Theme& kitTheme()
{
    static const kit::Theme theme = []
    {
        const juce::Colour accent (0xffffa53d);
        return kit::Theme::series ("FXtend", accent, getAccentPartner (accent));
    }();
    return theme;
}

const kit::Interaction& interaction()
{
    // The way juce::Slider behaves on its own, which is how FXtend's controls
    // have always worked: no fine mode, no double-click or Alt-click reset,
    // no menu, and the right button drags like the left.
    static const kit::Interaction rules = []
    {
        kit::Interaction i;
        i.dragPixels = 250;
        i.fineDragPixels = 250;
        i.doubleClick = kit::Interaction::DoubleClick::none;
        i.altClickResets = false;
        i.contextMenu = false;
        i.rightClickDrags = true;
        return i;
    }();
    return rules;
}

const kit::MeterScale& meterScale()
{
    static const kit::MeterScale scale { -60.0f, -9.0f, -1.0f, 0.0f, 0.86f };
    return scale;
}

void resetOnDoubleClickLikeJuce (kit::ValueSlider& slider)
{
    slider.onDoubleClick = [&slider]
    {
        const double target = slider.getDoubleClickReturnValue();

        if (slider.isDoubleClickReturnEnabled() && slider.getSliderStyle() != juce::Slider::IncDecButtons
            && slider.getMinimum() <= target && slider.getMaximum() >= target)
        {
            const juce::Slider::ScopedDragNotification drag (slider);
            slider.setValue (target, juce::sendNotificationSync);
        }
    };
}

Theme::Theme() : kit::LookAndFeel (kitTheme())
{
    interaction = fxui::interaction();
}

void Theme::setAccent (juce::Colour newAccent)
{
    if (newAccent == getAccent())
        return;

    auto changed = theme();
    changed.accent = changed.accentGradientStart = newAccent;
    changed.accentPartner = getAccentPartner (newAccent);
    setTheme (std::move (changed));
}

void Theme::drawLinearSlider (juce::Graphics& g, int x, int y, int width, int height, float position,
                              float minPosition, float maxPosition, juce::Slider::SliderStyle style, juce::Slider& slider)
{
    // The value bars of the settings are FXtend's (the Kit has none); the mixer faders and the rest are the series'.
    if (style != juce::Slider::LinearBar)
    {
        kit::LookAndFeel::drawLinearSlider (g, x, y, width, height, position, minPosition, maxPosition, style, slider);
        return;
    }

    // A value field in the series' style: the field of the combo boxes and buttons, and under the value the series'
    // slider (an outline track, the accent's gradient from the start or, for a range around zero, from the middle, a round thumb).
    const auto bounds = juce::Rectangle<int> (x, y, width, height).toFloat();
    const auto& tok = theme();
    const float alpha = slider.isEnabled() ? 1.0f : tok.disabledAlpha;
    const float radius = tok.controlRadius;
    const bool hover = slider.isMouseOverOrDragging() && slider.isEnabled();

    g.setColour ((hover ? tok.panelRaised.brighter (tok.hoverBrighten) : tok.panelRaised).withMultipliedAlpha (alpha));
    g.fillRoundedRectangle (bounds, radius);
    g.setColour (tok.outline.withMultipliedAlpha (alpha));
    g.drawRoundedRectangle (bounds.reduced (0.5f), radius, 1.0f);

    const auto track = juce::Rectangle<float> (bounds.getX() + 9.0f, bounds.getBottom() - 6.5f, bounds.getWidth() - 18.0f, 3.0f);
    const float proportion = juce::jlimit (0.0f, 1.0f, (position - bounds.getX()) / juce::jmax (1.0f, bounds.getWidth()));
    const float at = track.getX() + proportion * track.getWidth();
    const bool bipolar = slider.getProperties()["bipolar"]
                         || (slider.getMinimum() < 0.0 && juce::approximatelyEqual (slider.getMinimum(), -slider.getMaximum()));
    const float from = bipolar ? track.getCentreX() : track.getX();

    g.setColour (tok.outline.withMultipliedAlpha (alpha));
    g.fillRoundedRectangle (track, 1.5f);
    g.setGradientFill (juce::ColourGradient (tok.accentGradientStart.withMultipliedAlpha (alpha), track.getX(), 0.0f,
                                             tok.accentPartner.withMultipliedAlpha (alpha), track.getRight(), 0.0f, false));
    g.fillRoundedRectangle (juce::Rectangle<float> (juce::jmin (from, at), track.getY(), std::abs (at - from), track.getHeight()), 1.5f);

    g.setColour ((hover ? juce::Colours::white : tok.text).withMultipliedAlpha (alpha));
    g.fillEllipse (at - 3.5f, track.getCentreY() - 3.5f, 7.0f, 7.0f);
}

void Theme::drawButtonText (juce::Graphics& g, juce::TextButton& button, bool, bool)
{
    const auto colour = button.findColour (button.getToggleState() ? juce::TextButton::textColourOnId : juce::TextButton::textColourOffId)
                            .withMultipliedAlpha (button.isEnabled() ? 1.0f : 0.5f);
    const auto textFont = getTextButtonFont (button, button.getHeight());       // the series button font
    auto bounds = button.getLocalBounds().toFloat().reduced (6.0f, 0.0f);

    // FX type buttons carry a picture of the type next to their name.
    if (const auto* type = button.getProperties().getVarPointer ("fxType"))
    {
        const float glyphWidth = 26.0f, gap = 9.0f;
        const float textWidth = juce::GlyphArrangement::getStringWidth (textFont, button.getButtonText());
        const float total = juce::jmin (bounds.getWidth(), glyphWidth + gap + textWidth);
        auto content = bounds.withSizeKeepingCentre (total, bounds.getHeight());
        const auto fxType = (fxtend::FxType) (int) *type;

        drawTypeGlyph (g, content.removeFromLeft (glyphWidth).withSizeKeepingCentre (glyphWidth, 16.0f), fxType,
                       button.getToggleState() ? colour : fxui::getAccent (fxType));
        content.removeFromLeft (gap);
        bounds = content;
    }

    g.setColour (colour);
    g.setFont (textFont);
    g.drawFittedText (button.getButtonText(), bounds.toNearestInt(), juce::Justification::centred, 1, 0.8f);
}

juce::Label* Theme::createSliderTextBox (juce::Slider& slider)
{
    auto* label = LookAndFeel_V4::createSliderTextBox (slider);
    label->setFont (font (slider.getSliderStyle() == juce::Slider::LinearBar ? 13.5f : 14.0f, slider.getSliderStyle() != juce::Slider::LinearBar));

    // Set here rather than looked up: a control built before it is on screen
    // would otherwise pick up the default look's outline and colours.
    label->setColour (juce::Label::outlineColourId, juce::Colours::transparentBlack);
    label->setColour (juce::Label::backgroundColourId, juce::Colours::transparentBlack);
    label->setColour (juce::Label::textColourId, Colours::text);
    label->setColour (juce::TextEditor::outlineColourId, juce::Colours::transparentBlack);

    // In a value field, the value sits above the slider track, and the field stays in sight while a value is typed
    if (slider.getSliderStyle() == juce::Slider::LinearBar)
    {
        label->setBorderSize ({ 0, 4, 7, 4 });
        label->setColour (juce::Label::backgroundWhenEditingColourId, juce::Colours::transparentBlack);
    }

    return label;
}

} // namespace fxui
