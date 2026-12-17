// MIDI in empty (0-sample) blocks: some hosts send the notes and releases of a
// transport change that way. They are played at the start of the next block
// with samples in it, in the order they came, before what that block brings.
#include "PluginTestSupport.h"
#include "TestHost.h"

#include <catch2/catch_test_macros.hpp>

using namespace fxtend;
using namespace fxtest;

namespace
{
    using Events = std::vector<juce::MidiMessage>;

    juce::MidiMessage on (int note = 60)  { return juce::MidiMessage::noteOn (1, note, (juce::uint8) 100); }
    juce::MidiMessage off (int note = 60) { return juce::MidiMessage::noteOff (1, note); }
    juce::MidiMessage notesOff()          { return juce::MidiMessage::allNotesOff (1); }
    juce::MidiMessage soundOff()          { return juce::MidiMessage::allSoundOff (1); }

    juce::MidiBuffer at (int sample, const Events& events)
    {
        juce::MidiBuffer midi;

        for (const auto& event : events)
            midi.addEvent (event, sample);

        return midi;
    }

    /** The engine on a stopped (or playing) transport, block by block. */
    struct Rig
    {
        explicit Rig (StoppedNotes stoppedNotes, bool isPlaying = false) : playing (isPlaying)
        {
            EngineSettings settings;
            settings.stoppedNotes = stoppedNotes;
            engine.setSettings (settings);
            engine.setPatch (steadyNoisePatch());
            engine.prepare (48000.0, 512);
        }

        std::vector<float> run (const juce::MidiBuffer& midi = {}, int numSamples = 512)
        {
            juce::AudioBuffer<float> buffer (2, numSamples);
            TransportState state;
            state.isPlaying = playing;
            state.hasPpq = state.hasBpm = true;
            state.bpm = 120.0;
            state.ppq = ppq;
            engine.process (buffer, midi, state);

            if (playing)
                ppq += numSamples / 24000.0;

            return numSamples > 0 ? std::vector<float> (buffer.getReadPointer (0), buffer.getReadPointer (0) + numSamples) : std::vector<float>();
        }

        void empty (const Events& events) { run (at (0, events), 0); }
        int noteOns() const               { return engine.getStatus().noteOnCount.load(); }
        int active() const                { return engine.getStatus().activeVoices.load(); }

        FxEngine engine;
        bool playing;
        double ppq = 0.0;
    };

    float peakOf (const std::vector<float>& audio)
    {
        float peak = 0.0f;

        for (const float sample : audio)
            peak = std::max (peak, std::abs (sample));

        return peak;
    }
}

TEST_CASE ("The MIDI of an empty block is played at the start of the next one, once", "[empty-block]")
{
    for (const bool playing : { false, true })
    {
        CAPTURE (playing);
        Rig held (StoppedNotes::full, playing), direct (StoppedNotes::full, playing);

        held.empty ({ on() });
        CHECK (held.noteOns() == 0);
        bool same = held.run() == direct.run (at (0, { on() }));
        CHECK (held.noteOns() == 1);

        for (int i = 0; i < 20; ++i)
            same = same && held.run() == direct.run();

        CHECK (same);
        CHECK (held.noteOns() == 1);
        CHECK (peakOf (held.run()) > 0.0f);
    }
}

TEST_CASE ("Events of several empty blocks keep their order, and come before those of the next block", "[empty-block]")
{
    for (const auto mode : { StoppedNotes::full, StoppedNotes::gate })
    {
        CAPTURE ((int) mode);
        Rig held (mode), direct (mode);
        bool same = held.run (at (0, { on (60) })) == direct.run (at (0, { on (60) }));

        held.empty ({ off (60), on (62) });
        held.empty ({});
        held.empty ({ off (62), on (64) });
        held.empty ({ on (65) });

        const Events next { off (65), on (67) };
        Events all { off (60), on (62), off (62), on (64), on (65) };
        all.insert (all.end(), next.begin(), next.end());
        same = same && held.run (at (0, next)) == direct.run (at (0, all));

        for (int i = 0; i < 10; ++i)
            same = same && held.run() == direct.run();

        CHECK (same);
        CHECK (held.noteOns() == direct.noteOns());
        CHECK (held.noteOns() == 5);
        CHECK (held.active() == direct.active());
    }
}

TEST_CASE ("Releases in an empty block: Gate, All Notes Off, All Sound Off", "[empty-block]")
{
    for (const auto& release : { off(), notesOff(), soundOff() })
    {
        Rig rig (StoppedNotes::gate);
        rig.run (at (0, { on() }));
        REQUIRE (peakOf (rig.run()) > 0.0f);
        rig.empty ({ release });
        rig.run();
        CHECK (peakOf (rig.run()) == 0.0f);
        CHECK (rig.engine.isSilent());
    }

    // Full length: only All Sound Off ends it, as in any other block
    Rig full (StoppedNotes::full);
    full.run (at (0, { on() }));
    full.empty ({ off(), notesOff() });
    full.run();
    CHECK (peakOf (full.run()) > 0.0f);
    full.empty ({ soundOff() });
    CHECK (peakOf (full.run()) == 0.0f);
}

