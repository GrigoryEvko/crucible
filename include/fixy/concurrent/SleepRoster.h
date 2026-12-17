#pragma once

// The sleep and the wake of the workers of a pool: a worker with no work
// searches, then parks on a slot of its own, and a post of work wakes at most
// one parked worker, near the poster, and only when no worker searches.  The
// protocol is the sleep of rayon (RFC 5, rayon-core/src/sleep), with the wake
// of one sleeper of the group of the poster first.
//
// State
//   One word on its own cache line holds three counts:
//     searching  the workers that look for work, bits 0 to 9
//     sleeping   the workers that park or are about to park, bits 10 to 19
//     events     the job event counter, bits 20 to 63
//   A roster holds at most 1023 workers, so each count fits its 10 bits.  The
//   events counter wraps, and only its change and its parity count.
//
// Seats
//   Each worker parks on a slot of its own, and a wake marks one slot, so
//   two threads that park on one slot can lose a wake.  claim_seat(worker)
//   gives the seat of a worker, the one right to search and park on its
//   slot, and find_work is a door of the seat only.  A second live seat of
//   one worker ends the process.  A seat is linear: release() gives the
//   slot back, so the next claim of the worker takes the seat again, and a
//   drop keeps the slot for the life of the roster.  A move leaves the
//   source empty, and each door of an empty seat ends the process.  A waker
//   needs no seat: post and wake_one name a worker by its index.
//
// Worker
//   seat.find_work(ctx, search) enters the searching count and calls search
//   until it gives a value:
//     1. kRoundsUntilSleepy rounds of search, with a spin pause after each.
//     2. The worker becomes sleepy: it reads the events counter, and an even
//        counter becomes odd, so a post sees that a worker watches it.
//     3. One more round of search.
//     4. The worker marks its slot sleeping, sets its bit in the sleeper map,
//        and moves itself from searching to sleeping with one CAS of the
//        state, which holds only while the counter holds the value of step
//        2.  A counter that moved means a post since step 2: the worker
//        clears its bit and searches again from step 1.
//     5. The worker parks on the futex word of its slot until a wake marks
//        the slot notified.  It then clears its bit, moves itself from
//        sleeping to searching, and searches again from step 1.
//   A value of search ends the call, and the worker leaves the searching
//   count.
//
// Post
//   post(ctx, poster) runs after the caller published its work, such as a
//   push into a deque.  It runs a seq_cst fence, and an odd events counter
//   becomes even, so each sleepy worker fails its CAS of step 4.  When no
//   worker searches and a worker sleeps, the post claims one bit of the
//   sleeper map and wakes that slot: first in the group of the poster, then in
//   its node, then in the roster.  So a post makes at most one futex wake, and
//   a post while a worker searches makes none.  A worker that splits a range
//   posts the half that it leaves, so the wakes of a parallel loop double in
//   each round.
//
// Wake of one slot
//   wake_one(ctx, worker) runs after the caller published an event that one
//   worker waits for, such as the open of the latch of a join that the
//   worker waits on in its search.  It runs a seq_cst fence and moves an odd
//   events counter, as a post does.  It then claims the bit of that worker
//   and wakes its slot when the bit was set.
//
// Order
//   A post publishes its work, runs a seq_cst fence and reads the state.  A
//   worker changes the state with a seq_cst CAS in step 2 and runs a fence
//   before its search of step 3.  So the post reads the sleepy counter and
//   moves it, or the search of step 3 finds the work.  A worker in step 4 sets
//   its bit before its CAS, so a post that reads its sleeping count finds its
//   bit.  The waker claims a bit with fetch_and, so one post wakes one slot,
//   and two posts never claim one bit.  A claim of the bit of a worker that
//   failed its CAS in step 4 wakes a worker that searches already.  No wake is
//   lost.  wake_one takes the same steps as a post, and then it claims the bit
//   of its worker.  So its worker sees the event in the search of step 3,
//   fails its CAS of step 4, or set its bit before a CAS that the move of
//   wake_one reads, and then the claim finds the bit.
//
// Stop
//   wake_each(ctx) moves the counter and wakes each sleeper, so each worker
//   calls search again.  A pool stores its stop before the call, and its
//   search gives the stop as a value.
//
// Places
//   The constructor takes the place of each worker: its L3 group and its NUMA
//   node.  The workers of a group are next to each other, and so are the
//   workers of a node, so the near sleepers of a worker are a range of the
//   map.  The pool gives the workers in the order of the topology.
//
// Gate
//   A park blocks the thread and a wake makes a system call, so find_work,
//   post and wake_each take a context that may use the futex, or the key of
//   the futex call that such a context minted.  A pool mints the key one time
//   and holds it for its workers, as ParkWord holds it for a notifier.  The
//   foreground context owns no Block, so it cannot park or post, and it mints
//   no key.  The protocol changes only which worker runs a task and when, so
//   no value depends on it.

