#pragma once

// The table of the handles of the Vigils of the vessel.
//
// A C caller names a Vigil by a handle: a word of 64 bits that crucible_create
// gives (CrucibleHandle of vessel_api.h).  The handle is outside data, so each
// C entry checks it here, and a handle that names no live Vigil gives a
// refusal, never an end of the process.  A destroyed, a forged and a zero
// handle give stale.  A call on a thread that does not hold the Vigil gives
// wrong_thread.
//
// vigil_slots.h holds the classes of the table and the lookup of one op, which
// each recording kernel inlines.  This header states the protocol of a slot and
// holds the body of each cold door.
//
// The word
//   Bits 0 to 5 hold the index of a slot, bits 32 to 63 hold the generation of
//   the Vigil in its slot, and each other bit is zero.  The generation of a
//   Vigil is a live generation of foundation/core/Generation.h: an odd word,
//   1 for the first Vigil of a slot and 2 more for each next one.  So the word
//   0 names no Vigil.  The end of a Vigil ends the generation of its slot, so
//   the word of an ended Vigil never names the next Vigil of its slot.
//
// Retired slots
//   A wrap of the generation would let the word of a Vigil of long ago name a
//   new Vigil.  So a slot retires after 2^31 - 1 Vigils: it holds the retired
//   generation, the largest even word, and it takes no Vigil again.  A table
//   whose slots all retired gives full for each create.
//
// The slot
//   A slot holds five atomic words: the word of its live Vigil (live, 0 when
//   the slot is free), the thread that holds the slot (holder, a
//   ThreadClaimCell of foundation/effects/ThreadClaim.h), the generation of
//   the slot, the owner of the Vigil (owner), and the address of its recorder
//   (recorder).  The generation is the free
//   generation that the next Vigil starts from, also while that Vigil lives,
//   or the retired generation.  It never holds a live generation, and no
//   reader takes "live" from it: live is the one word that a reader of a
//   handle trusts.  The owner is the bits of a BoxWord of the slot, in the
//   form of its BoxCell: the Vigil belongs to the foreign caller of the
//   handle, and the rule process-wide-state refuses each static object whose
//   type reaches a Vigil, because each thread reaches a static.  So the owner
//   keeps no type, and the opt-out regions of the foreign ABI below turn it
//   into a BoxCell and back.  The recorder is the address of the VigilRecorder
//   of that Vigil as bits, for the same reason.  The protocol of the slot, and
//   no type, makes each use of the two safe (the threads, the orders and the end
//   below).  The
//   words are trivially destructible, so no Vigil ends at the exit of the
//   process.  A Vigil that no C caller destroys stays, as before the table.
//
// The open of the cell
//   A copy of the cell of a slot names the Vigil too, so the table opens only
//   the cell that withdraw took out of the slot, and no copy of that cell
//   stays in the slot (the end of a Vigil below).  The borrow of the Vigil
//   reads a copy of the cell through the unchecked borrow of the cell, which
//   opens no word.
//
// The lend of a Vigil
//   No public door gives a Ref of a Vigil or of its recorder, because nothing
//   would tie the Ref to the slot, and a withdraw ends the Vigil.  A door lends
//   the object to a body for one call:
//     with_held_vigil(handle, body, refused)
//                        a C entry
//     with_foreign_held_vigil(handle, body, refused)
//                        a C entry whose body holds the records of its caller or
//                        tensors
//     with_recorder(thread, body, otherwise)
//                        the record of one op
//   withdraw and release take the handle, so no caller keeps the proof of a hold.
//   The gates of with_held_vigil refuse a body that gives a borrow of the Vigil
//   back or stores one.  with_foreign_held_vigil refuses only the first of the two.
//   with_recorder refuses only a result whose type names a part of the Vigil
//   (vigil_slots.h says why).
//
//   No type sees a body that reaches withdraw with the same handle.  Code of
//   Python does that when it ends its session inside of an op or of a replay.
//   The record of an op holds an open nest, so withdraw gives busy there.  The
//   replay of a forward opens no nest, so the Vigil ends inside of it.  Thus a body
//   that runs code of Python with no open nest reads the Vigil only before that
//   code.
//
// The threads
//   The thread that holds a slot is the one thread that reads its Vigil
//   through the table.  The create claims the slot for the thread of the
//   create.  Each other door claims a free slot for its caller, and a slot that
//   another thread holds gives wrong_thread.  So a thread that does not hold a
//   slot never reads the memory of its Vigil, and only the holder ends the
//   Vigil.  The claim of a slot also claims the producer role of its Vigil
//   (try_claim_producer of crucible/VigilRecorder.h), and a release gives up
//   the two.  So the slot and its Vigil have one holder.  A claim of the
//   producer role that another thread holds, also through another Vigil, gives
//   wrong_thread too.
//
// The orders of the memory
//   - publish writes the owner and the recorder, and then stores the word of
//     the handle into live with release order.  Each read of live has acquire
//     order, so a thread that reads the word reads the owner and the recorder
//     that publish wrote.
//   - The claim of the holder is an exchange of acquire and release order.  It
//     pairs with the release store of the last holder (release, withdraw), so
//     each write of the last holder, such as the generation of the slot,
//     happens before each access of the next holder.
//   - A thread that read the word before it claimed the slot reads live again
//     after the claim.  A withdraw between the two reads stored 0 into live
//     before it freed the holder, so the second read gives 0, and the claim
//     gives stale and frees the slot.
//
// The end of a Vigil
//   withdraw stores 0 into live with release order, then it empties the
//   recorder, takes the owner back, ends the generation of the slot and frees
//   the holder.  The store of 0 ends each use of the Ref of the owner and of
//   the recorder: no door gives the Vigil after
//   it, and the holder, the one thread that read the Vigil, ended each use
//   before the call (busy of the table).  Only then does the owner become a
//   Box again, whose end ends the Vigil.
//
// The table of the process
//   vigil_handles is one table for the process.  CRUCIBLE_PROCESS_WIDE makes it
//   one object for libcrucible_vessel.so, which makes and ends each Vigil, and
//   libcrucible_dispatch.so, which reads the handle of the TLS state of
//   PyTorch for each op and opens and closes a session.  Python loads the two
//   with RTLD_LOCAL.  Each library holds its own definition, and the two share
//   one table only through the binding STB_GNU_UNIQUE of the symbol, which the
//   dynamic loader binds to one object in the process.  That binding also
//   makes each library NODELETE, so the table lives until the process ends.
//   A build with -fno-gnu-unique, or a linker that drops the binding, gives
//   two tables, and a handle of one library is then stale in the other.
//   test_session_lifecycle.py counts the definitions of the symbol in the two
//   libraries and holds that rule.

