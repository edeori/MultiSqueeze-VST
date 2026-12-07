#include "PluginEditor.h"
#include "MultiSqueezeFonts.h"
#include "BinaryData.h"
#include <cmath>
#include <initializer_list>
#include <utility>

namespace
{
    constexpr float referenceWidth = 1180.0f;
    constexpr float referenceHeight = 720.0f;

    void styleCaption (juce::Label& label, const juce::String& text)
    {
        label.setText (text, juce::dontSendNotification);
        label.setFont (MultiSqueezeFonts::uiMedium (15.0f));
        label.setColour (juce::Label::textColourId, MultiSqueezeLookAndFeel::textDim);
        label.setJustificationType (juce::Justification::centredLeft);
    }
}

MultiSqueezeAudioProcessorEditor::MultiSqueezeAudioProcessorEditor (MultiSqueezeAudioProcessor& owner)
    : AudioProcessorEditor (&owner), audioProcessor (owner), spectrum (owner)
{
    setLookAndFeel (&lookAndFeel);
    logoImage = juce::ImageFileFormat::loadFrom (BinaryData::moth_logo_png, (size_t) BinaryData::moth_logo_pngSize);

    for (auto* target : { &logoLayoutTarget, &gainReductionMeterLayoutTarget })
    {
        target->setInterceptsMouseClicks (false, false);
        addAndMakeVisible (*target);
    }

    makerLabel.setText ("MOTH PRODUCTION", juce::dontSendNotification);
    makerLabel.setFont (MultiSqueezeFonts::uiLight (12.0f));
    makerLabel.setColour (juce::Label::textColourId, juce::Colour (0xffa8adb7));
    addAndMakeVisible (makerLabel);

    titleLabel.setText ("MultiSqueeze", juce::dontSendNotification);
    titleLabel.setFont (MultiSqueezeFonts::title (30.0f));
    addAndMakeVisible (titleLabel);
    versionLabel.setText ("v" + juce::String (JucePlugin_VersionString), juce::dontSendNotification);
    versionLabel.setFont (MultiSqueezeFonts::uiLight (12.0f));
    versionLabel.setColour (juce::Label::textColourId, MultiSqueezeLookAndFeel::textDim);
    addAndMakeVisible (versionLabel);

    bypassButton.setClickingTogglesState (true);
    addAndMakeVisible (bypassButton);
    bypassAttachment = std::make_unique<ButtonAttachment> (audioProcessor.apvts, ParamIDs::bypass, bypassButton);

    lookaheadButton.setClickingTogglesState (true);
    lookaheadButton.setButtonText ("LOOKAHEAD  5 ms");
    lookaheadButton.setTooltip ("Delays the audio a few milliseconds so every band's compressor can react just before a transient arrives, instead of after. Adds that same amount of processing latency while enabled.");
    addAndMakeVisible (lookaheadButton);
    lookaheadAttachment = std::make_unique<ButtonAttachment> (audioProcessor.apvts, ParamIDs::lookahead, lookaheadButton);

    styleCaption (inspectLabel, "Band limits");
    addAndMakeVisible (inspectLabel);
    bandLabel.setFont (MultiSqueezeFonts::title (24.0f));
    bandLabel.setColour (juce::Label::textColourId, MultiSqueezeLookAndFeel::accent);
    bandLabel.setJustificationType (juce::Justification::centred);
    addAndMakeVisible (bandLabel);
    for (auto* button : { &previousBandButton, &nextBandButton, &addBandButton, &removeBandButton,
                          &compressorBypassButton, &soloButton, &muteButton, &autoGainButton })
        addAndMakeVisible (*button);
    compressorBypassButton.setClickingTogglesState (true);
    compressorBypassButton.setButtonText ("BYPASS");
    compressorBypassButton.setTooltip ("Bypass compression for the selected band");
    soloButton.setClickingTogglesState (true);
    muteButton.setClickingTogglesState (true);
    autoGainButton.setClickingTogglesState (true);
    autoGainButton.setButtonText ("AUTO");
    autoGainButton.getProperties().set (MultiSqueezeLookAndFeel::smallButtonProperty, true);
    autoGainButton.setTooltip ("Applies make-up gain scaled to how much this band is currently reducing (up to half the maximum, at 0 dBFS). Zero when nothing is being compressed. Perfectly synced to the compressor's own envelope, so it can't lag or pump. Combine with Makeup gain for extra trim.");
    addBandButton.onClick = [this] { audioProcessor.addBand(); refreshBandReadout(); };
    removeBandButton.onClick = [this] { audioProcessor.removeSelectedBand(); refreshBandReadout(); };
    previousBandButton.onClick = [this] { audioProcessor.selectAdjacentBand (-1); };
    nextBandButton.onClick = [this] { audioProcessor.selectAdjacentBand (1); };

    configureKnob (bandSliders[0], bandSliderLabels[0], "Threshold", " dB", 1);
    configureKnob (bandSliders[1], bandSliderLabels[1], "Ratio", ":1", 2);
    configureKnob (bandSliders[2], bandSliderLabels[2], "Attack", " ms", 1);
    configureKnob (bandSliders[3], bandSliderLabels[3], "Release", " ms", 0);
    configureKnob (bandSliders[4], bandSliderLabels[4], "Makeup", " dB", 1);
    configureKnob (bandSliders[5], bandSliderLabels[5], "Knee", " dB", 1);
    configureKnob (bandSliders[6], bandSliderLabels[6], "Range", " dB", 1);
    bandSliders[6].setTooltip ("Maximum dynamic gain change. Negative attenuates, positive boosts.");
    timingButton.setClickingTogglesState (true);
    timingButton.setTooltip ("Use percentage attack and release with a band-dependent peak hold.");
    addAndMakeVisible (timingButton);
    dynamicsBox.addItemList ({ "Classic", "Compress", "Expand" }, 1);
    dynamicsBox.setTooltip ("Classic uses the original unlimited compressor. Compress and Expand use the signed Range.");
    addAndMakeVisible (dynamicsBox);
    freeBandsButton.setClickingTogglesState (true);
    freeBandsButton.setTooltip ("Process independent regions with dynamic EQ. Turn off to use the crossover bank.");
    addAndMakeVisible (freeBandsButton);
    freeBandsAttachment = std::make_unique<ButtonAttachment> (audioProcessor.apvts, ParamIDs::freeBands, freeBandsButton);
    bandSliders[0].setTooltip ("Lowering Threshold increases gain reduction. Raise Makeup gain, or enable Auto Gain, to trim the level back up.");
    bandSliders[4].setTooltip ("Manual trim applied after compression.");
    bandSliders[5].setTooltip ("Width of the soft-knee transition around Threshold. 0 dB is a hard knee (compression starts abruptly at Threshold); wider values blend in more gradually.");

    styleCaption (detectorLabel, "Detector input");
    addAndMakeVisible (detectorLabel);
    sidechainBox.setTooltip ("Use this band, another active band, or an external sidechain as the detector.");
    sidechainBox.onChange = [this]
    {
        const int id = sidechainBox.getSelectedId();
        const int source = id - 1 - MultiSqueezeConstants::numSidechainBuses;
        if (attachedBand != audioProcessor.getSelectedBand() || id <= 0 || (source > 0 && (audioProcessor.activeBandMask() & (1u << (source - 1))) == 0))
            return;
        auto set = [this] (const juce::String& parameterID, int value)
        {
            auto* parameter = audioProcessor.apvts.getParameter (parameterID);
            const auto normalised = parameter->convertTo0to1 ((float) value);
            if (parameter->getValue() != normalised)
            {
                parameter->beginChangeGesture();
                parameter->setValueNotifyingHost (normalised);
                parameter->endChangeGesture();
            }
        };
        if (source <= 0)
            set (ParamIDs::sidechain (attachedBand), id - 1);
        set (ParamIDs::detectorBand (attachedBand), juce::jmax (0, source));
    };
    addAndMakeVisible (sidechainBox);
    if (audioProcessor.wrapperType == juce::AudioProcessor::wrapperType_AudioUnit)
    {
        addAndMakeVisible (dawSendButton);
        dawSendButton.setTooltip (audioProcessor.usesSharedDawSend
            ? "Use the Studio One sidechain send to control this band."
            : "Expose this band as a named sidechain destination in the DAW.");
        dawSendButton.onClick = [this]
        {
            audioProcessor.toggleDawSend (audioProcessor.getSelectedBand());
            refreshBandReadout();
        };
    }

    auto configureEdge = [this] (juce::Label& label)
    {
        label.setFont (MultiSqueezeFonts::numeric (13.0f));
        label.setColour (juce::Label::textColourId, MultiSqueezeLookAndFeel::accent);
        label.setColour (juce::Label::backgroundColourId, juce::Colour (0xff0c0c0e));
        label.setColour (juce::Label::outlineColourId, MultiSqueezeLookAndFeel::accent.withAlpha (0.35f));
        label.setColour (juce::Label::outlineWhenEditingColourId, MultiSqueezeLookAndFeel::accent);
        label.setJustificationType (juce::Justification::centred);
        addAndMakeVisible (label);
    };
    configureEdge (lowEdgeLabel);
    configureEdge (highEdgeLabel);
    lowEdgeLabel.onTextChange = [this]
    {
        audioProcessor.setBandLowerFrequency (audioProcessor.getSelectedBand(), parseFrequency (lowEdgeLabel.getText()));
    };
    highEdgeLabel.onTextChange = [this]
    {
        audioProcessor.setBandUpperFrequency (audioProcessor.getSelectedBand(), parseFrequency (highEdgeLabel.getText()));
    };

    gainReductionLabel.setFont (MultiSqueezeFonts::numeric (14.0f));
    gainReductionLabel.setColour (juce::Label::textColourId, juce::Colour (0xffdff47a));
    gainReductionLabel.setJustificationType (juce::Justification::centred);
    addAndMakeVisible (gainReductionLabel);

    styleCaption (spectrumTitle, "Band dynamics");
    addAndMakeVisible (spectrumTitle);
   #if JUCE_MAC
    const juce::String auditionKey ("Cmd");
   #else
    const juce::String auditionKey ("Ctrl");
   #endif
    spectrumHint.setText (auditionKey + " + hover to solo    |    Drag gain handles or THR",
                          juce::dontSendNotification);
    spectrumHint.setFont (MultiSqueezeFonts::uiLight (12.0f));
    spectrumHint.setColour (juce::Label::textColourId, MultiSqueezeLookAndFeel::textDim);
    spectrumHint.setJustificationType (juce::Justification::centredRight);
    addAndMakeVisible (spectrumHint);
    addAndMakeVisible (spectrum);

    styleCaption (outputLabel, "Master output");
    addAndMakeVisible (outputLabel);
    outputSlider.setSliderStyle (juce::Slider::LinearHorizontal);
    outputSlider.setTextBoxStyle (juce::Slider::TextBoxRight, false, 75, 24);
    outputSlider.setTextValueSuffix (" dB");
    outputSlider.setNumDecimalPlacesToDisplay (1);
    addAndMakeVisible (outputSlider);
    outputAttachment = std::make_unique<SliderAttachment> (audioProcessor.apvts, ParamIDs::output, outputSlider);

    refreshBandReadout();
    setResizable (true, true);
    setResizeLimits (900, 549, 1600, 976);
    if (auto* constrainer = getConstrainer())
        constrainer->setFixedAspectRatio ((double) referenceWidth / (double) referenceHeight);
    setSize (1180, 720);

#if defined (JUCE_LAYOUT_TUNER) && JUCE_LAYOUT_TUNER
    layoutTuner = std::make_unique<juce_layout_tuner::Overlay> (
        *this, juce::Rectangle<int> (0, 0, (int) referenceWidth, (int) referenceHeight), 8);

    for (const auto& target : std::initializer_list<std::pair<juce::Component*, const char*>> {
             { &makerLabel, "makerLabel" }, { &titleLabel, "titleLabel" },
             { &versionLabel, "versionLabel" },
             { &bypassButton, "bypassButton" }, { &lookaheadButton, "lookaheadButton" },
             { &inspectLabel, "inspectLabel" }, { &bandLabel, "bandLabel" },
             { &lowEdgeLabel, "lowEdgeLabel" },
             { &highEdgeLabel, "highEdgeLabel" }, { &detectorLabel, "detectorLabel" },
             { &gainReductionLabel, "gainReductionLabel" }, { &previousBandButton, "previousBandButton" },
             { &nextBandButton, "nextBandButton" }, { &addBandButton, "addBandButton" },
             { &removeBandButton, "removeBandButton" }, { &compressorBypassButton, "compressorBypassButton" },
             { &soloButton, "soloButton" }, { &muteButton, "muteButton" },
             { &autoGainButton, "autoGainButton" }, { &sidechainBox, "sidechainBox" },
             { &spectrumTitle, "spectrumTitle" }, { &spectrum, "spectrum" },
             { &outputLabel, "outputLabel" }, { &outputSlider, "outputSlider" },
             { &logoLayoutTarget, "logoLayoutTarget" },
             { &gainReductionMeterLayoutTarget, "gainReductionMeterLayoutTarget" } })
        layoutTuner->addTarget (*target.first, target.second);

    for (int i = 0; i < (int) bandSliders.size(); ++i)
    {
        layoutTuner->addTarget (bandSliderLabels[(size_t) i], "bandSliderLabels[" + juce::String (i) + "]");
        layoutTuner->addTarget (bandSliders[(size_t) i], "bandSliders[" + juce::String (i) + "]");
    }

    addAndMakeVisible (*layoutTuner);
    layoutTuner->setBounds (getLocalBounds());
    layoutTuner->activate (true);
#endif

    startTimerHz (20);
}

