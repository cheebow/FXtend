// R-6 (U-1 of the maintenance report): a state restored into a plugin that is
// already prepared must start its first note at its own levels.
//
// The master section glides to two of its settings - the limiter's boost
// (20 ms) and the output gain (over one block) - and was put straight on them
// only by prepareToPlay. A project restored after that started its first note
// at the levels of whatever sound had been loaded before; with a boosted
// limiter before and none after, far too loud. Now a restore asks for the
// levels to be set, and the audio thread does it at its next block - if, and
// only if, nothing is sounding. This is the one change of this update that
// alters audio on purpose, and only here: preset changes and everything that
// does not go through setStateInformation sound as they did.
#include "PluginTestSupport.h"
#include "TestHost.h"
#include "engine/FxTemplates.h"

#include <catch2/catch_test_macros.hpp>

#include <thread>

using namespace fxtend;
using namespace fxtest;

namespace
{
    constexpr double sampleRate = 48000.0;

    /** Plays one note without preparing again, as a host that is already running does. */
    std::vector<float> playOn (FXtendAudioProcessor& processor, FakePlayHead& playHead, int blockSize, int numBlocks, bool withNote = true)
    {
        std::vector<float> output;
        juce::AudioBuffer<float> buffer (2, blockSize);
        processor.setPlayHead (&playHead);

        for (int block = 0; block < numBlocks; ++block)
        {
            juce::MidiBuffer midi;

            if (block == 0 && withNote)
                midi.addEvent (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100), 0);

            buffer.clear();
            processor.processBlock (buffer, midi);

            for (int channel = 0; channel < 2; ++channel)
                output.insert (output.end(), buffer.getReadPointer (channel), buffer.getReadPointer (channel) + blockSize);

            playHead.ppq += blockSize * playHead.bpm / (60.0 * sampleRate);
        }

        processor.setPlayHead (nullptr);
        return output;
    }

    void prepare (FXtendAudioProcessor& processor, int blockSize)
    {
        processor.setPlayConfigDetails (0, 2, sampleRate, blockSize);
        processor.prepareToPlay (sampleRate, blockSize);
    }

    void load (FXtendAudioProcessor& processor, const char* presetName)
    {
        REQUIRE (processor.loadPreset (processor.getPresetManager().indexOf (presetName)).wasOk());
    }

    /** Plays the loaded sound for a moment, stops it, and runs until it is silent. */
    void playAndSilence (FXtendAudioProcessor& processor, int blockSize)
    {
        FakePlayHead playHead;
        playOn (processor, playHead, blockSize, 24000 / blockSize);
        processor.stopSound();
        playOn (processor, playHead, blockSize, 4, false);
        REQUIRE_FALSE (processor.isSounding());
    }

    float largestDifference (const std::vector<float>& a, const std::vector<float>& b)
    {
        REQUIRE (a.size() == b.size());
        float difference = 0.0f;

        for (size_t i = 0; i < a.size(); ++i)
            difference = std::max (difference, std::abs (a[i] - b[i]));

        return difference;
    }

    struct Variant
    {
        const char* name;
        std::function<void (FXtendAudioProcessor&)> apply;
    };

    /** The restored sound as the preset is, and with master settings as far
        from the previous sound's as they can be. */
    std::vector<Variant> variants()
    {
        return { { "as the preset is", [] (FXtendAudioProcessor&) {} },
                 { "gain -12 dB, cathedral reverb, limiter boost 12 dB", [] (FXtendAudioProcessor& p)
                   {
                       setParameter (p, ParamIDs::masterGain, -12.0f);
                       setParameter (p, "m_reverbType", 3.0f);
                       setParameter (p, "m_reverbMix", 0.5f);
                       setParameter (p, "m_reverbSize", 0.9f);
                       setParameter (p, "m_limiterBoost", 12.0f);
                       setParameter (p, ParamIDs::tailMode, 1.0f);
                   } },
                 { "gain +6 dB, room reverb, delay, no limiter", [] (FXtendAudioProcessor& p)
                   {
                       setParameter (p, ParamIDs::masterGain, 6.0f);
                       setParameter (p, "m_reverbType", 1.0f);
                       setParameter (p, "m_reverbMix", 0.6f);
                       setParameter (p, "m_delayMix", 0.4f);
                       setParameter (p, "m_limiter", 0.0f);
                       setParameter (p, ParamIDs::tailMode, 1.0f);
                   } } };
    }

    const char* const presetNames[] = { "Long Clap 01 Classic", "Impact 09 Cinematic", "Sub Drop 04 808 Dive", "Whoosh 02 Wide Resonant",
                                        "Riser 01 Classic Noise", "Impact 01 Deep", "Downlifter 01 Classic" };

    juce::MemoryBlock stateOf (const juce::File& storage, const char* presetName, const Variant& variant)
    {
        juce::MemoryBlock state;
        FXtendAudioProcessor source (storage);
        load (source, presetName);
        variant.apply (source);
        source.getStateInformation (state);
        return state;
    }
}

