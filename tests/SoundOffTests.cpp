// All Sound Off (CC 120) inside a block: what comes before it is heard, it
// silences everything at its own sample, and what comes after it plays. The
// reference is always the same events with the block cut at the CC 120, where
// the same must be heard.
#include "TestHost.h"

#include <catch2/catch_test_macros.hpp>

using namespace fxtend;
using namespace fxtest;

namespace
{
    // One sample is exactly 1/16384 of a quarter note, so that the position of
    // a block is the same number however the blocks before it were cut.
    constexpr double testRate = 32768.0;
    constexpr double testBpm = 120.0;
    constexpr int blockSize = 512;

    struct Event
    {
        int sample;
        juce::MidiMessage message;
    };

    juce::MidiMessage on (int note = 60)  { return juce::MidiMessage::noteOn (1, note, (juce::uint8) 100); }
    juce::MidiMessage off (int note = 60) { return juce::MidiMessage::noteOff (1, note); }
    juce::MidiMessage soundOff()          { return juce::MidiMessage::allSoundOff (1); }

    Patch naturalPatch()
    {
        auto patch = steadyNoisePatch();
        patch.tailMode = TailMode::natural;
        patch.master.reverbMix = 0.5f;
        patch.master.delayMix = 0.5f;
        return patch;
    }

    struct Result
    {
        std::vector<std::vector<float>> audio;
        int noteOns = 0;
    };

    /** Events sit on one timeline; the cuts are the block lengths to render it in, then whole blocks. */
    Result render (const Patch& patch, EngineSettings settings, bool playing, const std::vector<Event>& events,
                   std::vector<int> blocks, int totalSamples, int prepared = blockSize)
    {
        FxEngine engine;
        engine.setSettings (settings);
        engine.setPatch (patch);
        engine.prepare (testRate, prepared);

        Result result;
        result.audio.assign (2, {});
        size_t next = 0;

        for (int position = 0; position < totalSamples;)
        {
            const int length = std::min (next < blocks.size() ? blocks[next++] : blockSize, totalSamples - position);
            juce::MidiBuffer midi;

            for (const auto& event : events)
                if (event.sample >= position && event.sample < position + length)
                    midi.addEvent (event.message, event.sample - position);

            TransportState state;
            state.isPlaying = playing;
            state.hasPpq = state.hasBpm = state.hasTimeSig = true;
            state.ppq = playing ? position * testBpm / (60.0 * testRate) : 0.0;
            state.bpm = testBpm;

            juce::AudioBuffer<float> buffer (2, length);
            engine.process (buffer, midi, state);

            for (int channel = 0; channel < 2; ++channel)
                result.audio[(size_t) channel].insert (result.audio[(size_t) channel].end(), buffer.getReadPointer (channel),
                                                       buffer.getReadPointer (channel) + length);

            position += length;
        }

        result.noteOns = engine.getStatus().noteOnCount.load();
        return result;
    }
}

TEST_CASE ("All Sound Off silences from its own sample on, as if the block had been cut there", "[sound-off]")
{
    for (const bool natural : { false, true })
        for (const bool playing : { true, false })
            for (const int at : { 0, 1, 200, blockSize - 1 })
            {
                CAPTURE (natural, playing, at);
                const auto patch = natural ? naturalPatch() : steadyNoisePatch();
                const int block = 4 * blockSize;            // the block the CC 120 arrives in
                const std::vector<Event> events { { 0, on() }, { block + at, soundOff() } };
                const int total = 12 * blockSize;

                const auto whole = render (patch, {}, playing, events, {}, total);
                CHECK (peakBetween (whole.audio, block - 64, block) > 0.0f);
                CHECK (lastAudible (whole.audio) == block + at - 1);

                if (at > 0)
                {
                    const auto cut = render (patch, {}, playing, events,
                                             { blockSize, blockSize, blockSize, blockSize, at, blockSize - at }, total);
                    CHECK (whole.audio == cut.audio);
                }
            }
}