#include <fixy/os/Futex.h>
#include <foundation/ChannelBinding.h>
#include <foundation/Linear.h>
#include <foundation/Pinned.h>
#include <foundation/Platform.h>
#include <foundation/Transfer.h>
#include <foundation/core/Array.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Id.h>
#include <foundation/core/Index.h>
#include <foundation/core/Region.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/SpinHint.h>

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <utility>

namespace fixy::concurrent {

// The index of a worker in a roster.
using RosterWorker = ::foundation::core::Id<struct RosterWorkerTag, std::uint32_t>;

// The L3 group and the NUMA node of a worker, as positions that the pool
// gives (the places).
using PlaceGroup = ::foundation::core::Id<struct PlaceGroupTag, std::uint16_t>;
using PlaceNode = ::foundation::core::Id<struct PlaceNodeTag, std::uint16_t>;

struct WorkerPlace {
    PlaceGroup group{0};
    PlaceNode node{0};
};

// A snapshot of the counts of a roster.  The counts change with the threads.
struct RosterCounts {
    std::uint32_t searching = 0;
    std::uint32_t sleeping = 0;
};

// A search of a worker: it gives an Option, whose value ends find_work.
template <class Search>
concept WorkSearch = requires(Search& search) {
    { search() } noexcept;
    { search().is_some() } -> std::same_as<bool>;
};

template <std::size_t MaxWorkers>
class SleepRoster : ::foundation::Pinned<SleepRoster<MaxWorkers>> {
    static_assert(MaxWorkers >= 1 && MaxWorkers <= 1023, "a count of a roster holds 10 bits");

public:
    // The rounds of search before a worker becomes sleepy (the worker).
    static constexpr std::uint32_t kRoundsUntilSleepy = 32;

    // Takes the place of each worker (the places).  Complexity: O(n * g) for
    // the n workers and the g changes of a group or a node, for the check that
    // the workers of a group or a node are next to each other.
    explicit SleepRoster(::foundation::core::View<WorkerPlace const> places) noexcept
        : ranges_{ranges_of_(places)}, workers_{static_cast<std::uint32_t>(places.size())} {}

    SleepRoster(SleepRoster const&) = delete("each worker parks on the address of its slot");
    SleepRoster& operator=(SleepRoster const&) = delete("each worker parks on the address of its slot");

