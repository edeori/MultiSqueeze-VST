#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <array>
#include <cmath>

// Apply a second-order Butterworth shelf in the band coordinate
// u = (s^2 + centre^2) / (bandwidth * s). This maps both band edges to
// |u| = 1. The reciprocal shelves meet half the requested dB gain at
// each edge, reach the full gain at the centre, and unity at DC/Nyquist.
class FreeBandFilter
{
public:
    void setEdges (double rate, float low, float high)
    {
        const auto limit = rate * 0.49;
        const auto lo = std::tan (juce::MathConstants<double>::pi * juce::jlimit (1.0, limit * 0.999, (double) low) / rate);
        const auto hi = std::tan (juce::MathConstants<double>::pi * juce::jlimit (1.0, limit, (double) high) / rate);
        g = std::sqrt (lo * hi);
        inverse = 1.0 / (1.0 + g * g);
        bandwidth = juce::jmax (0.001, (hi - lo) / g);
        direct = bandwidth * g * inverse;
    }

    void detect (const juce::AudioBuffer<float>& input, juce::AudioBuffer<float>& band)
    {
        band.setSize (input.getNumChannels(), input.getNumSamples(), false, false, true);
        const auto feedback = 1.0 / (1.0 + direct * (sqrtTwo + direct));
        for (int c = 0; c < input.getNumChannels(); ++c)
            for (int i = 0; i < input.getNumSamples(); ++i)
            {
                const auto outputs = process (detector[(size_t) c], input.getSample (c, i), sqrtTwo, 1.0, feedback);
                band.setSample (c, i, (float) outputs.second);
            }
    }

    void apply (juce::AudioBuffer<float>& audio, const float* gains, bool muted)
    {
        // A host round-trip through a stepped dB parameter can move zero by
        // a few float ULPs. Skip the section entirely for a neutral block.
        const auto levels = juce::FloatVectorOperations::findMinAndMax (gains, audio.getNumSamples());
        if (! muted && levels.getStart() >= 0.999999f && levels.getEnd() <= 1.000001f)
        {
            audioState = {};
            return;
        }
        for (int i = 0; i < audio.getNumSamples(); ++i)
        {
            const auto level = muted ? 1.0 : juce::jmax (1.0e-12, (double) gains[i]);
            const auto a = std::sqrt (level);
            const auto rootA = std::sqrt (a);
            const auto k = sqrtTwo / rootA;
            const auto w = 1.0 / a;
            const auto feedback = 1.0 / (1.0 + direct * (k + w * direct));
            // Muting uses the complementary band-stop numerator u^2.
            const auto bpMix = muted ? -k : sqrtTwo * rootA - k;
            const auto lpMix = muted ? -w : a - w;
            for (int c = 0; c < audio.getNumChannels(); ++c)
            {
                const auto x = audio.getSample (c, i);
                const auto outputs = process (audioState[(size_t) c], x, k, w, feedback);
                audio.setSample (c, i, (float) (x + bpMix * outputs.first + lpMix * outputs.second));
            }
        }
    }

private:
    // Each resonator implements 1/u using two trapezoidal integrators.
    // Solve the instantaneous feedback loop before advancing either state.
    struct Resonator { double s1 = 0.0, s2 = 0.0; };
    struct Pair { Resonator first, second; };
    std::pair<double, double> process (Pair& state, double x, double k, double w, double feedback) const
    {
        const auto history = [this] (const Resonator& r) { return bandwidth * inverse * (r.s1 - g * r.s2); };
        const auto secondHistory = history (state.second);
        const auto y1 = (history (state.first) + direct * (x - w * secondHistory)) * feedback;
        const auto y2 = secondHistory + direct * y1;
        const auto advance = [this] (Resonator& r, double input)
        {
            const auto v = inverse * (r.s1 + g * (input - r.s2));
            r.s1 = 2.0 * v - r.s1;
            r.s2 += 2.0 * g * v;
        };
        advance (state.first, x - k * y1 - w * y2);
        advance (state.second, y1);
        return { y1, y2 };
    }

    static constexpr double sqrtTwo = 1.4142135623730951;
    double g = 0.0, inverse = 1.0, bandwidth = 1.0, direct = 0.0;
    std::array<Pair, 2> detector {}, audioState {};
};
