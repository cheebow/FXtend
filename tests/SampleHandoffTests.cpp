// How the sample audio reaches the audio thread (development/DECISIONS.md,
// 2026-12-17): always the newest set, without waiting, and nothing freed
// while the audio thread may still be reading it.
#include "PluginTestSupport.h"
#include "TestHost.h"
#include "engine/SampleHandoff.h"

#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <thread>

using namespace fxtend;
using namespace fxtest;

namespace
{
    std::unique_ptr<SampleHandoff::Set> setOf (const SampleData::Ptr& raw, const SampleData::Ptr& stretched = {})
    {
        auto set = std::make_unique<SampleHandoff::Set>();
        set->sources[0] = { raw.get(), stretched.get() };
        set->keep[0] = raw;
        set->keep[1] = stretched;
        return set;
    }

    /** Only the sample layer of slot 0 sounds, as a loop, through the whole body. */
    Patch sampleOnlyPatch()
    {
        Patch patch;
        patch.samples[0].enabled = 1.0f;
        patch.samples[0].mode = (float) (int) SampleMode::loop;
        patch.samples[0].levelDb = 0.0f;
        patch.master.limiter = 0.0f;
        return patch;
    }

    struct Player
    {
        Player (const juce::File& folder, const juce::File& sample) : processor (folder)
        {
            processor.setCurrentPatch (sampleOnlyPatch());
            REQUIRE (processor.loadSample (0, sample).wasOk());
            processor.setPlayHead (&playHead);
            processor.setPlayConfigDetails (0, 2, 48000.0, 256);
            processor.prepareToPlay (48000.0, 256);
        }

        ~Player() { processor.setPlayHead (nullptr); }

        float block (bool note = false)
        {
            juce::MidiBuffer midi;

            if (note)
                midi.addEvent (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100), 0);

            buffer.clear();
            processor.processBlock (buffer, midi);
            playHead.ppq += 256 * playHead.bpm / (60.0 * 48000.0);
            return buffer.getMagnitude (0, 256);
        }

        FakePlayHead playHead;
        FXtendAudioProcessor processor;
        juce::AudioBuffer<float> buffer { 2, 256 };
    };
}

TEST_CASE ("The handoff keeps a set alive while the audio thread may use it, and frees it after", "[sample-handoff]")
{
    const auto a = makeSineSample (0.1, 440.0), b = makeSineSample (0.1, 550.0), c = makeSineSample (0.1, 660.0);
    SampleHandoff handoff;

    CHECK (handoff.acquire()[0].raw == nullptr);    // nothing published yet

    handoff.publish (setOf (a));
    CHECK (handoff.acquire()[0].raw == a.get());
    CHECK (a->getReferenceCount() == 2);

    // Replaced while the audio thread is on it: kept until it moves on.
    handoff.publish (setOf (b));
    handoff.publish (setOf (c));                    // b is never taken up
    handoff.collect();
    CHECK (a->getReferenceCount() == 2);
    CHECK (b->getReferenceCount() == 1);            // freed: nobody could be reading it

    CHECK (handoff.acquire()[0].raw == c.get());    // always the newest
    CHECK (a->getReferenceCount() == 2);            // handed back, not freed by the audio thread
    handoff.collect();
    CHECK (a->getReferenceCount() == 1);
    CHECK (c->getReferenceCount() == 2);

    // Nothing new: the same set again.
    CHECK (handoff.acquire()[0].raw == c.get());
    handoff.collect();
    CHECK (c->getReferenceCount() == 2);

    // The audio thread never goes back to an older set.
    handoff.publish (setOf ({}));
    CHECK (handoff.acquire()[0].raw == nullptr);
    handoff.collect();
    CHECK (c->getReferenceCount() == 1);
}