MultiSqueezeAudioProcessorEditor::~MultiSqueezeAudioProcessorEditor()
{
    stopTimer();
    setLookAndFeel (nullptr);
}

void MultiSqueezeAudioProcessorEditor::configureKnob (juce::Slider& slider, juce::Label& label,
                                                       const juce::String& name, const juce::String& suffix,
                                                       int decimals)
{
    styleCaption (label, name);
    label.setJustificationType (juce::Justification::centred);
    addAndMakeVisible (label);
    slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
    slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 74, 23);
    slider.setTextValueSuffix (suffix);
    slider.setNumDecimalPlacesToDisplay (decimals);
    slider.setDoubleClickReturnValue (true, name == "Threshold" ? -18.0 : name == "Ratio" ? 4.0
                                      : name == "Knee" ? 6.0 : name == "Attack" ? 20.0
                                      : name == "Release" ? 120.0 : 0.0);
    addAndMakeVisible (slider);
}

float MultiSqueezeAudioProcessorEditor::parseFrequency (const juce::String& text)
{
    const auto trimmed = text.trim();
    const auto kilo = trimmed.endsWithIgnoreCase ("k") || trimmed.endsWithIgnoreCase ("khz");
    const auto value = trimmed.retainCharacters ("0123456789.,").replaceCharacter (',', '.').getFloatValue();
    return kilo ? value * 1000.0f : value;
}