    // The seat of one worker: the one right to search and park on the slot
    // of the worker (the seats).  It names one slot of one roster for its
    // life.  No lifetime starts over bytes as a seat, so no bytes become a
    // second seat of a slot.
    class [[nodiscard]][[= ::foundation::linear::linear{}]][[= ::foundation::transfer::not_shareable{}]]
                       [[= ::foundation::lifetime::no_start_over_bytes{}]] Seat {
        // The roster of the claim.  A move leaves the source empty, and each
        // door of an empty seat ends the process.
        ::foundation::ChannelBinding<SleepRoster> roster_;
        RosterWorker worker_;

        Seat(SleepRoster& roster, RosterWorker worker) noexcept : roster_{bind_(roster)}, worker_{worker} {}
        // An empty seat (make_empty_seat).
        explicit Seat(SleepRoster& roster) noexcept : roster_{bind_(roster)}, worker_{0} { roster_.unbind(); }
        friend class SleepRoster;

    public:
        Seat(Seat const&) = delete("a seat is the one right of its worker to park on its slot, and a copy is a "
                                   "second");
        Seat& operator=(Seat const&) = delete("a seat names one slot of one roster for its life");
        // A move gives the slot to the target and leaves the source empty.
        [[nodiscard]] Seat(Seat&&) noexcept = default;
        Seat& operator=(Seat&&) = delete("a seat names one slot of one roster for its life");
        ~Seat() = default;

        [[nodiscard]] RosterWorker worker() const noexcept { return worker_; }

        // Searches, and parks when it finds no work, until search gives a
        // value (the worker).  The call gives that value.  The form with a
        // key takes the key of the futex call that a context minted, as a
        // pool holds it for its workers (the gate).
        template <class Ctx, WorkSearch Search>
            requires ::fixy::futex::CtxMayUseFutex<Ctx>
        [[nodiscard]] auto find_work(Ctx const& ctx, Search&& search) noexcept {
            ::foundation::linear::lend_kept(search);
            return roster_->search_and_park_(::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::futex>(ctx),
                                             worker_, static_cast<Search&&>(search));
        }
        template <WorkSearch Search>
        [[nodiscard]] auto find_work(::fixy::futex::FutexKey key, Search&& search) noexcept {
            ::foundation::linear::lend_kept(search);
            return roster_->search_and_park_(key, worker_, static_cast<Search&&>(search));
        }

        // Gives the slot back and ends this seat (the seats), so the next
        // claim of the worker takes the seat again.  The seat is empty after
        // the call.
        void release() && noexcept {
            roster_->release_seat_(worker_);
            roster_.unbind();
        }
    };

    [[nodiscard]] std::uint32_t workers() const noexcept { return workers_; }

    // The seat of the worker (the seats).  A second live seat of one worker
    // ends the process, and so does a claim after the drop of a seat.  The
    // claim acquires each write of the last seat of the worker.  Complexity:
    // one exchange.
    [[nodiscard]] Seat claim_seat(RosterWorker worker) & noexcept {
        CRUCIBLE_PRE(worker.raw() < workers_);
        slots_.with_element(slot_of_(worker.raw()), [](ParkSlot& slot) noexcept {
            slot.seat_claim.take("a second seat of one worker of a SleepRoster.  Claim the seat of a worker one "
                                 "time, or release the seat before the next claim.");
        });
        return Seat{*this, worker};
    }
    // A seat binds its roster, so a roster that is a temporary gives no
    // seat: it ends at the end of the full expression, before a park.
    void claim_seat(RosterWorker worker) && = delete("a seat of a temporary roster dangles at the end of the full "
                                                     "expression");

    // An empty seat, which claims no slot, for a thread that never parks,
    // such as a worker of a pool that runs each job inline (the seats).  Each
    // door of it ends the process, and only the drop door ends it.
    [[nodiscard]] Seat make_empty_seat() noexcept { return Seat{*this}; }

    // After the caller published work: wakes at most one sleeper, near the
    // poster, when no worker searches (the post).  A post from a thread that
    // is no worker gives no poster.  Complexity: one fence and one load, and
    // a scan of the sleeper map only when it wakes.
    template <class Ctx>
        requires ::fixy::futex::CtxMayUseFutex<Ctx>
    void post(Ctx const& ctx, ::foundation::core::Option<RosterWorker> poster) noexcept {
        post(::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::futex>(ctx), std::move(poster));
    }
    void post(::fixy::futex::FutexKey key, ::foundation::core::Option<RosterWorker> poster) noexcept {
        ::foundation::core::fence_seq_cst();
        std::uint64_t const state = move_odd_events_();
        if (searching_of_(state) == 0 && sleeping_of_(state) != 0) [[unlikely]]
            static_cast<void>(wake_near_(key, std::move(poster)));
    }

