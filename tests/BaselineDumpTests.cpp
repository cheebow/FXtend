// Writes a description of everything a maintenance change must leave alone -
// parameter definitions, the audio of every factory preset, end points,
// sample layers, saved state and presets - as text files that two builds can
// be compared by. Not part of a normal test run:
//
//   FXTEND_RENDER_DIR=/an/empty/folder FXtendTests "[.baseline]"
//   FXTEND_RENDER_DIR=... FXTEND_STATE_IN=/folder/of/state-*.bin FXtendTests "[.baseline-read]"
//
// The second form restores plugin states written by another build and writes
// what they turned into, to check that versions read each other's projects.
#include "PluginTestSupport.h"
#include "TestHost.h"
#include "engine/FxTemplates.h"
#include "engine/LayerFields.h"
#include "engine/OfflineRenderer.h"
#include "engine/WavExport.h"
#include "preset/FactoryPresets.h"

#include <juce_cryptography/juce_cryptography.h>

#include <catch2/catch_test_macros.hpp>

#include <cstdlib>

using namespace fxtend;
using namespace fxtest;

namespace
{
    juce::File outputFolder()
    {
        const char* directory = std::getenv ("FXTEND_RENDER_DIR");
        REQUIRE (directory != nullptr);
        const juce::File folder (directory);
        REQUIRE (folder.createDirectory().wasOk());
        return folder;
    }

    /** Refuses to write over a file that is already there. */
    void writeNewText (const juce::File& file, const juce::String& text)
    {
        INFO (file.getFullPathName());
        REQUIRE_FALSE (file.exists());
        REQUIRE (file.replaceWithText (text, false, false, "\n"));
    }

    juce::String hashOf (const void* data, size_t bytes)
    {
        return juce::SHA256 (data, bytes).toHexString();
    }

    juce::String hashOf (const std::vector<std::vector<float>>& audio)
    {
        juce::MemoryBlock block;

        for (const auto& channel : audio)
            block.append (channel.data(), channel.size() * sizeof (float));

        return hashOf (block.getData(), block.getSize());
    }

    juce::String hashOf (const juce::AudioBuffer<float>& audio)
    {
        juce::MemoryBlock block;

        for (int channel = 0; channel < audio.getNumChannels(); ++channel)
            block.append (audio.getReadPointer (channel), (size_t) audio.getNumSamples() * sizeof (float));

        return hashOf (block.getData(), block.getSize());
    }

    struct LongRender
    {
        std::vector<std::vector<float>> audio;
        long long first = -1, last = -1;
    };

    /** preparedBlock: what the engine is told to expect. hostBlock: what it gets. */
    LongRender renderEngine (const Patch& patch, const EngineSettings& settings, double bpm, double sampleRate,
                             int preparedBlock, int hostBlock, long long totalSamples, long long noteAt = 0)
    {
        FxEngine engine;
        engine.setSettings (settings);
        engine.setPatch (patch);
        engine.prepare (sampleRate, preparedBlock);

        HostSim host;
        host.sampleRate = sampleRate;
        host.blockSize = hostBlock;
        host.bpmAt = [bpm] (long long) { return bpm; };
        host.events.push_back ({ noteAt, true });

        LongRender result;
        result.audio = host.render (engine, totalSamples);
        result.first = firstAudible (result.audio);
        result.last = lastAudible (result.audio);
        return result;
    }
}