void MultiSqueezeAudioProcessorEditor::attachSelectedBand()
{
    const auto band = audioProcessor.getSelectedBand();
    const bool mbTiming = audioProcessor.apvts.getRawParameterValue (ParamIDs::mbTiming (band))->load() >= 0.5f;
    if (band == attachedBand && mbTiming == attachedMbTiming)
        return;

    for (auto& attachment : bandSliderAttachments) attachment.reset();
    attachedMbTiming = mbTiming;
    timingAttachment.reset();
    timingAttachment = std::make_unique<ButtonAttachment> (audioProcessor.apvts, ParamIDs::mbTiming (band), timingButton);
    bandSliders[2].setTextValueSuffix (mbTiming ? " %" : " ms");
    bandSliders[3].setTextValueSuffix (mbTiming ? " %" : " ms");
    dynamicsAttachment.reset();
    compressorBypassAttachment.reset();
    soloAttachment.reset();
    muteAttachment.reset();
    autoGainAttachment.reset();

    bandSliderAttachments[0] = std::make_unique<SliderAttachment> (audioProcessor.apvts, ParamIDs::threshold (band), bandSliders[0]);
    bandSliderAttachments[1] = std::make_unique<SliderAttachment> (audioProcessor.apvts, ParamIDs::ratio (band), bandSliders[1]);
    bandSliderAttachments[2] = std::make_unique<SliderAttachment> (audioProcessor.apvts, mbTiming ? ParamIDs::attackPercent (band) : ParamIDs::attack (band), bandSliders[2]);
    bandSliderAttachments[3] = std::make_unique<SliderAttachment> (audioProcessor.apvts, mbTiming ? ParamIDs::releasePercent (band) : ParamIDs::release (band), bandSliders[3]);
    bandSliderAttachments[4] = std::make_unique<SliderAttachment> (audioProcessor.apvts, ParamIDs::gain (band), bandSliders[4]);
    bandSliderAttachments[5] = std::make_unique<SliderAttachment> (audioProcessor.apvts, ParamIDs::knee (band), bandSliders[5]);
    bandSliderAttachments[6] = std::make_unique<SliderAttachment> (audioProcessor.apvts, ParamIDs::range (band), bandSliders[6]);
    dynamicsAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (
        audioProcessor.apvts, ParamIDs::dynamicsMode (band), dynamicsBox);
    menuMask = ~0u;
    compressorBypassAttachment = std::make_unique<ButtonAttachment> (audioProcessor.apvts, ParamIDs::compressorBypass (band), compressorBypassButton);
    soloAttachment = std::make_unique<ButtonAttachment> (audioProcessor.apvts, ParamIDs::solo (band), soloButton);
    muteAttachment = std::make_unique<ButtonAttachment> (audioProcessor.apvts, ParamIDs::mute (band), muteButton);
    autoGainAttachment = std::make_unique<ButtonAttachment> (audioProcessor.apvts, ParamIDs::autoGain (band), autoGainButton);
    attachedBand = band;
}

