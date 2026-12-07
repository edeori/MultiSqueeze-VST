#include "SpectrumAnalyzer.h"
#include "PluginProcessor.h"
#include "MultiSqueezeLookAndFeel.h"
#include "MultiSqueezeFonts.h"
#include <algorithm>
#include <cmath>
#include <vector>

namespace
{
    constexpr float graphMinDb = -72.0f;
    constexpr float graphMaxDb = 12.0f;
    constexpr float releaseSmoothing = 0.76f;
}

#if JUCE_MAC
#include <CoreGraphics/CoreGraphics.h>
#endif

namespace
{
    bool auditionModifierDown()
    {
       #if JUCE_MAC
        return (CGEventSourceFlagsState (kCGEventSourceStateCombinedSessionState) & kCGEventFlagMaskCommand) != 0;
       #else
        return juce::ComponentPeer::getCurrentModifiersRealtime().isCommandDown();
       #endif
    }
}

SpectrumAnalyzer::SpectrumAnalyzer (MultiSqueezeAudioProcessor& owner) : processor (owner)
{
    setMouseCursor (juce::MouseCursor::CrosshairCursor);
    startTimerHz (30);
}

SpectrumAnalyzer::~SpectrumAnalyzer()
{
    stopTimer();
    if (draggedThreshold != nullptr) draggedThreshold->endChangeGesture();
    processor.setAuditionBand (-1);
}

juce::Rectangle<float> SpectrumAnalyzer::graphBounds() const
{
    auto bounds = getLocalBounds().toFloat();
    bounds.removeFromTop (48.0f);
    bounds.removeFromBottom (22.0f);
    bounds.removeFromLeft (28.0f);
    bounds.removeFromRight (38.0f);
    return bounds;
}

juce::Rectangle<float> SpectrumAnalyzer::overviewBounds() const
{
    auto bounds = getLocalBounds().toFloat();
    bounds.removeFromLeft (28.0f);
    bounds.removeFromRight (38.0f);
    bounds.setHeight (34.0f);
    return bounds;
}

float SpectrumAnalyzer::frequencyToX (float frequency) const
{
    const auto bounds = graphBounds();
    const auto proportion = std::log (juce::jlimit (MultiSqueezeConstants::minFrequencyHz,
                                                    MultiSqueezeConstants::maxFrequencyHz, frequency)
                                      / MultiSqueezeConstants::minFrequencyHz)
                            / std::log (MultiSqueezeConstants::maxFrequencyHz
                                        / MultiSqueezeConstants::minFrequencyHz);
    return bounds.getX() + proportion * bounds.getWidth();
}

float SpectrumAnalyzer::xToFrequency (float x) const
{
    const auto bounds = graphBounds();
    const auto proportion = juce::jlimit (0.0f, 1.0f, (x - bounds.getX()) / bounds.getWidth());
    return MultiSqueezeConstants::minFrequencyHz
           * std::pow (MultiSqueezeConstants::maxFrequencyHz / MultiSqueezeConstants::minFrequencyHz,
                       proportion);
}

float SpectrumAnalyzer::spectrumDbToY (float db) const
{
    return juce::jmap (juce::jlimit (graphMinDb, graphMaxDb, db), graphMinDb, graphMaxDb,
                       graphBounds().getBottom(), graphBounds().getY());
}

float SpectrumAnalyzer::gainToY (float gain) const
{
    return juce::jmap (juce::jlimit (-24.0f, 24.0f, gain), -24.0f, 24.0f,
                       graphBounds().getBottom(), graphBounds().getY());
}

float SpectrumAnalyzer::yToGain (float y) const
{
    return juce::jlimit (-24.0f, 24.0f,
                         juce::jmap (y, graphBounds().getBottom(), graphBounds().getY(), -24.0f, 24.0f));
}

