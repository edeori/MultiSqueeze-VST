#include "MultiSqueezeLookAndFeel.h"
#include "MultiSqueezeFonts.h"

#include <cmath>

const juce::Colour MultiSqueezeLookAndFeel::background { 0xff14151d };
const juce::Colour MultiSqueezeLookAndFeel::panel { 0xff242530 };
const juce::Colour MultiSqueezeLookAndFeel::accent { 0xffb5a4ff };
const juce::Colour MultiSqueezeLookAndFeel::textPrimary { 0xffeaf2f5 };
const juce::Colour MultiSqueezeLookAndFeel::textDim { 0xffb8b8c7 };

juce::Colour MultiSqueezeLookAndFeel::bandColour (int band)
{
    static constexpr juce::uint32 colours[] { 0xffa58cff, 0xff56cebb, 0xffedb468, 0xff6baee9, 0xffea86b4, 0xffb7d77f };
    return juce::Colour (colours[juce::jmax (0, band) % 6]);
}

MultiSqueezeLookAndFeel::MultiSqueezeLookAndFeel()
{
    setColour (juce::Slider::textBoxTextColourId, accent);
    setColour (juce::Slider::textBoxBackgroundColourId, juce::Colour (0xff1a1b24));
    setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
    setColour (juce::ComboBox::backgroundColourId, panel);
    setColour (juce::ComboBox::textColourId, textPrimary);
    setColour (juce::ComboBox::outlineColourId, accent.withAlpha (0.35f));
    setColour (juce::ComboBox::arrowColourId, accent);
    setColour (juce::PopupMenu::backgroundColourId, juce::Colour (0xff141517));
    setColour (juce::PopupMenu::textColourId, textPrimary);
    setColour (juce::PopupMenu::highlightedBackgroundColourId, accent.withAlpha (0.3f));
    setColour (juce::Label::textColourId, textPrimary);

}

void MultiSqueezeLookAndFeel::drawRotarySlider (juce::Graphics& g, int x, int y, int width, int height,
                                                 float position, float start, float end, juce::Slider& slider)
{
    const auto bounds = juce::Rectangle<float> ((float) x, (float) y, (float) width, (float) height);
    const auto centre = bounds.getCentre();
    const auto r = juce::jmax (1.0f, juce::jmin (bounds.getWidth(), bounds.getHeight()) * 0.40f);
    const auto angle = start + position * (end - start);
    const auto ink = slider.isEnabled() ? accent : textDim.withAlpha (0.35f);
    const juce::PathStrokeType stroke (3.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);
    juce::Path track, value;
    track.addCentredArc (centre.x, centre.y, r, r, 0, start, end, true);
    value.addCentredArc (centre.x, centre.y, r, r, 0, start, angle, true);
    g.setColour (juce::Colour (0xff454655));
    g.strokePath (track, stroke);
    g.setColour (ink);
    g.strokePath (value, stroke);
    const auto face = juce::Rectangle<float> (1.65f*r, 1.65f*r).withCentre (centre);
    g.setGradientFill (juce::ColourGradient (juce::Colour (0xff424452), centre.x, face.getY(),
                                             juce::Colour (0xff2b2c37), centre.x, face.getBottom(), false));
    g.fillEllipse (face);
    const juce::Point<float> direction { std::sin (angle), -std::cos (angle) };
    g.setColour (slider.isEnabled() ? textPrimary : textDim.withAlpha (0.4f));
    g.drawLine ({ centre + direction * (r * 0.38f), centre + direction * (r * 0.70f) }, 2.4f);

}

void MultiSqueezeLookAndFeel::drawLinearSlider (juce::Graphics& g, int x, int y, int width, int height,
                                                 float position, float, float,
                                                 juce::Slider::SliderStyle style, juce::Slider& slider)
{
    if (style != juce::Slider::LinearHorizontal)
        return LookAndFeel_V4::drawLinearSlider (g, x, y, width, height, position, 0, 0, style, slider);
    auto track = juce::Rectangle<float> ((float) x, (float) y + height * 0.42f, (float) width, 5.0f);
    g.setColour (juce::Colour (0xff090a0c));
    g.fillRoundedRectangle (track, 2.5f);
    g.setColour (accent.withMultipliedAlpha (slider.isEnabled() ? 0.9f : 0.35f));
    g.fillRoundedRectangle (track.withRight (position), 2.5f);
    g.fillRoundedRectangle ({ position - 3.0f, (float) y + height * 0.22f, 6.0f, height * 0.56f }, 3.0f);
}

void MultiSqueezeLookAndFeel::drawButtonBackground (juce::Graphics& g, juce::Button& button,
                                                     const juce::Colour&, bool highlighted, bool down)
{
    auto bounds = button.getLocalBounds().toFloat().reduced (1.0f);
    const auto on = button.getToggleState();
    g.setColour (on ? accent.withAlpha (0.88f) : juce::Colour (0xff30313f));
    g.fillRoundedRectangle (bounds, 5.0f);
    if (highlighted || down)
    {
        g.setColour (juce::Colours::white.withAlpha (down ? 0.12f : 0.06f));
        g.fillRoundedRectangle (bounds, 5.0f);
    }
    g.setColour (on ? accent : juce::Colour (0xff34414b));
    g.drawRoundedRectangle (bounds, 5.0f, 1.0f);
}

void MultiSqueezeLookAndFeel::drawButtonText (juce::Graphics& g, juce::TextButton& button, bool, bool)
{
    g.setFont (getTextButtonFont (button, button.getHeight()));
    g.setColour ((button.getToggleState() ? background : textPrimary).withMultipliedAlpha (button.isEnabled() ? 1.0f : 0.40f));
    g.drawFittedText (button.getButtonText(), button.getLocalBounds().reduced (5, 2), juce::Justification::centred, 1);
}

juce::Font MultiSqueezeLookAndFeel::getTextButtonFont (juce::TextButton& button, int height)
{
    if ((bool) button.getProperties().getWithDefault (smallButtonProperty, false))
        return MultiSqueezeFonts::uiMedium (juce::jmin (10.5f, height * 0.52f));

    return MultiSqueezeFonts::uiMedium (juce::jmin (14.0f, height * 0.48f));
}

juce::Font MultiSqueezeLookAndFeel::getComboBoxFont (juce::ComboBox&) { return MultiSqueezeFonts::uiMedium (14.0f); }
juce::Font MultiSqueezeLookAndFeel::getPopupMenuFont() { return MultiSqueezeFonts::uiLight (15.0f); }
