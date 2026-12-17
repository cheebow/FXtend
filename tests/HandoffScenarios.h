// Scenarios for the hand-over of sample audio to the audio thread
// (development/DECISIONS.md, 2026-12-17), written once for any hand-over with
// publish() / acquire() / collect() and a nested Set.
//
// No audio device: an engine renders block by block and is given, per block,
// what the hand-over returned. Each material is a sine of its own pitch (A 300
// Hz, B 500 Hz, C 700 Hz), so the output tells which one was played; the
// reference is the same engine given the expected sources directly.
//
// `takeUp (handoff, during)` is how a block takes up its set while writers
// publish the sets in `during` at that very moment. For the product's
// hand-over that is "publish them, then acquire" (its take-up is one exchange,
// so nothing can be published in the middle of it). The rule the scenarios
// check: a set published before a block takes up its set is the one that
// block plays (or a newer one); one published after it is taken up by the
// next block. So a Clear or a restore that is done before a block starts
// holds from that block on, whatever is published at the same time; and when
// the very first take-up finds nothing yet, that block has no sample and the
// next one has the newest set.
#pragma once

#include "TestHost.h"

#include <catch2/catch_test_macros.hpp>

#include <functional>
#include <memory>
#include <vector>

namespace handoffscenario
{
using namespace fxtend;

constexpr int blockSize = 256;
constexpr int numBlocks = 64;
constexpr int changeBlock = 30;      // the block before which a Clear or restore has completed

struct Materials
{
    SampleData::Ptr a = fxtest::makeSineSample (2.0, 300.0, 48000.0);
    SampleData::Ptr b = fxtest::makeSineSample (2.0, 500.0, 48000.0);
    SampleData::Ptr c = fxtest::makeSineSample (2.0, 700.0, 48000.0);
    SampleData::Ptr c2 = fxtest::makeSineSample (2.0, 710.0, 48000.0);
};

/** What slot 0 (the one that sounds) and slot 1 (not enabled: never heard) hold. */
struct Spec
{
    SampleData::Ptr slot0, slot1;
};

struct Step
{
    std::vector<Spec> before;           // published, and done, before the block takes up its set
    std::vector<Spec> during;           // published while it does (one per attempt)
    std::vector<Spec> afterTakeUp;      // published while the block is being rendered
};

using Steps = std::vector<Step>;

inline Patch patchFor (bool naturalTail)
{
    Patch patch;

    for (auto& layer : patch.samples)
        layer.enabled = 0.0f;           // slot 1 holds material too, and must never be heard

    patch.samples[0].enabled = 1.0f;
    patch.samples[0].mode = (float) (int) SampleMode::loop;
    patch.samples[0].levelDb = 0.0f;
    patch.samples[0].fadeInMs = 0.0f;
    patch.samples[0].fadeOutMs = 0.0f;
    patch.master.limiter = 0.0f;

    if (naturalTail)
    {
        patch.tailMode = TailMode::natural;
        patch.master.reverbMix = 0.5f;
        patch.master.delayMix = 0.3f;
    }

    return patch;
}

template <class Handoff>
std::unique_ptr<typename Handoff::Set> setOf (const Spec& spec)
{
    auto set = std::make_unique<typename Handoff::Set>();
    set->sources[0] = { spec.slot0.get(), nullptr };
    set->sources[1] = { spec.slot1.get(), nullptr };
    set->keep[0] = spec.slot0;
    set->keep[2] = spec.slot1;
    return set;
}

struct Rendered
{
    std::vector<float> left;
    std::vector<SampleSources> used;    // per block
};

struct Engine
{
    explicit Engine (const Patch& patch)
    {
        engine.setPatch (patch);
        engine.prepare (48000.0, blockSize);
    }

    void block (const SampleSources& sources, bool note, std::vector<float>& out)
    {
        juce::AudioBuffer<float> buffer (2, blockSize);
        juce::MidiBuffer midi;

        if (note)
            midi.addEvent (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100), 0);

        engine.setSampleSources (sources);
        engine.process (buffer, midi, TransportState {});
        out.insert (out.end(), buffer.getReadPointer (0), buffer.getReadPointer (0) + blockSize);
    }

    FxEngine engine;
};

template <class Handoff, class TakeUp>
Rendered render (const Patch& patch, const Steps& steps, TakeUp takeUp)
{
    Engine engine (patch);
    Handoff handoff;
    Rendered result;

    for (size_t k = 0; k < steps.size(); ++k)
    {
        for (const auto& spec : steps[k].before)
            handoff.publish (setOf<Handoff> (spec));

        const SampleSources sources = takeUp (handoff, steps[k].during);

        for (const auto& spec : steps[k].afterTakeUp)
            handoff.publish (setOf<Handoff> (spec));

        handoff.collect();
        result.used.push_back (sources);
        engine.block (sources, k == 0, result.left);
    }

    return result;
}

inline std::vector<float> renderReference (const Patch& patch, const std::vector<const SampleData*>& slot0PerBlock)
{
    Engine engine (patch);
    std::vector<float> out;

    for (size_t k = 0; k < slot0PerBlock.size(); ++k)
    {
        SampleSources sources;
        sources[0].raw = slot0PerBlock[k];
        engine.block (sources, k == 0, out);
    }

    return out;
}