    // After the caller published the event that one worker waits for, such
    // as the open of the latch of a join: wakes that worker when it parks or
    // is about to park (the wake of one slot).  Complexity: one fence, one
    // load and one fetch_and, and a futex wake only when the worker parks.
    template <class Ctx>
        requires ::fixy::futex::CtxMayUseFutex<Ctx>
    void wake_one(Ctx const& ctx, RosterWorker worker) noexcept {
        wake_one(::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::futex>(ctx), worker);
    }
    void wake_one(::fixy::futex::FutexKey key, RosterWorker worker) noexcept {
        CRUCIBLE_PRE(worker.raw() < workers_);
        ::foundation::core::fence_seq_cst();
        static_cast<void>(move_odd_events_());
        std::uint32_t const index = worker.raw();
        std::uint64_t const before =
            map_.with_element(map_word_of_(index), [index](::foundation::core::Atomic<std::uint64_t>& word) noexcept {
                return word.fetch_and_acq_rel(~bit_of_(index));
            });
        if ((before & bit_of_(index)) != 0) wake_slot_(key, index);
    }

    // Moves the events counter and wakes each sleeper, so each worker calls
    // search again (the stop).  Complexity: O(n) for the n workers.
    template <class Ctx>
        requires ::fixy::futex::CtxMayUseFutex<Ctx>
    void wake_each(Ctx const& ctx) noexcept {
        wake_each(::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::futex>(ctx));
    }
    void wake_each(::fixy::futex::FutexKey key) noexcept {
        static_cast<void>(state_.fetch_add_acq_rel(2 * kEventsOne));
        ::foundation::core::fence_seq_cst();
        while (wake_in_(key, 0, workers_)) {}
    }

    // The counts of the state.  The answer changes with the threads, so the
    // read takes the bare tag of Nondet.
    [[nodiscard]] RosterCounts counts(::foundation::effects::cap::Nondet /*nondet*/) const noexcept {
        std::uint64_t const state = state_.load_acquire();
        return RosterCounts{.searching = searching_of_(state), .sleeping = sleeping_of_(state)};
    }

    // The futex wakes that the roster made since its construction, for a test
    // and a bench.  The read takes the bare tag of Nondet.
    [[nodiscard]] std::uint64_t count_wakes(::foundation::effects::cap::Nondet /*nondet*/) const noexcept {
        return wakes_.load_acquire();
    }

private:
    static constexpr std::uint64_t kSearchingOne = 1;
    static constexpr std::uint64_t kSleepingOne = std::uint64_t{1} << 10;
    static constexpr std::uint64_t kEventsOne = std::uint64_t{1} << 20;
    static constexpr std::uint64_t kCountMask = 0x3FF;

    // The word of a slot: the worker runs, parks, or a waker marked it.
    static constexpr std::uint32_t kAwake = 0;
    static constexpr std::uint32_t kSleeping = 1;
    static constexpr std::uint32_t kNotified = 2;

    static constexpr std::size_t kMapWords = (MaxWorkers + 63) / 64;

    // The slot of one worker, on a cache line of its own: the futex word on
    // which the worker parks, and the claim of the seat of the worker (the
    // seats).
    struct alignas(64) ParkSlot {
        ::fixy::futex::FutexWord word{kAwake};
        ::foundation::EndpointClaim seat_claim{};
        // The bytes after the claim, so the slot holds no padding byte.
        ::foundation::core::FixedArray<std::uint8_t, 59> const pad{};
    };

    // The ranges of the group and of the node of one worker in the sleeper
    // map, which the constructor writes and each post reads.
    struct WorkerRanges {
        std::uint16_t group_begin = 0;
        std::uint16_t group_end = 0;
        std::uint16_t node_begin = 0;
        std::uint16_t node_end = 0;
    };

