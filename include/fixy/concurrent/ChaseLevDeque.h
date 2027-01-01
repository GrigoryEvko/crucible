#pragma once

// Single-owner, multi-thief lock-free work-stealing deque.  The owner
// pushes and pops at the bottom, which is LIFO and takes no CAS on the
// common path.  Thieves take from the top, so they contend with each
// other and with the owner only over the last element.
//
// That last element is the whole difficulty.  Without sequential
// consistency at two points, store-buffer reordering lets the owner and
// a thief both observe the pre-decrement state, both return the same
// item, and one item is lost.  The two points are:
//
//   1. In pop_bottom, after the owner decrements bottom.  The fence
//      orders that store globally ahead of the following load of top,
//      so a thief that already read top loses the CAS below.
//   2. In steal_top, between the load of top and the load of bottom.
//      The fence stops the bottom load from moving ahead of the top
//      load, where it would miss the owner's claim.
//
// Both CAS sites on top are seq_cst on success, so the total order
// admits exactly one winner.
//
// Orders of a cell
//   After a steal of item t, the owner stores item t + Capacity in the same
//   cell.  The thief of item t must not read that later item.  Two pairs of
//   orders each forbid it, and one pair is enough:
//     - the acquire load of top in a push, with the release half of the CAS
//       of a steal
//     - the release store of the cell in a push, with the acquire load of the
//       cell in a steal
//   With one half of each pair, or with less, the rules of C++ let the thief
//   read the later item and then win its CAS.  Such a run needs load buffering:
//   the load of the cell takes its value after the CAS of the same thread.
//   x86-64 has none, and the memory model of aarch64 permits it.  The model
//   checker of test/model/ has none either, so no test there can show such a
//   run.  So a person who relaxes one of the four orders keeps the other pair
//   whole.
//
// Steals
//   A steal gives a Steal: its item, or one of two misses.  StealEmpty says
//   that the deque held no item.  StealRetry says that the owner or another
//   thief won the item of a lost CAS, so the victim can still hold work, and
//   the thief tries it again before it looks at another victim or sleeps.  A
//   lost CAS never gives StealEmpty.  These are the three ends of Steal of
//   crossbeam-deque (StealResult).
//
// No batch steal
//   pop_bottom takes a cell with no CAS while it sees more than one item, and
//   that holds only while each thief moves top by one.  So one CAS for n
//   items is not safe here, and a batch takes a fence and a CAS for each
//   item, as the steal of a LIFO worker of crossbeam-deque does.  That batch
//   drains faster than the single steal only with two to four thieves, and
//   slower from eight thieves up, so the deque gives only the single steal.
//   The drain rows of bench/bench_chase_lev_deque.cpp measure the single
//   steal.
//
// Full push
//   push_bottom gives the item back in a DequeFull when the deque holds
//   Capacity items, so a pool runs that task inline on the owner, as Cilk
//   does.  No task is lost, and the buffer needs no growth.
//
// Tasks
//   The deque of a pool holds a TaskIndex, a 32-bit index into the task
//   array of the pool, so each cell stays lock-free.
//
// Ends
//   The deque is a body that the code of its ends reads, as the Worker and
//   the Stealer of crossbeam-deque split one deque.  The body has no public
//   door other than its constructor and its capacity:
//
//     auto ends = mint_chase_lev_ends(deque);
//     ends.owner      the OwnerEnd: push_bottom and pop_bottom
//     ends.stealer    a StealerEnd: steal_top, and it copies
//     mint_chase_lev_stealer(deque)
//                     a StealerEnd with no claim of the owner, so a pool
//                     can hand the stealer ends out before the owner of
//                     each deque mints its ends on its own thread
//
//   - The OwnerEnd is linear: it does not copy, and it ends through the drop
//     door of foundation/Linear.h or through release().  It moves to another
//     thread, so it is Sendable, and it states not_shareable{}, so no two
//     threads read one.
//     The mint takes the claim of the owner of the deque.  An end that its
//     holder drops keeps the claim for the life of the deque, so a second
//     mint of one deque ends the process.  std::move(end).release() gives
//     the claim back and ends the end, so a mint after it takes the role
//     again.  Its exchange of the claim acquires each write of the last
//     owner, so the new owner reads the bottom that the last one stored.  A
//     pool thus gives one deque to one caller after another (the caller
//     slots of fixy/concurrent/WorkerPool.h).
//   - The OwnerEnd is the one writer of bottom.  The cell of bottom names its
//     writer in its type (the cell of an owner of foundation/core/Atomic.h),
//     and only the OwnerEnd makes that proof, so no other code stores bottom.
//     Each deque of one type takes the same proof type.  The structure keeps
//     two deques apart: an OwnerEnd has no assignment, so each OwnerEnd
//     reaches only the deque of its mint.
//   - The OwnerEnd holds its deque through the binding of
//     foundation/ChannelBinding.h, as a handle of a channel does.  A move
//     gives the binding to the target and leaves the source empty, and each
//     door of an empty end ends the process.  So the source of a move is no
//     second writer of bottom.  The static rules refuse a use of the source
//     through a pointer or through a reference that a call gives back.  A
//     move through a callee that takes the end by an lvalue reference, and a
//     try_ call that moves the end also when it fails, give only a counted
//     line of the rule must-consume, so the check stays in each build.
//   - A StealerEnd copies, and two threads can use one at the same time: its
//     one part is a const Ref of a deque that two threads can write, so it is
//     Synchronized.  It holds steal_top and the snapshots.
//   - Each end refers to the deque, as a handle of a channel refers to its
//     channel, so the deque lives longer than each end.  The deque does not
//     move.
//
// T lives in an Atomic of the base, so it fits the word of one lock-free
// atomic instruction.  Anything larger is passed by an index into storage of
// its own.  A raw pointer moves an object to a thief thread with no transfer
// check, so DequeValue asks Sendable<T>, and a pointer fails it.