TEST_CASE ("Notes around an All Sound Off: before it they are heard up to it, after it they play on", "[sound-off]")
{
    EngineSettings overlap;
    overlap.retrigger = RetriggerMode::overlap;
    const int block = 3 * blockSize, total = 14 * blockSize;

    for (const bool natural : { false, true })
        for (const auto& settings : { EngineSettings {}, overlap })
        {
            CAPTURE (natural, (int) settings.retrigger);
            const auto patch = natural ? naturalPatch() : steadyNoisePatch();

            // a note that starts and is silenced within the block, and one that follows
            const std::vector<Event> events { { block + 50, on() }, { block + 250, soundOff() }, { block + 400, on (62) } };
            const auto whole = render (patch, settings, true, events, {}, total);
            const auto cut = render (patch, settings, true, events, { blockSize, blockSize, blockSize, 250, blockSize - 250 }, total);

            CHECK (whole.noteOns == 2);
            CHECK (peakBetween (whole.audio, block + 50, block + 250) > 0.0f);
            CHECK (peakBetween (whole.audio, block + 250, block + 400) == 0.0f);
            CHECK (peakBetween (whole.audio, block + 400, total) > 0.0f);
            CHECK (whole.audio == cut.audio);
        }
}

TEST_CASE ("All Sound Off and a Note On at the same sample happen in the order they arrived", "[sound-off]")
{
    const auto patch = steadyNoisePatch();
    const int block = 2 * blockSize, total = 8 * blockSize;

    for (const int at : { 0, 100, blockSize - 1 })
    {
        CAPTURE (at);
        const auto offFirst = render (patch, {}, true, { { 0, on() }, { block + at, soundOff() }, { block + at, on (62) } }, {}, total);
        CHECK (peakBetween (offFirst.audio, block + at, total) > 0.0f);

        const auto onFirst = render (patch, {}, true, { { 0, on() }, { block + at, on (62) }, { block + at, soundOff() } }, {}, total);
        CHECK (lastAudible (onFirst.audio) == block + at - 1);
        CHECK (onFirst.noteOns == 2);
    }
}

TEST_CASE ("Several All Sound Offs in a block, in a block longer than prepared, and Gate releases around them", "[sound-off]")
{
    EngineSettings gate;
    gate.stoppedNotes = StoppedNotes::gate;
    const int total = 12 * blockSize;

    const std::vector<Event> events { { 0, on (60) }, { 700, off (60) }, { 900, on (62) }, { 1000, soundOff() }, { 1000, soundOff() },
                                      { 1100, on (64) }, { 1300, off (62) }, { 1500, soundOff() }, { 1600, on (65) }, { 1900, off (65) } };

    for (const bool natural : { false, true })
        for (const bool playing : { false, true })
        {
            CAPTURE (natural, playing);
            const auto patch = natural ? naturalPatch() : steadyNoisePatch();
            const auto whole = render (patch, gate, playing, events, { 4 * blockSize }, total, 4 * blockSize);
            const auto cut = render (patch, gate, playing, events, { 1000, 500, 4 * blockSize - 1500 }, total, 4 * blockSize);
            CHECK (whole.noteOns == 4);
            CHECK (whole.audio == cut.audio);

            // prepared for less than the block: the same pieces, the same sound
            const auto pieces = render (patch, gate, playing, events, { 4 * blockSize }, total, 100);
            CHECK (firstAudible (pieces.audio) == firstAudible (whole.audio));
            CHECK (lastAudible (pieces.audio) == lastAudible (whole.audio));
            CHECK (peakBetween (pieces.audio, 1000, 1100) == 0.0f);
            CHECK (peakBetween (pieces.audio, 1500, 1600) == 0.0f);
        }
}

TEST_CASE ("After an All Sound Off in the middle of a block nothing of the old tail returns", "[sound-off]")
{
    // a short note, its Natural tail, the CC 120 in the tail, then a Strict sound
    EngineSettings shortNote;
    shortNote.lengthUnit = LengthUnit::beats;
    shortNote.lengthValue = 0.25;
    const int bodyEnd = 4096, at = bodyEnd + 4 * blockSize + 300, total = at + 20 * blockSize;
    const auto audio = render (naturalPatch(), shortNote, true, { { 0, on() }, { at, soundOff() } }, {}, total).audio;

    CHECK (peakBetween (audio, at - 64, at) > 0.0f);
    CHECK (lastAudible (audio) == at - 1);
}