    [[nodiscard]] static constexpr std::uint32_t searching_of_(std::uint64_t state) noexcept {
        return static_cast<std::uint32_t>(state & kCountMask);
    }
    [[nodiscard]] static constexpr std::uint32_t sleeping_of_(std::uint64_t state) noexcept {
        return static_cast<std::uint32_t>((state >> 10) & kCountMask);
    }
    [[nodiscard]] static constexpr std::uint64_t events_of_(std::uint64_t state) noexcept { return state >> 20; }

    [[nodiscard]] static ::foundation::core::Index<MaxWorkers> slot_of_(std::uint32_t index) noexcept {
        return ::foundation::core::Index<MaxWorkers>::check(index).expect("a worker of the roster has a slot");
    }
    [[nodiscard]] static ::foundation::core::Index<kMapWords> map_word_of_(std::uint32_t index) noexcept {
        return ::foundation::core::Index<kMapWords>::check(index / 64).expect("a worker has a bit of the map");
    }
    [[nodiscard]] static constexpr std::uint64_t bit_of_(std::uint32_t index) noexcept {
        return std::uint64_t{1} << (index % 64);
    }

    // The ranges of each worker (the places).  The workers of a group or of a
    // node that are not next to each other end the process.
    [[nodiscard]] static ::foundation::core::FixedArray<WorkerRanges, MaxWorkers>
    ranges_of_(::foundation::core::View<WorkerPlace const> places) noexcept {
        CRUCIBLE_PRE(places.size() >= 1 && places.size() <= MaxWorkers);
        ::foundation::core::FixedArray<WorkerRanges, MaxWorkers> ranges{};
        std::uint32_t const workers = static_cast<std::uint32_t>(places.size());
        std::uint32_t index = 0;
        std::uint32_t group_begin = 0;
        std::uint32_t node_begin = 0;
        WorkerPlace before = *places.get(0).expect("a roster has a worker");
        for (WorkerPlace const place : places) {
            if (place.group != before.group) {
                CRUCIBLE_FATAL_INVARIANT(!is_group_in_prefix_(places, index, place.group));
                group_begin = index;
            }
            if (place.node != before.node) {
                CRUCIBLE_FATAL_INVARIANT(!is_node_in_prefix_(places, index, place.node));
                node_begin = index;
            }
            ranges.set(slot_of_(index), WorkerRanges{.group_begin = static_cast<std::uint16_t>(group_begin),
                                                     .node_begin = static_cast<std::uint16_t>(node_begin)});
            before = place;
            ++index;
        }
        // The end of each range is the begin of the next range, so a pass
        // backward fills the ends.
        std::uint32_t group_end = workers;
        std::uint32_t node_end = workers;
        for (std::uint32_t at = workers; at-- > 0;) {
            WorkerRanges filled = ranges.at(slot_of_(at));
            filled.group_end = static_cast<std::uint16_t>(group_end);
            filled.node_end = static_cast<std::uint16_t>(node_end);
            ranges.set(slot_of_(at), filled);
            if (filled.group_begin == at) group_end = at;
            if (filled.node_begin == at) node_end = at;
        }
        return ranges;
    }

    // True when one of the first count places has the group or the node, so
    // its workers are not next to each other.  Complexity: O(count).
    [[nodiscard]] static bool is_group_in_prefix_(::foundation::core::View<WorkerPlace const> places,
                                                  std::uint32_t count, PlaceGroup group) noexcept {
        std::uint32_t seen = 0;
        for (WorkerPlace const place : places) {
            if (seen++ == count) return false;
            if (place.group == group) return true;
        }
        return false;
    }
    [[nodiscard]] static bool is_node_in_prefix_(::foundation::core::View<WorkerPlace const> places,
                                                 std::uint32_t count, PlaceNode node) noexcept {
        std::uint32_t seen = 0;
        for (WorkerPlace const place : places) {
            if (seen++ == count) return false;
            if (place.node == node) return true;
        }
        return false;
    }

    // The binding of a seat to its roster (the seats).
    [[nodiscard]] static ::foundation::ChannelBinding<SleepRoster> bind_(SleepRoster& roster) noexcept {
        return ::foundation::ChannelBinding<SleepRoster>{roster, ::foundation::BindingKey<SleepRoster>{}};
    }