#include <fixy/Mutation.h>

#include <foundation/ByteSeal.h>
#include <foundation/ChannelBinding.h>
#include <foundation/Linear.h>
#include <foundation/NoObject.h>
#include <foundation/Pinned.h>
#include <foundation/SoleWriterProof.h>
#include <foundation/Transfer.h>
#include <foundation/alloc/PlaceFacts.h>
#include <foundation/core/Array.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Index.h>
#include <foundation/core/OneOf.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>

// The claim the deque makes that no lattice grades.  foundation/diag/RowHash.h
// folds the identity, so the deque takes a cache slot of its own rather than
// the zero a bare payload has.
namespace fixy::row_discipline {
struct chase_lev_deque;
}  // namespace fixy::row_discipline

namespace fixy::concurrent {

// A value that a cell of the base holds with no lock, that a thief copies out
// with no destructor to run, and that moves to the thread of a thief
// (foundation/Transfer.h).
template <typename T>
concept DequeValue =
    ::foundation::core::AtomicValue<T> && std::is_trivially_destructible_v<T> && ::foundation::transfer::Sendable<T>;

// The role of the cell of bottom, which the proof of its writer names (the
// cell of an owner of foundation/core/Atomic.h).
struct DequeBottom final {};

// The three ends of a steal (the steals).
enum class StealResult : std::uint8_t {
    Success,
    Empty,
    Retry,
};

// A steal that gives no item: StealEmpty or StealRetry (the steals).
template <StealResult Kind>
    requires(Kind != StealResult::Success)
struct StealMiss final {
    [[nodiscard]] friend constexpr bool operator==(StealMiss, StealMiss) noexcept = default;
};

using StealEmpty = StealMiss<StealResult::Empty>;
using StealRetry = StealMiss<StealResult::Retry>;

// The end of a steal: its item, StealEmpty or StealRetry (the steals).
template <DequeValue T>
using Steal = ::foundation::core::OneOf<T, StealEmpty, StealRetry>;

// The item of a push into a full deque, which the push gives back (the full
// push).
template <DequeValue T>
struct DequeFull final {
    T item{};
};

// The index of a task in the task array of a pool, which the deque of the pool
// holds (the tasks).  An enumeration with no enumerators: a strong index of 32
// bits with no arithmetic, whose number comes out only through a cast.  The
// cells of the deque start from a value of their own, so the index has a
// default value, and an Id of foundation/core/Id.h has none.
enum class TaskIndex : std::uint32_t {
};

template <DequeValue T, std::size_t Capacity>
class ChaseLevDeque;

}  // namespace fixy::concurrent