int SpectrumAnalyzer::bandAt (float x) const
{
    if (processor.usesFreeBands())
    {
        const auto mask = processor.activeBandMask();
        const auto hz = xToFrequency (x);
        const auto contains = [&] (int band)
        {
            return (mask & (1u << band)) != 0 && hz >= processor.getBandLowFrequency (band)
                   && hz <= processor.getBandHighFrequency (band);
        };
        if (contains (processor.getSelectedBand())) return processor.getSelectedBand();
        for (int i = 0; i < MultiSqueezeConstants::maxBands; ++i)
            if (contains (i)) return i;
        return -1;
    }
    for (int band = 0; band < processor.getNumBands() - 1; ++band)
        if (x < frequencyToX (processor.getBandHighFrequency (band)))
            return band;
    return processor.getNumBands() - 1;
}

int SpectrumAnalyzer::bandAtPoint (juce::Point<float> pos) const
{
    if (processor.usesFreeBands() && graphBounds().contains (pos))
    {
        const auto mask = processor.activeBandMask();
        float nearest = 10.0f;
        int hit = -1;
        for (int band = 0; band < MultiSqueezeConstants::maxBands; ++band)
        {
            if ((mask & (1u << band)) == 0) continue;
            const auto x = (frequencyToX (processor.getBandLowFrequency (band))
                          + frequencyToX (processor.getBandHighFrequency (band))) * 0.5f;
            const auto y = gainToY (processor.apvts.getRawParameterValue (ParamIDs::gain (band))->load());
            const auto distance = pos.getDistanceFrom ({ x, y });
            if (distance < nearest) { nearest = distance; hit = band; }
        }
        if (hit >= 0) return hit;
    }
    return bandAt (pos.x);
}

int SpectrumAnalyzer::splitNear (float x) const
{
    if (processor.usesFreeBands()) return -1;
    int nearest = -1;
    auto distance = 9.0f;
    for (int band = 0; band < processor.getNumBands() - 1; ++band)
    {
        const auto candidate = std::abs (frequencyToX (processor.getBandHighFrequency (band)) - x);
        if (candidate < distance) { nearest = band; distance = candidate; }
    }
    return nearest;
}

juce::String SpectrumAnalyzer::formatFrequency (float frequency)
{
    return frequency >= 1000.0f ? juce::String (frequency / 1000.0f, 2) + " kHz"
                                : juce::String (juce::roundToInt (frequency)) + " Hz";
}

juce::Rectangle<float> SpectrumAnalyzer::thresholdLabelBounds (int band) const
{
    const auto left = frequencyToX (processor.getBandLowFrequency (band));
    const auto right = frequencyToX (processor.getBandHighFrequency (band));
    const auto db = processor.apvts.getRawParameterValue (ParamIDs::threshold (band))->load();
    return juce::Rectangle<float> (76, 16).withCentre ({ (left + right) * 0.5f, spectrumDbToY (db) - 12 })
                                          .constrainedWithin (graphBounds().reduced (2));
}

void SpectrumAnalyzer::mouseDown (const juce::MouseEvent& event)
{
    const int selected = processor.getSelectedBand();
    if (processor.activeBandMask() != 0 && thresholdLabelBounds (selected).contains (event.position))
    {
        draggedThreshold = processor.apvts.getParameter (ParamIDs::threshold (selected));
        thresholdAtMouseDown = draggedThreshold->convertFrom0to1 (draggedThreshold->getValue());
        draggedThreshold->beginChangeGesture();
        return;
    }
    draggedSplit = splitNear (event.position.x);
    draggedGainBand = -1;
    gestureStarted = false;
    dragLowEdge = false;
    movingRegion = false;
    if (processor.usesFreeBands())
    {
        const auto mask = processor.activeBandMask();
        float nearest = 7.0f;
        for (int i = 0; i < MultiSqueezeConstants::maxBands; ++i)
        {
            if ((mask & (1u << i)) == 0) continue;
            for (bool low : { false, true })
            {
                const auto edge = low ? processor.getBandLowFrequency (i) : processor.getBandHighFrequency (i);
                const auto distance = std::abs (frequencyToX (edge) - event.position.x);
                if (distance < nearest) { nearest = distance; draggedSplit = i; dragLowEdge = low; }
            }
        }
    }
    if (draggedSplit >= 0) { processor.setSelectedBand (draggedSplit); return; }

    const auto band = bandAtPoint (event.position);
    if (band < 0) return;
    processor.setSelectedBand (band);
    if (std::abs (gainToY (processor.apvts.getRawParameterValue (ParamIDs::gain (band))->load())
                  - event.position.y) < 9.0f)
    {
        draggedGainBand = band;
        dragStartLow = processor.getBandLowFrequency (band);
        dragStartHigh = processor.getBandHighFrequency (band);
    }
    repaint();
}