void MultiSqueezeAudioProcessorEditor::refreshBandReadout()
{
    attachSelectedBand();
    const auto band = audioProcessor.getSelectedBand();
    const auto count = audioProcessor.getNumBands();
    constexpr int firstBandId = 2 + MultiSqueezeConstants::numSidechainBuses;
    const auto mask = audioProcessor.activeBandMask();
    if (menuMask != mask)
    {
        sidechainBox.hidePopup();
        sidechainBox.clear (juce::dontSendNotification);
        sidechainBox.addItem ("Internal", 1);
        for (int i = 1; i <= MultiSqueezeConstants::numSidechainBuses; ++i)
            sidechainBox.addItem ("Sidechain " + juce::String (i), 1 + i);
        for (int i = 0; i < MultiSqueezeConstants::maxBands; ++i)
            if (i != band && (mask & (1u << i)) != 0)
                sidechainBox.addItem ("Band " + juce::String (i + 1), firstBandId + i);
        menuMask = mask;
    }
    const int source = juce::roundToInt (audioProcessor.apvts.getRawParameterValue (ParamIDs::detectorBand (band))->load());
    int detectorId = 1;
    if (source == 0)
        detectorId += juce::roundToInt (audioProcessor.apvts.getRawParameterValue (ParamIDs::sidechain (band))->load());
    else if ((mask & (1u << (source - 1))) != 0 && source != band + 1)
        detectorId = firstBandId + source - 1;
    sidechainBox.setSelectedId (detectorId, juce::dontSendNotification);
    if (dawSendButton.isVisible())
    {
        const bool receiving = audioProcessor.apvts.getRawParameterValue (ParamIDs::dawSend (band))->load() > 0;
        dawSendButton.setToggleState (receiving, juce::dontSendNotification);
        sidechainBox.setVisible (! receiving);
        const auto sendName = audioProcessor.usesSharedDawSend ? juce::String ("STUDIO ONE SIDECHAIN")
                                                              : "DAW SEND: BAND " + juce::String (band + 1);
        detectorLabel.setText (receiving ? sendName : juce::String ("DETECTOR INPUT"),
                               juce::dontSendNotification);
    }
    const bool freeMode = audioProcessor.usesFreeBands();
    const auto ordinal = juce::countNumberOfBits (mask & ((1u << band) - 1));
    bandLabel.setText (count > 0 ? "BAND " + juce::String (band + 1).paddedLeft ('0', 2) : "NO BANDS",
                       juce::dontSendNotification);
    previousBandButton.setEnabled (ordinal > 0);
    nextBandButton.setEnabled (ordinal + 1 < count);
    addBandButton.setEnabled (count < MultiSqueezeConstants::maxBands);
    removeBandButton.setEnabled (count > (freeMode ? 0 : 1));
    for (auto& slider : bandSliders) slider.setEnabled (count > 0);
    bandSliders[6].setEnabled (count > 0 && dynamicsBox.getSelectedId() != 1);
    for (juce::Component* c : std::initializer_list<juce::Component*> { &timingButton, &dynamicsBox, &sidechainBox, &dawSendButton,
             &compressorBypassButton, &soloButton, &muteButton, &autoGainButton, &lowEdgeLabel, &highEdgeLabel })
        c->setEnabled (count > 0);
    lowEdgeLabel.setEditable (false, freeMode || band > 0, false);
    highEdgeLabel.setEditable (false, freeMode || band + 1 < count, false);
    if (! lowEdgeLabel.isBeingEdited())
        lowEdgeLabel.setText (SpectrumAnalyzer::formatFrequency (audioProcessor.getBandLowFrequency (band)), juce::dontSendNotification);
    if (! highEdgeLabel.isBeingEdited())
        highEdgeLabel.setText (SpectrumAnalyzer::formatFrequency (audioProcessor.getBandHighFrequency (band)), juce::dontSendNotification);
    const auto autoGainEnabled = audioProcessor.apvts.getRawParameterValue (ParamIDs::autoGain (band))->load() >= 0.5f;
    autoGainButton.setButtonText (autoGainEnabled
                                      ? "AUTO +" + juce::String (audioProcessor.getAutoMakeupDb (band), 1)
                                      : "AUTO");
    const auto applied = count > 0 ? audioProcessor.getAppliedGainDb (band) : 0.0f;
    const auto reduction = count > 0 ? audioProcessor.getGainReductionDb (band) : 0.0f;
    bandLabel.setColour (juce::Label::textColourId, MultiSqueezeLookAndFeel::bandColour (band));
    const auto readout = juce::String (reduction < -0.05f ? "UP " : "GR ") + juce::String (std::abs (reduction), 1)
                       + " dB   BAND " + (applied > 0.0f ? "+" : "") + juce::String (applied, 1) + " dB";
    gainReductionLabel.setText (readout, juce::dontSendNotification);
}

