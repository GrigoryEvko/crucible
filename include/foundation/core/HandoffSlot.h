#pragma once

// A slot that one filler fills with a value that moves, and that each thread
// can take: the handoff of an owner, such as a span of huge pages, from a
// broker to the thread that needs it.
//
//   slot.fill(proof, value)   moves value into an empty slot and gives no
//                             value.  A slot that is not empty keeps its own
//                             value and gives value back
//   slot.take()               moves the value out of a full slot and empties
//                             it, from any thread.  No value for a slot that
//                             is not full
//   slot.is_full()            true when the slot holds a value, with acquire
//                             order
//   slot.take_held(key, body) the take of a test: it calls body while the
//                             slot still holds the state taking
//
// State
//   One word holds the state of the slot: empty, full or taking.  Only the
//   filler moves the word from empty to full, with a release store after it
//   built the value, so a taker that reads full reads the value.  A taker
//   claims the value with one compare-and-swap from full to taking, so two
//   takers never take one value.  The taker then moves the value out, ends
//   it in the slot, and stores empty with release.  The filler builds its
//   next value only after it read empty with acquire, so it never writes the
//   storage while a taker reads it.  The fill is a load and a store, with no
//   locked instruction, because no other thread moves the word from empty.
//
//   The fill takes the proof of the one writer of Owner and Role
//   (foundation/SoleWriterProof.h), as the cell of one filler of
//   foundation/core/Atomic.h does.
//
//   The taker and the end read the value through a laundered cast of the
//   storage, as ReservedRing and BumpArena do.  The state word full proves
//   that a fill built a value there with placement new.  The slot keeps no
//   pointer to its value, so the place check of the quarantine plugin reads
//   no object behind a member that a take can move.
//
// Zero
//   The word of empty is zero, and the storage of an empty slot holds no
//   value.  So a slot whose bytes read zero holds no value, such as a slot in
//   a child of fork() that reads a region of MADV_WIPEONFORK
//   (foundation/os/WipeOnForkBox.h).  The value that the parent held stays
//   in no slot of the child, and the child never ends it.
//
// End
//   The end of a full slot ends its value.  A taker in the middle of its take
//   holds the slot, so the owner of the slot ends it only when no thread
//   takes from it.
//
// Held take
//   A taker can lose its CPU between its compare-and-swap and its store of
//   empty, and the slot then reads neither empty nor full for that time.  A
//   filler must not take such a slot for a free one.  take_held lets a test
//   hold that state: it takes as take does, and it calls its body before the
//   store of empty.  It takes a HeldTakeKey, which only the door of a test
//   makes (HeldTakeDoor), so no other code holds a slot.

#include <foundation/ByteSeal.h>
#include <foundation/Linear.h>
#include <foundation/Pinned.h>
#include <foundation/SoleWriterProof.h>
#include <foundation/Transfer.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Choice.h>

#include <cstdint>
#include <new>
#include <type_traits>
#include <utility>

namespace foundation::core {

// The state of a slot (state).
enum class HandoffState : std::uint32_t {
    empty = 0,
    full = 1,
    taking = 2,
};

// The door of a test to a held take (held take).  This header declares it,
// and fixy/concurrent/HugePageBroker.h defines it, where its one friend makes
// a key only for a context that owns Test.
class HeldTakeDoor;

// The key of a held take (held take).  Only HeldTakeDoor makes one, and no
// copy of bytes builds one.
class HeldTakeKey final {
    friend class HeldTakeDoor;

    constexpr HeldTakeKey() noexcept = default;

    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

// A value that a slot hands: an object that moves and ends with no throw.
template <class T>
concept HandoffValue = std::is_object_v<T> && !std::is_const_v<T> && std::is_nothrow_move_constructible_v<T>
                    && std::is_nothrow_destructible_v<T>;

// The slot of one filler and many takers of a value that moves (the slot).
// It hands each value from the filler to one taker, so it is a cell of its
// payload (foundation/Transfer.h).
template <HandoffValue T, class Owner, class Role>
class[[= ::foundation::transfer::payload_cell{}]] HandoffSlot final
    : ::foundation::Pinned<HandoffSlot<T, Owner, Role>> {
public:
    using value_type = T;
    using proof_type = ::foundation::SoleWriterProof<Owner, Role>;

    constexpr HandoffSlot() noexcept = default;

    // A slot in a constant evaluation is never filled, so its end there ends
    // nothing, and the zero image of a class of slots evaluates.
    constexpr ~HandoffSlot() {
        if consteval {
            return;
        }
        if (state_.load_acquire() == HandoffState::full) value_()->~T();
    }

    // Moves value into an empty slot, with a release store of full, and gives
    // no value.  A slot that is not empty keeps its value and gives value
    // back (state).
    [[nodiscard]] Option<T> fill(proof_type const& /*proof*/, T&& value) noexcept {
        static_assert(::foundation::linear::HoldsNoLinearValue<T>,
                      "HandoffSlot: a full slot ends its value with no consume, so a linear value would be lost: give "
                      "it to the other thread through a channel or a join");
        if (state_.load_acquire() != HandoffState::empty) return Option<T>::some(static_cast<T&&>(value));
        ::new(static_cast<void*>(storage_)) T(static_cast<T&&>(value));
        state_.store_release(HandoffState::full);
        return Option<T>{};
    }

    // Moves the value out of a full slot and empties the slot, from any
    // thread.  No value for a slot that is empty or that another taker takes
    // from (state).
    [[nodiscard]] Option<T> take() noexcept {
        if (state_.cas_acq_rel(HandoffState::full, HandoffState::taking).is_err()) return Option<T>{};
        T* const held = value_();
        Option<T> taken = Option<T>::some(static_cast<T&&>(*held));
        held->~T();
        state_.store_release(HandoffState::empty);
        return taken;
    }

    // The take of a test (held take): moves the value out of a full slot,
    // calls body while the slot still holds the state taking, and then
    // empties the slot.  No value and no call of body for a slot that is not
    // full.  body holds no linear value by value.
    template <class Body>
        requires ::foundation::linear::LentNothrowCall<Body&>
    [[nodiscard]] Option<T> take_held(HeldTakeKey const& /*key*/, Body&& body) noexcept {
        ::foundation::linear::lend_kept(body);
        if (state_.cas_acq_rel(HandoffState::full, HandoffState::taking).is_err()) return Option<T>{};
        T* const held = value_();
        Option<T> taken = Option<T>::some(static_cast<T&&>(*held));
        held->~T();
        ::foundation::linear::call_lent(body);
        state_.store_release(HandoffState::empty);
        return taken;
    }

    // True when the slot holds a value, with acquire order.  The test reads
    // the state word and no value, so it is a state test of the rule
    // view-escape: a test after a take reads no value that the take moved.
    [[= ::foundation::linear::tests_full{}]] [[nodiscard]] bool is_full() const noexcept {
        return state_.load_acquire() == HandoffState::full;
    }

private:
    // The value of a full slot: the object that the last fill built in the
    // storage with placement new.  Only a holder of the state full, or of the
    // claim taking, calls it.
    [[nodiscard]] T* value_() noexcept { return __builtin_launder(static_cast<T*>(static_cast<void*>(storage_))); }

    Atomic<HandoffState> state_{};
    alignas(T) unsigned char storage_[sizeof(T)]{};
};

}  // namespace foundation::core