void SpectrumAnalyzer::mouseDrag (const juce::MouseEvent& event)
{
    if (draggedThreshold != nullptr)
    {
        const auto db = thresholdAtMouseDown - (float) event.getDistanceFromDragStartY()
                                               * (graphMaxDb - graphMinDb) / graphBounds().getHeight();
        draggedThreshold->setValueNotifyingHost (draggedThreshold->convertTo0to1 (db));
        repaint();
        return;
    }
    if (draggedSplit >= 0)
    {
        if (dragLowEdge) processor.setBandLowerFrequency (draggedSplit, xToFrequency (event.position.x));
        else processor.setBandUpperFrequency (draggedSplit, xToFrequency (event.position.x));
        repaint();
        return;
    }

    if (draggedGainBand >= 0)
    {
        if (processor.usesFreeBands() && (movingRegion || std::abs (event.getDistanceFromDragStartX()) > 2))
        {
            const auto ratio = juce::jlimit (MultiSqueezeConstants::minFrequencyHz / dragStartLow,
                                             MultiSqueezeConstants::maxFrequencyHz / dragStartHigh,
                                             xToFrequency (event.position.x) / xToFrequency (event.getMouseDownX()));
            auto* low = processor.apvts.getParameter (ParamIDs::freeLow (draggedGainBand));
            auto* high = processor.apvts.getParameter (ParamIDs::freeHigh (draggedGainBand));
            if (! movingRegion) { low->beginChangeGesture(); high->beginChangeGesture(); movingRegion = true; }
            high->setValueNotifyingHost (high->convertTo0to1 (dragStartHigh * ratio));
            low->setValueNotifyingHost (low->convertTo0to1 (dragStartLow * ratio));
        }
        if (auto* parameter = processor.apvts.getParameter (ParamIDs::gain (draggedGainBand)))
        {
            if (! gestureStarted) { parameter->beginChangeGesture(); gestureStarted = true; }
            parameter->setValueNotifyingHost (processor.apvts.getParameterRange (parameter->getParameterID())
                                                   .convertTo0to1 (yToGain (event.position.y)));
        }
        repaint();
    }
}

void SpectrumAnalyzer::mouseUp (const juce::MouseEvent&)
{
    if (draggedThreshold != nullptr)
    {
        draggedThreshold->endChangeGesture();
        draggedThreshold = nullptr;
    }
    if (draggedGainBand >= 0 && gestureStarted)
        if (auto* parameter = processor.apvts.getParameter (ParamIDs::gain (draggedGainBand)))
            parameter->endChangeGesture();
    if (movingRegion)
    {
        processor.apvts.getParameter (ParamIDs::freeLow (draggedGainBand))->endChangeGesture();
        processor.apvts.getParameter (ParamIDs::freeHigh (draggedGainBand))->endChangeGesture();
        movingRegion = false;
    }
    draggedSplit = draggedGainBand = -1;
    gestureStarted = false;
}

void SpectrumAnalyzer::mouseDoubleClick (const juce::MouseEvent& event)
{
    if (event.mods.isCommandDown() || (processor.activeBandMask() != 0
        && thresholdLabelBounds (processor.getSelectedBand()).contains (event.position))) return;
    if (const auto split = splitNear (event.position.x); split >= 0)
    {
        processor.setSelectedBand (split);
        processor.removeSelectedBand();
    }
    else if (graphBounds().contains (event.position))
    {
        processor.addBand (xToFrequency (event.position.x));
        if (! processor.usesFreeBands()) processor.setSelectedBand (bandAt (event.position.x));
    }
    repaint();
}