TEST_CASE ("Baseline: plugin identity and parameter definitions", "[.baseline]")
{
    juce::ScopedJuceInitialiser_GUI gui;
    const auto folder = outputFolder();
    TempStorage storage;
    FXtendAudioProcessor processor (storage.root);

    juce::String text;
    text << "name: " << JucePlugin_Name << "\n";
    text << "manufacturer: " << JucePlugin_Manufacturer << "\n";
    text << "manufacturer code: " << juce::String::toHexString ((int) JucePlugin_ManufacturerCode) << "\n";
    text << "plugin code: " << juce::String::toHexString ((int) JucePlugin_PluginCode) << "\n";
    text << "bundle id: " << JUCE_STRINGIFY (JucePlugin_CFBundleIdentifier) << "\n";
    text << "au type: " << juce::String::toHexString ((int) JucePlugin_AUMainType) << "\n";
    text << "is synth: " << (int) JucePlugin_IsSynth << " wants midi: " << (int) JucePlugin_WantsMidiInput << "\n";
    text << "state root: " << processor.getParameters().state.getType().toString() << "\n";
    text << "programs: " << processor.getNumPrograms() << " tail (strict): " << processor.getTailLengthSeconds() << "\n";

    int index = 0;

    for (auto* parameter : processor.getParameters().processor.getParameters())
    {
        auto* ranged = dynamic_cast<juce::RangedAudioParameter*> (parameter);
        REQUIRE (ranged != nullptr);
        const auto& range = ranged->getNormalisableRange();

        text << index++ << " | " << ranged->paramID << " | v" << ranged->getVersionHint() << " | " << ranged->getName (100)
             << " | label=" << ranged->getLabel()
             << " | range=" << exact (range.start) << ".." << exact (range.end) << " step=" << exact (range.interval) << " skew=" << exact (range.skew)
             << " | default=" << exact (ranged->getDefaultValue())
             << " | steps=" << ranged->getNumSteps() << " discrete=" << (int) ranged->isDiscrete() << " bool=" << (int) ranged->isBoolean()
             << " automatable=" << (int) ranged->isAutomatable() << " meta=" << (int) ranged->isMetaParameter()
             << " category=" << (int) ranged->getCategory()
             << " | text: " << ranged->getText (0.0f, 64) << " / " << ranged->getText (0.25f, 64) << " / "
             << ranged->getText (0.5f, 64) << " / " << ranged->getText (1.0f, 64) << "\n";
    }

    writeNewText (folder.getChildFile ("parameters.txt"), text);
}

TEST_CASE ("Baseline: the audio of every factory preset", "[.baseline]")
{
    const auto folder = outputFolder();
    juce::String text;

    for (const auto& preset : getFactoryPresets())
    {
        RenderRequest request;
        request.patch = preset.patch;
        request.settings.lengthValue = 2.0;
        request.bpm = 128.0;

        const auto offline = renderOffline (request);
        REQUIRE (offline.completed);

        // The same sound through the engine as a host drives it: small blocks,
        // and blocks far larger than the engine was told to expect.
        const long long total = 6 * 48000;
        const auto small = renderEngine (preset.patch, request.settings, 128.0, 48000.0, 64, 64, total);
        const auto oversized = renderEngine (preset.patch, request.settings, 128.0, 48000.0, 64, 4096, total, 777);
        const auto unequal = renderEngine (preset.patch, request.settings, 128.0, 48000.0, 512, 1500, total, 777);

        text << preset.name << " | offline " << offline.audio.getNumSamples() << " body " << offline.bodySamples << " " << hashOf (offline.audio)
             << " | 64/64 " << small.first << ".." << small.last << " " << hashOf (small.audio)
             << " | 64/4096 " << oversized.first << ".." << oversized.last << " " << hashOf (oversized.audio)
             << " | 512/1500 " << unequal.first << ".." << unequal.last << " " << hashOf (unequal.audio) << "\n";
    }

    writeNewText (folder.getChildFile ("factory-audio.txt"), text);
}

TEST_CASE ("Baseline: where the FX starts and ends", "[.baseline]")
{
    const auto folder = outputFolder();
    juce::String text;

    struct Length { LengthUnit unit; double value; const char* name; };
    const Length lengths[] = { { LengthUnit::bars, 1.0, "1 bar" }, { LengthUnit::bars, 4.0, "4 bars" },
                               { LengthUnit::beats, 3.0, "3 beats" }, { LengthUnit::quarterNotes, 0.25, "0.25 qn" } };
    struct Blocks { int prepared, host; };
    const Blocks blocks[] = { { 1, 1 }, { 17, 17 }, { 512, 512 }, { 4096, 4096 }, { 32, 4096 }, { 512, 2048 }, { 16, 100000 } };

    for (const double bpm : { 60.0, 97.5, 128.0, 174.0 })
    {
        for (const auto& length : lengths)
        {
            for (const TailMode mode : { TailMode::strict, TailMode::natural })
            {
                Patch patch = steadyNoisePatch();
                patch.tailMode = mode;
                patch.master.reverbMix = mode == TailMode::natural ? 0.3f : 0.0f;

                EngineSettings settings;
                settings.lengthUnit = length.unit;
                settings.lengthValue = length.value;

                const double seconds = FxEngine::lengthInQuarterNotes (length.unit, length.value, {}) * 60.0 / bpm;
                const long long total = (long long) ((seconds + (mode == TailMode::natural ? 12.0 : 1.0)) * 44100.0);

                for (const auto& block : blocks)
                {
                    if (block.host == 1 && seconds > 4.5)
                        continue;       // one sample at a time is slow; the short lengths cover it

                    const auto render = renderEngine (patch, settings, bpm, 44100.0, block.prepared, block.host, total, 333);
                    text << bpm << " bpm | " << length.name << " | " << (mode == TailMode::strict ? "strict" : "natural")
                         << " | prepared " << block.prepared << " host " << block.host
                         << " | " << render.first << ".." << render.last << " " << hashOf (render.audio) << "\n";
                }
            }
        }
    }

    writeNewText (folder.getChildFile ("timing.txt"), text);
}