namespace foundation::core {

// The door of a ChaseLevDeque to the door of a Ref (the doors of the owners
// above foundation/core/Ref.h).  Its one member is private, and ChaseLevDeque
// of fixy/concurrent/ChaseLevDeque.h is its one friend.  The invariant: the
// deque lends itself only to a StealerEnd that mint_chase_lev_ends or
// mint_chase_lev_stealer builds, with the brand of the ends of its type.  The
// OwnerEnd holds a binding of the deque in place of a Ref.  The deque is
// pinned, so it does not move under an end, and a second mint of the ends of
// one deque ends the process.  A home owner row of utils/rule-table.txt keeps
// this definition in this header.
class ChaseLevDequeRefDoor final : ::foundation::NoObject<ChaseLevDequeRefDoor> {
    template <::fixy::concurrent::DequeValue T, std::size_t Capacity>
    friend class ::fixy::concurrent::ChaseLevDeque;

    // The deque of an end, as a Ref of the brand of the ends.
    template <::foundation::brand::IsBrand Brand, RefTarget T>
    [[nodiscard]] CRUCIBLE_INLINE static constexpr Ref<T, Brand> lend_(T& object) noexcept {
        return detail::RefDoor::lend<Brand>(object);
    }
};

}  // namespace foundation::core

namespace fixy::concurrent {

// The brand of the Ref that each end of a deque of the type Deque holds.
template <class Deque>
struct DequeEndBrand final {};

// The two ends that mint_chase_lev_ends gives (the ends).
template <DequeValue T, std::size_t Capacity>
struct DequeEnds;

// The one door to the ends of a deque (the ends).  It takes the claim of the
// owner until the release of the OwnerEnd, so a mint while the claim is taken
// ends the process.  Complexity: O(1).
template <DequeValue T, std::size_t Capacity>
[[nodiscard]] DequeEnds<T, Capacity> mint_chase_lev_ends(ChaseLevDeque<T, Capacity>& deque) noexcept;

// A StealerEnd of a deque with no claim of the owner (the ends), for a pool
// that gives each worker the stealer end of each other worker before the
// workers start.  A thief holds only steal_top and the snapshots, so a
// second StealerEnd of one deque writes no bottom.  Complexity: O(1).
template <DequeValue T, std::size_t Capacity>
[[nodiscard]] typename ChaseLevDeque<T, Capacity>::StealerEnd
mint_chase_lev_stealer(ChaseLevDeque<T, Capacity>& deque) noexcept;

template <DequeValue T, std::size_t Capacity>
class ChaseLevDeque : public ::foundation::Pinned<ChaseLevDeque<T, Capacity>> {
public:
    class OwnerEnd;
    class StealerEnd;

    using value_type = T;
    static constexpr std::size_t channel_capacity = Capacity;
    using row_discipline = ::fixy::row_discipline::chase_lev_deque;
    using row_payload = T;
    // The facts of the deque as a part that holds items (foundation/alloc/PlaceFacts.h).  The owner
    // alone pushes.  The owner takes the newest item and each thief the oldest one, so the items end
    // in no order.  A full deque gives the item back (the full push).
    [[nodiscard]] static consteval ::foundation::alloc::PlaceFacts place_facts() noexcept {
        return ::foundation::alloc::PlaceFacts{
            .places = ::foundation::core::ElementCount{channel_capacity},
            .enders = ::foundation::alloc::SideCount::many,
            .order = ::foundation::alloc::EndOrder::none,
            .when_full = ::foundation::alloc::FullAnswer::refuses,
        };
    }
    static constexpr ::foundation::alloc::NoLoss no_loss = ::foundation::alloc::NoLoss::starter_keeps_content;

    static_assert((Capacity & (Capacity - 1)) == 0, "Capacity must be a power of two");
    // The ABA-safety argument assumes top and bottom index distinct
    // cells whenever the deque is non-empty.  At Capacity 1 the mask is
    // zero, so owner push, owner pop and thief steal all touch cell 0
    // whatever top and bottom hold, and the argument's separability
    // premise is false.  The published proof leaves that premise
    // implicit, and this bound makes it explicit.
    static_assert(Capacity >= 2, "Capacity must be >= 2 — the ABA-safety argument "
                                 "assumes top and bottom index distinct cells, and at "
                                 "Capacity 1 a zero mask collapses every access to cell 0");
    static_assert(Capacity <= (std::size_t{1} << 30), "Capacity must fit in 31-bit signed range "
                                                      "(top/bottom are int64; Capacity <= 2^30 keeps the "
                                                      "subtraction safe under any deque state)");