void SpectrumAnalyzer::showAudition (int slot)
{
    if (slot == auditionSlot) return;
    auditionSlot = slot;
    processor.setAuditionBand (slot);
    repaint();
}

int SpectrumAnalyzer::auditionTarget (juce::Point<float> pos) const
{
    return graphBounds().contains (pos) || overviewBounds().contains (pos) ? bandAtPoint (pos) : -1;
}

void SpectrumAnalyzer::mouseMove (const juce::MouseEvent& event)
{
    showAudition (event.mods.isCommandDown() ? auditionTarget (event.position) : -1);
}

void SpectrumAnalyzer::mouseExit (const juce::MouseEvent&)
{
    showAudition (-1);
}

void SpectrumAnalyzer::updateAudition()
{
    int slot = -1;
    if (isShowing() && juce::Process::isForegroundProcess() && isMouseOver())
    {
        const auto pos = getMouseXYRelative().toFloat();
        if (auditionModifierDown() && ! juce::ComponentPeer::getCurrentModifiersRealtime().isAnyMouseButtonDown())
            slot = auditionTarget (pos);
    }
    showAudition (slot);
}

void SpectrumAnalyzer::timerCallback()
{
    updateAudition();
    bool changed = false;
    if (processor.getInputSpectrumFifo().pullLatestBlock (inputSamples))
    {
        updatePath (inputSamples, inputPath);
        changed = true;
    }
    if (processor.getOutputSpectrumFifo().pullLatestBlock (outputSamples))
    {
        updatePath (outputSamples, outputPath);
        changed = true;
    }
    if (changed)
        repaint();
    else
        repaint(); // also follows automation and gain-reduction metering
}

void SpectrumAnalyzer::updatePath (const std::array<float, SpectrumFifo::fftSize>& samples, juce::Path& path)
{
    std::fill (fftData.begin(), fftData.end(), 0.0f);
    std::copy (samples.begin(), samples.end(), fftData.begin());
    window.multiplyWithWindowingTable (fftData.data(), (size_t) SpectrumFifo::fftSize);
    fft.performFrequencyOnlyForwardTransform (fftData.data());

    auto& magnitudes = &path == &inputPath ? inputMagnitudes : outputMagnitudes;
    for (int bin = 0; bin < SpectrumFifo::fftSize / 2; ++bin)
    {
        // performFrequencyOnlyForwardTransform is an unnormalised DFT: a full-
        // scale sine landing on a bin reads back as fftSize/2, not fftSize --
        // dividing by fftSize alone (the old code) under-read every level by
        // half (-6 dB). The *2 here restores the true input amplitude.
        const auto value = fftData[(size_t) bin] * 2.0f / (float) SpectrumFifo::fftSize;
        magnitudes[(size_t) bin] = value > magnitudes[(size_t) bin]
                                     ? value : magnitudes[(size_t) bin] * releaseSmoothing;
    }

    const auto bounds = graphBounds();
    const auto sampleRate = processor.getSampleRate() > 0.0 ? processor.getSampleRate() : 44100.0;
    path.clear();
    for (int pixel = 0; pixel <= (int) bounds.getWidth(); ++pixel)
    {
        const auto x = bounds.getX() + (float) pixel;
        const auto freqLo = xToFrequency (x - 0.5f);
        const auto freqHi = xToFrequency (x + 0.5f);
        const auto maxBin = SpectrumFifo::fftSize / 2 - 1;
        const auto binPosLo = freqLo * (float) SpectrumFifo::fftSize / (float) sampleRate;
        const auto binPosHi = freqHi * (float) SpectrumFifo::fftSize / (float) sampleRate;

        float value;
        if (binPosHi - binPosLo >= 1.0f)
        {
            // High end of a log-frequency axis: many FFT bins fall inside a
            // single pixel here, so average all of them instead of sampling
            // just the nearest one -- picking one made the curve jump between
            // neighbouring bins and look jagged.
            auto binLo = juce::jlimit (0, maxBin, juce::roundToInt (binPosLo));
            auto binHi = juce::jlimit (0, maxBin, juce::roundToInt (binPosHi));
            if (binHi < binLo)
                std::swap (binLo, binHi);
            float sum = 0.0f;
            for (int bin = binLo; bin <= binHi; ++bin)
                sum += magnitudes[(size_t) bin];
            value = sum / (float) (binHi - binLo + 1);
        }
        else
        {
            // Low end: the FFT's fixed ~11-12 Hz bin spacing is *wider* than
            // several consecutive pixels down here, so the same raw bin would
            // otherwise repeat across many pixels as a jagged staircase.
            // Linearly interpolate between the two surrounding bins instead,
            // which reconstructs a smooth curve at any frequency resolution.
            const auto binPos = juce::jlimit (0.0f, (float) maxBin, (binPosLo + binPosHi) * 0.5f);
            const auto binLo = (int) binPos;
            const auto binHi = juce::jmin (maxBin, binLo + 1);
            const auto frac = binPos - (float) binLo;
            value = magnitudes[(size_t) binLo] + (magnitudes[(size_t) binHi] - magnitudes[(size_t) binLo]) * frac;
        }

        const auto db = juce::Decibels::gainToDecibels (value, graphMinDb);
        const auto y = juce::jmap (juce::jlimit (graphMinDb, graphMaxDb, db), graphMinDb, graphMaxDb,
                                   bounds.getBottom(), bounds.getY());
        if (pixel == 0) path.startNewSubPath (x, y); else path.lineTo (x, y);
    }
}

