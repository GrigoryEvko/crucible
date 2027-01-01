#pragma once

// Slots of one owner thread, whose content a second thread can recall while the owner
// stands still.
//
//   RecallSlots<T, Count, Light, Spread>
//                       Count slots, each empty or with one T, behind a gate of
//                       foundation/core/RecallGate.h, which states the protocol, the
//                       fence and the limits
//
// Doors of the owner
//   take(slot)          the value of the slot, which is then empty, or no value for
//                       an empty slot
//   put(slot, value)    puts value into an empty slot and gives no value.  A full
//                       slot gives value back
//                       During a recall both doors find a closed gate: a take gives
//                       no value, and a put gives its value back
// Door of a filler, a second thread that hands values to the owner
//   try_fill(slot, value)
//                       puts value into an empty slot.  False for a full one
// Door of the recall
//   recall(barrier, body)
//                       takes the value of each full slot, and gives the slot and
//                       the value to body.  False when the owner is in a door, or
//                       when another recall runs, and then each slot stays
// Each thread
//   look(slot)          the value of the slot now, which the owner can take at the
//                       same time
//   ask(slot)           asks the cache for the line of the slot
// A child of fork()
//   open_after_fork()   opens the gate.  A slot that a lost thread emptied stays empty,
//                       and its value is lost with that thread
//
// Why
//   The owner uses its slots on its hot path.  Each door of the owner is two loads and
//   three stores, with no locked instruction.
//
//   HandoffSlot of foundation/core/HandoffSlot.h is a different slot: any thread can
//   take from it at any time, so each of its takes is a compare-and-swap.
//
// Fillers
//   A slot has one thread that fills it: the owner with put, or a second thread with
//   try_fill.  That second thread is the one that recalls, or it runs under the same
//   lock, so no fill runs beside a recall.  The two doors of one object must not mix.
//   A filler goes past the gate, so the slots are atomic.
//
// Orders
//   Each store of a slot is a release and each load is an acquire.  So what happened
//   before a put or a fill happened before the first use of the value after its take or
//   its recall.
//
// Spread
//   together            the slots and the marks of the gate stand side by side: the
//                       slots of an owner that fills them itself
//   a_line_each         each slot and each mark has a cache line of its own, for slots
//                       that a second thread fills.  Then a fill takes only the line
//                       of its own slot from the owner

#include <foundation/Linear.h>
#include <foundation/Pinned.h>
#include <foundation/Platform.h>
#include <foundation/Transfer.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Index.h>
#include <foundation/core/RecallGate.h>
#include <foundation/core/Ref.h>

#include <cstddef>

namespace foundation::core {

template <class T, std::size_t Count, RecallLight Light = CompilerBarrier, SlotSpread Spread = SlotSpread::together>
    requires AtomicValue<Option<T>> && IndexCount<Count>
class[[= ::foundation::transfer::payload_cell{}]] RecallSlots final
    : public ::foundation::Pinned<RecallSlots<T, Count, Light, Spread>> {
public:
    using value_type = T;
    using Slot = Index<Count>;
    static constexpr std::size_t slot_count = Count;

    constexpr RecallSlots() noexcept = default;

    // Complexity of each door of the owner: two loads and three stores.  A take usually
    // finds a value, and a put an empty slot, so that path has no taken branch.
    [[nodiscard]] CRUCIBLE_INLINE Option<T> take(Slot slot) noexcept {
        Option<T> held{};
        static_cast<void>(gate_.own([this, slot, &held]() noexcept {
            held = look(slot);
            if (held.is_some()) [[likely]]
                store_(slot, Option<T>{});
        }));
        return held;
    }
    [[nodiscard]] CRUCIBLE_INLINE Option<T> put(Slot slot, T value) noexcept {
        Option<T> refused = Option<T>::some(value);
        static_cast<void>(gate_.own([this, slot, value, &refused]() noexcept {
            if (look(slot).is_some()) [[unlikely]]
                return;
            store_(slot, Option<T>::some(value));
            refused = Option<T>{};
        }));
        return refused;
    }

    [[nodiscard]] bool try_fill(Slot slot, T value) noexcept {
        if (look(slot).is_some()) return false;
        store_(slot, Option<T>::some(value));
        return true;
    }

    // Complexity: one barrier, one exchange, and one load and one store for each slot.
    template <class Barrier, class Body>
        requires RecallBarrier<Barrier, RecallGate<Light, Spread>>
              && ::foundation::linear::LentNothrowCall<Body&, Slot, T>
    [[nodiscard]] bool recall(Barrier const& barrier, Body&& body) noexcept {
        ::foundation::linear::lend_kept(body);
        return gate_.recall(barrier, [this, &body]() noexcept {
            for (Slot const slot : IndexRange<Count>{}) {
                Option<T> held = look(slot);
                if (held.is_none()) continue;
                store_(slot, Option<T>{});
                ::foundation::linear::call_lent(body, slot, static_cast<Option<T>&&>(held).expect("the test above"));
            }
        });
    }

    [[nodiscard]] CRUCIBLE_INLINE Option<T> look(Slot slot) const noexcept {
        return slots_[slot.raw()].value.load_acquire();
    }
    CRUCIBLE_INLINE void ask(Slot slot) const noexcept { prefetch<PrefetchAccess::read, 3>(slots_[slot.raw()]); }

    void open_after_fork() noexcept { gate_.open_after_fork(); }

private:
    CRUCIBLE_INLINE void store_(Slot slot, Option<T> value) noexcept { slots_[slot.raw()].value.store_release(value); }

    detail::SpreadCell<Option<T>, Spread> slots_[Count]{};
    RecallGate<Light, Spread> gate_{};
};

}  // namespace foundation::core
