#include "PluginProcessor.h"
#include "PluginEditor.h"
#include <algorithm>
#include <cmath>

namespace
{
    void setPlainValue (juce::AudioProcessorValueTreeState& state, const juce::String& id, float value)
    {
        auto* p = state.getParameter (id);
        p->beginChangeGesture();
        p->setValueNotifyingHost (p->convertTo0to1 (value));
        p->endChangeGesture();
    }

    std::unique_ptr<juce::AudioParameterFloat> floatParam (const juce::String& id,
                                                            const juce::String& name,
                                                            juce::NormalisableRange<float> range,
                                                            float value,
                                                            const juce::String& unit = {})
    {
        return std::make_unique<juce::AudioParameterFloat> (juce::ParameterID { id, 1 }, name,
                                                            range, value, unit);
    }
}

juce::AudioProcessor::BusesProperties MultiSqueezeAudioProcessor::createBuses()
{
    auto buses = BusesProperties()
                    .withInput ("Input", juce::AudioChannelSet::stereo(), true)
                    .withOutput ("Output", juce::AudioChannelSet::stereo(), true);
    for (int i = 0; i < MultiSqueezeConstants::numSidechainBuses; ++i)
        buses = buses.withInput ("Sidechain " + juce::String (i + 1), juce::AudioChannelSet::stereo(), false);
    if (juce::PluginHostType::getPluginLoadedAs() == wrapperType_AudioUnit && ! juce::PluginHostType().isStudioOne())
        for (int i = 0; i < MultiSqueezeConstants::maxBands; ++i)
            buses = buses.withInput ("Band send " + juce::String (i + 1), juce::AudioChannelSet::stereo(), false);
    return buses;
}

MultiSqueezeAudioProcessor::MultiSqueezeAudioProcessor()
    : AudioProcessor (createBuses())
{
    freeModeParam = apvts.getRawParameterValue (ParamIDs::freeBands);
    bypassParam = apvts.getRawParameterValue (ParamIDs::bypass);
    outputParam = apvts.getRawParameterValue (ParamIDs::output);
    lookaheadParam = apvts.getRawParameterValue (ParamIDs::lookahead);

    for (int i = 0; i < MultiSqueezeConstants::maxSplits; ++i)
    {
        splitActiveParams[(size_t) i] = apvts.getRawParameterValue (ParamIDs::splitActive (i));
        splitFrequencyParams[(size_t) i] = apvts.getRawParameterValue (ParamIDs::splitFrequency (i));
    }

    for (int i = 0; i < MultiSqueezeConstants::maxBands; ++i)
    {
        freeParams[(size_t) i] = { apvts.getRawParameterValue (ParamIDs::freeActive (i)),
                                   apvts.getRawParameterValue (ParamIDs::freeLow (i)),
                                   apvts.getRawParameterValue (ParamIDs::freeHigh (i)),
                                   apvts.getRawParameterValue (ParamIDs::dynamicsMode (i)),
                                   apvts.getRawParameterValue (ParamIDs::range (i)),
                                   apvts.getRawParameterValue (ParamIDs::mbTiming (i)),
                                   apvts.getRawParameterValue (ParamIDs::attackPercent (i)),
                                   apvts.getRawParameterValue (ParamIDs::releasePercent (i)) };
        thresholdParams[(size_t) i] = apvts.getRawParameterValue (ParamIDs::threshold (i));
        ratioParams[(size_t) i] = apvts.getRawParameterValue (ParamIDs::ratio (i));
        kneeParams[(size_t) i] = apvts.getRawParameterValue (ParamIDs::knee (i));
        attackParams[(size_t) i] = apvts.getRawParameterValue (ParamIDs::attack (i));
        releaseParams[(size_t) i] = apvts.getRawParameterValue (ParamIDs::release (i));
        gainParams[(size_t) i] = apvts.getRawParameterValue (ParamIDs::gain (i));
        autoGainParams[(size_t) i] = apvts.getRawParameterValue (ParamIDs::autoGain (i));
        dawSendParams[(size_t) i] = apvts.getRawParameterValue (ParamIDs::dawSend (i));
        detectorBandParams[(size_t) i] = apvts.getRawParameterValue (ParamIDs::detectorBand (i));
        sidechainParams[(size_t) i] = apvts.getRawParameterValue (ParamIDs::sidechain (i));
        compressorBypassParams[(size_t) i] = apvts.getRawParameterValue (ParamIDs::compressorBypass (i));
        soloParams[(size_t) i] = apvts.getRawParameterValue (ParamIDs::solo (i));
        muteParams[(size_t) i] = apvts.getRawParameterValue (ParamIDs::mute (i));
    }
}