void MultiSqueezeAudioProcessorEditor::timerCallback()
{
    refreshBandReadout();
    repaint();
}

void MultiSqueezeAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.fillAll (MultiSqueezeLookAndFeel::background);
    const auto sx = getWidth() / referenceWidth;
    const auto sy = getHeight() / referenceHeight;
    const auto band = audioProcessor.getSelectedBand();
    const auto colour = MultiSqueezeLookAndFeel::bandColour (band);
    g.setColour (MultiSqueezeLookAndFeel::panel);
    g.fillRoundedRectangle (14*sx, 462*sy, 1152*sx, 192*sy, 12*sx);
    g.setColour (colour);
    g.fillRoundedRectangle (23*sx, 478*sy, 3*sx, 27*sy, sx);
    g.setColour (juce::Colour (0xff424250));
    g.drawVerticalLine (juce::roundToInt (263*sx), 480*sy, 637*sy);
    g.drawHorizontalLine (juce::roundToInt (663*sy), 16*sx, 1164*sx);

    const auto meter = gainReductionMeterLayoutTarget.getBounds().toFloat();
    g.setColour (juce::Colour (0xff111219));
    g.fillRoundedRectangle (meter, 3.0f);
    const auto reduction = audioProcessor.getNumBands() > 0 ? audioProcessor.getGainReductionDb (band) : 0.0f;
    g.setColour (colour);
    g.fillRoundedRectangle (meter.withWidth (meter.getWidth() * juce::jlimit (0.0f, 1.0f, std::abs (reduction) / 30.0f)), 3.0f);

    if (logoImage.isValid())
    {
        const auto logo = logoLayoutTarget.getBounds();
        g.drawImageWithin (logoImage, logo.getX(), logo.getY(), logo.getWidth(), logo.getHeight(),
                           juce::RectanglePlacement::centred);
    }
}

