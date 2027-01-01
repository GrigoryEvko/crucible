#pragma once

// Bounded multi-producer multi-consumer ring, on the cells of
// fixy/concurrent/SequenceCells.h: the bounded queue of Dmitry Vyukov.  The
// injector of a worker pool and the work queues of its workers push and pop
// on it.
//
// A producer claims a ticket with a compare-and-swap on the head, which the
// producers share, and a consumer claims a ticket with a compare-and-swap on
// the tail, which the consumers share.  Each side then touches only the cell
// of its ticket.  So a producer reads no word that a consumer writes other
// than the turn word of its cell, and a consumer reads no word that a
// producer writes other than the turn word of its cell.
//
// Turns
//   A producer claims its ticket only when the turn word of its cell shows
//   the cell free for its round (the turn of a writer of SequenceCells.h).
//   A behind turn shows a full ring at the ticket, and the push gives false.
//   A consumer claims its ticket only when the turn word shows the value of
//   its round (the turn of a reader).  A behind turn shows an empty ring at
//   the ticket, and the pop gives no value.  An ahead turn on either side
//   shows a stale ticket: another thread of that side claimed it, and the
//   loop reads the counter again.  A turn word only grows, and only the
//   holder of a claim moves the word of its cell, so the turn that a thread
//   read before its claim still holds after the claim.
//
// Progress
//   Each push and each pop is lock-free: a failed swap shows a swap of
//   another thread of that side.  A producer or a consumer that stops
//   between its claim and its publish holds its cell, and the side of the
//   other role waits at that cell: a pop at that ticket reads an empty ring,
//   and a push a round later reads a full ring.  That is the bound of the
//   form of Vyukov, and no try call waits for it.
//
// Order
//   The items of one producer leave in the order of its pushes, as far as
//   one consumer reads them.  Two consumers can read two items of one
//   producer in either order, and the schedule decides which consumer reads
//   which item.  So each pop is a merge, and it takes the bare tag of Nondet.
//
// Batches
//   A batch push is all or nothing.  It tests each cell of its tickets
//   before its claim, because many consumers free the cells in the order of
//   their own ends, not in the order of the tickets (the turn of a writer).
//   A batch pop takes the published cells from the tail up to the first cell
//   that is not published, and at most the size of its run.  It claims them
//   with one swap.
//
// Spacing of the cells
//   The ring takes the spacing of its cells as a parameter, as the MPSC ring
//   of fixy/concurrent/MpscRing.h does, with the spacing line by default:
//   threads of each side then claim adjacent tickets on different lines.
//
// Measured reason
//   The mpmc rows of bench_thread_scaling on luks-a set the form.  On isolated
//   cores of one L3 group, one producer and one consumer gave 27 million items
//   a second with the spacing line and 56 with packed cells, and the pinned
//   MPMCQueue of Erik Rigtorp, whose slots take 128 bytes, gave 44 with a
//   spread of 35 percent.  Two producers and two consumers gave 17.5 against
//   14.9.  On 32 CPUs that other work shares, 4, 8 and 16 producers with as
//   many consumers gave 11.9, 9.0 and 5.8 against 8.0, 6.1 and 4.2.  Each item
//   crosses the line of the head and the line of the tail one time, so the
//   swap of one counter bounds a side, and the batch calls, which claim 16
//   tickets with one swap, gave 107 million items a second with two producers
//   and two consumers.  The queue of Nikolaev (SCQ), which claims with a
//   fetch-and-add, stays out while the swap form keeps its lead at 16 threads
//   and more.

#include <fixy/Mutation.h>
#include <fixy/concurrent/RingValue.h>
#include <fixy/concurrent/SequenceCells.h>

#include <foundation/Linear.h>
#include <foundation/Pinned.h>
#include <foundation/Platform.h>
#include <foundation/alloc/PlaceFacts.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Bits.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Region.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>