TEST_CASE ("A state restored after prepareToPlay plays exactly like one restored before it", "[restorelevels]")
{
    // 7 previous sounds x 7 restored sounds x 3 sets of master settings x 2
    // block sizes, each with and without a note played before the restore:
    // 588 cases, every one bit for bit.
    juce::ScopedJuceInitialiser_GUI gui;
    TempStorage storage;
    int cases = 0;

    for (const auto& variant : variants())
    {
        for (const char* target : presetNames)
        {
            const auto state = stateOf (storage.root, target, variant);

            for (const char* previous : presetNames)
            {
                for (const int blockSize : { 64, 2048 })
                {
                    for (const bool playedBefore : { false, true })
                    {
                        INFO (previous << " -> " << target << " (" << variant.name << "), block " << blockSize
                                       << (playedBefore ? ", after a note of the previous sound" : ""));
                        const int numBlocks = (int) sampleRate / blockSize;

                        FXtendAudioProcessor late (storage.root), early (storage.root);
                        load (late, previous);
                        load (early, previous);
                        prepare (late, blockSize);
                        prepare (early, blockSize);

                        if (playedBefore)
                        {
                            playAndSilence (late, blockSize);
                            playAndSilence (early, blockSize);
                        }

                        // The case: the host restores into the running plugin.
                        late.setStateInformation (state.getData(), (int) state.getSize());

                        // The reference: the same state, and then prepared with it.
                        early.setStateInformation (state.getData(), (int) state.getSize());
                        prepare (early, blockSize);

                        FakePlayHead lateHead, earlyHead;
                        const auto actual = playOn (late, lateHead, blockSize, numBlocks);
                        const auto expected = playOn (early, earlyHead, blockSize, numBlocks);

                        REQUIRE (largestDifference (actual, expected) == 0.0f);
                        ++cases;
                    }
                }
            }
        }
    }

    REQUIRE (cases == 588);
}