TEST_CASE ("Baseline: several MIDI events inside blocks longer than announced", "[.baseline]")
{
    const auto folder = outputFolder();
    juce::String text;

    struct Scenario
    {
        const char* name;
        RetriggerMode retrigger;
        StoppedNotes stoppedNotes;
        bool playing;
        std::vector<MidiEvent> events;
    };

    const std::vector<Scenario> scenarios {
        { "restart, two notes in one block", RetriggerMode::restart, StoppedNotes::full, true, { { 100, true }, { 3000, true } } },
        { "restart, three notes and note offs", RetriggerMode::restart, StoppedNotes::full, true,
          { { 5, true }, { 900, false }, { 2500, true }, { 2501, true }, { 7000, false }, { 9000, true } } },
        { "overlap, a burst of notes", RetriggerMode::overlap, StoppedNotes::full, true,
          { { 0, true }, { 63, true }, { 64, true }, { 65, true }, { 1000, true }, { 4095, true }, { 4096, true }, { 6000, true }, { 6001, true }, { 6002, true } } },
        { "stopped, gate: keys held and released", RetriggerMode::restart, StoppedNotes::gate, false,
          { { 500, true }, { 4000, false }, { 4000, true }, { 4500, false }, { 9000, true, 64 }, { 9100, true, 67 }, { 12000, false, 64 }, { 20000, false, 67 } } },
        { "stopped, gate, overlap", RetriggerMode::overlap, StoppedNotes::gate, false,
          { { 10, true, 60 }, { 2000, true, 62 }, { 3000, false, 60 }, { 3000, true, 65 }, { 8000, false, 62 }, { 8191, false, 65 } } },
        { "stopped, full: note offs ignored", RetriggerMode::restart, StoppedNotes::full, false, { { 700, true }, { 800, false }, { 5000, true } } },
    };

    struct Blocks { int prepared, host; };

    for (const auto& scenario : scenarios)
    {
        for (const TailMode mode : { TailMode::strict, TailMode::natural })
        {
            for (const auto& blocks : { Blocks { 64, 8192 }, Blocks { 16, 30000 }, Blocks { 512, 1500 }, Blocks { 64, 64 } })
            {
                Patch patch = makeTemplate (FxType::impact);
                patch.tailMode = mode;
                patch.master.reverbMix = mode == TailMode::natural ? 0.3f : 0.0f;

                FxEngine engine;
                EngineSettings settings;
                settings.lengthUnit = LengthUnit::beats;
                settings.lengthValue = 0.5;
                settings.retrigger = scenario.retrigger;
                settings.stoppedNotes = scenario.stoppedNotes;
                settings.manualBpm = 128.0;
                engine.setSettings (settings);
                engine.setPatch (patch);
                engine.prepare (48000.0, blocks.prepared);

                HostSim host;
                host.blockSize = blocks.host;
                host.playing = scenario.playing;
                host.events = scenario.events;
                const auto audio = host.render (engine, 4 * 48000);

                text << scenario.name << " | " << (mode == TailMode::strict ? "strict" : "natural")
                     << " | prepared " << blocks.prepared << " host " << blocks.host
                     << " | " << firstAudible (audio) << ".." << lastAudible (audio) << " " << hashOf (audio) << "\n";
            }
        }
    }

    writeNewText (folder.getChildFile ("midi-in-large-blocks.txt"), text);
}