TEST_CASE ("More events than can be held: what sounds is released, and what comes afterwards plays", "[empty-block]")
{
    for (const int count : { 100, 255, 256, 257, 5000 })
        for (const auto& release : { off(), notesOff(), soundOff() })
            for (const bool separateBlocks : { false, true })
            {
                CAPTURE (count, separateBlocks, release.getDescription());
                Rig rig (StoppedNotes::gate);
                rig.run (at (0, { on (60) }));

                Events flood;

                for (int i = 0; i < count - 1; ++i)
                    flood.push_back ((i & 1) != 0 ? off (40) : on (40));

                if ((count - 1) % 2 != 0)
                    flood.push_back (off (40));

                // the release once as the last of them, once as the first
                for (const bool last : { true, false })
                {
                    if (! last)
                        rig.run (at (0, { on (60) }));

                    auto events = flood;
                    events.insert (last ? events.end() : events.begin(), release);

                    if (separateBlocks)
                        for (const auto& event : events)
                            rig.empty ({ event });
                    else
                        rig.empty (events);

                    rig.run();
                    CHECK (peakOf (rig.run()) == 0.0f);
                    CHECK (rig.active() == 0);
                }

                // and a note after the flood is not lost
                auto events = flood;
                events.push_back (release);
                events.push_back (on (72));
                rig.empty (events);
                rig.run();
                CHECK (peakOf (rig.run()) > 0.0f);
                CHECK (rig.active() == 1);
                rig.run (at (0, { off (72) }));
                CHECK (peakOf (rig.run()) == 0.0f);
            }
}

TEST_CASE ("What an empty block brought does not outlive a prepare or a reset", "[empty-block]")
{
    Rig rig (StoppedNotes::full);
    rig.empty ({ on() });
    rig.engine.reset();
    CHECK (peakOf (rig.run()) == 0.0f);
    rig.empty ({ on() });
    rig.engine.prepare (48000.0, 512);
    CHECK (peakOf (rig.run()) == 0.0f);
    CHECK (rig.noteOns() == 0);

    // A stop asked for by the panel silences what is sounding; a note that
    // arrived for the next block is played, as it is from that block itself.
    rig.run (at (0, { on (50) }));
    rig.empty ({ on (60) });
    rig.engine.stopAll();
    CHECK (peakOf (rig.run()) > 0.0f);
    CHECK (rig.active() == 1);
}

TEST_CASE ("An empty block's All Sound Off and one inside the next block", "[empty-block][sound-off]")
{
    Rig rig (StoppedNotes::full);
    rig.run (at (0, { on (60) }));
    rig.empty ({ soundOff(), on (62) });

    auto midi = at (100, { on (64) });
    midi.addEvent (soundOff(), 300);
    midi.addEvent (on (65), 400);
    const auto audio = rig.run (midi);
    const auto peak = [&audio] (int from, int to) { return peakOf ({ audio.begin() + from, audio.begin() + to }); };

    CHECK (peak (0, 100) > 0.0f);           // the note of the empty block
    CHECK (peak (100, 300) > 0.0f);
    CHECK (peak (300, 400) == 0.0f);
    CHECK (peak (400, 512) > 0.0f);
    CHECK (rig.noteOns() == 4);
    CHECK (rig.active() == 1);
}

TEST_CASE ("The plugin: notes, releases, auditions and bypass around empty blocks", "[empty-block][plugin]")
{
    juce::ScopedJuceInitialiser_GUI gui;
    TempStorage storage;
    FXtendAudioProcessor processor (storage.root);
    REQUIRE (processor.loadPreset (processor.getPresetManager().indexOf ("Riser 01 Classic Noise")).wasOk());
    setParameter (processor, ParamIDs::stoppedNotes, (float) (int) StoppedNotes::gate);
    processor.prepareToPlay (48000.0, 512);

    juce::AudioBuffer<float> buffer (2, 512), none (2, 0);
    const auto run = [&] (const Events& events = {}, int blocks = 1)
    {
        float peak = 0.0f;

        for (int i = 0; i < blocks; ++i)
        {
            auto midi = at (0, i == 0 ? events : Events {});
            buffer.clear();
            processor.processBlock (buffer, midi);
            peak = std::max (peak, buffer.getMagnitude (0, 512));
        }

        return peak;
    };
    const auto empty = [&] (const Events& events)
    {
        auto midi = at (0, events);
        processor.processBlock (none, midi);
        CHECK (midi.isEmpty());
    };
    const auto& status = processor.getEngine().getStatus();

    empty ({ on() });
    CHECK (run ({}, 100) > 0.0f);
    CHECK (status.noteOnCount.load() == 1);
    empty ({ off() });
    run();
    CHECK (run ({}, 10) == 0.0f);

    // An audition goes on through empty blocks, and ends when one of them brings a note
    const int tonal = processor.getPresetManager().indexOf ("Riser 02 Tonal");
    REQUIRE (processor.auditionPreset (tonal).wasOk());
    empty ({});
    CHECK (run ({}, 10) > 0.0f);
    empty ({ off (61) });
    run ({}, 2);
    CHECK (processor.getAuditionIndex() == tonal);
    empty ({ on (62) });
    run ({}, 2);
    CHECK (processor.getAuditionIndex() == -1);
    CHECK (status.activeVoices.load() == 1);
    CHECK (status.phase.load() < 0.05);

    // Bypassed: nothing is kept for later
    empty ({ on (63) });
    auto midi = juce::MidiBuffer();
    processor.processBlockBypassed (buffer, midi);
    CHECK (run ({}, 10) == 0.0f);
}