// The claim that the ring makes and no lattice grades.
// foundation/diag/RowHash.h folds the identity, so the ring takes a cache
// slot of its own rather than the zero a bare payload has.
namespace fixy::row_discipline {
struct mpmc_ring;
}  // namespace fixy::row_discipline

namespace fixy::concurrent {

// Capacity is a power of two, at least one cell and at most 2^32 cells
// (WideStepBound of fixy/Mutation.h), as for fixy/concurrent/MpscRing.h.
template <RingValue T, std::size_t Capacity, CellSpacing Spacing = CellSpacing::line>
    requires ::fixy::WideStepBound<Capacity>
class MpmcRing : public ::foundation::Pinned<MpmcRing<T, Capacity, Spacing>> {
    using cells_type = SequenceCells<T, Capacity, MpmcRing, Spacing>;

public:
    using value_type = T;
    static constexpr std::size_t channel_capacity = Capacity;
    static constexpr CellSpacing cell_spacing = Spacing;
    using row_discipline = ::fixy::row_discipline::mpmc_ring;
    using row_payload = T;
    // The facts of the ring as a part that holds items (foundation/alloc/PlaceFacts.h).  Each item
    // goes to one of the consumers, and the consumers free their cells in no order.  A push of a full
    // ring leaves its item with the producer, and no side holds an item back after its call.
    [[nodiscard]] static consteval ::foundation::alloc::PlaceFacts place_facts() noexcept {
        return ::foundation::alloc::PlaceFacts{
            .places = ::foundation::core::ElementCount{channel_capacity},
            .starters = ::foundation::alloc::SideCount::many,
            .enders = ::foundation::alloc::SideCount::many,
            .order = ::foundation::alloc::EndOrder::none,
            .when_full = ::foundation::alloc::FullAnswer::refuses,
        };
    }
    static constexpr ::foundation::alloc::NoLoss no_loss = ::foundation::alloc::NoLoss::starter_keeps_content;

    static_assert(::foundation::core::has_single_bit(Capacity),
                  "fixy::concurrent::MpmcRing<T, Capacity>: Capacity must be a power of two.  The cell of a ticket "
                  "is a bitwise AND with Capacity - 1, which is the ticket modulo Capacity only when Capacity is a "
                  "power of two.");

    MpmcRing() noexcept = default;

    // The head and the tail are counters of tickets (the writer Counter of
    // fixy/Mutation.h): a thread takes its ticket with the seed of the
    // counter and its swap of relaxed order, and the claim carries no data.
    // The release store of the turn word of a cell publishes the item or the
    // free cell, and the acquire load of the turn word reads it.

    [[nodiscard, gnu::hot]] bool try_push(T const& item) noexcept {
        // The copy reads the item before the claim of the ticket.
        const T value = item;
        auto seed = head_.load_seed();
        for (;;) {
            std::uint64_t const pos = seed.value();
            CellTicket const ticket{pos};
            CellTurn const turn = cells_.write_turn(ticket);
            if (turn == CellTurn::behind) [[unlikely]] {
                return false;
            }
            if (turn == CellTurn::ahead) [[unlikely]] {
                seed.reload();
                continue;
            }
            if (seed.advance_weak_relaxed(pos + 1)) [[likely]] {
                cells_.publish(write_ticket_(ticket), value);
                return true;
            }
        }
    }