TEST_CASE ("Baseline: sample layers, export, state and presets", "[.baseline]")
{
    juce::ScopedJuceInitialiser_GUI gui;
    const auto folder = outputFolder();
    const auto storage = folder.getChildFile ("storage");
    const auto states = folder.getChildFile ("states");
    REQUIRE_FALSE (storage.exists());
    REQUIRE (states.createDirectory().wasOk());

    const auto tone = folder.getChildFile ("source").getChildFile ("tone.wav");
    const auto sweep = folder.getChildFile ("source").getChildFile ("second.aiff");
    writeSineFile (tone, 3.0, 440.0);
    writeSineFile (sweep, 0.7, 180.0, 48000.0, 1, 16);

    juce::String text;
    int stateNumber = 0;

    const auto saveState = [&] (FXtendAudioProcessor& processor, const char* what)
    {
        juce::MemoryBlock state;
        processor.getStateInformation (state);
        const auto file = states.getChildFile ("state-" + juce::String (stateNumber++) + ".bin");
        REQUIRE_FALSE (file.exists());
        REQUIRE (file.replaceWithData (state.getData(), state.getSize()));

        FXtendAudioProcessor restored (storage);
        restored.setStateInformation (state.getData(), (int) state.getSize());
        text << "---- state " << what << " (" << file.getFileName() << "), restored:\n" << describeSound (restored);

        // Where the restored sound is not bit for bit the one that was saved.
        const auto before = juce::StringArray::fromLines (describeSound (processor));
        const auto after = juce::StringArray::fromLines (describeSound (restored));
        REQUIRE (before.size() == after.size());

        for (int line = 0; line < before.size(); ++line)
            if (before[line] != after[line])
                text << "  differs from what was saved: " << before[line] << "  ->  " << after[line] << "\n";
    };

    {
        FXtendAudioProcessor processor (storage);
        saveState (processor, "as constructed");

        for (const char* name : { "Whoosh 02 Wide Resonant", "Impact 09 Cinematic", "Sub Drop 04 808 Dive", "Long Clap 01 Classic" })
        {
            REQUIRE (processor.loadPreset (processor.getPresetManager().indexOf (name)).wasOk());
            saveState (processor, name);
        }

        // A sound of the user's own: curves by hand, every sample mode, odd values.
        Patch patch = makeTemplate (FxType::riser);
        patch.synth[0].ampPoints = { 0.0f, 0.123456789f, 0.5f, 1.0f };
        patch.synth[1].pitchPoints = { 1.0f, 0.75f, 0.3333333f, 0.0f };
        patch.synth[2].cutoffPoints = { 0.1f, 0.9f, 0.2f, 0.8f };
        patch.macros = { 0.11f, 0.22f, 0.33f, 0.44f };
        patch.tailMode = TailMode::natural;
        patch.master.reverbMix = 0.25f;

        for (size_t slot = 0; slot < patch.samples.size(); ++slot)
        {
            patch.samples[slot].enabled = 1.0f;
            patch.samples[slot].mode = (float) slot;
            patch.samples[slot].levelDb = -9.0f;
        }

        processor.setCurrentPatch (patch);
        setParameter (processor, ParamIDs::lengthValue, 2.0f);
        setParameter (processor, ParamIDs::manualBpm, 128.0f);
        REQUIRE (processor.loadSample (0, tone).wasOk());
        REQUIRE (processor.loadSample (1, tone).wasOk());
        REQUIRE (processor.loadSample (2, sweep).wasOk());
        REQUIRE (processor.loadSample (3, sweep).wasOk());
        saveState (processor, "own sound with samples");

        // Rendered as an export would render it.
        auto request = processor.makeRenderRequest();
        request.bpm = 128.0;
        REQUIRE (prepareStretchedSamples (request));
        const auto rendered = renderOffline (request);
        REQUIRE (rendered.completed);
        text << "---- sample layers offline: " << rendered.audio.getNumSamples() << " body " << rendered.bodySamples << " " << hashOf (rendered.audio) << "\n";

        for (const bool floating : { false, true })
        {
            WavExportOptions options;
            options.floatingPoint = floating;
            options.sampleRate = floating ? 96000.0 : 44100.0;
            const auto wav = folder.getChildFile (floating ? "export-float-96k.wav" : "export-24bit-44k.wav");
            REQUIRE_FALSE (wav.exists());
            REQUIRE (exportWav (request, wav, options).wasOk());
            text << "---- " << wav.getFileName() << ": " << wav.getSize() << " bytes " << SampleManager::hashFile (wav) << "\n";
        }

        // The same sound played by the plugin itself, in a host that is running.
        FakePlayHead playHead;
        playNote (processor, playHead, 512, 4096, 48000.0, false);
        processor.updateStretchRequests();
        REQUIRE (processor.waitForStretches (120000));

        for (const int block : { 64, 512 })
        {
            const auto playback = playNote (processor, playHead, block, 5 * 48000);
            text << "---- plugin playback, block " << block << ": last audible " << playback.lastAudible << " "
                 << hashOf (playback.left.data(), playback.left.size() * sizeof (float)) << "\n";
        }

        // User presets: one of pure synthesis (its file must not change by a byte), one with samples.
        REQUIRE (processor.saveUserPreset ("Baseline Samples").wasOk());
        REQUIRE (processor.loadPreset (processor.getPresetManager().indexOf ("Riser 02 Tonal")).wasOk());
        setParameter (processor, ParamIDs::macro (2), 0.875f);
        REQUIRE (processor.saveUserPreset ("Baseline Synth").wasOk());

        const auto synthFile = storage.getChildFile ("Presets").getChildFile ("Baseline Synth.fxpreset");
        text << "---- preset file Baseline Synth.fxpreset: " << synthFile.getSize() << " bytes " << SampleManager::hashFile (synthFile) << "\n";

        const auto package = folder.getChildFile ("baseline.fxtendpack");
        REQUIRE_FALSE (package.exists());
        REQUIRE (processor.loadPreset (processor.getPresetManager().indexOf ("Baseline Samples")).wasOk());
        REQUIRE (processor.exportPresetPackage (package).wasOk());
    }

    {
        // A second instance reads the presets back from disk.
        FXtendAudioProcessor processor (storage);

        for (const char* name : { "Baseline Synth", "Baseline Samples" })
        {
            REQUIRE (processor.loadPreset (processor.getPresetManager().indexOf (name)).wasOk());
            text << "---- user preset " << name << ", loaded:\n" << describeSound (processor);
        }
    }

    {
        // And "another computer" receives the package.
        const auto elsewhere = folder.getChildFile ("storage-import");
        REQUIRE_FALSE (elsewhere.exists());
        FXtendAudioProcessor processor (elsewhere);
        REQUIRE (processor.importPresetPackage (folder.getChildFile ("baseline.fxtendpack")).wasOk());
        text << "---- imported package:\n" << describeSound (processor);
    }

    writeNewText (folder.getChildFile ("sound-state-presets.txt"), text);
}

