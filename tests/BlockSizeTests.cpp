// LEGACY-003: a host may hand over a block longer than the one it announced
// in prepareToPlay. The engine then renders it in pieces through the working
// memory it has - it never allocates - and what comes out is what the whole
// block should be: every MIDI event on its sample, the body ending on the
// sample the musical length says, the tail ringing on.
//
// (That no memory is allocated is checked in RealtimeTests.cpp.)
#include "PluginTestSupport.h"
#include "TestHost.h"
#include "engine/FxTemplates.h"
#include "preset/FactoryPresets.h"

#include <catch2/catch_test_macros.hpp>

using namespace fxtend;
using namespace fxtest;

namespace
{
    using Audio = std::vector<std::vector<float>>;

    struct Setup
    {
        Patch patch = steadyNoisePatch();
        EngineSettings settings;
        double sampleRate = 48000.0;
        double bpm = 128.0;
        bool playing = true;
        std::vector<MidiEvent> events { { 0, true } };
        SampleSources sources;
    };

    /** preparedBlock: what the engine is told to expect. hostBlocks: the block
        lengths it then gets, used in turn. */
    Audio render (const Setup& setup, int preparedBlock, const std::vector<int>& hostBlocks, long long totalSamples)
    {
        FxEngine engine;
        engine.setSettings (setup.settings);
        engine.setPatch (setup.patch);
        engine.prepare (setup.sampleRate, preparedBlock);

        Audio output (2, std::vector<float> ((size_t) totalSamples, 0.0f));
        const int largest = *std::max_element (hostBlocks.begin(), hostBlocks.end());
        juce::AudioBuffer<float> buffer (2, largest);
        double ppq = 0.0;
        size_t next = 0;

        for (long long position = 0; position < totalSamples;)
        {
            const int numSamples = (int) std::min<long long> (hostBlocks[next++ % hostBlocks.size()], totalSamples - position);

            TransportState state;
            state.isPlaying = setup.playing;
            state.hasPpq = state.hasBpm = state.hasTimeSig = true;
            state.ppq = ppq;
            state.bpm = setup.bpm;

            juce::MidiBuffer midi;

            for (const auto& event : setup.events)
                if (event.sample >= position && event.sample < position + numSamples)
                    midi.addEvent (event.noteOn ? juce::MidiMessage::noteOn (1, event.note, (juce::uint8) event.velocity)
                                                : juce::MidiMessage::noteOff (1, event.note),
                                   (int) (event.sample - position));

            juce::AudioBuffer<float> view (buffer.getArrayOfWritePointers(), 2, numSamples);
            engine.setSampleSources (setup.sources);
            engine.process (view, midi, state);

            for (size_t channel = 0; channel < 2; ++channel)
                std::copy (view.getReadPointer ((int) channel), view.getReadPointer ((int) channel) + numSamples,
                           output[channel].begin() + position);

            if (setup.playing)
                ppq += numSamples * setup.bpm / (60.0 * setup.sampleRate);

            position += numSamples;
        }

        return output;
    }

    float largestDifference (const Audio& a, const Audio& b)
    {
        float difference = 0.0f;

        for (size_t channel = 0; channel < 2; ++channel)
            for (size_t n = 0; n < a[channel].size(); ++n)
                difference = std::max (difference, std::abs (a[channel][n] - b[channel][n]));

        return difference;
    }

    long long bodySamples (const Setup& setup)
    {
        const double seconds = FxEngine::lengthInQuarterNotes (setup.settings.lengthUnit, setup.settings.lengthValue, {}) * 60.0 / setup.bpm;
        return (long long) std::ceil (seconds * setup.sampleRate - 1.0e-6);
    }
}