    // Gives the claim of the seat of the worker back (the seats).
    void release_seat_(RosterWorker worker) noexcept {
        slots_.with_element(slot_of_(worker.raw()), [](ParkSlot& slot) noexcept { slot.seat_claim.release(); });
    }

    // The search and the park of the worker of a seat (the worker).
    template <WorkSearch Search>
    [[nodiscard]] auto search_and_park_(::fixy::futex::FutexKey key, RosterWorker worker, Search&& search) noexcept {
        CRUCIBLE_PRE(worker.raw() < workers_);
        static_cast<void>(state_.fetch_add_acq_rel(kSearchingOne));
        while (true) {
            for (std::uint32_t round = 0; round < kRoundsUntilSleepy; ++round) {
                auto found = ::foundation::linear::call_lent(search);
                if (found.is_some()) return leave_searching_(static_cast<decltype(found)&&>(found));
                CRUCIBLE_SPIN_PAUSE;
            }
            std::uint64_t const sleepy = become_sleepy_();
            auto found = ::foundation::linear::call_lent(search);
            if (found.is_some()) return leave_searching_(static_cast<decltype(found)&&>(found));
            if (try_mark_sleeping_(worker, sleepy)) park_(key, worker);
        }
    }

    template <class Found>
    [[nodiscard]] Found leave_searching_(Found&& found) noexcept {
        static_cast<void>(state_.fetch_sub_acq_rel(kSearchingOne));
        return static_cast<Found&&>(found);
    }

    // The move of an odd events counter to even of a post and of wake_one, so
    // each sleepy worker fails its CAS of step 4.  Gives the state after the
    // move.
    [[nodiscard]] std::uint64_t move_odd_events_() noexcept {
        std::uint64_t state = state_.load_acquire();
        while ((events_of_(state) & 1) != 0) {
            if (state_.cas_seq_cst(state, state + kEventsOne).is_ok()) return state + kEventsOne;
            state = state_.load_acquire();
        }
        return state;
    }

    // Step 2: the events counter that the worker watches, odd.
    [[nodiscard]] std::uint64_t become_sleepy_() noexcept {
        std::uint64_t state = state_.load_acquire();
        while ((events_of_(state) & 1) == 0) {
            if (state_.cas_seq_cst(state, state + kEventsOne).is_ok()) {
                state += kEventsOne;
                break;
            }
            state = state_.load_acquire();
        }
        ::foundation::core::fence_seq_cst();
        return events_of_(state);
    }

    // Step 4: true when the worker moved itself from searching to sleeping,
    // and false when a post moved the counter since step 2.
    [[nodiscard]] bool try_mark_sleeping_(RosterWorker worker, std::uint64_t sleepy) noexcept {
        std::uint32_t const index = worker.raw();
        slots_.with_element(slot_of_(index), [](ParkSlot& slot) noexcept { slot.word.store_release(kSleeping); });
        map_.with_element(map_word_of_(index), [index](::foundation::core::Atomic<std::uint64_t>& word) noexcept {
            static_cast<void>(word.fetch_or_acq_rel(bit_of_(index)));
        });
        std::uint64_t state = state_.load_acquire();
        while (events_of_(state) == sleepy) {
            if (state_.cas_seq_cst(state, state - kSearchingOne + kSleepingOne).is_ok()) return true;
            state = state_.load_acquire();
        }
        clear_bit_(index);
        slots_.with_element(slot_of_(index), [](ParkSlot& slot) noexcept { slot.word.store_release(kAwake); });
        return false;
    }

    // Step 5: parks until a waker marks the slot, then searches again.
    void park_(::fixy::futex::FutexKey key, RosterWorker worker) noexcept {
        std::uint32_t const index = worker.raw();
        ParkSlot const& slot = slots_.at(slot_of_(index));
        while (slot.word.load_acquire() == kSleeping) {
            static_cast<void>(::fixy::futex::detail::wait_on(key, slot.word, kSleeping, ::foundation::core::none)
                                  .expect("the kernel refused the futex wait of a worker on its own slot"));
        }
        slots_.with_element(slot_of_(index), [](ParkSlot& owned) noexcept { owned.word.store_release(kAwake); });
        clear_bit_(index);
        static_cast<void>(state_.fetch_sub_acq_rel(kSleepingOne - kSearchingOne));
    }