TEST_CASE ("The plugin: a host reset without a new prepare drops what empty blocks brought", "[empty-block][plugin][reset]")
{
    // An AU host that has already prepared the plugin calls reset() and not
    // prepareToPlay() (JUCE's AU wrapper: Reset). Called here through the
    // AudioProcessor interface, as a wrapper does. What came before the reset
    // is not played after it; what comes after it is, in an empty block or not.
    juce::ScopedJuceInitialiser_GUI gui;
    TempStorage storage;
    FXtendAudioProcessor processor (storage.root);
    REQUIRE (processor.loadPreset (processor.getPresetManager().indexOf ("Riser 01 Classic Noise")).wasOk());
    setParameter (processor, ParamIDs::stoppedNotes, (float) (int) StoppedNotes::gate);
    processor.prepareToPlay (48000.0, 512);
    juce::AudioProcessor& host = processor;

    juce::AudioBuffer<float> buffer (2, 512), none (2, 0);
    const auto run = [&] (const Events& events = {}, int blocks = 1)
    {
        float peak = 0.0f;

        for (int i = 0; i < blocks; ++i)
        {
            auto midi = at (0, i == 0 ? events : Events {});
            buffer.clear();
            processor.processBlock (buffer, midi);
            peak = std::max (peak, buffer.getMagnitude (0, 512));
        }

        return peak;
    };
    const auto empty = [&] (const Events& events)
    {
        auto midi = at (0, events);
        processor.processBlock (none, midi);
    };
    const auto& status = processor.getEngine().getStatus();
    const auto silenceAll = [&]
    {
        run ({ notesOff(), soundOff() });
        run ({}, 4);
        REQUIRE (run ({}, 4) == 0.0f);
    };

    SECTION ("an old Note On: not heard after the reset, in blocks with no input")
    {
        empty ({ on() });
        host.reset();
        const int before = status.noteOnCount.load();
        CHECK (run ({}, 50) == 0.0f);
        CHECK (status.noteOnCount.load() == before);
        CHECK (status.activeVoices.load() == 0);
    }

    SECTION ("an old All Sound Off: not kept either")
    {
        // Observed through a preview started after it: the engine plays a
        // preview at the start of the next block, before the MIDI kept from
        // empty blocks, so a kept All Sound Off would silence it there.
        // The control first: without a reset, it does.
        empty ({ soundOff() });
        processor.triggerPreview();
        CHECK (run ({}, 4) == 0.0f);
        silenceAll();

        empty ({ soundOff() });
        host.reset();
        processor.triggerPreview();
        CHECK (run ({}, 4) > 0.0f);
        CHECK (status.activeVoices.load() == 1);
    }

    SECTION ("an old Note On and a sound playing: the reset stops both, also with a full block next")
    {
        run ({ on (50) }, 4);
        REQUIRE (status.activeVoices.load() == 1);
        empty ({ on (60) });
        host.reset();
        const int before = status.noteOnCount.load();
        CHECK (run ({}, 50) == 0.0f);
        CHECK (status.noteOnCount.load() == before);
    }

    SECTION ("a new Note On after the reset plays, in an empty block, and its Note Off ends it")
    {
        empty ({ on (60) });
        host.reset();
        empty ({ on (62) });
        const int before = status.noteOnCount.load();
        CHECK (run ({}, 4) > 0.0f);
        CHECK (status.noteOnCount.load() == before + 1);
        CHECK (status.activeVoices.load() == 1);
        empty ({ off (62) });
        run ({}, 2);
        CHECK (run ({}, 10) == 0.0f);
    }

    SECTION ("a new Note On after the reset plays, in a full block, and its Note Off ends it")
    {
        empty ({ on (60) });
        host.reset();
        const int before = status.noteOnCount.load();
        CHECK (run ({ on (64) }, 4) > 0.0f);
        CHECK (status.noteOnCount.load() == before + 1);
        CHECK (status.activeVoices.load() == 1);
        run ({ off (64) }, 2);
        CHECK (run ({}, 10) == 0.0f);
    }

    SECTION ("the panel's Stop is not a reset: the note waiting for the next block still plays")
    {
        run ({ on (50) }, 4);
        empty ({ on (60) });
        const int before = status.noteOnCount.load();
        processor.stopSound();
        CHECK (run ({}, 4) > 0.0f);
        CHECK (status.noteOnCount.load() == before + 1);
        CHECK (status.activeVoices.load() == 1);
    }
}