TEST_CASE ("A block longer than announced gives the audio the whole block should have", "[blocksize]")
{
    // The voices are rendered identically however a block is cut up, and the
    // master section works in pieces of the announced length either way. So a
    // host that announces 64 and sends 4096 gets, to the bit, what one gets
    // that announces 64, sends 4096 - and whose engine has room for it.
    //
    // "Room for it" is what the code before this fix made by allocating in
    // the audio callback. The comparison with that code itself, for every
    // factory preset, is in development/MAINTENANCE_REPORT.md; here the pieces are
    // checked against the plain case they must agree with.
    for (const auto& preset : getFactoryPresets())
    {
        if (preset.name == emptyPresetName)
            continue;

        INFO (preset.name);

        Setup setup;
        setup.patch = preset.patch;
        setup.settings.lengthValue = 1.0;
        setup.events = { { 777, true } };       // off every block grid
        const long long total = 3 * 48000;

        // The plain case: blocks of the announced length.
        const auto plain = render (setup, 64, { 64 }, total);

        for (const auto& blocks : { std::vector<int> { 4096 }, std::vector<int> { 1500 }, std::vector<int> { 1, 7, 4096, 33, 512, 3000, 2 } })
        {
            const auto pieces = render (setup, 64, blocks, total);

            // Starts on the note's sample and ends where the plain case ends...
            REQUIRE (firstAudible (pieces) == firstAudible (plain));
            REQUIRE (firstAudible (pieces) >= 777);

            if (preset.patch.tailMode == TailMode::strict)
                REQUIRE (lastAudible (pieces) == lastAudible (plain));

            // ...and is the same audio, as closely as any two buffer sizes agree
            // (the host reports one position per block; see AudioRegressionTests).
            REQUIRE (largestDifference (pieces, plain) < 3.0e-3f);
        }
    }
}

TEST_CASE ("In a block longer than announced the body still ends on its exact sample", "[blocksize][timing]")
{
    struct Length { LengthUnit unit; double value; };

    for (const double bpm : { 60.0, 97.5, 128.0, 174.0 })
    {
        for (const auto& length : { Length { LengthUnit::bars, 1.0 }, Length { LengthUnit::beats, 3.0 }, Length { LengthUnit::quarterNotes, 0.25 } })
        {
            for (const long long noteAt : { 0LL, 333LL, 5000LL })
            {
                Setup setup;
                setup.sampleRate = 44100.0;
                setup.bpm = bpm;
                setup.settings.lengthUnit = length.unit;
                setup.settings.lengthValue = length.value;
                setup.events = { { noteAt, true }, { noteAt + 100, false } };     // the Note Off changes nothing while the host plays

                const long long body = bodySamples (setup);
                const long long total = noteAt + body + 44100;
                INFO (bpm << " bpm, length " << length.value << " unit " << (int) length.unit << ", note at " << noteAt << ", body " << body);

                for (const auto& blocks : { std::vector<int> { 16 }, std::vector<int> { 4096 }, std::vector<int> { 100000 }, std::vector<int> { 3, 2048, 1, 700 } })
                {
                    // Announced: 16 samples.
                    const auto audio = render (setup, 16, blocks, total);

                    REQUIRE (firstAudible (audio) >= noteAt);
                    REQUIRE (firstAudible (audio) <= noteAt + 2);

                    // The last samples sit at the bottom of the end fade and may
                    // round to zero, but the body never runs past its end.
                    const long long last = lastAudible (audio);
                    REQUIRE (last < noteAt + body);
                    REQUIRE (last >= noteAt + body - 4);
                }
            }
        }
    }
}