    ChaseLevDeque() noexcept = default;

    [[nodiscard]] static constexpr std::size_t capacity() noexcept { return Capacity; }

private:
    using cell_index = ::foundation::core::Index<Capacity>;
    using bottom_proof = ::foundation::SoleWriterProof<OwnerEnd, DequeBottom>;
    using end_ref = ::foundation::core::Ref<ChaseLevDeque, DequeEndBrand<ChaseLevDeque>>;
    using owner_binding = ::foundation::ChannelBinding<ChaseLevDeque>;

    // The Ref of the deque that a StealerEnd holds.
    [[nodiscard]] static end_ref lend_(ChaseLevDeque& deque) noexcept {
        return ::foundation::core::ChaseLevDequeRefDoor::lend_<DequeEndBrand<ChaseLevDeque>>(deque);
    }

    // The binding of the deque that the OwnerEnd holds.  Only the deque builds
    // the key of a binding to itself.
    [[nodiscard]] static owner_binding bind_(ChaseLevDeque& deque) noexcept {
        return owner_binding{deque, ::foundation::BindingKey<ChaseLevDeque>{}};
    }

    // The acquire load of top pairs with the thieves' releasing CAS, so
    // the capacity check counts completed steals.  The release store of
    // the cell and the release store of bottom that advertises it keep
    // the cell ahead of bottom.  The owner is the one writer of bottom,
    // so its relaxed load of bottom reads its own last store.  A full deque
    // gives the item back (the full push).
    [[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, DequeFull<T>>
    push_bottom_(bottom_proof const& proof, T item) noexcept {
        const std::int64_t b = bottom_.load_owned(proof);
        const std::int64_t t = top_.get();
        if (b - t >= static_cast<std::int64_t>(Capacity)) [[unlikely]] {
            return ::foundation::core::err(DequeFull<T>{.item = item});
        }
        buffer_.with_element(cell_of_(b),
                             [item](::foundation::core::Atomic<T>& cell) noexcept { cell.store_release(item); });
        bottom_.store_release(proof, b + 1);
        return ::foundation::core::Unit{};
    }

    // The owner is the one writer of bottom, and the relaxed loads of
    // bottom read its own last store.  A thief that takes the same cell
    // meets the owner at the seq_cst compare-and-swap of top.
    [[nodiscard]] ::foundation::core::Option<T> pop_bottom_(bottom_proof const& proof) noexcept {
        std::int64_t const b = bottom_.load_owned(proof) - 1;
        bottom_.store_release(proof, b);
        // The first of the two critical points.  It orders the bottom
        // decrement globally ahead of the load of top, so a thief
        // cannot slip in between and be missed.
        ::foundation::core::fence_seq_cst();
        // The thieves write top, so the owner is not its one writer, and the
        // read takes acquire order: a relaxed read is only for the own
        // variable of the thread.  The fence above carries the order of the
        // claim of the last item.  On x86-64 the acquire load is the same
        // plain load.
        std::int64_t t = top_.get();

        if (t > b) {
            bottom_.store_release(proof, b + 1);
            return ::foundation::core::none;
        }

        T const item = buffer_.at(cell_of_(b)).load_acquire();
        if (t < b) {
            // More than one element, so no thief can reach slot b.
            return ::foundation::core::Option<T>::some(item);
        }

        // One element left, and a thief may be claiming it.  A won CAS
        // takes it, a lost CAS means the thief already advanced top and
        // owns it.  Either way the deque ends up empty, so bottom is
        // restored on both paths.
        bool const has_won = top_.compare_exchange_advance_seq_cst(t, t + 1);
        bottom_.store_release(proof, b + 1);
        if (!has_won) return ::foundation::core::none;
        return ::foundation::core::Option<T>::some(item);
    }

    // Any thread.  Gives StealEmpty when the deque is empty, and StealRetry
    // when another thief or the owner wins the race for the item at top.
    // This does not spin, so the caller tries again (the steals).
    [[nodiscard]] Steal<T> steal_top_() noexcept {
        std::int64_t const t = top_.get();
        // The second critical point.  It keeps the bottom load from
        // moving ahead of the top load, where it would miss an owner
        // decrement that happened after that load.
        ::foundation::core::fence_seq_cst();
        // Acquire, to pair with the release store of bottom in push_bottom_,
        // and so observe the cell the owner just wrote.
        std::int64_t const b = bottom_.load_acquire();

        if (t >= b) {
            return StealEmpty{};
        }

        // Speculative: a lost CAS below means the owner or another
        // thief claimed slot t, and this value is discarded.  A thief does
        // not own the cell, so the read takes acquire order.
        T const item = buffer_.at(cell_of_(t)).load_acquire();

        if (!top_.compare_exchange_advance_seq_cst(t, t + 1)) {
            return StealRetry{};
        }
        return item;
    }

    // Snapshots.  Both values can change before the call returns, so
    // these are for telemetry and polling decisions, never for a
    // correctness invariant in the caller.  The schedule of the owner and
    // the thieves decides the values, so each snapshot takes the bare tag
    // of Nondet.
    [[nodiscard]] std::size_t size_approx_(::foundation::effects::cap::Nondet /*nondet*/) const noexcept {
        const std::int64_t t = top_.get();
        const std::int64_t b = bottom_.load_acquire();
        const std::int64_t diff = b - t;
        return diff > 0 ? static_cast<std::size_t>(diff) : 0;
    }

    // The cell of a position: the low bits of the position, with no
    // compare.  A position is never negative, so its word keeps its value.
    [[nodiscard]] static constexpr cell_index cell_of_(std::int64_t position) noexcept {
        return cell_index::mask(static_cast<std::size_t>(position));
    }

    // Each member takes a cache line of its own.  The thieves' CAS
    // traffic on top must not invalidate the line the owner writes
    // bottom on, and neither counter must share a line with the cells.
    //
    // top only ever advances, and compare_exchange_advance is what
    // holds that at the type level.
    alignas(64)::fixy::AtomicMonotonic<std::int64_t> top_ = ::fixy::mint_atomic_monotonic<std::int64_t>(0);
    alignas(64)::foundation::core::Atomic<std::int64_t, bottom_proof> bottom_{0};
    alignas(64)::foundation::core::FixedArray<::foundation::core::Atomic<T>, Capacity> buffer_{};
    // The claim of the owner, which the mint takes and the release of the
    // OwnerEnd gives back.
    ::foundation::EndpointClaim owner_claim_{};
};

// The end of the owner of a deque (the ends).  It has no assignment, so it
// reaches only the deque of its mint, and each proof of bottom that it makes
// writes that deque.  No lifetime starts over bytes as an OwnerEnd, so no
// bytes become a second writer of bottom.
template <DequeValue T, std::size_t Capacity>
class [[nodiscard]][[= ::foundation::linear::linear{}]][[= ::foundation::transfer::not_shareable{}]]
                   [[= ::foundation::lifetime::no_start_over_bytes{}]] ChaseLevDeque<T, Capacity>::OwnerEnd {
    // The deque of the mint.  A move leaves the source empty, and each door
    // of an empty end ends the process (the ends).
    owner_binding deque_;

    // Takes the claim of the owner until the release of this end, so a
    // second OwnerEnd of one deque ends the process here.
    [[nodiscard]] explicit OwnerEnd(ChaseLevDeque& deque) noexcept : deque_{bind_(deque)} {
        deque_->owner_claim_.take(
            "a second OwnerEnd of one work-stealing deque.  Mint the ends of a deque one time, or release the "
            "OwnerEnd before the next mint.");
    }

    friend DequeEnds<T, Capacity> mint_chase_lev_ends<T, Capacity>(ChaseLevDeque& deque) noexcept;

    // The proof of the one writer of bottom.  Only an OwnerEnd makes it, and
    // it lives for one call.
    [[nodiscard]] static constexpr bottom_proof prove_bottom_() noexcept { return bottom_proof{}; }

public:
    OwnerEnd(OwnerEnd const&) =
        delete("an OwnerEnd is the one writer of the bottom of its deque, and a copy is a second");
    OwnerEnd& operator=(OwnerEnd const&) = delete("an OwnerEnd names one deque for its life");
    // A move gives the deque to the target and leaves the source empty, so a
    // door of the source ends the process and writes no bottom.
    [[nodiscard]] OwnerEnd(OwnerEnd&&) noexcept = default;
    OwnerEnd& operator=(OwnerEnd&&) = delete("an OwnerEnd names one deque for its life");

    ~OwnerEnd() = default;

    // Gives the claim of the owner back and ends this end (the ends), so the
    // next mint of the ends of the deque takes the role again.  The end is
    // empty after the call.
    void release() && noexcept {
        deque_->owner_claim_.release();
        deque_.unbind();
    }

    // Pushes an item at the bottom, or gives the item back in a DequeFull
    // when the deque holds Capacity items, so the caller runs it (the full
    // push).  Complexity: O(1).
    [[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, DequeFull<T>> push_bottom(T item) noexcept {
        return deque_->push_bottom_(prove_bottom_(), item);
    }

    // Takes the last item that the owner pushed, or no value when the deque
    // is empty or a thief won the last item.  Complexity: O(1).
    [[nodiscard]] ::foundation::core::Option<T> pop_bottom() noexcept { return deque_->pop_bottom_(prove_bottom_()); }

    [[nodiscard]] std::size_t size_approx(::foundation::effects::cap::Nondet nondet) const noexcept {
        return deque_->size_approx_(nondet);
    }

    [[nodiscard]] bool empty_approx(::foundation::effects::cap::Nondet nondet) const noexcept {
        return deque_->size_approx_(nondet) == 0;
    }
};

// The end of a thief (the ends).  It copies, and two threads can use one at
// the same time.
template <DequeValue T, std::size_t Capacity>
class [[nodiscard]] ChaseLevDeque<T, Capacity>::StealerEnd {
    end_ref const deque_;

    explicit StealerEnd(ChaseLevDeque& deque) noexcept : deque_{lend_(deque)} {}

    friend DequeEnds<T, Capacity> mint_chase_lev_ends<T, Capacity>(ChaseLevDeque& deque) noexcept;
    friend StealerEnd mint_chase_lev_stealer<T, Capacity>(ChaseLevDeque& deque) noexcept;

public:
    StealerEnd(StealerEnd const& other) noexcept : deque_{other.deque_} {}
    StealerEnd& operator=(StealerEnd const&) = delete("a StealerEnd names one deque for its life");
    ~StealerEnd() = default;

    // Takes the oldest item, or gives StealEmpty for an empty deque and
    // StealRetry when another thread won the item (the steals).  Complexity:
    // O(1).
    [[nodiscard]] Steal<T> steal_top() const noexcept { return deque_->steal_top_(); }

    [[nodiscard]] std::size_t size_approx(::foundation::effects::cap::Nondet nondet) const noexcept {
        return deque_->size_approx_(nondet);
    }

    [[nodiscard]] bool empty_approx(::foundation::effects::cap::Nondet nondet) const noexcept {
        return deque_->size_approx_(nondet) == 0;
    }
};

// A binding takes the two ends by name.  The OwnerEnd is linear, so its
// holder ends it through the drop door.
template <DequeValue T, std::size_t Capacity>
struct [[nodiscard]] DequeEnds {
    typename ChaseLevDeque<T, Capacity>::OwnerEnd owner;
    typename ChaseLevDeque<T, Capacity>::StealerEnd stealer;
};

// The OwnerEnd comes first in the braced list, so the claim of the owner is
// taken before the StealerEnd exists.
template <DequeValue T, std::size_t Capacity>
[[nodiscard]] DequeEnds<T, Capacity> mint_chase_lev_ends(ChaseLevDeque<T, Capacity>& deque) noexcept {
    using Deque = ChaseLevDeque<T, Capacity>;
    return DequeEnds<T, Capacity>{typename Deque::OwnerEnd{deque}, typename Deque::StealerEnd{deque}};
}

template <DequeValue T, std::size_t Capacity>
[[nodiscard]] typename ChaseLevDeque<T, Capacity>::StealerEnd
mint_chase_lev_stealer(ChaseLevDeque<T, Capacity>& deque) noexcept {
    return typename ChaseLevDeque<T, Capacity>::StealerEnd{deque};
}

}  // namespace fixy::concurrent