TEST_CASE ("Baseline: the sound is changed while the plugin runs", "[.baseline]")
{
    // Two files. "changed-while-running.txt" holds what must never change:
    // presets switched in a running plugin, and states restored while
    // something sounds. "restored-into-silence.txt" holds the first note
    // after a state was restored into a prepared, silent plugin - which the
    // maintenance update changed on purpose (the master section's levels;
    // see tests/RestoreLevelTests.cpp), so there the two builds differ.
    juce::ScopedJuceInitialiser_GUI gui;
    const auto folder = outputFolder();
    TempStorage storage;
    constexpr int blockSize = 256;

    const auto play = [] (FXtendAudioProcessor& processor, int numBlocks, bool withNote)
    {
        std::vector<float> output;
        juce::AudioBuffer<float> buffer (2, blockSize);

        for (int block = 0; block < numBlocks; ++block)
        {
            juce::MidiBuffer midi;

            if (block == 0 && withNote)
                midi.addEvent (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100), 0);

            buffer.clear();
            processor.processBlock (buffer, midi);
            output.insert (output.end(), buffer.getReadPointer (0), buffer.getReadPointer (0) + blockSize);
            output.insert (output.end(), buffer.getReadPointer (1), buffer.getReadPointer (1) + blockSize);
        }

        return output;
    };

    const auto hashOfFloats = [] (const std::vector<float>& audio) { return hashOf (audio.data(), audio.size() * sizeof (float)); };
    const char* const names[] = { "Long Clap 01 Classic", "Impact 09 Cinematic", "Sub Drop 04 808 Dive", "Whoosh 02 Wide Resonant", "Riser 01 Classic Noise" };

    const auto stateOf = [&] (const char* name, bool louder)
    {
        juce::MemoryBlock state;
        FXtendAudioProcessor source (storage.root);
        REQUIRE (source.loadPreset (source.getPresetManager().indexOf (name)).wasOk());

        if (louder)
        {
            setParameter (source, ParamIDs::masterGain, 6.0f);
            setParameter (source, "m_limiter", 0.0f);
        }

        source.getStateInformation (state);
        return state;
    };

    juce::String unchanged, intended;

    for (const char* previous : names)
    {
        for (const char* next : names)
        {
            // A preset loaded into a running plugin (host stopped), then a note.
            {
                FXtendAudioProcessor processor (storage.root);
                REQUIRE (processor.loadPreset (processor.getPresetManager().indexOf (previous)).wasOk());
                processor.prepareToPlay (48000.0, blockSize);
                play (processor, 60, true);
                REQUIRE (processor.loadPreset (processor.getPresetManager().indexOf (next)).wasOk());
                play (processor, 8, false);
                unchanged << "preset " << previous << " -> " << next << " | " << hashOfFloats (play (processor, 190, true)) << "\n";
            }

            for (const bool louder : { false, true })
            {
                const auto state = stateOf (next, louder);

                // A state restored while the previous sound is in its body, and 150 blocks later (tail or silence).
                for (const int restoreAfter : { 20, 150 })
                {
                    FXtendAudioProcessor processor (storage.root);
                    REQUIRE (processor.loadPreset (processor.getPresetManager().indexOf (previous)).wasOk());
                    processor.prepareToPlay (48000.0, blockSize);
                    const auto before = play (processor, restoreAfter, true);
                    const bool sounding = processor.isSounding();
                    processor.setStateInformation (state.getData(), (int) state.getSize());
                    const auto after = play (processor, 190, false);
                    const auto line = juce::String ("state ") + previous + " -> " + next + (louder ? " (+6 dB, no limiter)" : "")
                                      + ", restored after " + juce::String (restoreAfter) + " blocks | " + hashOfFloats (after) + "\n";

                    // Still sounding: the restored sound takes over the playing voice, levels gliding. Never changed.
                    (sounding ? unchanged : intended) << (sounding ? "" : "(nothing was sounding, no note follows) ") << line;
                }

                // Restored into a prepared, silent plugin, then the first note.
                {
                    FXtendAudioProcessor processor (storage.root);
                    REQUIRE (processor.loadPreset (processor.getPresetManager().indexOf (previous)).wasOk());
                    processor.prepareToPlay (48000.0, blockSize);
                    processor.setStateInformation (state.getData(), (int) state.getSize());
                    intended << "first note after restoring " << next << (louder ? " (+6 dB, no limiter)" : "") << " into a plugin prepared with " << previous
                             << " | " << hashOfFloats (play (processor, 190, true)) << "\n";
                }
            }
        }
    }

    writeNewText (folder.getChildFile ("changed-while-running.txt"), unchanged);
    writeNewText (folder.getChildFile ("restored-into-silence.txt"), intended);
}