    // All or nothing: a batch that does not fit pushes no items, and it gives
    // 0.  A batch of more items than Capacity never fits, so a caller that
    // waits for room for it waits for ever.  The push tests the cell of each
    // ticket of the batch before its one claim (the batches).  A free cell
    // stays free until the holder of its ticket writes it, so each cell is
    // still free after the claim.  Complexity: linear in the items of the
    // batch.
    [[nodiscard, gnu::hot]] std::size_t try_push_batch(::foundation::core::View<T const> items) noexcept {
        const std::size_t count = items.size();
        if (count == 0) return 0;
        if (count > Capacity) [[unlikely]]
            return 0;
        T const* const source = first_of_(::foundation::core::detail::BaseLayerRead{}, items);
        auto seed = head_.load_seed();
        for (;;) {
            std::uint64_t const pos = seed.value();
            CellTurn const turn = batch_write_turn_(pos, count);
            if (turn == CellTurn::behind) [[unlikely]] {
                return 0;
            }
            if (turn == CellTurn::ahead) [[unlikely]] {
                seed.reload();
                continue;
            }
            if (seed.advance_weak_relaxed(pos + count)) [[likely]] {
                for (std::size_t place = 0; place < count; ++place) {
                    cells_.publish(write_ticket_(CellTicket{pos + place}), source[place]);
                }
                return count;
            }
        }
    }

    // The pop of one of the consumers.  A pop is a merge (the order), so it
    // takes the bare tag of Nondet.
    [[nodiscard, gnu::hot]] ::foundation::core::Option<T> try_pop(::foundation::effects::cap::Nondet) noexcept {
        return pop_one_();
    }

    // Gives each item that the ring holds to drop, the oldest first, and
    // returns when the ring is empty.  The order of the items reads the
    // merge, so the drop holds no state: its class is empty, and it can only
    // end each item.  The drain borrows its drop and calls it for each item,
    // so the drop holds no linear value (HoldsNoLinearValue of
    // foundation/Linear.h).  A pop of another thread during the drain takes
    // its item, so the drain gives each item one time.  Complexity: linear in
    // the count of the items.
    template <typename Drop>
        requires(__is_empty(__remove_cvref(Drop))) && (__is_nothrow_invocable(Drop&, T))
             && ::foundation::linear::HoldsNoLinearValue<Drop>
    void drain(Drop&& drop) noexcept {
        bool is_popped = true;
        while (is_popped) {
            is_popped = pop_one_().match(
                [&drop](T item) noexcept {
                    ::foundation::linear::call_lent(drop, static_cast<T&&>(item));
                    return true;
                },
                [] noexcept { return false; });
        }
    }

    // A batch pop is a merge, as a pop is, so it takes the bare tag of
    // Nondet.  The door takes the ViewMut of a frame by value, so the pop is
    // the one writer of the run.  The door of each brand calls one body
    // (try_pop_batch_).  Complexity: linear in the items taken.
    template <::foundation::brand::IsBrand Brand, std::size_t Extent>
    [[nodiscard, gnu::hot]] std::size_t try_pop_batch(::foundation::effects::cap::Nondet,
                                                      ::foundation::core::ViewMut<T, Brand, Extent> out) noexcept {
        return try_pop_batch_(::foundation::core::View<T>{::foundation::core::detail::run_of_(out)});
    }

    // A snapshot reads cells and counters that the other threads write, and
    // the schedule decides when they write them.  So each snapshot takes the
    // bare tag of Nondet.
    [[nodiscard]] bool empty_approx(::foundation::effects::cap::Nondet) const noexcept {
        return cells_.read_turn(CellTicket{tail_.get()}) != CellTurn::free;
    }

    // The two loads are not one snapshot, so the tail can pass the head that
    // was read for it.  The clamp absorbs that.
    [[nodiscard]] std::size_t size_approx(::foundation::effects::cap::Nondet) const noexcept {
        const std::uint64_t head = head_.get();
        const std::uint64_t tail = tail_.get();
        const std::uint64_t count = head > tail ? head - tail : 0;
        return count > Capacity ? Capacity : static_cast<std::size_t>(count);
    }

