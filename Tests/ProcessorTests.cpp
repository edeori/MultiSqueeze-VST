#include "../Source/PluginProcessor.h"
#include "../Source/SpectrumAnalyzer.h"
#include <iostream>
#include <cmath>
int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    int failures = 0;
    auto check = [&] (bool ok, const char* name) { if (!ok) { ++failures; std::cerr << name << '\n'; } };
    {
        MultiSqueezeAudioProcessor processor;
        processor.prepareToPlay (48000, 256);
        processor.apvts.getParameter (ParamIDs::solo (1))->setValueNotifyingHost (1);
        auto outputDC = [&]
        {
            juce::AudioBuffer<float> audio (2, 256);
            juce::MidiBuffer midi;
            for (int n = 0; n < 100; ++n)
            {
                for (int c = 0; c < 2; ++c)
                    juce::FloatVectorOperations::fill (audio.getWritePointer (c), 0.01f, 256);
                processor.processBlock (audio, midi);
            }
            return std::abs (audio.getSample (0, 255));
        };
        {
            SpectrumAnalyzer graph (processor);
            graph.setSize (480, 240);
            juce::Component& target = graph;
            const juce::Point<float> pos { 38.0f, 90.0f };
            const juce::MouseEvent hover (juce::Desktop::getInstance().getMainMouseSource(), pos,
                juce::ModifierKeys::commandModifier, 0, 0, 0, 0, 0, &graph, &graph,
                juce::Time::getCurrentTime(), pos, {}, 0, false);
            target.mouseEnter (hover);
            check (outputDC() > 0.008f, "hover isolates the low band over the latched solo");
            target.mouseExit (hover);
            check (outputDC() < 0.0001f && processor.apvts.getRawParameterValue (ParamIDs::solo (1))->load() > 0.5f,
                   "hover release restores latched multiband solo");
            const int selected = processor.getSelectedBand();
            auto* threshold = processor.apvts.getRawParameterValue (ParamIDs::threshold (selected));
            const auto initial = threshold->load();
            const auto centre = std::sqrt (processor.getBandLowFrequency (selected) * processor.getBandHighFrequency (selected));
            const juce::Point<float> label { 28.0f + 414.0f * std::log (centre / 20) / std::log (1000.0f),
                                             48.0f + (12 - initial) * 170.0f / 84.0f - 12.0f };
            const juce::MouseEvent down (hover.source, label, juce::ModifierKeys::leftButtonModifier,
                0, 0, 0, 0, 0, &graph, &graph, juce::Time::getCurrentTime(), label, {}, 1, false);
            graph.mouseDown (down);
            graph.mouseDrag (down.withNewPosition (label.translated (0, 17)));
            graph.mouseUp (down);
            check (std::abs (threshold->load() - (initial - 8.4f)) < 0.1f, "dragging THR follows the level scale");
        }
        if (argc > 1)
        {
            std::unique_ptr<juce::AudioProcessorEditor> editor (processor.createEditor());
            processor.apvts.getParameter (ParamIDs::solo (1))->setValueNotifyingHost (0);
            for (const int width : { 900, 1600, 1180 })
            {
                editor->setSize (width, juce::roundToInt (width * 720.0 / 1180.0));
                for (auto* child : editor->getChildren())
                    if (child->isVisible())
                        check (! child->getBounds().isEmpty() && editor->getLocalBounds().contains (child->getBounds()),
                               "visible editor controls fit at supported sizes");
            }
            juce::Thread::sleep (60);
            juce::Timer::callPendingTimersSynchronously();
            std::array<float, SpectrumFifo::fftSize> pending {};
            processor.getInputSpectrumFifo().pullLatestBlock (pending);
            processor.getOutputSpectrumFifo().pullLatestBlock (pending);
            juce::AudioBuffer<float> signal (2, 256);
            juce::MidiBuffer midi;
            for (int block = 0; block < 160; ++block)
            {
                for (int i = 0; i < 256; ++i)
                {
                    const auto phase = juce::MathConstants<double>::twoPi * (block * 256 + i) / 48000.0;
                    const float value = (float) (0.50 * std::sin (phase * 55) + 0.18 * std::sin (phase * 250)
                                                + 0.12 * std::sin (phase * 1200) + 0.06 * std::sin (phase * 6500));
                    for (int ch = 0; ch < 2; ++ch) signal.setSample (ch, i, value);
                }
                processor.processBlock (signal, midi);
            }
            juce::Thread::sleep (60);
            juce::Timer::callPendingTimersSynchronously();
            juce::FileOutputStream stream { juce::File (argv[1]) };
            stream.setPosition (0);
            stream.truncate();
            check (juce::PNGImageFormat().writeImageToStream (editor->createComponentSnapshot (editor->getLocalBounds()), stream),
                   "render multiband editor");
        }
    }
    for (bool hostBypass : { false, true })
    {
        MultiSqueezeAudioProcessor processor;
        auto set = [&] (const juce::String& id, float value) {
            auto* p = processor.apvts.getParameter(id);
            p->setValueNotifyingHost(p->convertTo0to1(value));
        };
        set(ParamIDs::lookahead, 1);
        set(ParamIDs::bypass, hostBypass ? 0 : 1);
        processor.prepareToPlay(48000, 512);
        const int latency = processor.getLatencySamples();
        check(latency > 0 && latency < 512, "lookahead latency");
        juce::AudioBuffer<float> audio(2, 512); audio.clear();
        audio.setSample(0, 0, 1); audio.setSample(1, 0, 1);
        juce::MidiBuffer midi;
        if (hostBypass) processor.processBlockBypassed(audio, midi);
        else processor.processBlock(audio, midi);
        for (int i=0; i<512; ++i)
            check(std::abs(audio.getSample(0,i) - (i == latency ? 1.0f : 0.0f)) < 1e-6f,
                  "bypass impulse must match announced latency");
        juce::MemoryBlock state; processor.getStateInformation(state);
        MultiSqueezeAudioProcessor restored;
        restored.setStateInformation(state.getData(), (int)state.getSize());
        check(restored.apvts.getRawParameterValue(ParamIDs::lookahead)->load() == 1, "state recall");
    }
    {
        MultiSqueezeAudioProcessor processor;
        auto set = [&] (const juce::String& id, float value)
        {
            auto* p = processor.apvts.getParameter (id);
            p->setValueNotifyingHost (p->convertTo0to1 (value));
        };
        set (ParamIDs::splitActive (0), 0);
        set (ParamIDs::splitActive (1), 0);
        set (ParamIDs::threshold (0), -24);
        set (ParamIDs::ratio (0), 4);
        set (ParamIDs::attack (0), 1);
        processor.prepareToPlay (48000, 256);
        juce::AudioBuffer<float> block (2, 256);
        juce::MidiBuffer midi;
        const auto input = juce::Decibels::decibelsToGain (-12.0f);
        for (int automatic : { 0, 1 })
            for (float trim : { -6.0f, 6.0f })
            {
                set (ParamIDs::autoGain (0), (float) automatic);
                set (ParamIDs::gain (0), trim);
                for (int n = 0; n < 100; ++n)
                {
                    for (int ch = 0; ch < 2; ++ch)
                        juce::FloatVectorOperations::fill (block.getWritePointer (ch), input, 256);
                    processor.processBlock (block, midi);
                }
                const auto measured = juce::Decibels::gainToDecibels (block.getSample (0, 255) / input);
                check (std::abs (measured - (trim - 9.0f + automatic * 4.5f)) < 0.02f,
                       "manual gain, threshold/ratio and automatic makeup at the audio output");
                check (std::abs (measured - processor.getAppliedGainDb (0)) < 0.001f,
                       "applied band gain meter agrees with the audio output");
            }
        processor.processBlockBypassed (block, midi);
        check (processor.getAppliedGainDb (0) == 0 && processor.getGainReductionDb (0) == 0,
               "bypass clears the applied gain and reduction meters");
    }
    {
        MultiSqueezeAudioProcessor routed;
        auto set = [&] (const juce::String& id, float value)
        {
            auto* parameter = routed.apvts.getParameter (id);
            parameter->setValueNotifyingHost (parameter->convertTo0to1 (value));
        };
        // DC lives in the first band. Its muted, heavily trimmed signal must
        // still drive the high band's detector at the original crossover level.
        set (ParamIDs::mute (0), 1);
        set (ParamIDs::gain (0), -24);
        set (ParamIDs::detectorBand (2), 1);
        routed.prepareToPlay (48000, 256);
        auto processDC = [&]
        {
            juce::AudioBuffer<float> block (2, 256);
            juce::MidiBuffer events;
            for (int n = 0; n < 160; ++n)
            {
                for (int ch = 0; ch < 2; ++ch)
                    juce::FloatVectorOperations::fill (block.getWritePointer (ch), 1.0f, 256);
                routed.processBlock (block, events);
            }
        };
        processDC();
        check (routed.getGainReductionDb (2) > 12, "muted pre-compression band drives high detector");
        set (ParamIDs::detectorBand (2), 4);
        processDC();
        check (routed.getGainReductionDb (2) < 0.01f, "inactive detector falls back to self");

        routed.setSelectedBand (2);
        std::unique_ptr<juce::AudioProcessorEditor> editor (routed.createEditor());
        juce::ComboBox* menu = nullptr;
        for (auto* component : editor->getChildren())
            if (auto* combo = dynamic_cast<juce::ComboBox*> (component))
                menu = combo;
        check (menu != nullptr, "detector menu exists");
        if (menu != nullptr)
        {
            check (menu->getNumItems() == 7 && menu->getItemText (5) == "Band 1"
                   && menu->getItemText (6) == "Band 2" && menu->getText() == "Internal",
                   "only other active bands appear in detector menu");
            menu->setSelectedItemIndex (6, juce::sendNotificationSync);
            juce::MemoryBlock state;
            routed.getStateInformation (state);
            MultiSqueezeAudioProcessor recalled;
            recalled.setStateInformation (state.getData(), (int) state.getSize());
            check (recalled.apvts.getRawParameterValue (ParamIDs::detectorBand (2))->load() == 2,
                   "selected detector band persists");
            menu->setSelectedItemIndex (4, juce::sendNotificationSync);
            check (routed.apvts.getRawParameterValue (ParamIDs::detectorBand (2))->load() == 0
                   && routed.apvts.getRawParameterValue (ParamIDs::sidechain (2))->load() == 4,
                   "external bus remains selectable after using a band");
            auto click = [&] (const juce::String& label)
            {
                for (auto* component : editor->getChildren())
                    if (auto* button = dynamic_cast<juce::TextButton*> (component))
                        if (button->getButtonText() == label)
                            button->onClick();
            };
            click ("+ ADD BAND");
            check (menu->getNumItems() == 8, "added band updates open editor");
            click ("- REMOVE");
            check (menu->getNumItems() == 7, "removed band disappears from open editor");
        }
    }
    {
        juce::AudioProcessor::setTypeOfNextNewPlugin (juce::AudioProcessor::wrapperType_AudioUnit);
        MultiSqueezeAudioProcessor sends;
        juce::AudioProcessor::setTypeOfNextNewPlugin (juce::AudioProcessor::wrapperType_Undefined);
        sends.setSelectedBand (2);
        std::unique_ptr<juce::AudioProcessorEditor> editor (sends.createEditor());
        juce::TextButton* toggle = nullptr;
        for (auto* component : editor->getChildren())
            if (auto* button = dynamic_cast<juce::TextButton*> (component))
                if (button->getButtonText() == "SIDECHAIN")
                    toggle = button;
        check (toggle != nullptr, "AU has per-band sidechain switch");
        if (toggle != nullptr)
        {
            toggle->onClick();
            check (toggle->getToggleState() && sends.getDawSendMap()[0] == 3, "switch exposes inspected band");
            sends.toggleDawSend (0);
            toggle->onClick();
            check (sends.getDawSendMap()[0] == 0 && sends.getDawSendMap()[1] == 1,
                   "disabling a send keeps other host connections stable");
            juce::MemoryBlock state;
            sends.getStateInformation (state);
            MultiSqueezeAudioProcessor recalled;
            recalled.setStateInformation (state.getData(), (int) state.getSize());
            recalled.toggleDawSend (2);
            check (recalled.getDawSendMap()[0] == 3 && recalled.getDawSendMap()[1] == 1,
                   "recalled sends re-use reserved indices");
        }
    }
    {
        MultiSqueezeAudioProcessor free;
        auto set = [&] (const juce::String& id, float value)
        {
            auto* p = free.apvts.getParameter (id);
            p->setValueNotifyingHost (p->convertTo0to1 (value));
        };
        set (ParamIDs::freeBands, 1);
        set (ParamIDs::autoGain (0), 0);
        set (ParamIDs::dynamicsMode (0), 1);
        set (ParamIDs::range (0), 0);
        set (ParamIDs::threshold (0), -24);
        set (ParamIDs::attack (0), 1);
        set (ParamIDs::release (0), 20);
        set (ParamIDs::knee (0), 0);
        free.prepareToPlay (48000, 256);
        auto measure = [&] (float hz, float level)
        {
            juce::AudioBuffer<float> audio (2, 256);
            juce::MidiBuffer midi;
            double in = 0, out = 0;
            for (int n = 0; n < 375; ++n)
            {
                for (int i = 0; i < 256; ++i)
                {
                    const auto x = (float) (juce::Decibels::decibelsToGain (level) * std::sin (
                        juce::MathConstants<double>::twoPi * hz * (n * 256 + i) / 48000.0));
                    audio.setSample (0, i, x);
                    audio.setSample (1, i, -x);
                    if (n >= 300) in += x * x;
                }
                free.processBlock (audio, midi);
                if (n >= 300)
                    for (int i = 0; i < 256; ++i) out += std::pow (audio.getSample (0, i), 2);
            }
            return 10 * std::log10 (out / in);
        };
        // At neutral gain, check sample identity (phase and amplitude) on transients.
        juce::AudioBuffer<float> impulse (2, 256);
        juce::MidiBuffer midi;
        impulse.clear(); impulse.setSample (0, 7, 0.75f); impulse.setSample (1, 83, -0.5f);
        free.processBlock (impulse, midi);
        for (int i = 0; i < 256; ++i)
            check (impulse.getSample (0, i) == (i == 7 ? 0.75f : 0.0f)
                   && impulse.getSample (1, i) == (i == 83 ? -0.5f : 0.0f), "free-band neutral impulse");
        for (float trim : { -6.0f, 6.0f })
        {
            set (ParamIDs::gain (0), trim);
            check (std::abs (measure (500, -30) - trim) < 0.03, "free band centre gain");
            for (float edge : { 250.0f, 1000.0f })
                check (std::abs (measure (edge, -30) - trim * 0.5f) < 0.03, "free band half-gain edge");
            check (std::abs (measure (4000, -30)) < 0.05, "distant frequency preserved");
        }
        set (ParamIDs::gain (0), 0);
        for (int mode : { 1, 2 })
            for (float range : { -6.0f, 6.0f })
            {
                set (ParamIDs::dynamicsMode (0), (float) mode);
                set (ParamIDs::range (0), range);
                const bool below = (mode == 2) != (range > 0);
                check (std::abs (measure (500, below ? -48 : -6) - range) < 0.05,
                       "four signed-range modes reach the limit on the correct side");
                check (std::abs (measure (500, below ? -6 : -48)) < 0.05,
                       "four signed-range modes leave opposite side at unity");
            }
        // A DC external detector with fixed amplitude removes all ambiguity
        // about peak vs RMS when testing the unsaturated ratio and knee.
        juce::AudioBuffer<float> detector (1, 256), signal (1, 256);
        CompressorBand compressor;
        CompressorBand::Settings settings;
        settings.thresholdDb = -24; settings.attackMs = 1; settings.releaseMs = 10;
        settings.ratio = 4; settings.kneeDb = 0;
        for (auto mode : { CompressorBand::Mode::Compress, CompressorBand::Mode::Expand })
            for (float range : { -15.0f, 15.0f })
            {
                settings.mode = mode; settings.rangeDb = range;
                const bool below = (mode == CompressorBand::Mode::Expand) != (range > 0);
                const auto level = settings.thresholdDb + (below ? -2.0f : 2.0f);
                juce::FloatVectorOperations::fill (detector.getWritePointer (0), juce::Decibels::decibelsToGain (level), 256);
                compressor.prepare (48000);
                for (int n = 0; n < 100; ++n)
                {
                    juce::FloatVectorOperations::fill (signal.getWritePointer (0), 0.1f, 256);
                    compressor.process (signal, &detector, settings);
                }
                const auto actual = juce::Decibels::gainToDecibels (signal.getSample (0, 255) / 0.1f);
                const auto expected = std::copysign (mode == CompressorBand::Mode::Expand ? 6.0f : 1.5f, range);
                check (std::abs (actual - expected) < 0.01f, "uncapped compression/expansion transfer");
            }
        free.addBand (4000);
        free.setSelectedBand (0);
        free.removeSelectedBand();
        check (free.getNumBands() == 1 && free.getSelectedBand() == 1
               && std::abs (free.getBandLowFrequency (1) - 2000) < 1, "free band survives deletion of neighbour");
        juce::MemoryBlock state;
        free.getStateInformation (state);
        MultiSqueezeAudioProcessor recalled;
        recalled.setStateInformation (state.getData(), (int) state.getSize());
        check (recalled.usesFreeBands() && recalled.activeBandMask() == 2u, "sparse free band session recall");
        free.removeSelectedBand();
        check (free.getNumBands() == 0 && std::abs (measure (500, -6)) < 0.001, "empty free bank passes dry audio");
    }
    MultiSqueezeAudioProcessor processor;
    while (processor.addBand()) {}
    check(processor.getNumBands() == 16, "16 band limit");
    processor.prepareToPlay(22050, 512);
    juce::AudioBuffer<float> audio(2,512); audio.clear(); audio.setSample(0,0,0.5f);
    juce::MidiBuffer midi; processor.processBlock(audio,midi);
    for(int i=0;i<512;++i) check(std::isfinite(audio.getSample(0,i)), "low-rate 16 band output finite");
    std::cout << "Processor test failures: " << failures << '\n';
    return failures ? 1 : 0;
}