TEST_CASE ("The handoff under writers on other threads: never an older set, never a set already freed", "[sample-handoff]")
{
    constexpr int numSamples = 4;
    std::array<SampleData::Ptr, numSamples> samples;

    for (int i = 0; i < numSamples; ++i)
        samples[(size_t) i] = makeSineSample (0.01, 100.0 * (i + 1));

    SampleHandoff handoff;
    std::atomic<int> published { 0 };
    std::atomic<bool> stop { false };

    // Each set is tagged with its number in the stretched pointer's slot 1 (as a fake address).
    std::thread writer ([&]
    {
        for (int n = 1; ! stop.load(); ++n)
        {
            auto set = setOf (samples[(size_t) (n % numSamples)]);
            set->sources[1].raw = reinterpret_cast<const SampleData*> ((std::uintptr_t) n * 16);
            handoff.publish (std::move (set));
            published = n;

            if (n % 8 == 0)
                handoff.collect();
        }
    });

    std::uintptr_t last = 0;
    bool forwards = true, alive = true;

    for (int block = 0; block < 200000; ++block)
    {
        const auto& sources = handoff.acquire();
        const auto tag = (std::uintptr_t) sources[1].raw;
        forwards = forwards && tag >= last;
        last = tag;

        // The audio of the set must still be there: read it.
        if (sources[0].raw != nullptr)
            alive = alive && sources[0].raw->getNumFrames() > 0 && std::isfinite (sources[0].raw->audio.getSample (0, 0));
    }

    stop = true;
    writer.join();
    handoff.collect();

    CHECK (forwards);
    CHECK (alive);
    CHECK (published.load() > 100);
}

TEST_CASE ("Swapping samples while the plugin plays never drops a block of the sample layers", "[sample-handoff][plugin]")
{
    juce::ScopedJuceInitialiser_GUI gui;
    TempStorage storage;
    const auto file = storage.root.getChildFile ("tone.wav");
    writeSineFile (file, 2.0, 330.0);

    Player swapped (storage.root, file), reference (storage.root, file);

    // Another slot is changed over and over, on another thread: every change
    // hands the audio thread a whole new set of sources, slot 0 included.
    std::atomic<bool> stop { false };
    std::atomic<int> swaps { 0 };
    std::thread other ([&]
    {
        while (! stop.load())
        {
            swapped.processor.clearSample (1);
            ++swaps;
        }
    });

    int differentBlocks = 0;
    float quietest = 1.0f;

    for (int block = 0; block < 1500; ++block)
    {
        const float a = swapped.block (block == 0);
        reference.block (block == 0);
        bool same = true;

        for (int channel = 0; channel < 2; ++channel)
            for (int n = 0; n < 256; ++n)
                same = same && juce::exactlyEqual (swapped.buffer.getSample (channel, n), reference.buffer.getSample (channel, n));

        differentBlocks += same ? 0 : 1;

        if (block > 20 && block < 1200)
            quietest = std::min (quietest, a);
    }

    stop = true;
    other.join();

    INFO ("swaps on the other thread: " << swaps.load());
    CHECK (swaps.load() > 100);
    CHECK (quietest > 0.01f);       // never a silent block (the loop's seam dips, in the reference too)
    CHECK (differentBlocks == 0);
}

TEST_CASE ("A cleared sample, or one a restored state does not have, never comes back", "[sample-handoff][plugin]")
{
    juce::ScopedJuceInitialiser_GUI gui;
    TempStorage storage;
    const auto file = storage.root.getChildFile ("tone.wav");
    writeSineFile (file, 2.0, 330.0);

    // A state of the same sound without the sample.
    juce::MemoryBlock withoutSample;
    {
        FXtendAudioProcessor empty (storage.root);
        empty.setCurrentPatch (sampleOnlyPatch());
        empty.getStateInformation (withoutSample);
    }

    for (const bool restore : { false, true })
    {
        CAPTURE (restore);
        Player player (storage.root, file);
        float before = 0.0f;

        for (int block = 0; block < 60; ++block)
            before = std::max (before, player.block (block == 0));

        REQUIRE (before > 0.1f);

        // From another thread, as a host may restore a state.
        std::thread ([&]
        {
            if (restore)
                player.processor.setStateInformation (withoutSample.getData(), (int) withoutSample.getSize());
            else
                player.processor.clearSample (0);
        }).join();

        // Other slots keep changing: new sets, never the old audio again.
        std::atomic<bool> stop { false };
        std::thread other ([&] { while (! stop.load()) player.processor.clearSample (2); });
        float after = 0.0f;

        for (int block = 0; block < 600; ++block)
            after = std::max (after, player.block (block == 300));

        stop = true;
        other.join();
        CHECK (after == 0.0f);
        CHECK (player.processor.getSampleInfo (0).ref.isEmpty());
    }
}