    [[nodiscard]] static constexpr std::size_t capacity() noexcept { return Capacity; }

private:
    // The oldest item, or no value when the ring is empty at the tail.  The
    // body of the pop and of the drain.
    [[nodiscard, gnu::always_inline]] ::foundation::core::Option<T> pop_one_() noexcept {
        auto seed = tail_.load_seed();
        for (;;) {
            std::uint64_t const pos = seed.value();
            CellTicket const ticket{pos};
            CellTurn const turn = cells_.read_turn(ticket);
            if (turn == CellTurn::behind) {
                return ::foundation::core::none;
            }
            if (turn == CellTurn::ahead) [[unlikely]] {
                seed.reload();
                continue;
            }
            if (seed.advance_weak_relaxed(pos + 1)) [[likely]] {
                return ::foundation::core::Option<T>::some(cells_.take(read_ticket_(ticket)));
            }
        }
    }

    // The turn of a batch of count tickets from pos: behind when a cell still
    // holds a round before its ticket, ahead when a cell is past its round,
    // and free when each cell is free for its ticket.  A behind cell decides
    // first, so a full ring gives behind and not a retry.
    [[nodiscard]] CellTurn batch_write_turn_(std::uint64_t pos, std::size_t count) const noexcept {
        CellTurn turn = CellTurn::free;
        for (std::size_t place = 0; place < count; ++place) {
            CellTurn const cell = cells_.write_turn(CellTicket{pos + place});
            if (cell == CellTurn::behind) return CellTurn::behind;
            if (cell == CellTurn::ahead) turn = CellTurn::ahead;
        }
        return turn;
    }

    // The body of the batch pop (try_pop_batch).  The count is the run of
    // published cells from the tail, at most Capacity and at most the size of
    // out.  A published cell stays published until the holder of its ticket
    // takes it, so each counted cell is still published after the claim.
    [[nodiscard, gnu::hot]] std::size_t try_pop_batch_(::foundation::core::View<T> out) noexcept {
        const std::size_t bound = Capacity < out.size() ? Capacity : out.size();
        if (bound == 0) return 0;
        T* const target = first_of_(::foundation::core::detail::BaseLayerRead{}, out);
        auto seed = tail_.load_seed();
        for (;;) {
            std::uint64_t const pos = seed.value();
            CellTurn const first = cells_.read_turn(CellTicket{pos});
            if (first == CellTurn::behind) return 0;
            if (first == CellTurn::ahead) [[unlikely]] {
                seed.reload();
                continue;
            }
            std::size_t count = 1;
            while (count < bound && cells_.read_turn(CellTicket{pos + count}) == CellTurn::free) {
                ++count;
            }
            if (seed.advance_weak_relaxed(pos + count)) [[likely]] {
                for (std::size_t place = 0; place < count; ++place) {
                    target[place] = cells_.take(read_ticket_(CellTicket{pos + place}));
                }
                return count;
            }
        }
    }

    // The write ticket of a ticket that the swap of the head won, and the read
    // ticket of a ticket that the swap of the tail won (the proof of a ticket
    // of fixy/concurrent/SequenceCells.h).
    [[nodiscard, gnu::always_inline]] static constexpr typename cells_type::WriteTicket
    write_ticket_(CellTicket ticket) noexcept {
        return typename cells_type::WriteTicket{ticket};
    }

    [[nodiscard, gnu::always_inline]] static constexpr typename cells_type::ReadTicket
    read_ticket_(CellTicket ticket) noexcept {
        return typename cells_type::ReadTicket{ticket};
    }

    // The producers write head_, and the consumers write tail_.  Each counter
    // takes a line of its own, which AtomicMonotonic carries: it is
    // alignas(64) and at least a line in size.
    cells_type cells_{};
    ::fixy::AtomicMonotonic<std::uint64_t, ::foundation::core::Counter> head_ =
        ::fixy::mint_atomic_monotonic<std::uint64_t, ::foundation::core::Counter>(0);
    ::fixy::AtomicMonotonic<std::uint64_t, ::foundation::core::Counter> tail_ =
        ::fixy::mint_atomic_monotonic<std::uint64_t, ::foundation::core::Counter>(0);
};

}  // namespace fixy::concurrent