    void clear_bit_(std::uint32_t index) noexcept {
        map_.with_element(map_word_of_(index), [index](::foundation::core::Atomic<std::uint64_t>& word) noexcept {
            static_cast<void>(word.fetch_and_acq_rel(~bit_of_(index)));
        });
    }

    // Wakes one sleeper near the poster: in its group, its node, then the
    // roster (the post).  True when it claimed a sleeper.
    [[nodiscard]] bool wake_near_(::fixy::futex::FutexKey key,
                                  ::foundation::core::Option<RosterWorker> poster) noexcept {
        bool const has_woken_near = std::move(poster).match(
            [this, key](RosterWorker near) noexcept {
                WorkerRanges const ranges = ranges_.at(slot_of_(near.raw()));
                return wake_in_(key, ranges.group_begin, ranges.group_end)
                    || wake_in_(key, ranges.node_begin, ranges.node_end);
            },
            []() noexcept { return false; });
        return has_woken_near || wake_in_(key, 0, workers_);
    }

    // Claims the first set bit of [begin, end) of the sleeper map and wakes
    // its slot.  True when it claimed one.  Complexity: O(w) for the w words
    // of the range.
    [[nodiscard]] bool wake_in_(::fixy::futex::FutexKey key, std::uint32_t begin, std::uint32_t end) noexcept {
        for (std::uint32_t first = begin; first < end; first = (first / 64 + 1) * 64) {
            std::uint32_t const last = end < (first / 64 + 1) * 64 ? end : (first / 64 + 1) * 64;
            std::uint64_t const high = last % 64 == 0 ? ~std::uint64_t{0} : bit_of_(last) - 1;
            std::uint64_t const mask = high & ~(bit_of_(first) - 1);
            ::foundation::core::Index<kMapWords> const at = map_word_of_(first);
            std::uint64_t bits = map_.at(at).load_acquire() & mask;
            while (bits != 0) {
                std::uint64_t const bit = bits & (~bits + 1);
                std::uint64_t const before =
                    map_.with_element(at, [bit](::foundation::core::Atomic<std::uint64_t>& word) noexcept {
                        return word.fetch_and_acq_rel(~bit);
                    });
                if ((before & bit) != 0) {
                    wake_slot_(key, (first / 64) * 64 + static_cast<std::uint32_t>(__builtin_ctzll(bit)));
                    return true;
                }
                bits = before & mask & ~bit;
            }
        }
        return false;
    }

    // Marks a claimed slot and wakes its worker when it parks.
    void wake_slot_(::fixy::futex::FutexKey key, std::uint32_t index) noexcept {
        std::uint32_t const before = slots_.with_element(
            slot_of_(index), [](ParkSlot& slot) noexcept { return slot.word.exchange_acq_rel(kNotified); });
        if (before != kSleeping) return;
        static_cast<void>(wakes_.fetch_add_acq_rel(1));
        static_cast<void>(::fixy::futex::detail::wake_waiters(key, slots_.at(slot_of_(index)).word, 1)
                              .expect("the kernel refused the futex wake of the slot of a worker"));
    }

    alignas(64)::foundation::core::Atomic<std::uint64_t> state_{0};
    alignas(64)::foundation::core::Atomic<std::uint64_t> wakes_{0};
    alignas(64)::foundation::core::FixedArray<::foundation::core::Atomic<std::uint64_t>, kMapWords> map_{};
    alignas(64)::foundation::core::FixedArray<ParkSlot, MaxWorkers> slots_{};
    ::foundation::core::FixedArray<WorkerRanges, MaxWorkers> const ranges_{};
    std::uint32_t const workers_ = 0;
};

}  // namespace fixy::concurrent