juce::AudioProcessorValueTreeState::ParameterLayout MultiSqueezeAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;
    layout.add (std::make_unique<juce::AudioParameterBool> (juce::ParameterID { ParamIDs::bypass, 1 }, "Bypass", false));
    layout.add (floatParam (ParamIDs::output, "Output", { -24.0f, 24.0f, 0.01f }, 0.0f, "dB"));
    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::lookahead, 1 }, "Lookahead", false));

    juce::NormalisableRange<float> frequencyRange { MultiSqueezeConstants::minFrequencyHz,
                                                    MultiSqueezeConstants::maxFrequencyHz, 0.1f, 0.25f };
    for (int i = 0; i < MultiSqueezeConstants::maxSplits; ++i)
    {
        const auto defaultFrequency = 120.0f * std::pow (3.2f, (float) i);
        layout.add (std::make_unique<juce::AudioParameterBool> (
            juce::ParameterID { ParamIDs::splitActive (i), 1 }, "Split " + juce::String (i + 1), i < 2));
        layout.add (floatParam (ParamIDs::splitFrequency (i), "Split frequency " + juce::String (i + 1),
                                frequencyRange, juce::jlimit (25.0f, 19000.0f, defaultFrequency), "Hz"));
    }

    juce::NormalisableRange<float> ratioRange { 1.0f, 20.0f, 0.01f, 0.45f };
    juce::NormalisableRange<float> attackRange { 0.1f, 200.0f, 0.01f, 0.35f };
    juce::NormalisableRange<float> releaseRange { 5.0f, 2000.0f, 0.1f, 0.35f };
    juce::StringArray sidechains { "Internal", "Sidechain 1", "Sidechain 2", "Sidechain 3", "Sidechain 4" };

    for (int i = 0; i < MultiSqueezeConstants::maxBands; ++i)
    {
        const auto suffix = " " + juce::String (i + 1);
        layout.add (floatParam (ParamIDs::threshold (i), "Threshold" + suffix, { -60.0f, 0.0f, 0.01f }, -18.0f, "dB"));
        layout.add (floatParam (ParamIDs::ratio (i), "Ratio" + suffix, ratioRange, 4.0f, ":1"));
        layout.add (floatParam (ParamIDs::knee (i), "Knee" + suffix, { 0.0f, 24.0f, 0.01f }, 6.0f, "dB"));
        layout.add (floatParam (ParamIDs::attack (i), "Attack" + suffix, attackRange, 20.0f, "ms"));
        layout.add (floatParam (ParamIDs::release (i), "Release" + suffix, releaseRange, 120.0f, "ms"));
        layout.add (floatParam (ParamIDs::gain (i), "Band gain" + suffix, { -24.0f, 24.0f, 0.01f }, 0.0f, "dB"));
        layout.add (std::make_unique<juce::AudioParameterBool> (
            juce::ParameterID { ParamIDs::autoGain (i), 1 }, "Auto gain" + suffix, true));
        layout.add (std::make_unique<juce::AudioParameterChoice> (
            juce::ParameterID { ParamIDs::sidechain (i), 1 }, "Detector" + suffix, sidechains, 0));
        layout.add (std::make_unique<juce::AudioParameterBool> (
            juce::ParameterID { ParamIDs::compressorBypass (i), 1 }, "Compressor bypass" + suffix, false));
        layout.add (std::make_unique<juce::AudioParameterBool> (
            juce::ParameterID { ParamIDs::solo (i), 1 }, "Solo" + suffix, false));
        layout.add (std::make_unique<juce::AudioParameterBool> (
            juce::ParameterID { ParamIDs::mute (i), 1 }, "Mute" + suffix, false));
    }
    juce::StringArray bandSources { "Use detector input" };
    for (int i = 1; i <= MultiSqueezeConstants::maxBands; ++i)
        bandSources.add ("Band " + juce::String (i));
    for (int i = 0; i < MultiSqueezeConstants::maxBands; ++i)
        layout.add (std::make_unique<juce::AudioParameterChoice> (
            juce::ParameterID { ParamIDs::detectorBand (i), 2 }, "Detector band " + juce::String (i + 1), bandSources, 0));
    for (int i = 0; i < MultiSqueezeConstants::maxBands; ++i)
        layout.add (std::make_unique<juce::AudioParameterInt> (
            juce::ParameterID { ParamIDs::dawSend (i), 3 }, "DAW send slot " + juce::String (i + 1),
            -MultiSqueezeConstants::maxDawSends, MultiSqueezeConstants::maxDawSends, 0,
            juce::AudioParameterIntAttributes().withAutomatable (false)));
    // Append new parameters so existing automation and sessions retain their indices.
    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { ParamIDs::freeBands, 4 }, "Free bands", false));
    for (int i = 0; i < MultiSqueezeConstants::maxBands; ++i)
    {
        const auto suffix = " " + juce::String (i + 1);
        layout.add (std::make_unique<juce::AudioParameterBool> (
            juce::ParameterID { ParamIDs::freeActive (i), 4 }, "Free band active" + suffix, i == 0));
        layout.add (std::make_unique<juce::AudioParameterChoice> (
            juce::ParameterID { ParamIDs::dynamicsMode (i), 4 }, "Dynamics mode" + suffix,
            juce::StringArray { "Classic", "Compress", "Expand" }, 0));
        auto addFloat = [&] (const juce::String& id, const juce::String& name,
                             juce::NormalisableRange<float> range, float value, const juce::String& unit)
        {
            layout.add (std::make_unique<juce::AudioParameterFloat> (juce::ParameterID { id, 4 },
                        name + suffix, range, value, juce::AudioParameterFloatAttributes().withLabel (unit)));
        };
        addFloat (ParamIDs::range (i), "Range", { -30.0f, 30.0f, 0.01f }, -6.0f, "dB");
        addFloat (ParamIDs::freeLow (i), "Free band low", frequencyRange, 250.0f, "Hz");
        addFloat (ParamIDs::freeHigh (i), "Free band high", frequencyRange, 1000.0f, "Hz");
    }
    for (int i = 0; i < MultiSqueezeConstants::maxBands; ++i)
    {
        const auto suffix = " " + juce::String (i + 1);
        layout.add (std::make_unique<juce::AudioParameterBool> (
            juce::ParameterID { ParamIDs::mbTiming (i), 5 }, "MB timing" + suffix, false));
        for (bool attack : { true, false })
            layout.add (std::make_unique<juce::AudioParameterFloat> (
                juce::ParameterID { attack ? ParamIDs::attackPercent (i) : ParamIDs::releasePercent (i), 5 },
                (attack ? "MB attack" : "MB release") + suffix, juce::NormalisableRange<float> { 0, 100, 0.1f },
                35.0f, juce::AudioParameterFloatAttributes().withLabel ("%")));
    }
    return layout;
}