#include "vessel_api.h"
#include "vigil_slots.h"

#include <crucible/ValidatedOp.h>
#include <crucible/Vigil.h>
#include <crucible/VigilRecorder.h>
#include <fixy/Core.h>
#include <foundation/NoObject.h>
#include <foundation/Quarantine.h>

#include <bit>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <utility>

namespace crucible::vessel {

// The code of a refusal in the C ABI.
[[nodiscard]] constexpr std::uint32_t handle_code_of(HandleRefusal refused) noexcept {
    switch (refused) {
        case HandleRefusal::stale:
            return CRUCIBLE_HANDLE_STALE;
        case HandleRefusal::wrong_thread:
            return CRUCIBLE_HANDLE_WRONG_THREAD;
        case HandleRefusal::busy:
            return CRUCIBLE_HANDLE_BUSY;
        case HandleRefusal::full:
            return CRUCIBLE_HANDLE_FULL;
        default:
            ::fixy::unreachable();
    }
}

// The word of a slot and the live generation of its Vigil.
[[nodiscard]] constexpr VigilHandle handle_of(VigilSlotIndex index, LiveVigilGeneration generation) noexcept {
    return VigilHandle{(std::uint64_t{generation.raw()} << kGenerationShift) | std::uint64_t{index.raw()}};
}

// The bits of the word of the C ABI (CrucibleHandle of vessel_api.h): the
// index of the slot in bits 0 to 5, the generation in bits 32 to 63, and each
// other bit zero.  The first Vigil of a slot has the generation 1, and the
// last one has the largest odd word below the largest word.  The ctypes test
// test_vigil_handle.py pins the same bits from Python.
static_assert(sizeof(VigilHandle) == sizeof(CrucibleHandle) && kVigilSlots == 64 && kSlotIndexMask == 63U);
static_assert(handle_of(VigilSlotIndex::check(5).expect("5 is below the count of the slots"),
                        FreeVigilGeneration{}.started())
                  .raw()
              == 0x0000000100000005ULL);
static_assert(handle_of(VigilSlotIndex::check(63).expect("63 is below the count of the slots"),
                        LiveVigilGeneration::check(0xFFFFFFFDU).expect("the largest live generation"))
                  .raw()
              == 0xFFFFFFFD0000003FULL);

// The grant tag of the key of the unchecked borrow of the cell of a slot.
struct VigilSlotBorrowGrant final {};

}  // namespace crucible::vessel