TEST_CASE ("Baseline: states written by another build", "[.baseline-read]")
{
    juce::ScopedJuceInitialiser_GUI gui;
    const auto folder = outputFolder();
    const char* input = std::getenv ("FXTEND_STATE_IN");
    REQUIRE (input != nullptr);

    // The folder the states were made with, so that their samples are found.
    const char* storageText = std::getenv ("FXTEND_STATE_STORAGE");
    TempStorage temporary;
    const juce::File storage = storageText != nullptr ? juce::File (storageText) : temporary.root;

    auto files = juce::File (input).findChildFiles (juce::File::findFiles, false, "*.bin");
    files.sort();
    REQUIRE (files.size() > 0);

    juce::String text;

    for (const auto& file : files)
    {
        juce::MemoryBlock state;
        REQUIRE (file.loadFileAsData (state));

        FXtendAudioProcessor processor (storage);
        const auto before = describeSound (processor);
        processor.setStateInformation (state.getData(), (int) state.getSize());
        const auto after = describeSound (processor);
        text << "---- " << file.getFileName() << (after == before ? " (nothing changed)" : "") << "\n" << after;

        // What the state plays like once its stretch renders are in.
        FakePlayHead playHead;
        playNote (processor, playHead, 512, 4096, 48000.0, false);
        processor.updateStretchRequests();
        REQUIRE (processor.waitForStretches (120000));
        const auto playback = playNote (processor, playHead, 512, 2 * 48000);
        text << "playback: last audible " << playback.lastAudible << " " << hashOf (playback.left.data(), playback.left.size() * sizeof (float)) << "\n";
    }

    writeNewText (folder.getChildFile ("states-read.txt"), text);
}