bool MultiSqueezeAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto mainIn = layouts.getChannelSet (true, 0);
    const auto mainOut = layouts.getChannelSet (false, 0);
    if ((mainIn != juce::AudioChannelSet::mono() && mainIn != juce::AudioChannelSet::stereo()) || mainIn != mainOut)
        return false;

    for (int bus = 1; bus < layouts.inputBuses.size(); ++bus)
    {
        const auto set = layouts.getChannelSet (true, bus);
        if (! set.isDisabled() && set != juce::AudioChannelSet::mono() && set != juce::AudioChannelSet::stereo())
            return false;
    }
    return true;
}

void MultiSqueezeAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    const auto channels = juce::jmax (1, getMainBusNumOutputChannels());
    processingRate = sampleRate;
    freeFilters = {};
    previousFreeMask = 0;
    gainScratch.setSize (1, samplesPerBlock);
    inputScratch.setSize (channels, samplesPerBlock);
    splitter.prepare ({ sampleRate, (juce::uint32) samplesPerBlock, (juce::uint32) channels });
    for (auto& bandBuffer : bandBuffers)
        bandBuffer.setSize (channels, samplesPerBlock);
    for (auto& compressor : compressors)
        compressor.prepare (sampleRate);

    lookaheadLatencySamples = juce::jmax (1, (int) std::round (0.001 * MultiSqueezeConstants::lookaheadMs * sampleRate));
    bypassDelay.setSize (channels, lookaheadLatencySamples);
    bypassDelay.clear();
    bypassWritePosition = 0;
    lastLookaheadEnabled = lookaheadParam->load() >= 0.5f;
    setLatencySamples (lastLookaheadEnabled ? lookaheadLatencySamples : 0);
}

