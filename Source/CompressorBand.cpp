#include "CompressorBand.h"
#include "Parameters.h"
#include <cmath>

namespace
{
float attackMilliseconds (float percent)
{
    const auto x = juce::jlimit (0.0f, 100.0f, percent) * 0.01f;
    const auto squared = x * x;
    return 0.25f + 599.75f * squared * squared;
}

float releaseMilliseconds (float percent)
{
    constexpr float x[] { 0, 10, 25, 50, 70, 90, 100 };
    constexpr float y[] { 0, 0.002f, 0.05f, 0.16f, 0.36f, 0.91f, 1 };
    const auto p = juce::jlimit (0.0f, 100.0f, percent);
    int i = 1;
    while (p > x[i]) ++i;
    auto shape = juce::jmap (p, x[i - 1], x[i], y[i - 1], y[i]);
    if (shape > 0.7f) shape = 0.7f + (shape - 0.7f) * (13.0f / 3.0f);
    return 5.0f + 2495.0f * shape;
}
}

void CompressorBand::prepare (double newSampleRate) noexcept
{
    sampleRate = juce::jmax (1.0, newSampleRate);
    lookaheadSamples = juce::jmax (1, (int) std::round (0.001 * MultiSqueezeConstants::lookaheadMs * sampleRate));
    lookaheadBuffer.setSize (maxLookaheadChannels, lookaheadSamples, false, true, true);
    reset();
}

void CompressorBand::reset() noexcept
{
    peakWindowSize = peakWindowPosition = 0;
    previousWindowPeak = currentWindowPeak = 0.0f;
    envelope = 0.0f;
    clearMeters();
    lookaheadBuffer.clear();
    lookaheadWritePos = 0;
}

void CompressorBand::clearMeters() noexcept
{
    gainReductionDb = 0.0f;
    autoMakeupDb = 0.0f;
    appliedGainDb = 0.0f;
}