void MultiSqueezeAudioProcessorEditor::resized()
{
    const auto sx = (float) getWidth() / referenceWidth;
    const auto sy = (float) getHeight() / referenceHeight;
    const auto bounds = [sx, sy] (float x, float y, float w, float h)
    {
        return juce::Rectangle<int> (juce::roundToInt (x * sx), juce::roundToInt (y * sy),
                                     juce::roundToInt (w * sx), juce::roundToInt (h * sy));
    };

    logoLayoutTarget.setBounds (bounds (18, 9, 38, 38));
    makerLabel.setBounds (bounds (63, 5, 153, 16));
    titleLabel.setBounds (bounds (61, 17, 232, 34));
    versionLabel.setBounds (bounds (280, 17, 46, 22));
    spectrumHint.setBounds (bounds (350, 12, 395, 32));
    addBandButton.setBounds (bounds (770, 10, 104, 34));
    removeBandButton.setBounds (bounds (880, 10, 92, 34));
    bypassButton.setBounds (bounds (1064, 10, 96, 34));
    spectrum.setBounds (bounds (12, 56, 1156, 398));
    previousBandButton.setBounds (bounds (32, 477, 30, 30));
    bandLabel.setBounds (bounds (64, 475, 145, 35));
    nextBandButton.setBounds (bounds (212, 477, 30, 30));
    inspectLabel.setBounds (bounds (32, 516, 212, 19));
    lowEdgeLabel.setBounds (bounds (32, 537, 100, 29));
    highEdgeLabel.setBounds (bounds (141, 537, 101, 29));
    compressorBypassButton.setBounds (bounds (32, 577, 84, 30));
    soloButton.setBounds (bounds (121, 577, 57, 30));
    muteButton.setBounds (bounds (183, 577, 59, 30));
    gainReductionLabel.setBounds (bounds (32, 610, 210, 25));
    gainReductionMeterLayoutTarget.setBounds (bounds (36, 637, 202, 5));
    spectrumTitle.setBounds (bounds (279, 471, 136, 28));
    dynamicsBox.setBounds (bounds (420, 470, 113, 30));
    timingButton.setBounds (bounds (540, 470, 100, 30));
    detectorLabel.setBounds (bounds (705, 470, 134, 30));
    freeBandsButton.setBounds (bounds (22, 676, 122, 31));
    lookaheadButton.setBounds (bounds (154, 676, 148, 31));
    outputLabel.setBounds (bounds (649, 676, 102, 31));
    outputSlider.setBounds (bounds (755, 671, 401, 41));
    sidechainBox.setBounds (bounds (845, 469, dawSendButton.isVisible() ? 175 : 302, 32));
    dawSendButton.setBounds (bounds (1026, 469, 121, 32));

    constexpr float cellWidth = 126.0f;
    for (int i = 0; i < (int) bandSliders.size(); ++i)
    {
        const auto x = 278.0f + cellWidth * (float) i;
        bandSliderLabels[(size_t) i].setBounds (bounds (x, 508, i == 4 ? 72 : cellWidth, 23));
        bandSliders[(size_t) i].setBounds (bounds (x + 5, 530, cellWidth - 10, 112));
    }
    autoGainButton.setBounds (bounds (278 + 4 * cellWidth + 73, 509, 48, 21));

#if defined (JUCE_LAYOUT_TUNER) && JUCE_LAYOUT_TUNER
    if (layoutTuner != nullptr)
    {
        layoutTuner->setBounds (getLocalBounds());
        layoutTuner->toFront (false);
    }
#endif
}