int MultiSqueezeAudioProcessor::getActiveSplits (
    std::array<ActiveSplit, MultiSqueezeConstants::maxSplits>& result) const noexcept
{
    int count = 0;
    for (int i = 0; i < MultiSqueezeConstants::maxSplits; ++i)
        if (splitActiveParams[(size_t) i]->load() >= 0.5f)
            result[(size_t) count++] = { splitFrequencyParams[(size_t) i]->load(), i };
    std::sort (result.begin(), result.begin() + count,
               [] (const ActiveSplit& a, const ActiveSplit& b) { return a.frequency < b.frequency; });
    return count;
}

// Positive slots receive audio. A negative slot stays reserved for its band so
// disabling a send cannot silently redirect an existing DAW connection.
MultiSqueezeAudioProcessor::SendMap MultiSqueezeAudioProcessor::getDawSendMap() const noexcept
{
    SendMap map {};
    if (usesSharedDawSend)
    {
        map[0] = -1;
        return map;
    }
    const auto mask = activeBandMask();
    for (int band = 0; band < MultiSqueezeConstants::maxBands; ++band)
    {
        if ((mask & (1u << band)) == 0) continue;
        const int slot = juce::roundToInt (dawSendParams[(size_t) band]->load());
        if (slot > 0 && slot <= (int) map.size() && map[(size_t) slot - 1] == 0)
            map[(size_t) slot - 1] = band + 1;
    }
    const bool hasBandSend = std::any_of (map.begin(), map.end(), [] (int band) { return band > 0; });
    // Preserve the four original inputs for sessions using the legacy detector menu.
    for (int band = 0; band < MultiSqueezeConstants::maxBands; ++band)
    {
        if ((mask & (1u << band)) == 0) continue;
        const int bus = juce::roundToInt (sidechainParams[(size_t) band]->load());
        if (bus > 0 && detectorBandParams[(size_t) band]->load() == 0
            && dawSendParams[(size_t) band]->load() <= 0 && map[(size_t) bus - 1] == 0)
            map[(size_t) bus - 1] = -1;
    }
    if (! hasBandSend)
        std::fill_n (map.begin(), MultiSqueezeConstants::numSidechainBuses, -1);
    return map;
}

void MultiSqueezeAudioProcessor::toggleDawSend (int band)
{
    if (band < 0 || band >= MultiSqueezeConstants::maxBands || (activeBandMask() & (1u << band)) == 0)
        return;
    int slot = -juce::roundToInt (dawSendParams[(size_t) band]->load());
    if (slot == 0)
    {
        std::array<bool, MultiSqueezeConstants::maxDawSends + 1> reserved {};
        for (auto* parameter : sidechainParams)
            reserved[(size_t) juce::roundToInt (parameter->load())] = true;
        for (auto* parameter : dawSendParams)
            reserved[(size_t) std::abs (juce::roundToInt (parameter->load()))] = true;
        for (slot = 1; slot <= MultiSqueezeConstants::maxDawSends; ++slot)
            if (! reserved[(size_t) slot])
                break;
    }
    auto* parameter = apvts.getParameter (ParamIDs::dawSend (band));
    parameter->beginChangeGesture();
    parameter->setValueNotifyingHost (parameter->convertTo0to1 ((float) slot));
    parameter->endChangeGesture();
}

unsigned MultiSqueezeAudioProcessor::activeBandMask() const noexcept
{
    if (usesFreeBands())
    {
        unsigned mask = 0;
        for (int i = 0; i < MultiSqueezeConstants::maxBands; ++i)
            if (freeParams[(size_t) i].active->load() >= 0.5f)
                mask |= 1u << i;
        return mask;
    }
    int splits = 0;
    for (auto* active : splitActiveParams)
        splits += active->load() >= 0.5f ? 1 : 0;
    return (1u << (splits + 1)) - 1u;
}

int MultiSqueezeAudioProcessor::getNumBands() const noexcept
{
    return juce::countNumberOfBits (activeBandMask());
}

int MultiSqueezeAudioProcessor::getSelectedBand() const noexcept
{
    const auto slot = selectedBand.load();
    if (! usesFreeBands()) return juce::jlimit (0, juce::jmax (0, getNumBands() - 1), slot);
    const auto mask = activeBandMask();
    if ((mask & (1u << slot)) != 0) return slot;
    for (int i = 0; i < MultiSqueezeConstants::maxBands; ++i)
        if ((mask & (1u << i)) != 0) return i;
    return 0;
}

void MultiSqueezeAudioProcessor::setSelectedBand (int band) noexcept
{
    selectedBand.store (juce::jlimit (0, MultiSqueezeConstants::maxBands - 1, band));
}

