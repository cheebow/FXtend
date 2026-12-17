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
    thread always gets the newest set, without waiting; it never frees
    anything and never touches a reference count.

    Writers (any thread but the audio thread) publish a whole new set: the
    pointers the engine reads, and the references that keep that audio alive.
    The set it replaces is retired, and collect() frees it once the audio
    thread is known not to be using it.

    How that is known (hazard pointers): the audio thread writes the set it is
    about to use to `candidate`, then reads `current` again. Only if the set is
    still current does it use it; it then writes it to `inUse` as well, where
    it stays until the audio thread has confirmed the next block's set. A
    writer takes a set out of `current` before collect() reads the two, and
    all of these accesses are sequentially consistent, so a retired set found
    in neither can no longer be taken up. The audio thread retries only when a
    set is published at that very moment. After eight retries in a row it
    keeps the set of its last block (still protected by `inUse`); that is
    never older than a set it has already played.

    A layer compares the pointers of a block with those of the block before.
    The audio of a retired set is freed only once the audio thread is on a
    newer set, so its address cannot be reused while a layer still holds it.

    Destroy only when the audio thread no longer calls acquire(). */
class SampleHandoff
{
public:
    struct Set
    {
        SampleSources sources;
        std::array<SampleData::Ptr, numSampleLayers * 2> keep;     // the owners of the audio in `sources`
    };

    SampleHandoff() = default;
    ~SampleHandoff() = default;
    SampleHandoff (const SampleHandoff&) = delete;
    SampleHandoff& operator= (const SampleHandoff&) = delete;

    // ---- Not the audio thread --------------------------------------------

    /** Makes `set` the one the audio thread gets from its next acquire() on. */
    void publish (std::unique_ptr<Set> set)
    {
        const std::lock_guard<std::mutex> lock (mutex);
        current.store (set.get(), std::memory_order_seq_cst);

        if (owned != nullptr)
            retired.push_back (std::move (owned));

        owned = std::move (set);
    }

    /** Frees the retired sets the audio thread cannot be using any more. The
        audio is freed after the lock is let go. */
    void collect()
    {
        std::vector<std::unique_ptr<Set>> freed;

        {
            const std::lock_guard<std::mutex> lock (mutex);
            const Set* const announced = candidate.load (std::memory_order_seq_cst);
            const Set* const used = inUse.load (std::memory_order_seq_cst);

            for (auto& set : retired)
                if (set.get() != announced && set.get() != used)
                    freed.push_back (std::move (set));

            std::erase (retired, nullptr);
        }
    }

    /** Sets acquire() gave up on in favour of the last block's (diagnostics, tests). */
    std::uint64_t contention() const noexcept { return contended.load (std::memory_order_relaxed); }

    // ---- The audio thread (one) ------------------------------------------

    /** The sources for this block. Valid until the next call. */
    const SampleSources& acquire() noexcept
    {
        const Set* set = current.load (std::memory_order_seq_cst);

        for (int attempt = 0; attempt < 8; ++attempt)
        {
            candidate.store (set, std::memory_order_seq_cst);
            const Set* const again = current.load (std::memory_order_seq_cst);

            if (again == set)
            {
                inUse.store (set, std::memory_order_seq_cst);
                lastSet = set;
                return set != nullptr ? set->sources : none;
            }

            set = again;
        }

        contended.fetch_add (1, std::memory_order_relaxed);
        return lastSet != nullptr ? lastSet->sources : none;
    }

private:
    static constexpr SampleSources none {};

    std::atomic<const Set*> current { nullptr };
    std::atomic<const Set*> candidate { nullptr }, inUse { nullptr };
    std::atomic<std::uint64_t> contended { 0 };
    const Set* lastSet = nullptr;               // audio thread only

    std::mutex mutex;                           // writers; the audio thread never takes it
    std::unique_ptr<Set> owned;                 // the current set
    std::vector<std::unique_ptr<Set>> retired;

    static_assert (std::atomic<const Set*>::is_always_lock_free);
};

} // namespace fxtend
