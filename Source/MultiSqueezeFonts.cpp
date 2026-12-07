#include "MultiSqueezeFonts.h"
#include "BinaryData.h"

namespace MultiSqueezeFonts
{
    juce::Font title (float size)
    {
        static const auto face = juce::Typeface::createSystemTypefaceFor (BinaryData::OxaniumBold_ttf,
                                                                           BinaryData::OxaniumBold_ttfSize);
        return juce::Font (juce::FontOptions (face)).withHeight (size);
    }

    juce::Font uiLight (float size)  { return juce::Font (juce::FontOptions (size)); }
    juce::Font uiMedium (float size) { return juce::Font (juce::FontOptions (size, juce::Font::bold)); }
    juce::Font numeric (float size)
    {
        static const auto face = juce::Typeface::createSystemTypefaceFor (BinaryData::RajdhaniMedium_ttf,
                                                                           BinaryData::RajdhaniMedium_ttfSize);
        return juce::Font (juce::FontOptions (face)).withHeight (size);
    }
}