void MultiSqueezeAudioProcessor::selectAdjacentBand (int direction)
{
    if (direction == 0) return;
    const auto mask = activeBandMask();
    for (int i = getSelectedBand() + direction; i >= 0 && i < MultiSqueezeConstants::maxBands; i += direction)
        if ((mask & (1u << i)) != 0) { setSelectedBand (i); return; }
}

void MultiSqueezeAudioProcessor::setBandLowerFrequency (int band, float hz)
{
    if (usesFreeBands())
        setPlainValue (apvts, ParamIDs::freeLow (band), juce::jlimit (20.0f, getBandHighFrequency (band) / 1.01f, hz));
    else if (band > 0)
        setBandUpperFrequency (band - 1, hz);
}

float MultiSqueezeAudioProcessor::getBandLowFrequency (int band) const noexcept
{
    if (usesFreeBands())
        return juce::jmin (freeParams[(size_t) band].low->load(), 20000.0f / 1.01f);
    std::array<ActiveSplit, MultiSqueezeConstants::maxSplits> splits {};
    const auto count = getActiveSplits (splits);
    band = juce::jlimit (0, count, band);
    return band == 0 ? MultiSqueezeConstants::minFrequencyHz : splits[(size_t) band - 1].frequency;
}

float MultiSqueezeAudioProcessor::getBandHighFrequency (int band) const noexcept
{
    if (usesFreeBands())
        return juce::jmax (getBandLowFrequency (band) * 1.01f, freeParams[(size_t) band].high->load());
    std::array<ActiveSplit, MultiSqueezeConstants::maxSplits> splits {};
    const auto count = getActiveSplits (splits);
    band = juce::jlimit (0, count, band);
    return band == count ? MultiSqueezeConstants::maxFrequencyHz : splits[(size_t) band].frequency;
}

void MultiSqueezeAudioProcessor::setBandUpperFrequency (int band, float frequencyHz)
{
    if (usesFreeBands())
    {
        setPlainValue (apvts, ParamIDs::freeHigh (band), juce::jlimit (getBandLowFrequency (band) * 1.01f, 20000.0f, frequencyHz));
        return;
    }
    std::array<ActiveSplit, MultiSqueezeConstants::maxSplits> splits {};
    const auto count = getActiveSplits (splits);
    if (band < 0 || band >= count)
        return;

    const auto minimum = band == 0 ? MultiSqueezeConstants::minFrequencyHz : splits[(size_t) band - 1].frequency * 1.01f;
    const auto maximum = band == count - 1 ? MultiSqueezeConstants::maxFrequencyHz : splits[(size_t) band + 1].frequency / 1.01f;
    if (auto* parameter = apvts.getParameter (ParamIDs::splitFrequency (splits[(size_t) band].parameterSlot)))
    {
        if (minimum > maximum)
            return; // Coincident automated splits leave no editable gap.
        const auto value = juce::jlimit (minimum, maximum, frequencyHz);
        parameter->beginChangeGesture();
        parameter->setValueNotifyingHost (apvts.getParameterRange (parameter->getParameterID()).convertTo0to1 (value));
        parameter->endChangeGesture();
    }
}