void SpectrumAnalyzer::paint (juce::Graphics& g)
{
    const auto bounds = graphBounds();
    const auto overview = overviewBounds();
    g.setColour (juce::Colour (0xff12131b).withAlpha (0.94f));
    g.fillRoundedRectangle (getLocalBounds().toFloat(), 7.0f);

    g.setColour (juce::Colour (0xff0a0e12));
    g.fillRoundedRectangle (overview, 4.0f);
    g.setColour (juce::Colour (0xff34414b));
    g.drawRoundedRectangle (overview.reduced (0.5f), 4.0f, 1.0f);

    const auto mask = processor.activeBandMask();
    const auto selected = processor.getSelectedBand();
    for (int band = 0; band < MultiSqueezeConstants::maxBands; ++band)
    {
        if ((mask & (1u << band)) == 0) continue;
        const auto left = frequencyToX (processor.getBandLowFrequency (band));
        const auto right = frequencyToX (processor.getBandHighFrequency (band));
        const auto colour = MultiSqueezeLookAndFeel::bandColour (band);
        const bool listening = band == auditionSlot;
        const float strength = listening ? 0.49f : band == selected ? 0.34f : 0.20f;
        juce::ColourGradient tint (colour.withAlpha (strength), left, bounds.getBottom(),
                                   colour.withAlpha (strength * 0.14f), left, bounds.getY(), false);
        g.setGradientFill (tint);
        g.fillRect (bounds.withX (left).withRight (right));

        auto railBand = overview.withX (left).withRight (right);
        g.setColour (colour.withAlpha (strength));
        g.fillRoundedRectangle (railBand.reduced (1.0f), 4.0f);
        g.setColour (colour);
        g.fillRect (railBand.withHeight (listening ? 4.0f : 2.0f));
        g.setFont (MultiSqueezeFonts::numeric (13.0f));
        g.drawText ((listening && railBand.getWidth() > 70.0f ? "SOLO  " : "") + juce::String (band + 1), railBand,
                    juce::Justification::centred);
    }

    g.setColour (juce::Colour (0xff34414b));
    g.drawRect (bounds, 1.0f);

    static constexpr std::array<float, 10> frequencies { 20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000 };
    for (auto frequency : frequencies)
    {
        const auto x = frequencyToX (frequency);
        g.setColour (juce::Colour (0xff303640).withAlpha (0.65f));
        g.drawVerticalLine (juce::roundToInt (x), bounds.getY(), bounds.getBottom());
        g.setColour (MultiSqueezeLookAndFeel::textDim);
        g.setFont (MultiSqueezeFonts::numeric (12.0f));
        g.drawText (formatFrequency (frequency), juce::Rectangle<float> (x - 28.0f, bounds.getBottom() + 3.0f, 56.0f, 15.0f),
                    juce::Justification::centred);
    }

    for (int db = -60; db <= 12; db += 12)
    {
        const auto y = spectrumDbToY ((float) db);
        g.setColour (juce::Colour (0xff2a3038).withAlpha (0.55f));
        g.drawHorizontalLine (juce::roundToInt (y), bounds.getX(), bounds.getRight());
        g.setColour (MultiSqueezeLookAndFeel::textDim);
        g.setFont (MultiSqueezeFonts::numeric (12.0f));
        const auto label = db > 0 ? "+" + juce::String (db) : juce::String (db);
        g.drawText (label, juce::Rectangle<float> (0.0f, y - 7.0f, bounds.getX() - 5.0f, 14.0f),
                    juce::Justification::centredRight);
    }

    g.setColour (MultiSqueezeLookAndFeel::textDim);
    g.setFont (MultiSqueezeFonts::uiMedium (9.0f));
    g.drawText ("LEVEL", juce::Rectangle<float> (0.0f, bounds.getY() - 18.0f, bounds.getX() - 5.0f, 14.0f),
                juce::Justification::centredRight);

    for (const auto gainDb : { -24, -12, 0, 12, 24 })
    {
        const auto y = gainToY ((float) gainDb);
        g.setColour (gainDb == 0 ? MultiSqueezeLookAndFeel::accent.withAlpha (0.8f)
                                 : juce::Colour (0xff3a444d).withAlpha (0.75f));
        g.drawLine (bounds.getRight(), y, bounds.getRight() + 4.0f, y, 1.0f);
        g.setColour (gainDb == 0 ? MultiSqueezeLookAndFeel::textPrimary
                                 : MultiSqueezeLookAndFeel::textDim);
        g.setFont (MultiSqueezeFonts::numeric (9.5f));
        const auto label = gainDb > 0 ? "+" + juce::String (gainDb) : juce::String (gainDb);
        g.drawText (label,
                    juce::Rectangle<float> (bounds.getRight() + 5.0f, y - 7.0f,
                                            (float) getWidth() - bounds.getRight() - 6.0f, 14.0f),
                    juce::Justification::centredLeft);
    }

    g.setColour (MultiSqueezeLookAndFeel::textDim);
    g.setFont (MultiSqueezeFonts::uiMedium (8.5f));
    g.drawText ("GAIN", juce::Rectangle<float> (bounds.getRight() + 4.0f, bounds.getY() - 18.0f,
                                                 (float) getWidth() - bounds.getRight() - 5.0f, 14.0f),
                juce::Justification::centredLeft);

    if (! outputPath.isEmpty())
    {
        auto fill = outputPath;
        fill.lineTo (bounds.getRight(), bounds.getBottom());
        fill.lineTo (bounds.getX(), bounds.getBottom());
        fill.closeSubPath();
        g.setGradientFill (juce::ColourGradient (juce::Colour (0x584fdac8), 0, bounds.getY(),
                                                 juce::Colour (0x105cd6ca), 0, bounds.getBottom(), false));
        g.fillPath (fill);
    }
    g.setColour (juce::Colour (0xff77838f).withAlpha (0.75f));
    g.strokePath (inputPath, juce::PathStrokeType (1.0f));
    g.setColour (juce::Colour (0xff77e4d3));
    g.strokePath (outputPath, juce::PathStrokeType (1.6f));

    for (int band = 0; band < MultiSqueezeConstants::maxBands; ++band)
    {
        if ((mask & (1u << band)) == 0) continue;
        const auto left = frequencyToX (processor.getBandLowFrequency (band));
        const auto right = frequencyToX (processor.getBandHighFrequency (band));
        const auto gain = processor.apvts.getRawParameterValue (ParamIDs::gain (band))->load();
        const auto y = gainToY (gain);
        const auto colour = MultiSqueezeLookAndFeel::bandColour (band);
        const auto appliedY = gainToY (processor.getAppliedGainDb (band));
        g.setColour (colour.withAlpha (0.32f));
        g.fillRect (left, juce::jmin (y, appliedY), right - left, std::abs (y - appliedY));
        g.setColour (colour);
        g.drawLine (left, y, right, y, band == selected ? 2.0f : 1.0f);
        const auto handle = juce::Rectangle<float> (11, 11).withCentre ({ (left + right) * 0.5f, y });
        g.setColour (juce::Colour (0xff171822));
        g.fillEllipse (handle);
        g.setColour (colour);
        g.drawEllipse (handle, 2.0f);
        if (band == selected) g.fillEllipse (handle.reduced (3.0f));
        if (band == auditionSlot) g.drawEllipse (handle.expanded (4.0f), 2.0f);

    }

    if (mask == 0) return;
    const auto threshold = processor.apvts.getRawParameterValue (ParamIDs::threshold (selected))->load();
    const auto thresholdY = spectrumDbToY (threshold);
    const auto thresholdLeft = frequencyToX (processor.getBandLowFrequency (selected));
    const auto thresholdRight = frequencyToX (processor.getBandHighFrequency (selected));
    const auto thresholdCentre = (thresholdLeft + thresholdRight) * 0.5f;
    const auto thresholdHalfWidth = juce::jmax (8.0f, juce::jmin (42.0f, (thresholdRight - thresholdLeft) * 0.5f - 6.0f));
    const auto thresholdColour = threshold <= -36.0f ? juce::Colour (0xffffb547)
                                                     : MultiSqueezeLookAndFeel::textPrimary;

    g.setColour (thresholdColour.withAlpha (0.95f));
    g.drawLine (thresholdCentre - thresholdHalfWidth, thresholdY,
                thresholdCentre + thresholdHalfWidth, thresholdY, 1.6f);
    g.fillPath ([thresholdCentre, thresholdY]
    {
        juce::Path marker;
        marker.addTriangle (thresholdCentre - 4.0f, thresholdY - 5.0f,
                            thresholdCentre + 4.0f, thresholdY - 5.0f,
                            thresholdCentre, thresholdY);
        return marker;
    }());

    const auto thresholdText = "THR  " + juce::String (threshold, 1) + " dB";
    const auto thresholdLabel = thresholdLabelBounds (selected);
    g.setColour (juce::Colour (0xff07090b).withAlpha (0.88f));
    g.fillRoundedRectangle (thresholdLabel, 3.0f);
    g.setColour (thresholdColour.withAlpha (0.8f));
    g.drawRoundedRectangle (thresholdLabel, 3.0f, 0.8f);
    g.setColour (thresholdColour);
    g.setFont (MultiSqueezeFonts::numeric (12.0f));
    g.drawText (thresholdText, thresholdLabel, juce::Justification::centred);

    for (int band = 0; band < MultiSqueezeConstants::maxBands; ++band)
    {
        if ((mask & (1u << band)) == 0) continue;
        g.setColour (MultiSqueezeLookAndFeel::bandColour (band).withAlpha (0.72f));
        if (processor.usesFreeBands())
            g.drawVerticalLine (juce::roundToInt (frequencyToX (processor.getBandLowFrequency (band))), bounds.getY(), bounds.getBottom());
        else if (band + 1 == processor.getNumBands()) break;
        const auto x = frequencyToX (processor.getBandHighFrequency (band));
        g.drawVerticalLine (juce::roundToInt (x), bounds.getY(), bounds.getBottom());
        g.fillEllipse ({ x - 4.0f, bounds.getCentreY() - 4.0f, 8.0f, 8.0f });
    }

    g.setColour (juce::Colour (0xff303640));
    g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (0.5f), 7.0f, 1.0f);
}