// The grant of the key of the unchecked borrow of a box cell (the hatch
// borrow_unchecked of foundation/core/Ref.h).  An explicit specialization
// names the namespace of its primary template, so this one names
// foundation::core and not the export of fixy/Core.h.  Its member is private,
// and its friend is VigilSlot, whose protocol keeps the cell in the slot while
// a Ref of the Vigil lives.  No object of the class exists.
template <>
struct foundation::core::BoxCellUncheckedBorrowKeyGrant<crucible::vessel::VigilSlotBorrowGrant> final
    : ::foundation::NoObject<BoxCellUncheckedBorrowKeyGrant<crucible::vessel::VigilSlotBorrowGrant>> {
private:
    friend class ::crucible::vessel::VigilSlot;

    [[nodiscard]] static constexpr ::fixy::BoxCellUncheckedBorrowKey make_() noexcept {
        return ::fixy::BoxCellUncheckedBorrowKey{};
    }
};

namespace crucible::vessel {

// ── The cold doors of a slot ────────────────────────────────────────────

inline VigilSlot::Owner VigilSlot::owner_of(::fixy::Box<Vigil>&& vigil) noexcept {
    const ::fixy::box_word_key<VigilSlot> key{};
    const ::fixy::BoxCell<Vigil, VigilSlot> cell = std::move(vigil).release_to_word(key).seal(key);
    // The C caller owns the Vigil through its handle.  The slot keeps the
    // cell as bits that no type ties to the Vigil, and the protocol of the
    // slot (live, holder, generation and the end of a Vigil above) is the
    // one rule of each use of them.
    CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[caller-owns-vigil]: the C caller owns the Vigil, so a static slot keeps its BoxWord as bits")
    return Owner{std::bit_cast<std::uint64_t>(cell)};
    CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
}

inline ::fixy::Box<Vigil> VigilSlot::claim(Owner&& owner) noexcept {
    const std::uint64_t bits = ::fixy::exchange(owner.bits_, std::uint64_t{0});
    // owner_of made the bits, and withdraw took them out of a slot after
    // its store of 0 into live, so no other owner, no copy in a slot and
    // no Ref of a borrow holds them (the end of a Vigil above).  So this
    // open is the one open of the cell that gives the word to a claim.
    CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[bits-owner]: the bits of an owner are the bits of a BoxWord of the slot")
    auto cell = std::bit_cast<::fixy::BoxCell<Vigil, VigilSlot>>(bits);
    CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
    const ::fixy::box_word_key<VigilSlot> key{};
    return ::fixy::claim_box(std::move(cell).open(key), key);
}

inline ::fixy::Result<VigilSlot::Held, HandleRefusal> VigilSlot::try_hold(VigilHandle handle) noexcept {
    // The word 0 names no Vigil, also for a free slot, whose live is 0.
    if (handle.raw() == 0U || live_.load_acquire() != handle.raw()) return ::fixy::err(HandleRefusal::stale);
    if (holder_.is_held_by_caller()) return Held{handle};
    if (!holder_.try_claim()) return ::fixy::err(HandleRefusal::wrong_thread);
    // The second read of live (the orders above).
    if (live_.load_acquire() != handle.raw()) {
        static_cast<void>(holder_.release());
        return ::fixy::err(HandleRefusal::stale);
    }
    if (!vigil_()->try_claim_producer()) {
        static_cast<void>(holder_.release());
        return ::fixy::err(HandleRefusal::wrong_thread);
    }
    return Held{handle};
}

inline ::fixy::Option<VigilSlot::Held> VigilSlot::try_reserve(VigilSlotIndex index) noexcept {
    if (live_.load_acquire() != 0U) return ::fixy::none;
    if (!holder_.try_claim()) return ::fixy::none;
    // A slot that a Vigil took between the two reads stays as it is.
    if (live_.load_acquire() != 0U) {
        static_cast<void>(holder_.release());
        return ::fixy::none;
    }
    return generation_of_cell_().try_free().match(
        [index](FreeVigilGeneration free) noexcept {
            return ::fixy::Option<Held>::some(Held{handle_of(index, free.started())});
        },
        [this] noexcept {
            static_cast<void>(holder_.release());
            return ::fixy::Option<Held>{::fixy::none};
        });
}

inline ::fixy::Result<VigilHandle, HandleRefusal> VigilSlot::publish(Held&& reserved, Owner&& owner) noexcept {
    owner_.store_release(::fixy::exchange(owner.bits_, std::uint64_t{0}));
    if (!vigil_()->try_claim_producer()) {
        const ::fixy::Box<Vigil> refused = claim(Owner{owner_.exchange_acq_rel(0U)});
        static_cast<void>(holder_.release());
        return ::fixy::err(HandleRefusal::wrong_thread);
    }
    VigilRecorder& recorder = *vigil_();
    CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[slot-keeps-recorder]: the C caller owns the Vigil, so a static slot keeps the address of its recorder as bits")
    recorder_.store_release(std::bit_cast<std::uint64_t>(std::addressof(recorder)));
    CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
    live_.store_release(reserved.handle().raw());
    return reserved.handle();
}

inline VigilSlot::Owner VigilSlot::withdraw(Held&& held) noexcept {
    static_cast<void>(held);
    live_.store_release(0U);
    recorder_.store_release(0U);
    Owner owner{owner_.exchange_acq_rel(0U)};
    // The slot held a Vigil, so the cell holds the free generation that
    // try_reserve started the handle of the Vigil from, and no door wrote
    // the cell since.  The holder reads own data, with no test.
    const LiveVigilGeneration ended = generation_of_cell_().free_of_own_slot().started();
    generation_.store_release(ended.ended().raw());
    static_cast<void>(holder_.release());
    return owner;
}

inline void VigilSlot::release(Held&& held) noexcept {
    static_cast<void>(held);
    static_cast<void>(holder_.release());
}

inline ::fixy::Ref<Vigil> VigilSlot::vigil_of_(Held const& held) const noexcept {
    static_cast<void>(held);
    return vigil_();
}

inline bool VigilSlot::is_free() const noexcept {
    return live_.load_acquire() == 0U && !generation_of_cell_().is_retired();
}

inline VigilSlotGeneration VigilSlot::generation_of_cell_() const noexcept {
    return VigilSlotGeneration::of_own_word(generation_.load_acquire());
}

// The cell stays in the slot, so the slot takes the Ref through the unchecked
// borrow of the cell, which opens no word.  The protocol of the slot keeps the
// cell in the slot while a Ref of it lives.
CRUCIBLE_INLINE ::fixy::Ref<Vigil> VigilSlot::vigil_() const noexcept {
    // The caller holds a live slot, so the bits are the bits of the cell
    // that publish wrote, and only withdraw on this thread takes them back
    // (the threads and the end of a Vigil above).
    CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[holder-live-slot]: the holder of a live slot borrows the Vigil of its owner bits")
    const auto cell = std::bit_cast<::fixy::BoxCell<Vigil, VigilSlot>>(owner_.load_acquire());
    CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
    return ::fixy::erase_brand(cell.borrow_unchecked(
        ::fixy::box_word_key<VigilSlot>{}, ::fixy::BoxCellUncheckedBorrowKeyGrant<VigilSlotBorrowGrant>::make_()));
}

// True when an op of the Vigil runs on the calling thread: a nest or a frame
// of its record stack is open.  The caller holds the slot, so it holds the
// producer role of the Vigil, and the mint takes its fast path.
[[nodiscard]] inline bool is_busy(Vigil& vigil) noexcept {
    const VigilFgCtx fg = vigil.mint_producer_context();
    const OpRecordStack& stack = vigil.op_record_stack(fg);
    return !stack.depth().is_top() || stack.held() != 0U;
}

// ── The cold doors of the table ─────────────────────────────────────────

template <std::size_t SlotCount>
    requires(SlotCount > 0 && SlotCount <= kVigilSlots)
VigilHandleTable<SlotCount>::VigilHandleTable(FreeVigilGeneration first) noexcept {
    for (const SlotIndex at : ::fixy::IndexRange<SlotCount>{}) {
        slots_.with_element(at, [first](VigilSlot& slot) noexcept { slot.start_at_(first); });
    }
}

template <std::size_t SlotCount>
    requires(SlotCount > 0 && SlotCount <= kVigilSlots)
bool VigilHandleTable<SlotCount>::has_free_slot() const noexcept {
    for (const SlotIndex at : ::fixy::IndexRange<SlotCount>{}) {
        if (slots_.at(at).is_free()) return true;
    }
    return false;
}

template <std::size_t SlotCount>
    requires(SlotCount > 0 && SlotCount <= kVigilSlots)
auto VigilHandleTable<SlotCount>::admit(::fixy::Box<Vigil>&& vigil) noexcept
    -> ::fixy::Result<VigilHandle, HandleRefusal> {
    using Admitted = ::fixy::Result<VigilHandle, HandleRefusal>;
    VigilSlot::Owner owner = VigilSlot::owner_of(std::move(vigil));
    return first_reserved_([this, &owner](HeldVigil&& reserved, SlotIndex at) noexcept {
               return slots_.with_element(at, [&reserved, &owner](VigilSlot& slot) noexcept {
                   return slot.publish(std::move(reserved), std::move(owner));
               });
           })
        .match([](Admitted published) noexcept { return published; },
               [&owner] noexcept {
                   const ::fixy::Box<Vigil> refused = VigilSlot::claim(std::move(owner));
                   return Admitted{::fixy::err(HandleRefusal::full)};
               });
}

template <std::size_t SlotCount>
    requires(SlotCount > 0 && SlotCount <= kVigilSlots)
auto VigilHandleTable<SlotCount>::hold_(VigilHandle handle) noexcept -> ::fixy::Result<HeldVigil, HandleRefusal> {
    return SlotIndex::check(handle.raw() & kSlotIndexMask)
        .match(
            [this, handle](SlotIndex at) noexcept {
                return slots_.with_element(at, [handle](VigilSlot& slot) noexcept { return slot.try_hold(handle); });
            },
            [] noexcept { return ::fixy::Result<HeldVigil, HandleRefusal>{::fixy::err(HandleRefusal::stale)}; });
}

template <std::size_t SlotCount>
    requires(SlotCount > 0 && SlotCount <= kVigilSlots)
auto VigilHandleTable<SlotCount>::vigil_of_(HeldVigil const& held) const noexcept -> ::fixy::Ref<Vigil> {
    return slots_.at(slot_of_(held)).vigil_of_(held);
}

template <std::size_t SlotCount>
    requires(SlotCount > 0 && SlotCount <= kVigilSlots)
template <class Body, class Refused>
auto VigilHandleTable<SlotCount>::lend_(VigilHandle handle, Body& body, Refused& refused) noexcept
    -> ::foundation::linear::lent_result_t<Body&, Vigil&> {
    return hold_(handle).match(
        [this, &body](HeldVigil held) noexcept { return ::foundation::linear::call_lent(body, *vigil_of_(held)); },
        [&refused](HandleRefusal reason) noexcept -> ::foundation::linear::lent_result_t<Body&, Vigil&> {
            return ::foundation::linear::call_lent(refused, reason);
        });
}

template <std::size_t SlotCount>
    requires(SlotCount > 0 && SlotCount <= kVigilSlots)
template <class Body, class Refused>
    requires TakesVigil<Body> && AnswersRefusal<Refused, Body>
auto VigilHandleTable<SlotCount>::with_held_vigil(VigilHandle handle, Body&& body, Refused&& refused) noexcept
    -> ::foundation::linear::lent_result_t<Body&, Vigil&> {
    return lend_(handle, body, refused);
}

template <std::size_t SlotCount>
    requires(SlotCount > 0 && SlotCount <= kVigilSlots)
template <class Body, class Refused>
    requires TakesForeignVigil<Body> && AnswersRefusal<Refused, Body>
auto VigilHandleTable<SlotCount>::with_foreign_held_vigil(VigilHandle handle, Body&& body, Refused&& refused) noexcept
    -> ::foundation::linear::lent_result_t<Body&, Vigil&> {
    return lend_(handle, body, refused);
}

template <std::size_t SlotCount>
    requires(SlotCount > 0 && SlotCount <= kVigilSlots)
auto VigilHandleTable<SlotCount>::withdraw(VigilHandle handle) noexcept
    -> ::fixy::Result<::fixy::Box<Vigil>, HandleRefusal> {
    CRUCIBLE_TRY(held, hold_(handle));
    Vigil& vigil = *vigil_of_(held);
    if (is_busy(vigil)) return ::fixy::err(HandleRefusal::busy);
    vigil.release_producer_claim();
    VigilSlot::Owner owner = slots_.with_element(
        slot_of_(held), [&held](VigilSlot& slot) noexcept { return slot.withdraw(std::move(held)); });
    return VigilSlot::claim(std::move(owner));
}

template <std::size_t SlotCount>
    requires(SlotCount > 0 && SlotCount <= kVigilSlots)
auto VigilHandleTable<SlotCount>::release(VigilHandle handle) noexcept -> ::fixy::Result<::fixy::Unit, HandleRefusal> {
    CRUCIBLE_TRY(held, hold_(handle));
    Vigil& vigil = *vigil_of_(held);
    if (is_busy(vigil)) return ::fixy::err(HandleRefusal::busy);
    vigil.release_producer_claim();
    slots_.with_element(slot_of_(held), [&held](VigilSlot& slot) noexcept { slot.release(std::move(held)); });
    return ::fixy::Unit{};
}

template <std::size_t SlotCount>
    requires(SlotCount > 0 && SlotCount <= kVigilSlots)
auto VigilHandleTable<SlotCount>::claim_recorder_(VigilHandle handle) noexcept
    -> ::fixy::Option<::fixy::Ref<VigilRecorder>> {
    // Only a live Vigil refuses with wrong_thread, and then the op is the op of a foreign thread.
    const bool is_foreign =
        hold_(handle).match([](HeldVigil) noexcept { return false; },
                            [](HandleRefusal refused) noexcept { return refused == HandleRefusal::wrong_thread; });
    if (is_foreign)
        for (SlotIndex const at : SlotIndex::check(handle.raw() & kSlotIndexMask))
            foreign_ops_.with_element(at, [handle](ForeignOpCount& ops) noexcept { ops.add(handle); });
    return held_recorder_(handle);
}

template <std::size_t SlotCount>
    requires(SlotCount > 0 && SlotCount <= kVigilSlots)
template <class Body, class Otherwise>
    requires TakesRecorder<Body, Otherwise>
decltype(auto) VigilHandleTable<SlotCount>::with_recorder(VigilHandle handle, Body&& body, Otherwise&& otherwise) {
    ::fixy::Option<::fixy::Ref<VigilRecorder>> held = held_recorder_(handle);
    if (held.is_none()) held = claim_recorder_(handle);
    CRUCIBLE_LET_ELSE(recorder, std::move(held), static_cast<Otherwise&&>(otherwise)());
    return static_cast<Body&&>(body)(*recorder);
}

template <std::size_t SlotCount>
    requires(SlotCount > 0 && SlotCount <= kVigilSlots)
template <class Body>
::fixy::Option<::fixy::Result<VigilHandle, HandleRefusal>>
VigilHandleTable<SlotCount>::first_reserved_(Body const& body) noexcept {
    using Given = ::fixy::Option<::fixy::Result<VigilHandle, HandleRefusal>>;
    for (const SlotIndex at : ::fixy::IndexRange<SlotCount>{}) {
        Given given =
            slots_.with_element(at, [at](VigilSlot& slot) noexcept { return slot.try_reserve(at); })
                .match([&body, at](HeldVigil reserved) noexcept { return Given::some(body(std::move(reserved), at)); },
                       [] noexcept { return Given{::fixy::none}; });
        if (given.is_some()) return given;
    }
    return ::fixy::none;
}

template <std::size_t SlotCount>
    requires(SlotCount > 0 && SlotCount <= kVigilSlots)
constexpr VigilHandleTable<SlotCount>::SlotIndex VigilHandleTable<SlotCount>::slot_of_(HeldVigil const& held) noexcept {
    return SlotIndex::check(held.handle().raw() & kSlotIndexMask)
        .expect("a proof names a slot of the table that made it");
}

// The answer of a C entry for a refusal of a lend: the CRUCIBLE_HANDLE_* status of it.
inline constexpr auto answer_refusal = [](HandleRefusal refused) static noexcept { return handle_code_of(refused); };

}  // namespace crucible::vessel