bool MultiSqueezeAudioProcessor::addBand (float preferredFrequencyHz)
{
    if (usesFreeBands())
    {
        const auto mask = activeBandMask();
        if (preferredFrequencyHz <= 0.0f)
        {
            // Centre a new region in the largest uncovered log-frequency interval.
            std::array<std::pair<float, float>, MultiSqueezeConstants::maxBands> regions {};
            int used = 0;
            for (int i = 0; i < MultiSqueezeConstants::maxBands; ++i)
                if ((mask & (1u << i)) != 0)
                    regions[(size_t) used++] = { getBandLowFrequency (i), getBandHighFrequency (i) };
            std::sort (regions.begin(), regions.begin() + used);
            float left = 20.0f, widest = 1.0f;
            preferredFrequencyHz = 500.0f;
            for (int n = 0; n <= used; ++n)
            {
                const auto right = n < used ? regions[(size_t) n].first : 20000.0f;
                if (right / left > widest)
                {
                    widest = right / left;
                    preferredFrequencyHz = std::sqrt (left * right);
                }
                if (n < used) left = juce::jmax (left, regions[(size_t) n].second);
            }
        }
        for (int i = 0; i < MultiSqueezeConstants::maxBands; ++i)
        {
            if ((mask & (1u << i)) != 0) continue;
            const auto hz = preferredFrequencyHz;
            setPlainValue (apvts, ParamIDs::freeLow (i), juce::jlimit (20.0f, 10000.0f, hz * 0.5f));
            setPlainValue (apvts, ParamIDs::freeHigh (i), juce::jlimit (40.0f, 20000.0f, hz * 2.0f));
            setPlainValue (apvts, ParamIDs::freeActive (i), 1.0f);
            setSelectedBand (i);
            return true;
        }
        return false;
    }
    std::array<ActiveSplit, MultiSqueezeConstants::maxSplits> splits {};
    const auto count = getActiveSplits (splits);
    if (count >= MultiSqueezeConstants::maxSplits)
        return false;

    int freeSlot = 0;
    while (freeSlot < MultiSqueezeConstants::maxSplits && splitActiveParams[(size_t) freeSlot]->load() >= 0.5f)
        ++freeSlot;

    if (preferredFrequencyHz <= 0.0f)
    {
        float widestRatio = 0.0f;
        float lower = MultiSqueezeConstants::minFrequencyHz;
        float upper = MultiSqueezeConstants::maxFrequencyHz;
        for (int interval = 0; interval <= count; ++interval)
        {
            const auto lo = interval == 0 ? MultiSqueezeConstants::minFrequencyHz : splits[(size_t) interval - 1].frequency;
            const auto hi = interval == count ? MultiSqueezeConstants::maxFrequencyHz : splits[(size_t) interval].frequency;
            if (hi / lo > widestRatio) { widestRatio = hi / lo; lower = lo; upper = hi; }
        }
        preferredFrequencyHz = std::sqrt (lower * upper);
    }

    if (auto* frequency = apvts.getParameter (ParamIDs::splitFrequency (freeSlot)))
    {
        frequency->beginChangeGesture();
        frequency->setValueNotifyingHost (apvts.getParameterRange (frequency->getParameterID()).convertTo0to1 (
            juce::jlimit (MultiSqueezeConstants::minFrequencyHz, MultiSqueezeConstants::maxFrequencyHz, preferredFrequencyHz)));
        frequency->endChangeGesture();
    }
    if (auto* active = apvts.getParameter (ParamIDs::splitActive (freeSlot)))
    {
        active->beginChangeGesture();
        active->setValueNotifyingHost (1.0f);
        active->endChangeGesture();
    }
    return true;
}

bool MultiSqueezeAudioProcessor::removeSelectedBand()
{
    if (usesFreeBands())
    {
        if (activeBandMask() == 0) return false;
        setPlainValue (apvts, ParamIDs::freeActive (getSelectedBand()), 0.0f);
        return true;
    }
    std::array<ActiveSplit, MultiSqueezeConstants::maxSplits> splits {};
    const auto count = getActiveSplits (splits);
    if (count == 0)
        return false;
    const auto band = juce::jlimit (0, count, selectedBand.load());
    const auto splitToRemove = band == count ? band - 1 : band;
    if (auto* active = apvts.getParameter (ParamIDs::splitActive (splits[(size_t) splitToRemove].parameterSlot)))
    {
        active->beginChangeGesture();
        active->setValueNotifyingHost (0.0f);
        active->endChangeGesture();
    }
    setSelectedBand (juce::jmin (band, count - 1));
    return true;
}

float MultiSqueezeAudioProcessor::getGainReductionDb (int band) const noexcept
{
    return compressors[(size_t) juce::jlimit (0, MultiSqueezeConstants::maxBands - 1, band)].getGainReductionDb();
}

float MultiSqueezeAudioProcessor::getAppliedGainDb (int band) const noexcept
{
    return compressors[(size_t) juce::jlimit (0, MultiSqueezeConstants::maxBands - 1, band)].getAppliedGainDb();
}

float MultiSqueezeAudioProcessor::getAutoMakeupDb (int band) const noexcept
{
    return compressors[(size_t) juce::jlimit (0, MultiSqueezeConstants::maxBands - 1, band)].getAutoMakeupDb();
}

void MultiSqueezeAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    processAudio (buffer, false);
}

void MultiSqueezeAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    processAudio (buffer, true);
}