TEST_CASE ("The levels are set without the message thread, and only by the newest restore", "[restorelevels]")
{
    juce::ScopedJuceInitialiser_GUI gui;
    TempStorage storage;
    const auto all = variants();
    const auto loud = stateOf (storage.root, "Impact 09 Cinematic", all[2]);        // +6 dB, no limiter
    const auto quiet = stateOf (storage.root, "Sub Drop 04 808 Dive", all[1]);      // -12 dB, boosted limiter
    constexpr int blockSize = 256;
    const int numBlocks = (int) sampleRate / blockSize;

    const auto reference = [&] (const juce::MemoryBlock& state)
    {
        FXtendAudioProcessor early (storage.root);
        load (early, "Long Clap 01 Classic");
        prepare (early, blockSize);
        playAndSilence (early, blockSize);
        early.setStateInformation (state.getData(), (int) state.getSize());
        prepare (early, blockSize);
        FakePlayHead playHead;
        return playOn (early, playHead, blockSize, numBlocks);
    };

    const auto prepared = [&] (FXtendAudioProcessor& processor)
    {
        load (processor, "Long Clap 01 Classic");
        prepare (processor, blockSize);
        playAndSilence (processor, blockSize);
    };

    SECTION ("Restored on a thread of the host's while this thread - the message thread - only waits")
    {
        FXtendAudioProcessor processor (storage.root);
        prepared (processor);
        std::thread host ([&] { processor.setStateInformation (loud.getData(), (int) loud.getSize()); });
        host.join();

        FakePlayHead playHead;
        REQUIRE (playOn (processor, playHead, blockSize, numBlocks) == reference (loud));
    }

    SECTION ("Two restores in a row, with or without audio in between: the last one's sound, at its levels")
    {
        for (const bool audioBetween : { false, true })
        {
            FXtendAudioProcessor processor (storage.root);
            prepared (processor);
            processor.setStateInformation (quiet.getData(), (int) quiet.getSize());

            if (audioBetween)
            {
                FakePlayHead idle;
                playOn (processor, idle, blockSize, 3, false);
            }

            processor.setStateInformation (loud.getData(), (int) loud.getSize());

            FakePlayHead playHead;
            REQUIRE (playOn (processor, playHead, blockSize, numBlocks) == reference (loud));
        }
    }

    SECTION ("Silent blocks between the restore and the first note change nothing")
    {
        FXtendAudioProcessor processor (storage.root);
        prepared (processor);
        processor.setStateInformation (loud.getData(), (int) loud.getSize());

        FakePlayHead playHead, idle;
        playOn (processor, idle, blockSize, 50, false);
        REQUIRE (playOn (processor, playHead, blockSize, numBlocks) == reference (loud));
    }

    SECTION ("A preset loaded after the restore, before any audio: the request is withdrawn, and the preset sounds as presets always have")
    {
        // What a preset change has always sounded like here: the same steps without any restore.
        FXtendAudioProcessor plain (storage.root);
        prepared (plain);
        load (plain, "Impact 01 Deep");
        load (plain, "Impact 09 Cinematic");

        FXtendAudioProcessor processor (storage.root);
        prepared (processor);
        processor.setStateInformation (quiet.getData(), (int) quiet.getSize());
        load (processor, "Impact 01 Deep");
        load (processor, "Impact 09 Cinematic");

        FakePlayHead a, b;
        REQUIRE (describeSound (processor) == describeSound (plain));
        REQUIRE (playOn (processor, a, blockSize, numBlocks) == playOn (plain, b, blockSize, numBlocks));
    }

    SECTION ("An FX type chosen after the restore withdraws the request as well")
    {
        // (A new FX type keeps the output gain of the sound before it: -12 dB in the restored state.)
        FXtendAudioProcessor plain (storage.root);
        prepared (plain);
        setParameter (plain, ParamIDs::masterGain, -12.0f);
        plain.selectFxType (FxType::impact);

        FXtendAudioProcessor processor (storage.root);
        prepared (processor);
        processor.setStateInformation (quiet.getData(), (int) quiet.getSize());
        processor.selectFxType (FxType::impact);

        FakePlayHead a, b;
        REQUIRE (playOn (processor, a, blockSize, numBlocks) == playOn (plain, b, blockSize, numBlocks));
    }
}

