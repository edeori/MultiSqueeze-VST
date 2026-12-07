#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <array>
#include <memory>

#include "PluginProcessor.h"
#include "SpectrumAnalyzer.h"
#include "MultiSqueezeLookAndFeel.h"

#if defined (JUCE_LAYOUT_TUNER) && JUCE_LAYOUT_TUNER
#include "Debug/JuceLayoutTuner.h"
#endif

class MultiSqueezeAudioProcessorEditor final : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit MultiSqueezeAudioProcessorEditor (MultiSqueezeAudioProcessor&);
    ~MultiSqueezeAudioProcessorEditor() override;
    void paint (juce::Graphics&) override;
    void resized() override;

private:
    using SliderAttachment = juce::AudioProcessorValueTreeState::SliderAttachment;
    using ButtonAttachment = juce::AudioProcessorValueTreeState::ButtonAttachment;

    void timerCallback() override;
    void attachSelectedBand();
    void refreshBandReadout();
    void configureKnob (juce::Slider&, juce::Label&, const juce::String&, const juce::String&, int decimals);
    static float parseFrequency (const juce::String&);

    MultiSqueezeLookAndFeel lookAndFeel;
    MultiSqueezeAudioProcessor& audioProcessor;
    juce::Image logoImage;
    juce::Component logoLayoutTarget, gainReductionMeterLayoutTarget;
    SpectrumAnalyzer spectrum;

    juce::Label makerLabel, titleLabel, versionLabel;
    juce::TextButton bypassButton { "BYPASS" };
    juce::TextButton lookaheadButton { "LOOKAHEAD" };
    std::unique_ptr<ButtonAttachment> bypassAttachment, lookaheadAttachment;

    juce::Label inspectLabel, bandLabel, lowEdgeLabel, highEdgeLabel, detectorLabel, gainReductionLabel;
    juce::TextButton previousBandButton { "<" }, nextBandButton { ">" };
    juce::TextButton addBandButton { "+ ADD BAND" }, removeBandButton { "- REMOVE" };
    juce::TextButton compressorBypassButton { "COMP BYPASS" }, soloButton { "SOLO" }, muteButton { "MUTE" };
    juce::TextButton autoGainButton { "AUTO GAIN" };
    juce::ComboBox dynamicsBox, sidechainBox;
    juce::TextButton freeBandsButton { "FREE BANDS" };
    std::unique_ptr<ButtonAttachment> freeBandsAttachment;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> dynamicsAttachment;
    juce::TextButton dawSendButton { "SIDECHAIN" };

    std::array<juce::Slider, 7> bandSliders;
    std::array<juce::Label, 7> bandSliderLabels;
    std::array<std::unique_ptr<SliderAttachment>, 7> bandSliderAttachments;
    unsigned menuMask = 0;
    std::unique_ptr<ButtonAttachment> compressorBypassAttachment, soloAttachment, muteAttachment, autoGainAttachment;

    juce::Label spectrumTitle, spectrumHint, outputLabel;
    juce::Slider outputSlider;
    std::unique_ptr<SliderAttachment> outputAttachment;
    juce::TextButton timingButton { "MB TIMING" };
    std::unique_ptr<ButtonAttachment> timingAttachment;
    bool attachedMbTiming = false;
    int attachedBand = -1;

#if defined (JUCE_LAYOUT_TUNER) && JUCE_LAYOUT_TUNER
    std::unique_ptr<juce_layout_tuner::Overlay> layoutTuner;
#endif

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MultiSqueezeAudioProcessorEditor)
};