void MultiSqueezeAudioProcessor::processAudio (juce::AudioBuffer<float>& buffer, bool hostBypassed)
{
    juce::ScopedNoDenormals noDenormals;
    auto mainInput = getBusBuffer (buffer, true, 0);
    auto mainOutput = getBusBuffer (buffer, false, 0);
    const auto channels = mainOutput.getNumChannels();
    const auto samples = mainOutput.getNumSamples();
    if (samples == 0) return;

    const auto lookaheadEnabled = lookaheadParam->load() >= 0.5f;
    if (lookaheadEnabled != lastLookaheadEnabled)
    {
        lastLookaheadEnabled = lookaheadEnabled;
        setLatencySamples (lookaheadEnabled ? lookaheadLatencySamples : 0);
    }

    inputScratch.setSize (channels, samples, false, false, true);
    inputScratch.clear();
    for (int channel = 0; channel < juce::jmin (channels, mainInput.getNumChannels()); ++channel)
        inputScratch.copyFrom (channel, 0, mainInput, channel, 0, samples);

    for (int sample = 0; sample < samples; ++sample)
        inputSpectrum.push (inputScratch.getSample (0, sample));

    const bool freeMode = usesFreeBands();
    const bool bypassed = hostBypassed || bypassParam->load() >= 0.5f;
    // Keep dry delay history current even while active; bypass must retain
    // exactly the latency announced to the host.
    for (int sample = 0; sample < samples; ++sample)
    {
        for (int channel = 0; channel < channels; ++channel)
        {
            const auto raw = inputScratch.getSample (channel, sample);
            const auto delayed = bypassDelay.getSample (channel, bypassWritePosition);
            bypassDelay.setSample (channel, bypassWritePosition, raw);
            if (bypassed || freeMode)
                mainOutput.setSample (channel, sample, lookaheadEnabled ? delayed : raw);
        }
        bypassWritePosition = (bypassWritePosition + 1) % lookaheadLatencySamples;
    }
    if (bypassed)
    {
        for (auto& compressor : compressors)
            compressor.clearMeters();
        for (int sample = 0; sample < samples; ++sample)
            outputSpectrum.push (mainOutput.getSample (0, sample));
        return;
    }

    std::array<ActiveSplit, MultiSqueezeConstants::maxSplits> activeSplits {};
    const auto numSplits = getActiveSplits (activeSplits);
    std::array<float, MultiSqueezeConstants::maxSplits> frequencies {};
    for (int i = 0; i < numSplits; ++i)
        frequencies[(size_t) i] = activeSplits[(size_t) i].frequency;

    const auto mask = freeMode ? activeBandMask() : (1u << (numSplits + 1)) - 1u;
    if (freeMode)
    {
        gainScratch.setSize (1, samples, false, false, true);
        for (int i = 0; i < MultiSqueezeConstants::maxBands; ++i)
        {
            if ((mask & (1u << i)) == 0) continue;
            auto& filter = freeFilters[(size_t) i];
            if ((previousFreeMask & (1u << i)) == 0)
            {
                filter = {};
                compressors[(size_t) i].reset();
            }
            const auto& params = freeParams[(size_t) i];
            const auto lo = juce::jmin (params.low->load(), 20000.0f / 1.01f);
            filter.setEdges (processingRate, lo, juce::jmax (lo * 1.01f, params.high->load()));
            filter.detect (inputScratch, bandBuffers[(size_t) i]);
        }
    }
    else
    {
        if (previousFreeMask != 0)
        {
            splitter.reset();
            for (auto& compressor : compressors) compressor.reset();
        }
        splitter.process (juce::dsp::AudioBlock<const float> (inputScratch), frequencies, numSplits, bandBuffers);
    }
    previousFreeMask = freeMode ? mask : 0u;

    const int preview = auditionBand.load();
    const bool auditioning = juce::isPositiveAndBelow (preview, MultiSqueezeConstants::maxBands)
                          && (mask & (1u << preview)) != 0;
    bool anySolo = auditioning;
    for (int band = 0; band < MultiSqueezeConstants::maxBands; ++band)
        if ((mask & (1u << band)) != 0 && soloParams[(size_t) band]->load() >= 0.5f)
            anySolo = true;
    if (! freeMode || anySolo) mainOutput.clear();

    for (int band = 0; band < MultiSqueezeConstants::maxBands; ++band)
    {
        if ((mask & (1u << band)) == 0) continue;
        auto scChoice = juce::roundToInt (sidechainParams[(size_t) band]->load());
        juce::AudioBuffer<float> sidechainView;
        const juce::AudioBuffer<float>* detector = nullptr;
        const int sourceBand = juce::roundToInt (detectorBandParams[(size_t) band]->load()) - 1;
        const int sendSlot = juce::roundToInt (dawSendParams[(size_t) band]->load());
        const bool dawSend = wrapperType == wrapperType_AudioUnit && sendSlot > 0;
        if (dawSend)
            scChoice = usesSharedDawSend ? 1 : sendSlot;
        if (! dawSend && sourceBand >= 0 && sourceBand < MultiSqueezeConstants::maxBands && (mask & (1u << sourceBand)) != 0)
            detector = &bandBuffers[(size_t) sourceBand];
        else if ((dawSend || sourceBand < 0) && scChoice > 0 && scChoice < getBusCount (true)
                 && getBus (true, scChoice)->isEnabled())
        {
            sidechainView = getBusBuffer (buffer, true, scChoice);
            if (sidechainView.getNumChannels() > 0)
                detector = &sidechainView;
        }

        CompressorBand::Settings settings;
        settings.mode = static_cast<CompressorBand::Mode> (juce::roundToInt (freeParams[(size_t) band].mode->load()));
        settings.rangeDb = freeParams[(size_t) band].range->load();
        settings.thresholdDb = thresholdParams[(size_t) band]->load();
        settings.ratio = ratioParams[(size_t) band]->load();
        settings.kneeDb = kneeParams[(size_t) band]->load();
        settings.attackMs = attackParams[(size_t) band]->load();
        settings.releaseMs = releaseParams[(size_t) band]->load();
        const auto& timing = freeParams[(size_t) band];
        settings.mbTiming = timing.mbTiming->load() >= 0.5f;
        if (settings.mbTiming)
        {
            settings.attackPercent = timing.attackPercent->load();
            settings.releasePercent = timing.releasePercent->load();
            const auto detectorBand = ! dawSend && sourceBand >= 0 && detector != nullptr && detector != &sidechainView
                                    ? sourceBand : band;
            settings.lowHz = freeMode ? freeParams[(size_t) detectorBand].low->load()
                                      : detectorBand > 0 ? frequencies[(size_t) detectorBand - 1] : 20.0f;
        }
        settings.makeupDb = gainParams[(size_t) band]->load();
        settings.autoGainEnabled = autoGainParams[(size_t) band]->load() >= 0.5f;
        settings.lookaheadEnabled = lookaheadEnabled;
        settings.bypassed = compressorBypassParams[(size_t) band]->load() >= 0.5f;
        // Keep every crossover output intact for bands processed later in this block.
        for (int channel = 0; channel < channels; ++channel)
            inputScratch.copyFrom (channel, 0, bandBuffers[(size_t) band], channel, 0, samples);
        compressors[(size_t) band].process (inputScratch, detector, settings, freeMode ? gainScratch.getWritePointer (0) : nullptr);

        const auto shouldMix = muteParams[(size_t) band]->load() < 0.5f
                               && (auditioning ? band == preview : ! anySolo || soloParams[(size_t) band]->load() >= 0.5f);
        if (freeMode && ! anySolo)
            freeFilters[(size_t) band].apply (mainOutput, gainScratch.getReadPointer (0), ! shouldMix);
        else if (shouldMix)
            for (int channel = 0; channel < channels; ++channel)
                mainOutput.addFrom (channel, 0, inputScratch, channel, 0, samples);
    }

    const auto outputDb = outputParam->load();
    if (std::abs (outputDb) > 0.0001f)
        mainOutput.applyGain (juce::Decibels::decibelsToGain (outputDb));
    for (int sample = 0; sample < samples; ++sample)
        outputSpectrum.push (mainOutput.getSample (0, sample));
}

juce::AudioProcessorEditor* MultiSqueezeAudioProcessor::createEditor()
{
    return new MultiSqueezeAudioProcessorEditor (*this);
}

juce::AudioProcessorParameter* MultiSqueezeAudioProcessor::getBypassParameter() const
{
    return apvts.getParameter (ParamIDs::bypass);
}

void MultiSqueezeAudioProcessor::getStateInformation (juce::MemoryBlock& destination)
{
    if (auto xml = apvts.copyState().createXml())
        copyXmlToBinary (*xml, destination);
}

void MultiSqueezeAudioProcessor::setStateInformation (const void* data, int size)
{
    if (auto xml = getXmlFromBinary (data, size))
        if (xml->hasTagName (apvts.state.getType()))
            apvts.replaceState (juce::ValueTree::fromXml (*xml));
    setSelectedBand (selectedBand.load());
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MultiSqueezeAudioProcessor();
}