inline std::vector<const SampleData*> slot0Of (const Rendered& rendered)
{
    std::vector<const SampleData*> slot0;

    for (const auto& sources : rendered.used)
        slot0.push_back (sources[0].raw);

    return slot0;
}

inline float peakOfBlocks (const std::vector<float>& audio, int from, int to)
{
    float peak = 0.0f;

    for (int n = from * blockSize; n < to * blockSize; ++n)
        peak = std::max (peak, std::abs (audio[(size_t) n]));

    return peak;
}

/** `count` sets that change only slot 1 (as another slot's load or stretch result would). */
inline std::vector<Spec> otherSlotChanges (const Materials& m, const SampleData::Ptr& slot0, int count)
{
    std::vector<Spec> specs;

    for (int i = 0; i < count; ++i)
        specs.push_back ({ slot0, i % 2 == 0 ? m.c : m.c2 });

    return specs;
}

/** Runs every scenario with `takeUp` and checks it. `writers` is how many sets
    are published at the moment a block takes up its set. */
template <class Handoff, class TakeUp>
void checkAll (TakeUp takeUp, int writers)
{
    const Materials m;

    SECTION ("The very first take-up meets writers: no stale reference, and the sound plays once they are done")
    {
        Steps steps (numBlocks);
        steps[0].during = otherSlotChanges (m, m.a, writers);
        const auto patch = patchFor (false);
        const auto rendered = render<Handoff> (patch, steps, takeUp);
        const auto slot0 = slot0Of (rendered);

        CHECK ((slot0[0] == nullptr || slot0[0] == m.a.get()));

        for (int k = 1; k < numBlocks; ++k)
            CHECK (slot0[(size_t) k] == m.a.get());

        CHECK (rendered.left == renderReference (patch, slot0));
        CHECK (peakOfBlocks (rendered.left, 4, numBlocks) > 0.2f);       // 0.31 at velocity 100
        CHECK (fxtest::estimateFrequency (rendered.left, 4 * blockSize, numBlocks * blockSize, 48000.0) > 295.0);
    }

    SECTION ("Another slot changes while the sample plays: no block of it is lost or shifted")
    {
        Steps steps (numBlocks);
        steps[0].before = { { m.a, {} } };

        for (int k = 20; k < 26; ++k)
            steps[(size_t) k].during = otherSlotChanges (m, m.a, writers);

        const auto patch = patchFor (false);
        const auto rendered = render<Handoff> (patch, steps, takeUp);
        CHECK (rendered.left == renderReference (patch, std::vector<const SampleData*> (numBlocks, m.a.get())));
    }

    for (const bool natural : { false, true })
        for (const int replaced : { 0, 1 })     // 0: Clear, 1: another state with sample B
        {
            const auto after = replaced == 0 ? SampleData::Ptr() : m.b;
            DYNAMIC_SECTION ((replaced == 0 ? "A is cleared" : "a state with B is restored") << (natural ? ", Natural tail" : ", Strict")
                             << ", done before the next block, then other slots change at the take-up: A is not played again")
            {
                for (const int contendedBlocks : { 1, 4 })
                {
                    CAPTURE (contendedBlocks);
                    Steps steps (numBlocks);
                    steps[0].before = { { m.a, {} } };
                    steps[changeBlock].before = { { after, {} } };

                    for (int k = changeBlock; k < changeBlock + contendedBlocks; ++k)
                        steps[(size_t) k].during = otherSlotChanges (m, after, writers);

                    const auto patch = patchFor (natural);
                    const auto rendered = render<Handoff> (patch, steps, takeUp);
                    const auto slot0 = slot0Of (rendered);

                    for (int k = changeBlock; k < numBlocks; ++k)
                    {
                        CAPTURE (k);
                        CHECK (slot0[(size_t) k] == after.get());
                    }

                    // The reference: A up to the change, then what replaced it. A
                    // Natural tail of what A played before is in the reference too.
                    std::vector<const SampleData*> expected (numBlocks, after.get());
                    std::fill (expected.begin(), expected.begin() + changeBlock, m.a.get());
                    CHECK (rendered.left == renderReference (patch, expected));
                }
            }
        }

    SECTION ("A Clear while a block is being rendered with A: that block keeps A (nothing is taken back), the next does not")
    {
        Steps steps (numBlocks);
        steps[0].before = { { m.a, {} } };
        steps[changeBlock].afterTakeUp = { { {}, {} } };
        steps[changeBlock + 1].during = otherSlotChanges (m, {}, writers);

        const auto patch = patchFor (false);
        const auto rendered = render<Handoff> (patch, steps, takeUp);
        const auto slot0 = slot0Of (rendered);
        CHECK (slot0[changeBlock] == m.a.get());
        CHECK (slot0[changeBlock + 1] == nullptr);

        std::vector<const SampleData*> expected (numBlocks, nullptr);
        std::fill (expected.begin(), expected.begin() + changeBlock + 1, m.a.get());
        CHECK (rendered.left == renderReference (patch, expected));
        CHECK (peakOfBlocks (rendered.left, changeBlock, changeBlock + 1) > 0.2f);       // 0.31 at velocity 100
        CHECK (peakOfBlocks (rendered.left, changeBlock + 2, numBlocks) == 0.0f);
    }
}
} // namespace handoffscenario