TEST_CASE ("MIDI events keep their place and order inside a block longer than announced", "[blocksize][midi]")
{
    // One block of 8192 samples, announced as 64: 128 pieces.
    const auto oneBlock = [] (Setup setup)
    {
        return render (setup, 64, { 8192 }, 8192 * 3);
    };

    Setup setup;
    setup.settings.lengthUnit = LengthUnit::beats;
    setup.settings.lengthValue = 0.25;       // 5625 samples at 128 BPM

    SECTION ("Two notes in one block, Restart: the second takes over where it stands")
    {
        setup.events = { { 100, true }, { 3000, true } };
        const auto audio = oneBlock (setup);

        REQUIRE (firstAudible (audio) >= 100);
        REQUIRE (firstAudible (audio) <= 102);
        REQUIRE (lastAudible (audio) < 3000 + 5625);
        REQUIRE (lastAudible (audio) >= 3000 + 5625 - 4);

        // The same two notes, each in a block of its own, as a host with
        // small buffers would send them: the same audio.
        const auto small = render (setup, 64, { 64 }, 8192 * 3);
        REQUIRE (largestDifference (audio, small) < 3.0e-3f);
        REQUIRE (lastAudible (audio) == lastAudible (small));
    }

    SECTION ("Two notes in one block, Overlap: both play their whole length")
    {
        setup.settings.retrigger = RetriggerMode::overlap;
        setup.events = { { 100, true }, { 7000, true } };
        const auto audio = oneBlock (setup);

        REQUIRE (firstAudible (audio) >= 100);
        REQUIRE (peakBetween (audio, 100 + 5625, 7000) == 0.0f);       // the gap between them
        REQUIRE (peakBetween (audio, 7000, 7000 + 5625) > 0.01f);
        REQUIRE (lastAudible (audio) < 7000 + 5625);
        REQUIRE (lastAudible (audio) >= 7000 + 5625 - 4);
    }

    SECTION ("Host stopped, Gate: a key released later in the same block ends the sound there")
    {
        setup.playing = false;
        setup.settings.stoppedNotes = StoppedNotes::gate;
        setup.settings.manualBpm = 128.0;
        setup.settings.lengthValue = 4.0;        // long enough to still be sounding
        setup.events = { { 500, true }, { 4000, false } };
        const auto audio = oneBlock (setup);

        REQUIRE (firstAudible (audio) >= 500);
        REQUIRE (firstAudible (audio) <= 502);
        REQUIRE (peakBetween (audio, 3000, 4000) > 0.01f);

        // Released at 4000 with a 5 ms fade: gone within 240 samples, not at the block's end.
        REQUIRE (lastAudible (audio) >= 4000);
        REQUIRE (lastAudible (audio) < 4000 + 250);
    }

    SECTION ("The order of events on the same sample is kept")
    {
        // Off then on at the same position: the note sounds. (On then off would not, in Gate mode.)
        setup.playing = false;
        setup.settings.stoppedNotes = StoppedNotes::gate;
        setup.settings.lengthValue = 4.0;
        setup.events = { { 500, true }, { 4000, false }, { 4000, true } };
        const auto audio = oneBlock (setup);

        REQUIRE (peakBetween (audio, 6000, 8000) > 0.01f);
    }
}

TEST_CASE ("A Natural tail rings on and dies away the same in blocks longer than announced", "[blocksize][tail]")
{
    Setup setup;
    setup.patch.tailMode = TailMode::natural;
    setup.patch.master.reverbMix = 0.4f;
    setup.patch.master.delayMix = 0.3f;
    setup.settings.lengthUnit = LengthUnit::beats;
    setup.settings.lengthValue = 1.0;            // 22500 samples
    const long long total = 12 * 48000;

    const auto plain = render (setup, 256, { 256 }, total);
    const auto pieces = render (setup, 256, { 4096 }, total);

    // The body is over, the tail is not...
    REQUIRE (peakBetween (plain, 22500 + 4800, 22500 + 9600) > 1.0e-3f);
    REQUIRE (peakBetween (pieces, 22500 + 4800, 22500 + 9600) > 1.0e-3f);
    REQUIRE (largestDifference (pieces, plain) < 3.0e-3f);

    // ...and it ends: silence, and no further than a block later than in small blocks.
    REQUIRE (lastAudible (plain, 1.0e-4f) < total - 48000);
    REQUIRE (std::abs (lastAudible (pieces, 1.0e-4f) - lastAudible (plain, 1.0e-4f)) <= 4096);
    REQUIRE (peakBetween (pieces, total - 24000, total) == 0.0f);

    // A Strict sound after it starts clean: nothing of the tail is left over.
    setup.patch.tailMode = TailMode::strict;
    const auto strict = render (setup, 256, { 4096 }, 3 * 48000);
    REQUIRE (lastAudible (strict) < 22500);
    REQUIRE (peakBetween (strict, 22500, 3 * 48000) == 0.0f);
}