void CompressorBand::process (juce::AudioBuffer<float>& signal,
                              const juce::AudioBuffer<float>* sidechain,
                              const Settings& settings, float* linearGains) noexcept
{
    const auto channels = signal.getNumChannels();
    const auto samples = signal.getNumSamples();
    if (channels == 0 || samples == 0)
        return;

    const auto& detector = sidechain != nullptr && sidechain->getNumChannels() > 0 ? *sidechain : signal;
    const auto window = settings.mbTiming ? juce::jmax (1, (int) std::ceil (sampleRate * 0.5 / juce::jmax (20.0f, settings.lowHz))) : 0;
    if (window != peakWindowSize)
    {
        peakWindowSize = window;
        peakWindowPosition = 0;
        previousWindowPeak = currentWindowPeak = 0.0f;
    }
    const auto attackMs = settings.mbTiming ? attackMilliseconds (settings.attackPercent) : settings.attackMs;
    const auto releaseMs = settings.mbTiming ? releaseMilliseconds (settings.releasePercent) : settings.releaseMs;
    const auto attack = std::exp (-1.0f / (0.001f * juce::jmax (0.01f, attackMs) * (float) sampleRate));
    const auto release = std::exp (-1.0f / (0.001f * juce::jmax (1.0f, releaseMs) * (float) sampleRate));
    const auto ratio = juce::jmax (1.0f, settings.ratio);
    const auto kneeDb = juce::jmax (0.0f, settings.kneeDb);
    const bool classic = settings.mode == Mode::Classic;
    const bool expand = settings.mode == Mode::Expand;
    const bool boost = ! classic && settings.rangeDb > 0.0f;
    const bool triggerBelow = expand != boost;
    const auto slope = expand ? ratio - 1.0f : 1.0f - 1.0f / ratio;

    // Auto Gain: a fixed, static make-up amount -- half the reduction a
    // signal sitting continuously at 0 dBFS would receive -- but scaled down
    // by how much of that maximum is actually being reduced *right now*,
    // using the very same envelope that drives the reduction itself below.
    // That means exactly 0 dB make-up whenever nothing is being compressed
    // (quiet material that never reaches Threshold), rising smoothly towards
    // the full static amount only as the signal approaches 0 dBFS. There is
    // no separate follower with its own timing, so it can't drift out of
    // sync with the compressor and turn into a second, slower compressor.
    constexpr float autoGainCeilingDb = 30.0f;
    const auto maxReductionAt0dBFS = juce::jmax (0.001f, -settings.thresholdDb * slope);
    const auto staticMakeup = settings.autoGainEnabled && ! expand && ! boost
                                  ? juce::jlimit (0.0f, autoGainCeilingDb, maxReductionAt0dBFS * 0.5f)
                                  : 0.0f;

    float lastReduction = 0.0f;
    float lastAutoMakeup = 0.0f;

    float lastGainDb = 0.0f;
    for (int sample = 0; sample < samples; ++sample)
    {
        float peak = 0.0f;
        for (int channel = 0; channel < detector.getNumChannels(); ++channel)
            peak = juce::jmax (peak, std::abs (detector.getSample (channel, sample)));

        // Two adjacent peak windows bridge bass zero crossings without delaying audio.
        if (peakWindowSize > 0)
        {
            currentWindowPeak = juce::jmax (peak, currentWindowPeak);
            peak = juce::jmax (previousWindowPeak, currentWindowPeak);
            if (++peakWindowPosition == peakWindowSize)
            {
                previousWindowPeak = currentWindowPeak;
                currentWindowPeak = 0.0f;
                peakWindowPosition = 0;
            }
        }
        const auto coefficient = peak > envelope ? attack : release;
        envelope = coefficient * envelope + (1.0f - coefficient) * peak;
        const auto levelDb = juce::Decibels::gainToDecibels (envelope, -120.0f);
        const auto overDb = triggerBelow ? settings.thresholdDb - levelDb : levelDb - settings.thresholdDb;

        // Standard quadratic soft-knee compressor curve (as used in most
        // hardware and software compressors): flat below the knee, a smooth
        // parabolic blend through it, and the plain Threshold/Ratio slope
        // above it. No escalation, no hidden extra behaviour -- Ratio means
        // exactly what it says at any Threshold.
        if (settings.bypassed)
            lastReduction = 0.0f;
        else if (overDb <= -kneeDb * 0.5f)
            lastReduction = 0.0f;
        else if (overDb >= kneeDb * 0.5f)
            lastReduction = overDb * slope;
        else
        {
            const auto x = overDb + kneeDb * 0.5f;
            lastReduction = slope * (x * x) / (2.0f * juce::jmax (0.001f, kneeDb));
        }

        if (! classic)
            lastReduction = juce::jmin (lastReduction, std::abs (settings.rangeDb)) * (boost ? -1.0f : 1.0f);
        lastAutoMakeup = staticMakeup * juce::jlimit (0.0f, 1.0f, lastReduction / maxReductionAt0dBFS);
        lastGainDb = settings.makeupDb + lastAutoMakeup - lastReduction;
        const auto totalGain = juce::Decibels::decibelsToGain (lastGainDb);

        if (linearGains != nullptr)
            linearGains[sample] = totalGain;

        for (int channel = 0; channel < channels; ++channel)
        {
            const auto rawSample = signal.getSample (channel, sample);
            auto delayedSample = rawSample;
            if (channel < maxLookaheadChannels)
            {
                if (settings.lookaheadEnabled)
                    delayedSample = lookaheadBuffer.getSample (channel, lookaheadWritePos);
                lookaheadBuffer.setSample (channel, lookaheadWritePos, rawSample);
            }
            signal.setSample (channel, sample, delayedSample * totalGain);
        }
        lookaheadWritePos = (lookaheadWritePos + 1) % lookaheadSamples;
    }

    appliedGainDb = lastGainDb;
    gainReductionDb = lastReduction;
    autoMakeupDb = lastAutoMakeup;
}
