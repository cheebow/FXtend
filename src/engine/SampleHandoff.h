#pragma once

#include "SampleData.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <vector>

namespace fxtend
{

/** Hands the sample audio of every slot over to the audio thread. The audio
    thread takes up the newest set at the start of a block with one atomic
    exchange: it never waits or retries, never frees anything and never
    touches a reference count.

    Writers (any thread but the audio thread) publish a whole new set: the
    pointers the engine reads, and the references that keep that audio alive.
    It goes into `slot`, marked as new.

    When the audio thread finds a new set there, it exchanges it for the set
    it has been using, which it is done with: the slot then holds that old
    set, unmarked. So whatever a writer or collect() takes out of the slot is
    either a set the audio thread never took up, or one it has handed back -
    never the one it is using (`kept`, which only the audio thread sees).
    Those sets are freed by collect(), outside the writers' lock.

    Consequences:
      - A set published before a block starts is the one that block plays (or
        a newer one). A set that has been replaced - a cleared sample, the
        sound before a restored state - is never taken up again.
      - A set replaced while a block is being rendered stays in use until the
        block ends; the next block takes up the newest.
      - The layers compare a block's pointers with those of the block before.
        At a take-up the set handed back and the new one are both alive, so
        two different pieces of audio there never share an address.

    Destroy only when the audio thread no longer calls acquire(). */
class SampleHandoff
{
public:
    struct Set
    {
        SampleSources sources;
        std::array<SampleData::Ptr, numSampleLayers * 2> keep;     // the owners of the audio in `sources`
    };

    static_assert (alignof (Set) >= 2, "the lowest bit of the pointer marks a new set");
    static_assert (std::atomic<std::uintptr_t>::is_always_lock_free);

    SampleHandoff() = default;
    SampleHandoff (const SampleHandoff&) = delete;
    SampleHandoff& operator= (const SampleHandoff&) = delete;

    ~SampleHandoff()
    {
        delete pointerOf (slot.load (std::memory_order_acquire));
        delete kept;
    }

    // ---- Not the audio thread --------------------------------------------

    /** Makes `set` the one the audio thread takes up at its next block. */
    void publish (std::unique_ptr<Set> set)
    {
        const auto taken = slot.exchange (reinterpret_cast<std::uintptr_t> (set.release()) | newMark, std::memory_order_acq_rel);
        retire (pointerOf (taken));
    }

    /** Frees the sets that are no longer used: those replaced before the audio
        thread took them up, and those it has handed back. */
    void collect()
    {
        // A set the audio thread handed back may wait in the slot: take it out
        // unless a writer has put a new one there in the meantime.
        auto value = slot.load (std::memory_order_acquire);

        if (value != 0 && (value & newMark) == 0 && slot.compare_exchange_strong (value, 0, std::memory_order_acq_rel))
            retire (pointerOf (value));

        std::vector<std::unique_ptr<Set>> freed;

        {
            const std::lock_guard<std::mutex> lock (mutex);
            freed.swap (retired);
        }
    }

    // ---- The audio thread (one) ------------------------------------------

    /** The sources for this block. Valid until the next call. */
    const SampleSources& acquire() noexcept
    {
        if ((slot.load (std::memory_order_acquire) & newMark) != 0)
        {
            // Only this thread takes the mark away, so what comes out is new.
            Set* const fetched = pointerOf (slot.exchange (reinterpret_cast<std::uintptr_t> (kept), std::memory_order_acq_rel));
            kept = fetched;
        }

        return kept != nullptr ? kept->sources : none;
    }

private:
    static constexpr std::uintptr_t newMark = 1;
    static constexpr SampleSources none {};

    static Set* pointerOf (std::uintptr_t value) noexcept { return reinterpret_cast<Set*> (value & ~newMark); }

    void retire (Set* set)
    {
        if (set == nullptr)
            return;

        const std::lock_guard<std::mutex> lock (mutex);
        retired.emplace_back (set);
    }

    std::atomic<std::uintptr_t> slot { 0 };    // a new set (marked), a set handed back, or nothing
    Set* kept = nullptr;                        // audio thread only: the set in use

    std::mutex mutex;                           // `retired`; the audio thread never takes it
    std::vector<std::unique_ptr<Set>> retired;
};

} // namespace fxtend
