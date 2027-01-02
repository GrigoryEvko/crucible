// The pop of a batch of ops from the trace ring into new columns (crucible/TraceRing.h).  The drain
// stage calls it one time for each batch, so each unit that uses the ring holds only its call.

#include <crucible/TraceRing.h>
#include <crucible/Types.h>
#include <fixy/Core.h>
#include <foundation/Platform.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace crucible {

::fixy::Result<TraceRing::OpColumns, ::fixy::AllocError>
TraceRing::try_pop_columns(Consumer& consumer, ::foundation::effects::Alloc allocation, ParkEntries most) noexcept
    CRUCIBLE_NO_THREAD_SAFETY {
    TraceRing& ring = *consumer.owner_;
    uint64_t const tail = consumer.state_.own_tail.get();
    uint64_t const count = ::fixy::min(ring.head_.get() - tail, uint64_t{most.raw()});
    if (count == 0) return OpColumns{};
    Slots const& slots = *ring.slots_;
    // The slot of a counter, as mask_slot_ gives it.  The check folds away, and with it GCC 16 keeps the
    // counter in a register of each copy loop.  With the mask alone, three of the five loops add the tail
    // and the row again for each op.
    static constexpr auto slot_of = [](uint64_t counter) noexcept {
        return RingSlot::check(counter & MASK).expect("a masked counter of the ring is below CAPACITY");
    };
    CRUCIBLE_TRY(ops,
                 ::fixy::try_mint_heap_columns(
                     allocation, ::fixy::ElementCount{count},
                     [&slots, tail](std::size_t row) noexcept { return slots.entries.copy_at(slot_of(tail + row)); },
                     [&slots, tail](std::size_t row) noexcept { return slots.meta_starts.at(slot_of(tail + row)); },
                     [&slots, tail](std::size_t row) noexcept { return slots.scope_hashes.at(slot_of(tail + row)); },
                     [&slots, tail](std::size_t row) noexcept { return slots.callsite_hashes.at(slot_of(tail + row)); },
                     [&slots, tail](std::size_t row) noexcept { return slots.depths.at(slot_of(tail + row)); }));
    // The release of the tail follows the last copy, so the producer
    // writes no slot that a column still reads.
    ring.tail_.advance_sole_writer_by_wide_step(prove_tail_writer_(), consumer.state_.own_tail,
                                                ::fixy::WideStep<CAPACITY>::check_within_bound(count));
    return OpColumns{std::move(ops)};
}

}  // namespace crucible