TEST_CASE ("While something is sounding the levels are left to glide, as before", "[restorelevels]")
{
    // At the engine, where "restored" is one call: two engines do exactly the
    // same, and one of them is told the new sound was restored.
    const auto render = [] (bool restored, bool sounding, TailMode tailOfFirst)
    {
        Patch first = makeTemplate (FxType::impact);
        first.tailMode = tailOfFirst;
        first.master.reverbMix = 0.4f;
        first.master.limiter = 1.0f;
        first.master.limiterBoostDb = 12.0f;
        first.masterGainDb = -6.0f;

        Patch second = makeTemplate (FxType::riser);
        second.master.limiter = 0.0f;
        second.masterGainDb = 6.0f;

        FxEngine engine;
        EngineSettings settings;
        settings.lengthUnit = LengthUnit::beats;
        settings.lengthValue = 1.0;                 // 22500 samples at 128 BPM
        engine.setSettings (settings);
        engine.setPatch (first);
        engine.prepare (sampleRate, 256);

        TransportState transport;
        transport.isPlaying = true;
        transport.hasPpq = transport.hasBpm = transport.hasTimeSig = true;
        transport.bpm = 128.0;

        juce::AudioBuffer<float> buffer (2, 256);
        juce::MidiBuffer note, none;
        note.addEvent (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100), 0);
        std::vector<float> output;

        // The first sound: in its body after 40 blocks, in its tail after 100,
        // and long gone after 4000 (the body is 88 blocks long).
        const int switchAt = sounding ? (tailOfFirst == TailMode::natural ? 100 : 40) : 4000;

        for (int block = 0; block < switchAt + 200; ++block)
        {
            if (block == switchAt)
            {
                engine.setPatch (second);

                if (restored)
                    engine.primeMasterIfIdle();
            }

            engine.process (buffer, block == 0 || block == switchAt + 2 ? note : none, transport);
            transport.ppq += 256 * transport.bpm / (60.0 * sampleRate);

            if (block >= switchAt)
                output.insert (output.end(), buffer.getReadPointer (0), buffer.getReadPointer (0) + 256);
        }

        return output;
    };

    // In the body, and in a Natural tail: told or not, the same audio.
    REQUIRE (render (true, true, TailMode::strict) == render (false, true, TailMode::strict));
    REQUIRE (render (true, true, TailMode::natural) == render (false, true, TailMode::natural));

    // From silence it does make the difference it is there to make...
    const auto primed = render (true, false, TailMode::strict);
    const auto gliding = render (false, false, TailMode::strict);
    REQUIRE (largestDifference (primed, gliding) > 0.01f);

    // ...and the request does not outlive its block: a restore that arrived
    // while the sound was playing is not acted on once it has ended.
    const auto lateEffect = [] (bool restored)
    {
        Patch first = makeTemplate (FxType::impact);
        first.tailMode = TailMode::strict;
        first.master.limiter = 1.0f;
        first.master.limiterBoostDb = 12.0f;

        Patch second = makeTemplate (FxType::riser);
        second.master.limiter = 0.0f;
        second.masterGainDb = 6.0f;

        FxEngine engine;
        EngineSettings settings;
        settings.lengthUnit = LengthUnit::beats;
        settings.lengthValue = 1.0;
        engine.setSettings (settings);
        engine.setPatch (first);
        engine.prepare (sampleRate, 256);

        TransportState transport;
        transport.isPlaying = true;
        transport.hasPpq = transport.hasBpm = transport.hasTimeSig = true;
        transport.bpm = 128.0;

        juce::AudioBuffer<float> buffer (2, 256);
        juce::MidiBuffer note, none;
        note.addEvent (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100), 0);
        std::vector<float> output;

        for (int block = 0; block < 600; ++block)
        {
            if (block == 40)
            {
                engine.setPatch (second);       // while the first sound is in its body

                if (restored)
                    engine.primeMasterIfIdle();
            }

            engine.process (buffer, block == 0 || block == 400 ? note : none, transport);       // the next note long after it has ended
            transport.ppq += 256 * transport.bpm / (60.0 * sampleRate);
            output.insert (output.end(), buffer.getReadPointer (0), buffer.getReadPointer (0) + 256);
        }

        return output;
    };

    REQUIRE (lateEffect (true) == lateEffect (false));
}