TEST_CASE ("Sample layers play the same in blocks longer than announced", "[blocksize][sample]")
{
    const auto sample = makeSineSample (2.0, 220.0);
    const auto stretched = makeSineSample (60.0 / 128.0, 220.0, 48000.0);

    Setup setup;
    setup.patch = Patch();
    setup.patch.master.limiter = 0.0f;
    setup.settings.lengthUnit = LengthUnit::beats;
    setup.settings.lengthValue = 1.0;

    for (size_t slot = 0; slot < setup.patch.samples.size(); ++slot)
    {
        setup.patch.samples[slot].enabled = 1.0f;
        setup.patch.samples[slot].mode = (float) slot;      // stretch, resample, loop, one-shot
        setup.patch.samples[slot].levelDb = -12.0f;
        setup.sources[slot] = { sample.get(), stretched.get() };
    }

    setup.events = { { 250, true } };
    const long long total = 2 * 48000;

    const auto plain = render (setup, 128, { 128 }, total);
    REQUIRE (peakBetween (plain, 1000, 20000) > 0.05f);

    for (const auto& blocks : { std::vector<int> { 5000 }, std::vector<int> { 1, 129, 4096, 17 } })
    {
        const auto pieces = render (setup, 128, blocks, total);
        REQUIRE (firstAudible (pieces) == firstAudible (plain));
        REQUIRE (largestDifference (pieces, plain) < 3.0e-3f);

        // The one-shot layer plays on past the body by design; everything
        // else stops with it. Either way: the same last sample.
        REQUIRE (std::abs (lastAudible (pieces) - lastAudible (plain)) <= 1);
    }
}

TEST_CASE ("The plugin renders blocks longer than announced, also offline", "[blocksize][plugin]")
{
    juce::ScopedJuceInitialiser_GUI gui;
    TempStorage storage;

    const auto play = [&] (int announced, int blockSize, bool offline)
    {
        FXtendAudioProcessor processor (storage.root);
        REQUIRE (processor.loadPreset (processor.getPresetManager().indexOf ("Riser 01 Classic Noise")).wasOk());
        setParameter (processor, ParamIDs::lengthValue, 1.0f);

        FakePlayHead playHead;
        processor.setPlayHead (&playHead);
        processor.setNonRealtime (offline);
        processor.setPlayConfigDetails (0, 2, 48000.0, announced);
        processor.prepareToPlay (48000.0, announced);

        const long long total = 3 * 48000;
        std::vector<float> output;
        juce::AudioBuffer<float> buffer (2, blockSize);

        for (long long position = 0; position < total; position += blockSize)
        {
            juce::MidiBuffer midi;

            if (position == 0)
                midi.addEvent (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100), 40);

            processor.processBlock (buffer, midi);
            output.insert (output.end(), buffer.getReadPointer (0), buffer.getReadPointer (0) + blockSize);
            playHead.ppq += blockSize * playHead.bpm / (60.0 * 48000.0);
        }

        processor.setPlayHead (nullptr);
        output.resize ((size_t) total);
        return output;
    };

    const auto lastOf = [] (const std::vector<float>& audio)
    {
        for (size_t n = audio.size(); n-- > 0;)
            if (std::abs (audio[n]) > 0.0f)
                return (long long) n;

        return -1LL;
    };

    // One bar at 128 BPM is 90000 samples; the note is on sample 40.
    const auto plain = play (128, 128, false);
    REQUIRE (lastOf (plain) < 90040);
    REQUIRE (lastOf (plain) >= 90040 - 4);

    for (const bool offline : { false, true })
    {
        const auto pieces = play (128, 4800, offline);
        INFO ((offline ? "offline" : "real time"));
        REQUIRE (lastOf (pieces) == lastOf (plain));

        float difference = 0.0f;

        for (size_t n = 0; n < plain.size(); ++n)
            difference = std::max (difference, std::abs (pieces[n] - plain[n]));

        REQUIRE (difference < 3.0e-3f);
    }
}
